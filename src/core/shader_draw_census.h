#pragma once
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <tuple>

// Sampled original game shader pairs. The material route describes work on
// the logical draw. A deferred packet can be submitted after this hook.
struct NorthlightShaderDrawCensus {
    enum Class : unsigned { Wmo, Skinned, Rigid, ModelUnknown, Classes };
    enum Route : unsigned { Native, Fused, Deferred, Immediate, Fallback, Failed, Routes };
    static const char* className(unsigned c){
        constexpr const char* names[]={"wmo","skinned","rigid","model-unknown"};return names[c];
    }
    static const char* routeName(unsigned r){
        constexpr const char* names[]={"native","fused","deferred","immediate","fallback","failed"};return names[r];
    }
    struct Key {
        uint64_t vs=0,ps=0;
        Class kind=ModelUnknown;
        Route route=Native;
        unsigned known=0;
        bool operator==(const Key& b)const{
            return vs==b.vs&&ps==b.ps&&kind==b.kind&&route==b.route&&known==b.known;
        }
    };
    struct Bin {Key key;unsigned calls=0;uint64_t primitives=0;};
    static constexpr unsigned Capacity=256;
    static constexpr unsigned DefaultGpuSpans=256,MaxGpuSpans=8192;
    std::array<Bin,Capacity> bins{};
    Key draw{};
    unsigned top=0,used=0,eligible=0,submitted=0,overflow=0,targetCalls=0,primitives=0;
    unsigned gpuSpans=DefaultGpuSpans;
    uint64_t totalPrimitives=0,targetVs=0,targetPs=0;
    bool targeting=false,haveDraw=false;
    static std::unique_ptr<NorthlightShaderDrawCensus> configured(){
        const char* limit=std::getenv("NORTHLIGHT_PROFILE_SHADER_TOP");
        const char* pair=std::getenv("NORTHLIGHT_PROFILE_SHADER_PAIR");
        if(!limit&&!pair)return {};
        const char* spans=pair?std::getenv("NORTHLIGHT_PROFILE_SHADER_SPANS"):nullptr;
        unsigned topCount=8,gpuSpans=DefaultGpuSpans;
        auto parse=[](const char* a,const char* b,auto& out,int base){
            const auto result=std::from_chars(a,b,out,base);
            return result.ec==std::errc{}&&result.ptr==b;
        };
        uint64_t vs=0,ps=0;
        if((limit&&(!parse(limit,limit+std::strlen(limit),topCount,10)||!topCount||topCount>64))||
           (spans&&(!parse(spans,spans+std::strlen(spans),gpuSpans,10)||!gpuSpans||gpuSpans>MaxGpuSpans))||
           (pair&&(std::strlen(pair)!=33||pair[16]!=':'||!parse(pair,pair+16,vs,16)||!parse(pair+17,pair+33,ps,16)))){
            logf("SCENE_SHADER_CONFIG disabled=1 reason=invalid-option");return {};
        }
        auto result=std::unique_ptr<NorthlightShaderDrawCensus>(new(std::nothrow) NorthlightShaderDrawCensus);
        if(result){result->top=topCount;result->gpuSpans=gpuSpans;result->targeting=pair!=nullptr;result->targetVs=vs;result->targetPs=ps;}
        return result;
    }
    void reset(){used=eligible=submitted=overflow=targetCalls=0;totalPrimitives=0;haveDraw=false;}
    void observe(uint64_t vs,uint64_t ps,unsigned known,Class kind,unsigned count){
        draw={vs,ps,kind,Native,known};primitives=count;haveDraw=true;++eligible;
    }
    bool matches()const{return haveDraw&&targeting&&draw.known==3&&draw.vs==targetVs&&draw.ps==targetPs;}
    void submit(bool success){
        if(!success)draw.route=Failed;
        ++submitted;totalPrimitives+=primitives;targetCalls+=matches();
        auto end=bins.begin()+used;
        auto found=std::find_if(bins.begin(),end,[&](const Bin& bin){return bin.key==draw;});
        if(found==end){
            if(used==Capacity){++overflow;return;}
            *found={draw,0,0};++used;
        }
        ++found->calls;found->primitives+=primitives;
    }
    void report(uint64_t frame) {
        std::sort(bins.begin(),bins.begin()+used,[](const Bin& a,const Bin& b){
            if(a.calls!=b.calls)return a.calls>b.calls;
            return std::tie(a.key.vs,a.key.ps,a.key.known,a.key.kind,a.key.route)<std::tie(b.key.vs,b.key.ps,b.key.known,b.key.kind,b.key.route);
        });
        unsigned printed=0;uint64_t knownPrimitives=0;
        for(unsigned i=0;i<std::min(top,used);++i){
            const auto& b=bins[i];printed+=b.calls;knownPrimitives+=b.primitives;
            logf("SCENE_SHADER frame=%llu class=%s route=%s vs=%016llx ps=%016llx vsKnown=%u psKnown=%u calls=%u primitives=%llu",
                (unsigned long long)frame,className(b.key.kind),routeName(b.key.route),(unsigned long long)b.key.vs,
                (unsigned long long)b.key.ps,b.key.known&1,b.key.known>>1,b.calls,(unsigned long long)b.primitives);
        }
        logf("SCENE_SHADER_COVERAGE frame=%llu scope=world-material-native-hook eligible=%u submitted=%u otherCalls=%u otherPrimitives=%llu overflowCalls=%u keys=%u keyLimit=%u top=%u targetCalls=%u",
            (unsigned long long)frame,eligible,submitted,submitted-printed,(unsigned long long)(totalPrimitives-knownPrimitives),overflow,used,Capacity,top,targetCalls);
    }
};
