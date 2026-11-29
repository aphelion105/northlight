#pragma once
#include "particle_lights.h"
#include "saved_state.h"

// Replay the proven emissive sky draw at low resolution. Its own shader
// evaluates the animated opacity, colour and second texture.
class NorthlightNativeSkyFlash {
    static constexpr UINT Width=80,Height=45;
    static constexpr unsigned NoFrame=~0u;
    struct Slot {
        IDirect3DSurface9* surface=nullptr;
        IDirect3DQuery9* event=nullptr;
        unsigned frame=NoFrame;
        bool pending=false;
        void release(){
            if(event)event->Release();
            if(surface)surface->Release();
            *this={};
        }
    } slots[2];
    IDirect3DSurface9* staging=nullptr;
    bool refused=false;

    bool prepare(IDirect3DDevice9* d,Slot& slot){
        if(refused)return false;
        if(!staging&&FAILED(d->CreateOffscreenPlainSurface(Width,Height,D3DFMT_A8R8G8B8,
                                                           D3DPOOL_SYSTEMMEM,&staging,nullptr))){
            refused=true;
            return false;
        }
        if(slot.surface)return true;
        if(FAILED(d->CreateRenderTarget(Width,Height,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,
                                        &slot.surface,nullptr))||FAILED(d->CreateQuery(D3DQUERYTYPE_EVENT,&slot.event))){
            slot.release();
            refused=true;
            return false;
        }
        return true;
    }

    static unsigned strength(DWORD color){return std::max({(color>>16)&255u,(color>>8)&255u,color&255u});}
    bool read(IDirect3DDevice9* d,const Slot& slot,const float* projection,NorthlightParticleLights::Sample& sample){
        if(FAILED(d->GetRenderTargetData(slot.surface,staging)))return false;
        D3DLOCKED_RECT image{};
        if(FAILED(staging->LockRect(&image,nullptr,D3DLOCK_READONLY)))return false;
        const auto row=[&](UINT y){return reinterpret_cast<const DWORD*>(static_cast<const char*>(image.pBits)+y*image.Pitch);};
        UINT bestX=0,bestY=0,best=0;
        for(UINT y=0;y<Height;++y)for(UINT x=0;x<Width;++x){
            const unsigned value=strength(row(y)[x]);
            if(value>best){best=value;bestX=x;bestY=y;}
        }
        if(best<3){staging->UnlockRect();return false;}
        unsigned sum=0;
        float xsum=0,ysum=0;
        // Follow the brightest lobe if several bolts overlap in the frame.
        for(UINT y=bestY>3?bestY-3:0;y<std::min(Height,bestY+4);++y)
            for(UINT x=bestX>3?bestX-3:0;x<std::min(Width,bestX+4);++x){
                const unsigned weight=strength(row(y)[x]);
                if(weight*2<best)continue;
                sum+=weight;xsum+=(x+.5f)*weight;ysum+=(y+.5f)*weight;
            }
        const DWORD color=row(bestY)[bestX];
        staging->UnlockRect();
        sample.position[0]=(2*xsum/(sum*Width)-1)/projection[0];
        sample.position[1]=(1-2*ysum/(sum*Height))/projection[1];
        sample.position[2]=1/projection[2];
        for(unsigned c=0;c<3;++c){
            const float encoded=float((color>>(16-c*8))&255)/255;
            sample.rgb[c]=.22f*encoded*encoded;
        }
        return true;
    }
public:
    ~NorthlightNativeSkyFlash(){reset();}
    void reset(){
        for(auto& slot:slots)slot.release();
        if(staging)staging->Release();
        staging=nullptr;refused=false;
    }

    template<class Draw> bool replay(IDirect3DDevice9* d,NorthlightStateBlockPool& states,unsigned frame,Draw draw){
        Slot* slot=nullptr;
        for(auto& candidate:slots)if(!candidate.pending&&candidate.frame==frame)slot=&candidate;
        const bool first=!slot;
        if(first)for(auto& candidate:slots)if(!candidate.pending){slot=&candidate;break;}
        if(!slot||!prepare(d,*slot))return false;
        SavedState saved(d,&states);
        if(!saved.ok)return false;
        d->SetDepthStencilSurface(nullptr);
        for(DWORD i=1;i<4;++i)d->SetRenderTarget(i,nullptr);
        if(FAILED(d->SetRenderTarget(0,slot->surface)))return false;
        const D3DVIEWPORT9 sky={0,0,Width,Height,saved.viewport.MinZ,saved.viewport.MaxZ};
        if(FAILED(d->SetViewport(&sky)))return false;
        for(auto state:{D3DRS_ZENABLE,D3DRS_ZWRITEENABLE,D3DRS_STENCILENABLE,D3DRS_SCISSORTESTENABLE})
            d->SetRenderState(state,FALSE);
        if(first&&FAILED(d->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0)))return false;
        if(FAILED(draw())){slot->frame=NoFrame;return false;}
        slot->frame=frame;
        return true;
    }

    bool collect(IDirect3DDevice9* d,unsigned frame,const float* projection,
                 NorthlightParticleLights::Sample& sample,unsigned& sampledFrame){
        Slot* latest=nullptr;
        for(auto& slot:slots){
            if(slot.pending){
                const auto hr=slot.event->GetData(nullptr,0,0);
                if(hr==S_FALSE)continue;
                slot.pending=false;
                if(hr==S_OK&&frame-slot.frame<=2&&(!latest||frame-slot.frame<frame-latest->frame))latest=&slot;
            }else if(slot.frame==frame){
                slot.pending=SUCCEEDED(slot.event->Issue(D3DISSUE_END));
            }
        }
        if(!latest)return false;
        sampledFrame=latest->frame;
        latest->frame=NoFrame;
        return projection&&read(d,*latest,projection,sample);
    }
};
