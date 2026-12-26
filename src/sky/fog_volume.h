#pragma once
#include "atmosphere_parameters.h"
#include "fog_volume_compiled_shaders.h"
#include "screen_quad.h"

// Three RGBA16F atlases: coefficients/history and two prefix-scan scratch images.
// The screen depth only participates in resolve, so receiver motion cannot drag history.
struct NorthlightFogVolume {
    IDirect3DTexture9* texture[3]={};IDirect3DSurface9* surface[3]={};
#if defined(_WIN32) && defined(__i386__)
    static constexpr unsigned SparseActor=10,InjectCount=SparseActor+1;
#else
    static constexpr unsigned InjectCount=10;
#endif
    static constexpr unsigned NoisyActor=2;
    IDirect3DPixelShader9* inject[InjectCount]={},*temporal=nullptr,*prefix=nullptr,*prefixFirst=nullptr,*resolve=nullptr;
    unsigned cellWidth=0,cellHeight=0,history=2,result=1;
    bool valid=false,refused=false,cacheReady=false;
    float previous[4]={};
    unsigned updates=0,reuses=0,unsupported=0;
    DWORD shaderSlots=0,maxWidth=0,maxHeight=0,retryAt=0;
    static bool temporary(HRESULT hr){return hr==D3DERR_OUTOFVIDEOMEMORY||hr==E_OUTOFMEMORY||hr==D3DERR_DEVICELOST||hr==D3DERR_DEVICENOTRESET;}
    bool waiting()const{return retryAt&&LONG(GetTickCount()-retryAt)<0;}
    template<class T>static void drop(T*& p){if(p)p->Release();p=nullptr;}
    void reset(){
        for(auto*& p:surface)drop(p);for(auto*& p:texture)drop(p);for(auto*& p:inject)drop(p);
        drop(temporal);drop(prefix);drop(prefixFirst);drop(resolve);cellWidth=cellHeight=unsupported=shaderSlots=maxWidth=maxHeight=retryAt=0;valid=refused=cacheReady=false;
    }
    bool capabilities(IDirect3DDevice9* d){
        if(refused||waiting())return false;
        if(shaderSlots)return true;
        D3DCAPS9 caps{};const HRESULT hr=d->GetDeviceCaps(&caps);
        if(FAILED(hr)){if(temporary(hr))retryAt=GetTickCount()+1000;else refused=true;return false;}
        shaderSlots=caps.MaxPixelShader30InstructionSlots;maxWidth=caps.MaxTextureWidth;maxHeight=caps.MaxTextureHeight;
        refused=shaderSlots<std::max({kVolumeTemporalShaderSlots,kVolumePrefixShaderSlots,kVolumePrefixFirstShaderSlots,kVolumeResolveShaderSlots});
        return !refused;
    }
    IDirect3DPixelShader9* injectShader(IDirect3DDevice9* d,unsigned variant){
        if(variant>=InjectCount)return nullptr;
        if(inject[variant]||(unsupported&(1u<<variant)))return inject[variant];
        if(!capabilities(d))return nullptr;
        static const DWORD* const code[]={kVolumeInjectShader,kVolumeInjectQuietShader,kVolumeInjectActorShader,kVolumeInjectActorQuietShader,
            kVolumeInjectTransitionShader,kVolumeInjectQuietTransitionShader,kVolumeInjectActorTransitionShader,kVolumeInjectActorQuietTransitionShader,kVolumeInjectAmbientShader,kVolumeInjectAmbientQuietShader
#if defined(_WIN32) && defined(__i386__)
            ,kVolumeInjectActorZeroShader
#endif
        };
        static const unsigned slots[]={kVolumeInjectShaderSlots,kVolumeInjectQuietShaderSlots,kVolumeInjectActorShaderSlots,kVolumeInjectActorQuietShaderSlots,
            kVolumeInjectTransitionShaderSlots,kVolumeInjectQuietTransitionShaderSlots,kVolumeInjectActorTransitionShaderSlots,kVolumeInjectActorQuietTransitionShaderSlots,kVolumeInjectAmbientShaderSlots,kVolumeInjectAmbientQuietShaderSlots
#if defined(_WIN32) && defined(__i386__)
            ,kVolumeInjectActorZeroShaderSlots
#endif
        };
        static_assert(sizeof(code)/sizeof(code[0])==InjectCount&&sizeof(slots)/sizeof(slots[0])==InjectCount);
        const HRESULT hr=slots[variant]>shaderSlots?D3DERR_NOTAVAILABLE:d->CreatePixelShader(code[variant],&inject[variant]);
        if(FAILED(hr)){
            drop(inject[variant]);
            // Optional shader failure must not delay the ordinary atlas.
            if(variant<10&&temporary(hr))retryAt=GetTickCount()+1000;
            else unsupported|=1u<<variant;
        }
        return inject[variant];
    }
    bool resources(IDirect3DDevice9* d,unsigned w,unsigned h){
        if(texture[0])return true;if(refused||waiting())return false;
        cellWidth=std::max(1u,(w+15)/16);cellHeight=std::max(1u,(h+15)/16);
        if(!capabilities(d))return false;
        if(cellWidth*8>maxWidth||cellHeight*8>maxHeight){refused=true;return false;}
        HRESULT hr=d->CreatePixelShader(kVolumeTemporalShader,&temporal);
        if(SUCCEEDED(hr))hr=d->CreatePixelShader(kVolumePrefixShader,&prefix);
        if(SUCCEEDED(hr))hr=d->CreatePixelShader(kVolumePrefixFirstShader,&prefixFirst);
        if(SUCCEEDED(hr))hr=d->CreatePixelShader(kVolumeResolveShader,&resolve);
        for(unsigned i=0;i<3&&SUCCEEDED(hr);++i){
            hr=d->CreateTexture(cellWidth*8,cellHeight*8,1,D3DUSAGE_RENDERTARGET,D3DFMT_A16B16G16R16F,D3DPOOL_DEFAULT,&texture[i],nullptr);
            if(SUCCEEDED(hr))hr=texture[i]->GetSurfaceLevel(0,&surface[i]);
        }
        if(FAILED(hr)){reset();if(temporary(hr))retryAt=GetTickCount()+1000;else refused=true;return false;}
        return true;
    }
    void grid(IDirect3DDevice9* d,float range){
        const float size[]={float(cellWidth),float(cellHeight),1.f/(cellWidth*8),1.f/(cellHeight*8)};
        const float pass[]={range,0,0,0};d->SetPixelShaderConstantF(154,size,1);d->SetPixelShaderConstantF(155,pass,1);
    }
    static void sampler(IDirect3DDevice9* d,unsigned s){
        d->SetSamplerState(s,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);d->SetSamplerState(s,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
        d->SetSamplerState(s,D3DSAMP_MIPFILTER,D3DTEXF_NONE);d->SetSamplerState(s,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);d->SetSamplerState(s,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);d->SetSamplerState(s,D3DSAMP_SRGBTEXTURE,FALSE);
    }
    bool target(IDirect3DDevice9* d,unsigned i){
        // Unbind both atlas readers before rotating render targets (native D3D9).
        d->SetTexture(0,nullptr);d->SetTexture(2,nullptr);
        return SUCCEEDED(d->SetRenderTarget(0,surface[i]));
    }
    HRESULT draw(IDirect3DDevice9* d,unsigned top=0){
        const unsigned width=cellWidth*8,height=cellHeight*8;
        const D3DVIEWPORT9 viewport{0,top,width,height-top,0,1};
        d->SetViewport(&viewport);
        return NorthlightScreen::drawQuad(d,width,height);
    }
    unsigned raw()const{return (history+1)%3;}
    bool injection(IDirect3DDevice9* d,IDirect3DPixelShader9* shader,float range,bool noisy,bool first){
        if(!shader)return false;
        d->SetPixelShader(shader);d->SetRenderState(D3DRS_COLORWRITEENABLE,first?15:7);
        d->SetRenderState(D3DRS_ALPHABLENDENABLE,!first);d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_ONE);d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_ONE);d->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD);d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE,FALSE);
        float pass[]={range,0,0,NorthlightAtmosphere::FirstSample};d->SetPixelShaderConstantF(155,pass,1);
        if(FAILED(draw(d)))return false;
        if(noisy){pass[3]=NorthlightAtmosphere::SecondSample;d->SetPixelShaderConstantF(155,pass,1);d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);
            if(FAILED(draw(d)))return false;d->SetRenderState(D3DRS_ALPHABLENDENABLE,!first);}
        return true;
    }
    // Caller has finished additive source injection into raw().
    template<class Mark>
    bool integrate(IDirect3DDevice9* d,float range,const float projection[4],bool useHistory,Mark mark){
        const unsigned input=raw(),next=(history+2)%3;
        float pass[]={range,0,valid&&useHistory?.85f:0.f,0};
        valid=false; // Never cache a partially written temporal/prefix sequence.
        cacheReady=pass[2]==0;
        sampler(d,0);
        if(cacheReady){
            // With zero history weight the coefficient atlas is already the new history.
            history=input;
        }else{
            if(!target(d,next))return false;
            sampler(d,2);d->SetTexture(0,texture[input]);d->SetTexture(2,texture[history]);
            d->SetPixelShaderConstantF(155,pass,1);d->SetPixelShaderConstantF(156,previous,1);d->SetPixelShader(temporal);
            if(FAILED(draw(d)))return false;
            history=next;
        }
        mark("FogAtlasTemporal");
        previous[0]=projection[0];previous[1]=projection[1];previous[2]=projection[2];previous[3]=range;
        unsigned source=history;
        const unsigned scratch[2]={(history+2)%3,(history+1)%3};
        static constexpr const char* labels[]={"FogAtlasPrefix1","FogAtlasPrefix2","FogAtlasPrefix3",
            "FogAtlasPrefix4","FogAtlasPrefix5","FogAtlasPrefix6"};
        // The first draw integrates the coefficients and combines adjacent slices.
        for(unsigned step=0;step<6;++step){
            const unsigned dest=scratch[step&1];
            if(!target(d,dest))return false;
            d->SetTexture(0,texture[source]);pass[1]=float(1u<<step);pass[2]=0;
            d->SetPixelShaderConstantF(155,pass,1);
            // Steps 1 through 5 share one shader. RT and texture changes do
            // not unbind a pixel shader. Never publish a failed sequence.
            if(step<2&&FAILED(d->SetPixelShader(step?prefix:prefixFirst)))return false;
            // These complete rows were already final when this target was last written.
            const unsigned settledRows=step>=4?(1u<<(step-4))*cellHeight:0;
            if(FAILED(draw(d,settledRows)))return false;source=dest;
            mark(labels[step]);
        }
        result=source;valid=true;++updates;return true;
    }
    bool integrate(IDirect3DDevice9* d,float range,const float projection[4],bool useHistory){
        return integrate(d,range,projection,useHistory,[](const char*){});
    }
    bool composite(IDirect3DDevice9* d,IDirect3DSurface9* output,unsigned w,unsigned h){
        d->SetTexture(0,nullptr);d->SetTexture(2,nullptr);
        if(FAILED(d->SetRenderTarget(0,output)))return false;
        sampler(d,0);d->SetTexture(0,texture[result]);d->SetPixelShader(resolve);
        D3DVIEWPORT9 vp={0,0,w,h,0,1};d->SetViewport(&vp);
        const bool ok=SUCCEEDED(NorthlightScreen::drawQuad(d,w,h));d->SetTexture(0,nullptr);return ok;
    }
};
