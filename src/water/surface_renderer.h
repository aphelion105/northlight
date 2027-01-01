#pragma once
#include "surface_compiled_shaders.h"
#include "screen_quad.h"
#include "quality_settings.h"
#include "surface_frame.h"
#include "heat_shimmer.h"
#include "weather_lens.h"
#include "weather_sand_lens.h"
#include "weather_texture_data.h"
#include "weather_roof.h"
#include <cstring>
#include <optional>
#include <memory>

// Included after SavedState, drop, logf and NameMaskCompositeBind.
class NorthlightSurfaceRenderer {
    friend struct NorthlightWeatherLensTestAccess;
    friend struct NorthlightWeatherArtTestAccess;
    IDirect3DDevice9* d;NorthlightStateBlockPool stateBlocks;
    IDirect3DPixelShader9* heatPS=nullptr;
    IDirect3DPixelShader9* weatherPS[4]={};IDirect3DPixelShader9* lensPS=nullptr;bool failed=false,lensFailed=false,weatherUsed=false;
    IDirect3DPixelShader9* coatingPS[2]={};bool coatingFailed[2]={};NorthlightWeatherSand::State sandState;
    IDirect3DTexture9* art[3]={};bool artFailed[3]={};
    IDirect3DTexture9* roofTexture=nullptr;
    std::shared_ptr<const NorthlightWeatherShelter::Roof> uploadedRoof;
    NorthlightWeatherMotion::Tracker motion;
    NorthlightWeatherLens::State lensState;
    bool backdrop=false;
    std::array<NorthlightWeatherLens::IndexedQuad,NorthlightWeatherLens::VisibleCapacity> lensQuads;
    HRESULT drawParticles(const NorthlightWeatherLens::Batch& batch,unsigned height,float aspect){
        batch.expand(lensQuads,height,aspect);
        d->SetPixelShader(lensPS);
        d->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX4|D3DFVF_TEXCOORDSIZE4(2)|D3DFVF_TEXCOORDSIZE4(3));
        return d->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST,0,4*batch.count,2*batch.count,
            NorthlightWeatherLens::QuadIndices.data(),D3DFMT_INDEX16,lensQuads.data(),sizeof(NorthlightWeatherLens::Vertex));
    }
    bool check(HRESULT hr,const char* stage){if(SUCCEEDED(hr))return true;if(!failed)logf("SURFACE disabled: %s hr=0x%08lx (native weather retained)",stage,(unsigned long)hr);failed=true;return false;}
    // The caller restores a whole batch; standalone passes own their snapshot.
    std::optional<SavedState> saveState(const SavedState* enclosing){
        if(enclosing&&enclosing->coversDevice(d))return std::nullopt;
        return std::optional<SavedState>(std::in_place,d,&stateBlocks);
    }
    HRESULT quad(UINT w,UINT h){D3DVIEWPORT9 vp={0,0,w,h,0,1};d->SetViewport(&vp);return NorthlightScreen::drawQuad(d,w,h);}
    void state(){
        d->SetDepthStencilSurface(nullptr);for(unsigned i=1;i<4;++i)d->SetRenderTarget(i,nullptr);d->SetVertexShader(nullptr);d->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX1);d->SetStreamSourceFreq(0,1);
        for(auto s:{D3DRS_ZENABLE,D3DRS_ZWRITEENABLE,D3DRS_ALPHATESTENABLE,D3DRS_ALPHABLENDENABLE,D3DRS_SEPARATEALPHABLENDENABLE,D3DRS_STENCILENABLE,D3DRS_SCISSORTESTENABLE,D3DRS_FOGENABLE,D3DRS_LIGHTING,D3DRS_SRGBWRITEENABLE,D3DRS_CLIPPLANEENABLE,D3DRS_WRAP0})d->SetRenderState(s,0);
        d->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);d->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID);d->SetRenderState(D3DRS_COLORWRITEENABLE,15);d->SetRenderState(D3DRS_MULTISAMPLEMASK,0xffffffff);d->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS,TRUE);
        d->SetTextureStageState(0,D3DTSS_TEXCOORDINDEX,0);d->SetTextureStageState(0,D3DTSS_TEXTURETRANSFORMFLAGS,D3DTTFF_DISABLE);
        DWORD point=0;d->GetRenderState(D3DRS_POINTSIZE,&point);if(point==MAKEFOURCC('A','2','M','1'))d->SetRenderState(D3DRS_POINTSIZE,MAKEFOURCC('A','2','M','0'));
        for(unsigned i=0;i<8;++i){d->SetTexture(i,nullptr);d->SetSamplerState(i,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);d->SetSamplerState(i,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);d->SetSamplerState(i,D3DSAMP_MINFILTER,i==0||i==4?D3DTEXF_LINEAR:D3DTEXF_POINT);d->SetSamplerState(i,D3DSAMP_MAGFILTER,i==0||i==4?D3DTEXF_LINEAR:D3DTEXF_POINT);d->SetSamplerState(i,D3DSAMP_MIPFILTER,D3DTEXF_NONE);d->SetSamplerState(i,D3DSAMP_MAXMIPLEVEL,0);d->SetSamplerState(i,D3DSAMP_MIPMAPLODBIAS,0);d->SetSamplerState(i,D3DSAMP_SRGBTEXTURE,FALSE);}
    }
    void blend(){d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);d->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD);d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_ONE);d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);}
    bool ensureArt(unsigned index){
        if(art[index])return true;if(artFailed[index])return false;
        using namespace NorthlightWeatherArt;
        UINT w=index==2?kNoiseWidth:index?kSnowWidth:kFrostWidth,h=index==2?kNoiseHeight:index?kSnowHeight:kFrostHeight;
        const unsigned char* bytes=index==2?kNoiseTexels:index?kSnowTexels:kFrostTexels;
        HRESULT hr=d->CreateTexture(w,h,0,0,D3DFMT_L8,D3DPOOL_MANAGED,&art[index],nullptr);
        if(SUCCEEDED(hr))for(UINT level=0,levels=art[index]->GetLevelCount();level<levels;++level){
            D3DLOCKED_RECT lock{};hr=art[index]->LockRect(level,&lock,nullptr,0);if(FAILED(hr))break;
            for(UINT y=0;y<h;++y)std::memcpy(static_cast<char*>(lock.pBits)+y*lock.Pitch,bytes+y*w,w);
            hr=art[index]->UnlockRect(level);if(FAILED(hr))break;
            bytes+=w*h;w=std::max(1u,w/2);h=std::max(1u,h/2);
        }
        if(FAILED(hr)){drop(art[index]);artFailed[index]=true;logf("SURFACE weather material unavailable: %u",index);return false;}return true;
    }
    void bindArt(unsigned index,unsigned sampler){
        d->SetTexture(sampler,art[index]);d->SetSamplerState(sampler,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);d->SetSamplerState(sampler,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);d->SetSamplerState(sampler,D3DSAMP_MIPFILTER,D3DTEXF_LINEAR);
    }
