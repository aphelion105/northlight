#pragma once
#include "celestial_glow.h"
#include "weather_effects.h"
#include "celestial_disc_compiled_shaders.h"
#include "saved_state.h"
#include "screen_quad.h"

// One in-flight 1x1 measurement of the sky foreground around a celestial source.
// Scene depth is deliberately excluded: buildings hide the disc only for
// the camera, whereas foreground cloud transmission applies to the world.
class NorthlightNativeSkyVisibility {
    IDirect3DPixelShader9* shader=nullptr;
    IDirect3DQuery9* query=nullptr;
    IDirect3DSurface9 *target=nullptr,*cpu=nullptr;
    bool pending=false,refused=false,measured=false;
    unsigned submitted=0;
    DWORD measuredAt=0,tick=0;
    float sample=1.f,visible=1.f;
    NorthlightWeatherEffects::StormTransmission cloud;
    template<class T> static void release(T*& p){if(p)p->Release();p=nullptr;}
    bool prepare(IDirect3DDevice9* d){
        if(refused)return false;
        if(shader)return true;
        if(FAILED(d->CreatePixelShader(kMoonSkyboxTransmissionPSShader,&shader))||
           FAILED(d->CreateQuery(D3DQUERYTYPE_EVENT,&query))||
           FAILED(d->CreateRenderTarget(1,1,D3DFMT_R32F,D3DMULTISAMPLE_NONE,0,FALSE,&target,nullptr))||
           FAILED(d->CreateOffscreenPlainSurface(1,1,D3DFMT_R32F,D3DPOOL_SYSTEMMEM,&cpu,nullptr))){
            reset();refused=true;return false;
        }
        return true;
    }
public:
    ~NorthlightNativeSkyVisibility(){reset();}
    void reset(){
        release(shader);release(query);release(target);release(cpu);
        pending=refused=measured=false;submitted=measuredAt=tick=0;
        sample=visible=1.f;cloud={};
    }
    float gain()const{return visible;}
    bool valid()const{return measured;}
    bool hasHistory()const{return pending||measured||visible<1.f;}
    void observe(IDirect3DDevice9* d,IDirect3DTexture9* layers,const NorthlightCelestialDisc::Disc& disc,
                 const float* view,const float* projection,unsigned width,unsigned height,unsigned frame,DWORD now,bool outsideBillboard,float storm=0){
        bool sampled=false;
        if(pending){
            const HRESULT ready=query->GetData(nullptr,0,0);
            if(ready!=S_FALSE)pending=false;
            if(ready==S_OK&&SUCCEEDED(d->GetRenderTargetData(target,cpu))){
                D3DLOCKED_RECT lock{};
                if(SUCCEEDED(cpu->LockRect(&lock,nullptr,D3DLOCK_READONLY))){
                    const float value=*static_cast<const float*>(lock.pBits);
                    if(std::isfinite(value)){
                        sample=std::clamp(value,0.f,1.f);measuredAt=now;measured=sampled=true;
                    }
                    cpu->UnlockRect();
                }
            }
        }
        measured=measured&&DWORD(now-measuredAt)<1500;
        const float goal=cloud.target(sample,measured,sampled,storm);
        const float step=tick?std::min<DWORD>(now-tick,100)*.001f:.1f;
        tick=now;
        visible+=(goal-visible)*(1-std::exp(-step/(goal<visible?.060f:.140f)));
        if(std::abs(visible-goal)<.002f)visible=goal;
        if(pending||!layers||(submitted&&frame-submitted<3))return;
        float taps[45][4]={};
        // The annulus is wider than the disc. Use its visible taps when the
        // sun enters the view so the light does not switch on a 75% threshold.
        const float minVisible=outsideBillboard?.25f:.75f;
        if(NorthlightCelestialGlow::sourceTaps(disc,view,projection,width,height,1.f,outsideBillboard,taps)<minVisible||!prepare(d))return;
        SavedState saved(d);if(!saved.ok)return;
        d->SetDepthStencilSurface(nullptr);
        for(unsigned slot=1;slot<4;++slot)d->SetRenderTarget(slot,nullptr);
        if(FAILED(d->SetRenderTarget(0,target)))return;
        for(auto state:{D3DRS_ZENABLE,D3DRS_ZWRITEENABLE,D3DRS_ALPHATESTENABLE,D3DRS_FOGENABLE,
                        D3DRS_STENCILENABLE,D3DRS_SCISSORTESTENABLE,D3DRS_ALPHABLENDENABLE,
                        D3DRS_SRGBWRITEENABLE,D3DRS_CLIPPLANEENABLE,D3DRS_WRAP0})d->SetRenderState(state,0);
        d->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID);d->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
        d->SetRenderState(D3DRS_COLORWRITEENABLE,15);
        d->SetVertexShader(nullptr);d->SetStreamSourceFreq(0,1);d->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX1);
        d->SetPixelShader(shader);d->SetTexture(6,layers);
        d->SetSamplerState(6,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);d->SetSamplerState(6,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
        d->SetSamplerState(6,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);d->SetSamplerState(6,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
        d->SetSamplerState(6,D3DSAMP_MIPFILTER,D3DTEXF_NONE);d->SetSamplerState(6,D3DSAMP_SRGBTEXTURE,FALSE);
        d->SetPixelShaderConstantF(13,taps[13],32);
        if(SUCCEEDED(NorthlightScreen::drawViewportQuad(d,1,1))&&SUCCEEDED(query->Issue(D3DISSUE_END))){
            pending=true;submitted=frame;
        }
    }
};
