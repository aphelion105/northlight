#pragma once
#include <d3d9.h>
#include <array>
#include <cstdlib>

// Optional sampling of the game's actual skinned submissions. A zero
// includes depth, alpha and stencil rejection. Never wait for the GPU.
struct NorthlightCrowdVisibilityProbe {
    struct Item {IDirect3DQuery9 *query=nullptr,*control=nullptr;bool paired=false,bounded=false;unsigned triangles=0,kind=0;};
    std::array<Item,768> items{};
    unsigned used=0,ordinal=0,sourceFrame=0;
    struct Latency {unsigned calls=0,ready=0,zero=0;};
    Latency latency[4]{};
    static constexpr unsigned intervals[4]={8,32,128,256};
    bool enabled=std::getenv("NORTHLIGHT_CROWD_VISIBILITY")!=nullptr;
    bool take(unsigned frame){
        return enabled&&(frame%31==0||frame%31==15)&&(!used||sourceFrame==frame)&&used<items.size();
    }
    void reset(){
        for(auto& item:items){if(item.query)item.query->Release();if(item.control)item.control->Release();item={};}
        used=ordinal=sourceFrame=0;
        for(auto& row:latency)row={};
    }
    template<class Repeat> HRESULT compareDepth(Item& item,IDirect3DDevice9* d,Repeat repeat){
        item.paired=false;
        if(!item.control&&FAILED(d->CreateQuery(D3DQUERYTYPE_OCCLUSION,&item.control)))return S_OK;
        if(!item.control)return S_OK;
        // Keep the original depth test for the game submission. Repeat on
        // the same device without any writes, only changing depth acceptance.
        constexpr D3DRENDERSTATETYPE states[]={D3DRS_COLORWRITEENABLE,D3DRS_COLORWRITEENABLE1,
            D3DRS_COLORWRITEENABLE2,D3DRS_COLORWRITEENABLE3,D3DRS_STENCILWRITEMASK,D3DRS_ZWRITEENABLE,D3DRS_ZFUNC};
        constexpr DWORD values[]={0,0,0,0,0,FALSE,D3DCMP_ALWAYS};
        DWORD before[7]{};
        for(unsigned k=0;k<7;++k)if(FAILED(d->GetRenderState(states[k],before+k)))return S_OK;
        unsigned n=0;
        while(n<7){
            if(before[n]!=values[n]&&FAILED(d->SetRenderState(states[n],values[n])))break;
            ++n;
        }
        if(n==7&&SUCCEEDED(item.control->Issue(D3DISSUE_BEGIN))){
            const auto hr=repeat();const auto end=item.control->Issue(D3DISSUE_END);
            item.paired=SUCCEEDED(hr)&&SUCCEEDED(end);
        }
        bool restored=true;
        while(n){--n;if(before[n]!=values[n]&&FAILED(d->SetRenderState(states[n],before[n])))restored=false;}
        return restored?S_OK:E_FAIL;
    }
    template<class Draw,class Repeat> HRESULT submit(IDirect3DDevice9* d,unsigned frame,unsigned triangles,unsigned kind,bool bounded,Draw draw,Repeat repeat){
        if(((ordinal++ + frame/31)&7u)!=0)return draw();
        // A separate sample frame measures availability without the
        // control repeats. Never force a flush to obtain a result.
        if(frame%31==15)for(unsigned i=0;i<4;++i){
            if(used<intervals[i])continue;
            auto& row=latency[i];++row.calls;
            DWORD pixels=0;
            if(items[used-intervals[i]].query->GetData(&pixels,sizeof pixels,0)==S_OK){
                ++row.ready;row.zero+=pixels==0;
            }
        }
        auto& item=items[used];
        if(!item.query&&FAILED(d->CreateQuery(D3DQUERYTYPE_OCCLUSION,&item.query)))return draw();
        if(!item.query||FAILED(item.query->Issue(D3DISSUE_BEGIN)))return draw();
        const auto result=draw();
        if(SUCCEEDED(item.query->Issue(D3DISSUE_END))&&SUCCEEDED(result)){
            sourceFrame=frame;item.triangles=triangles;item.kind=kind;item.bounded=bounded;++used;
            if(frame%31==0&&FAILED(compareDepth(item,d,repeat)))return E_FAIL;
        }
        return result;
    }
    template<class Log> void poll(unsigned frame,Log log){
        ordinal=0;
        if(!used||frame-sourceFrame<3)return;
        if(sourceFrame%31==15){
            for(unsigned i=0;i<4;++i){
                auto& row=latency[i];
                if(row.calls)log("CROWD_QUERY_READY frame=%u drawsLater=%u checks=%u ready=%u zero=%u",
                    sourceFrame,8*intervals[i],row.calls,row.ready,row.zero);
                row={};
            }
            used=0;
            return;
        }
        struct Counts {unsigned draws=0,zero=0,tris=0,hidden=0,tiny=0,unknown=0,paired=0,bounded=0,depth=0,boundedDepth=0,depthTris=0,other=0,reverse=0;};
        Counts totals[3]{};
        for(unsigned i=0;i<used;++i){
            auto& item=items[i];auto& row=totals[item.kind];
            DWORD pixels=0;
            if(item.query->GetData(&pixels,sizeof pixels,0)!=S_OK){++row.unknown;continue;}
            ++row.draws;row.tris+=item.triangles;
            if(!pixels){++row.zero;row.hidden+=item.triangles;}
            else if(pixels<=16)++row.tiny;
            DWORD control=0;
            if(item.paired&&item.control->GetData(&control,sizeof control,0)==S_OK){
                ++row.paired;row.bounded+=item.bounded;
                if(!pixels&&control){++row.depth;row.boundedDepth+=item.bounded;row.depthTris+=item.triangles;}
                else if(!pixels)++row.other;
                if(pixels>control)++row.reverse;
            }
        }
        for(unsigned i=0;i<3;++i){
            const auto& row=totals[i];
            if(row.draws||row.unknown)log("CROWD_VISIBILITY frame=%u kind=%u draws=%u zero=%u tiny=%u triangles=%u rejectedTriangles=%u unknown=%u paired=%u depth=%u depthTriangles=%u other=%u reverse=%u bounded=%u boundedDepth=%u stride=8",
                sourceFrame,i,row.draws,row.zero,row.tiny,row.tris,row.hidden,row.unknown,row.paired,row.depth,row.depthTris,row.other,row.reverse,row.bounded,row.boundedDepth);
        }
        used=0;
    }
};