public:
    struct BindingAudit {
        void (*record)(void*,const char*,unsigned,HRESULT);
        void* context;
        void operator()(const char* entry,unsigned samplers,HRESULT draw)const{
            if(record)record(context,entry,samplers,draw);
        }
    };
    explicit NorthlightSurfaceRenderer(IDirect3DDevice9* device):d(device),stateBlocks(device){}
    ~NorthlightSurfaceRenderer(){reset();for(auto& p:weatherPS)drop(p);for(auto& p:coatingPS)drop(p);for(auto& p:art)drop(p);drop(lensPS);drop(heatPS);}
    void reset(){drop(roofTexture);uploadedRoof.reset();stateBlocks.clear();failed=lensFailed=weatherUsed=false;lensState={};sandState={};motion={};coatingFailed[0]=coatingFailed[1]=false;for(auto& f:artFailed)f=false;}
    void setBackdrop(bool menu){
        if(backdrop==menu)return;
        backdrop=menu;lensState.clear();sandState={};motion={};
    }
    void setMotion(const NorthlightSurfaceFrame& context,unsigned kind,const NorthlightQuality::Settings& q,double time,float intensity=1.f){motion.update(context,kind,q.weatherWindDirection,q.weatherWindStrength,q.weatherCameraMotion!=0,time,intensity);}
    const NorthlightWeatherMotion::Flow& weatherFlow()const{return motion.flow;}
    void endFrame(){if(!weatherUsed||failed)stateBlocks.clear();weatherUsed=false;}
    unsigned lensParticleCount()const{return lensState.count;}
    unsigned lensMergeCount()const{return lensState.merges;}
    float frostCoverage()const{return lensState.frost;}
    void precipitation(IDirect3DSurface9* targetSurface,IDirect3DTexture9* finalDepth,UINT w,UINT h,const NorthlightSurfaceFrame& context,NorthlightQuality::Preset preset,IDirect3DSurface9* nameDepth,const SavedState* enclosingState=nullptr,std::shared_ptr<const NorthlightWeatherShelter::Roof> roof={},BindingAudit audit={}){
        if(failed||!finalDepth||context.c[3][0]<=0)return;const bool snow=context.c[3][1]>.5f;if(snow&&!ensureArt(1))return;
        auto saved=saveState(enclosingState);if(saved&&!saved->ok)return;state();unsigned i=(preset==NorthlightQuality::Preset::Performance?2:0)+(snow?1:0);
        weatherUsed=true;
        const DWORD* shaders[]={kRainQualityShader,kSnowQualityShader,kRainPerformanceShader,kSnowPerformanceShader};
        if(!weatherPS[i]&&!check(d->CreatePixelShader(shaders[i],&weatherPS[i]),"precipitation shader"))return;
        if(!check(d->SetRenderTarget(0,targetSurface),"precipitation target"))return;blend();d->SetRenderState(D3DRS_COLORWRITEENABLE,7);d->SetPixelShader(weatherPS[i]);d->SetTexture(3,finalDepth);d->SetPixelShaderConstantF(0,&context.c[0][0],10);
        if(roof&&uploadedRoof!=roof){
            if(!roofTexture&&!check(d->CreateTexture(roof->Size,roof->Size,1,0,D3DFMT_R32F,D3DPOOL_MANAGED,&roofTexture,nullptr),"weather roof texture"))return;
            D3DLOCKED_RECT lock{};if(!check(roofTexture->LockRect(0,&lock,nullptr,0),"weather roof upload"))return;
            for(unsigned y=0;y<roof->Size;++y)std::memcpy(static_cast<char*>(lock.pBits)+y*lock.Pitch,roof->height.data()+y*roof->Size,roof->Size*sizeof(float));
            if(!check(roofTexture->UnlockRect(0),"weather roof unlock"))return;uploadedRoof=roof;
        }
        const float roofMap[]={roof?roof->x:0,roof?roof->y:0,1.f/NorthlightWeatherShelter::Roof::Span,roof?1.f:0.f};
        d->SetPixelShaderConstantF(12,roofMap,1);d->SetTexture(5,roof?roofTexture:nullptr);
        if(snow)bindArt(1,2);
        NameMaskCompositeBind protect(d,nameDepth);
        const HRESULT hr=quad(w,h);check(hr,"supplemental precipitation");
        if(audit.record){
            const char* entries[]={"RainQuality","SnowQuality","RainPerformance","SnowPerformance"};
            audit(entries[i],snow?0x2cu:0x28u,hr);
        }
    }
    bool shimmer(IDirect3DSurface9* target,IDirect3DTexture9* scene,IDirect3DSurface9* copy,
                 IDirect3DTexture9* depth,IDirect3DTexture9* coverage,bool emission,IDirect3DTexture9* magma,
                 IDirect3DSurface9* nameDepth,NorthlightHeat::Frame& heat){
        if(!heat.active()||!target||!scene||!copy||target==copy||!depth)return false;
        if(!heatPS&&FAILED(d->CreatePixelShader(kHeatShimmerShader,&heatPS)))return false;
        state();
        if(FAILED(d->StretchRect(target,nullptr,copy,nullptr,D3DTEXF_NONE))||FAILED(d->SetRenderTarget(0,target)))return false;
        heat.data[2][2]=coverage?(emission?2.f:1.f):0.f;
        d->SetRenderState(D3DRS_COLORWRITEENABLE,7);
        d->SetTexture(0,scene);d->SetTexture(3,depth);
        d->SetTexture(6,coverage?coverage:depth);d->SetTexture(7,magma?magma:depth);
        d->SetPixelShaderConstantF(13,heat.data[0],UINT(std::size(heat.data)));
        d->SetPixelShader(heatPS);
        NameMaskCompositeBind protect(d,nameDepth);
        const bool ok=SUCCEEDED(quad(heat.view.fullW,heat.view.fullH));
        d->SetTexture(0,nullptr);d->SetTexture(3,nullptr);d->SetTexture(6,nullptr);d->SetTexture(7,nullptr);
        return ok;
    }
    void lens(IDirect3DSurface9* target,IDirect3DTexture9* scene,IDirect3DSurface9* sceneSurface,UINT w,UINT h,bool snow,double time,float visibility,IDirect3DSurface9* nameDepth,float intensity=1.f,float heat=0.f,float size=1.f,bool rivulets=true,float frostVisibility=0.f,const SavedState* enclosingState=nullptr,BindingAudit audit={}){
        if(lensFailed||!target||!scene||!sceneSurface||target==sceneSurface||!w||!h||(!(visibility>0)&&!(frostVisibility>0)))return;
        lensState.advance(time,intensity,snow,heat,float(w)/float(h),size,rivulets,motion.flow);
        NorthlightWeatherLens::Batch batch;
        if(visibility>0)lensState.particles(rivulets,batch);
        float frost=snow?lensState.frost*std::clamp(frostVisibility,0.f,1.f):0;
        if(frost>0&&!ensureArt(0))frost=0;
        if(!batch.count&&!(frost>0))return;
        auto saved=saveState(enclosingState);if(saved&&!saved->ok)return;state();
        // The earlier world copy is no longer current after world and spell composition.
        // Reuse its texture, copying only on frames that actually draw lens optics.
        if(batch.count&&!lensPS&&FAILED(d->CreatePixelShader(kWeatherLensParticleShader,&lensPS))){lensFailed=true;logf("SURFACE lens shader unavailable");return;}
        if(FAILED(d->StretchRect(target,nullptr,sceneSurface,nullptr,D3DTEXF_NONE))||FAILED(d->SetRenderTarget(0,target))){lensFailed=true;logf("SURFACE lens scene copy unavailable");return;}
        weatherUsed=true;
        const auto params=NorthlightWeatherLens::Parameters::glass(visibility,float(w)/h,intensity,frost);
        d->SetRenderState(D3DRS_COLORWRITEENABLE,7);
        d->SetTexture(0,scene);d->SetPixelShaderConstantF(10,params.lens,1);
        d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);d->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD);
        d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
        const D3DVIEWPORT9 viewport={0,0,w,h,0,1};d->SetViewport(&viewport);
        NameMaskCompositeBind protect(d,nameDepth);
        // Keep the snow atlas bound while surviving ice melts into rain.
        if(batch.count && (art[1] || (snow && ensureArt(1))))bindArt(1,2);
        if(batch.count){
            const HRESULT hr=drawParticles(batch,h,lensState.aspect);
            if(FAILED(hr)){lensFailed=true;logf("SURFACE lens draw unavailable");}
            audit("WeatherLensParticle",art[1]?5u:1u,hr);
        }
        if(frost>0&&!coatingFailed[0]){
            if(!coatingPS[0]&&FAILED(d->CreatePixelShader(kFrostVignetteShader,&coatingPS[0]))){coatingFailed[0]=true;logf("SURFACE frost shader unavailable");return;}
            d->SetPixelShaderConstantF(11,params.coating,1);
            bindArt(0,1);
            d->SetPixelShader(coatingPS[0]);d->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX1);
            const HRESULT hr=quad(w,h);
            if(FAILED(hr)){coatingFailed[0]=true;logf("SURFACE frost draw unavailable");}
            audit("FrostVignette",3u,hr);
        }
    }
    void sandLens(IDirect3DSurface9* target,UINT w,UINT h,double time,float visibility,IDirect3DSurface9* nameDepth,float intensity=1.f,float size=1.f,const SavedState* enclosingState=nullptr,BindingAudit audit={}){
        if(coatingFailed[1]||!target||!w||!h||!(visibility>0))return;
        sandState.advance(time,intensity,float(w)/h,std::clamp(size,.25f,3.f),motion.flow);
        NorthlightWeatherLens::Batch batch;
        sandState.particles(batch);
        if(!ensureArt(2))return;
        auto saved=saveState(enclosingState);if(saved&&!saved->ok)return;state();
        if(!coatingPS[1]&&FAILED(d->CreatePixelShader(kSandLensShader,&coatingPS[1]))){coatingFailed[1]=true;logf("SURFACE sand shader unavailable");return;}
        if(FAILED(d->SetRenderTarget(0,target)))return;weatherUsed=true;
        const auto params=sandState.parameters(visibility,intensity);
        d->SetPixelShaderConstantF(10,params.lens,1);d->SetPixelShaderConstantF(11,params.coating,1);d->SetPixelShader(coatingPS[1]);
        bindArt(2,4);d->SetSamplerState(4,D3DSAMP_ADDRESSU,D3DTADDRESS_WRAP);d->SetSamplerState(4,D3DSAMP_ADDRESSV,D3DTADDRESS_WRAP);
        d->SetRenderState(D3DRS_COLORWRITEENABLE,7);d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);d->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD);
        d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
        NameMaskCompositeBind protect(d,nameDepth);
        const HRESULT hr=quad(w,h);
        if(FAILED(hr)){coatingFailed[1]=true;logf("SURFACE sand draw unavailable");}
        audit("SandLens",0x10u,hr);
        if(batch.count&&!coatingFailed[1]){
            if(!lensPS&&FAILED(d->CreatePixelShader(kWeatherLensParticleShader,&lensPS))){coatingFailed[1]=true;return;}
            const HRESULT particle=drawParticles(batch,h,sandState.aspect);
            if(FAILED(particle)){coatingFailed[1]=true;logf("SURFACE sand lens particles unavailable");}
            audit("WeatherLensParticle",0x15u,particle);
        }
    }
};
