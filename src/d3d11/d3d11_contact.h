#pragma once
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstring>
#include <iterator>
#include <memory>
#include <string>
#include "ScreenVS.h"
#include "NearestDepth.h"
#include "CompositeSamples.h"
#include "QuestMarkerRestore.h"
#include "QuestMarkerRestoreMS.h"
#include "AOOnly.h"
#include "AO.h"
#include "d3d11_ao_variants.h"
#include "AOBlurNoWater.h"
#include "Composite.h"
#include "CompositeNeutral.h"
#include "effect_registers.h"
#include "temporal_write_targets.h"
#include "screen_neutral.h"
#include "HorizonComposite.h"
#include "ActorShadow.h"
#include "ActorShadowUniform.h"
#include "RegionalAppearance.h"
#include "WorldNormalsNoDistance.h"
#include "WorldFog.h"
#include "WorldFogActor.h"
#include "MoonFloorFog.h"
#include "MoonFloorFogActor.h"
#include "WorldFogAmbient.h"
#include "LocalLampFog.h"
#include "ResolveFogHistory.h"
#include "FilterFogEdges.h"
#include "FilterFogHorizontal.h"
#include "FilterFogVertical.h"
#include "WitnessFogHistory.h"
#include "ForeverFog.h"
#include "ForeverFogActor.h"
#include "ForeverFogNoNoise.h"
#include "ForeverFogActorNoNoise.h"
#include "ForeverFogActorTiled.h"
#include "ForeverFogActorTiledNoNoise.h"
#include "FogActorMin4.h"
#include "FogActorMinGuard.h"
#include "WorldMoonCloudSky.h"
#include "FogClouds.h"
#include "FogCloudsActor.h"
#include "FogCloudsAmbient.h"
#ifdef small
#undef small // Windows RPC defines this name used by the wind's fine-scale coordinates.
#endif
#include "../sky/fog_clouds.h"
#include "imported_fog_bank.h"

#include "d3d11_clouds.h"
#include "d3d11_froxel.h"
#include "d3d11_water_fog_march.h"
#include "d3d11_fog_profile.h"
#include "d3d11_family_profile.h"
#include "d3d11_frame_capture.h"
namespace nl11 {
struct LampConstants {
    float position[128][4]{},colour[128][4]{};
    int cube[128]{},actorCube[128]{};
    float fogExtinction[128]{};
    float shadowOrigin[128][4]{};
};

struct Texture {
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11RenderTargetView> rtv;

    bool create(ID3D11Device *d, UINT w, UINT h, DXGI_FORMAT storage, DXGI_FORMAT view,
                DXGI_SAMPLE_DESC samples, bool renderable, bool depthTarget=false) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=w; desc.Height=h; desc.MipLevels=desc.ArraySize=1;
        desc.Format=storage; desc.SampleDesc=samples;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE | (renderable ? D3D11_BIND_RENDER_TARGET : 0) |
                       (depthTarget ? D3D11_BIND_DEPTH_STENCIL : 0);
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
        sv.Format=view;
        if (samples.Count>1) sv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2DMS;
        else { sv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D; sv.Texture2D.MipLevels=1; }
        return SUCCEEDED(d->CreateTexture2D(&desc,nullptr,&texture)) &&
               SUCCEEDED(d->CreateShaderResourceView(texture.Get(),&sv,&srv)) &&
               (!renderable || SUCCEEDED(d->CreateRenderTargetView(texture.Get(),nullptr,&rtv)));
    }
};

struct Pass {
    ComPtr<ID3D11PixelShader> shader;
    int scene=-1,depth=-1,ambient=-1;
    int previousFog=-1,previousDistance=-1;
    int grade[3]={-1,-1,-1};
    int shadows[5]={-1,-1,-1,-1,-1};
    int probes[7]={-1,-1,-1,-1,-1,-1,-1};
    int field=-1,cloud=-1,noise=-1;

    template<size_t N> bool create(ID3D11Device *d, const BYTE (&bytes)[N]) {
        ComPtr<ID3D11ShaderReflection> reflection;
        if (FAILED(d->CreatePixelShader(bytes,N,nullptr,&shader)) ||
            FAILED(D3DReflect(bytes,N,IID_PPV_ARGS(&reflection)))) return false;
        D3D11_SHADER_DESC desc{};
        reflection->GetDesc(&desc);
        for (UINT i=0;i<desc.BoundResources;++i) {
            D3D11_SHADER_INPUT_BIND_DESC bind{};
            reflection->GetResourceBindingDesc(i,&bind);
            if (bind.Type!=D3D_SIT_TEXTURE) continue;
            if (!strcmp(bind.Name,"FogResult") || !strcmp(bind.Name,"ShadedLiquid") || !strcmp(bind.Name,"SolidDepth") || !strcmp(bind.Name,"LampShadow") ||
                !strcmp(bind.Name,"ActorLampShadow") || !strcmp(bind.Name,"FineActorVisibility") ||
                !strcmp(bind.Name,"PreviousFogShadow") ||
                !strcmp(bind.Name,"PrelitReceiver") || !strcmp(bind.Name,"PrelitReceiverSamples") ||
                !strcmp(bind.Name,"RigidReceiver") || !strcmp(bind.Name,"RigidReceiverSamples") ||
                !strcmp(bind.Name,"ReceiverNormals") || !strcmp(bind.Name,"ReceiverNormalSamples") ||
                !strcmp(bind.Name,"MenuPointDelta") || !strcmp(bind.Name,"MenuPointDeltaSamples") ||
                !strcmp(bind.Name,"MenuDepthSamples") || !strcmp(bind.Name,"SolarNear") || !strcmp(bind.Name,"SolarFar") ||
                !strcmp(bind.Name,"LunarNear") || !strcmp(bind.Name,"LunarFar") ||
                !strcmp(bind.Name,"SolarFine") || !strcmp(bind.Name,"LunarFine") ||
                (!strncmp(bind.Name,"Step",4) && bind.BindPoint>=38 && bind.BindPoint<=46)) continue;
            if (bind.BindPoint>=16) return false;
            if (!strcmp(bind.Name,"Scene") || !strcmp(bind.Name,"AmbientLinear") || !strcmp(bind.Name,"HdrScene") ||
                !strcmp(bind.Name,"DirectFogFloor") || !strcmp(bind.Name,"VolumeInput") || !strcmp(bind.Name,"FogBuffer")) scene=bind.BindPoint;
            else if (!strcmp(bind.Name,"Depth") || !strcmp(bind.Name,"FinalDepth") || !strcmp(bind.Name,"HdrAux")) depth=bind.BindPoint;
            else if (!strcmp(bind.Name,"FogHistory")) previousFog=bind.BindPoint;
            else if (!strcmp(bind.Name,"DepthHistory")) previousDistance=bind.BindPoint;
            else if (!strcmp(bind.Name,"LensScene") || !strcmp(bind.Name,"Diffuse")) scene=bind.BindPoint;
            else if (!strcmp(bind.Name,"SnowMaterial") || !strcmp(bind.Name,"FrostMaterial") ||
                     !strcmp(bind.Name,"MaterialStatistics")) ambient=bind.BindPoint;
            else if (!strcmp(bind.Name,"Ambient") || !strcmp(bind.Name,"HdrExtra") || !strcmp(bind.Name,"VolumeHistory")) ambient=bind.BindPoint;
            else if (!strcmp(bind.Name,"AppearanceDay")) grade[0]=bind.BindPoint;
            else if (!strcmp(bind.Name,"AppearanceDusk")) grade[1]=bind.BindPoint;
            else if (!strcmp(bind.Name,"AppearanceNight")) grade[2]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ShadowNear")) shadows[0]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ShadowFar")) shadows[1]=bind.BindPoint;
            else if (!strcmp(bind.Name,"NormalBuffer")) shadows[2]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ActorMap") || !strcmp(bind.Name,"FogActorMap")) shadows[3]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ActorTileMap") || !strcmp(bind.Name,"FogActorTiles")) shadows[4]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ProbeR")) probes[0]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ProbeG")) probes[1]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ProbeB")) probes[2]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ProbeVisibility")) probes[3]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ProbeMetadata")) probes[4]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ProbePrevious")) probes[5]=bind.BindPoint;
            else if (!strcmp(bind.Name,"DetailProbes")) probes[6]=bind.BindPoint;
            else if (!strcmp(bind.Name,"RegionalFog")) field=bind.BindPoint;
            else if (!strcmp(bind.Name,"CloudNoise") || !strcmp(bind.Name,"WeatherNoise")) noise=bind.BindPoint;
            else if (!strcmp(bind.Name,"SurfaceCloudField") || !strcmp(bind.Name,"FogMoonCloudAtlas") ||
                     !strcmp(bind.Name,"SurfaceMoonCloudAtlas")) cloud=bind.BindPoint;
        }
        return true;
    }

    void draw(ID3D11DeviceContext *ctx, ID3D11RenderTargetView *target, UINT w, UINT h,
              ID3D11ShaderResourceView *color, ID3D11ShaderResourceView *z, ID3D11ShaderResourceView *ao,
              const ComPtr<ID3D11ShaderResourceView> *luts=nullptr,ID3D11ShaderResourceView *const *maps=nullptr,
              const ComPtr<ID3D11ShaderResourceView> *atlas=nullptr,ID3D11ShaderResourceView *fog=nullptr,
              ID3D11ShaderResourceView *cloudField=nullptr,ID3D11ShaderResourceView *bankNoise=nullptr) const {
        ID3D11ShaderResourceView *views[16]{};
        ctx->PSSetShaderResources(0,16,views);
        ctx->OMSetRenderTargets(1,&target,nullptr);
        if (scene>=0) views[scene]=color;
        if (depth>=0) views[depth]=z;
        if (ambient>=0) views[ambient]=ao;
        if (luts) for (unsigned i=0;i<3;++i) if (grade[i]>=0) views[grade[i]]=luts[i].Get();
        if (maps) for (unsigned i=0;i<5;++i) if (shadows[i]>=0) views[shadows[i]]=maps[i];
        if (atlas) for (unsigned i=0;i<7;++i) if (probes[i]>=0) views[probes[i]]=atlas[i].Get();
        if (field>=0) views[field]=fog;
        if (cloud>=0) views[cloud]=cloudField;
        if (noise>=0) views[noise]=bankNoise;
        ctx->PSSetShaderResources(0,16,views);
        D3D11_VIEWPORT viewport{0,0,float(w),float(h),0,1};
        ctx->RSSetViewports(1,&viewport);
        ctx->PSSetShader(shader.Get(),nullptr,0);
        ctx->Draw(3,0);
    }
};

// A query failure releases the slot. Only a completed query can replace the
// last observation, including when a driver wrote the output on failure.
inline bool pollWitness(ID3D11DeviceContext *ctx,ID3D11Query *query,bool &pending,UINT64 &samples) {
    if (!pending) return false;
    UINT64 value=0;
    const auto status=ctx->GetData(query,&value,sizeof value,D3D11_ASYNC_GETDATA_DONOTFLUSH);
    pending=status==S_FALSE;
    if (status!=S_OK) return false;
    samples=value;
    return true;
}

struct FogHistory {
    struct Frame { Texture fog,distance; };
    Frame frames[2];
    std::string map;
    float view[4][4]{},eye[3]{},projection[2][4]{},depthScale=0,mode=0;
    unsigned next=0;
    bool valid=false,written=false;
    ComPtr<ID3D11Query> witness;
    ComPtr<ID3D11BlendState> noWrites;
    UINT64 changedPixels=0,submittedAt=0,reportedAt=0;
    ULONGLONG nextWitness=0;
    bool pending=false;

    void endFrame() {
        valid=written;
        written=false;
    }

    const Texture& resolve(ID3D11Device *dev,ID3D11DeviceContext *ctx,const Pass &pass,ID3D11Buffer *constants,
                           ID3D11SamplerState *point,ID3D11SamplerState *linear,const Texture &fog,
                           ID3D11ShaderResourceView *depth,UINT w,UINT h,const float (*world)[4],const char *scene,
                           bool movingBanks,ID3D11PixelShader *witnessShader=nullptr) {
        if (!pass.shader || pass.scene<0 || pass.depth<0 || pass.previousFog<0 || pass.previousDistance<0 ||
            !scene || !*scene || written) return fog;
        auto &target=frames[next];
        using NorthlightTemporalTargets::Plane;
        if (!NorthlightTemporalTargets::ensure(&target.fog,&target.distance,
                [](const Texture& t){return t.srv && t.rtv;},
                [&](Texture& t,Plane p){
                    const auto fmt=p==Plane::Color?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R32_FLOAT;
                    return t.create(dev,w,h,fmt,fmt,{1,0},true);
                },[](Texture& t){t={};})) return fog;
        if (pollWitness(ctx,witness.Get(),pending,changedPixels)) reportedAt=submittedAt;
        float travel=0,turn=0;
        for (unsigned i=0;i<3;++i) {
            const float distance=world[6][i]-eye[i];
            travel+=distance*distance;
            const float direction=world[5][i]-view[i][2];
            turn+=direction*direction;
        }
        const bool reuse=valid && map==scene && travel<=40.f*40.f && mode==world[21][0] &&
            depthScale==world[2][0] && !std::memcmp(projection,world,sizeof projection);
        float rows[256][4];
        std::memcpy(rows,world,sizeof rows);
        std::memcpy(rows[53],view,sizeof view);
        rows[64][1]=reuse?(movingBanks?.5f:.85f):0.f;
        ctx->UpdateSubresource(constants,0,nullptr,rows,0,0);
        const auto &prior=frames[next^1];
        ID3D11RenderTargetView *outputs[]={target.fog.rtv.Get(),target.distance.rtv.Get()};
        ctx->OMSetRenderTargets(2,outputs,nullptr);
        ID3D11ShaderResourceView *inputs[16]{};
        inputs[pass.depth]=depth;
        inputs[pass.scene]=fog.srv.Get();
        if (reuse) {inputs[pass.previousFog]=prior.fog.srv.Get();inputs[pass.previousDistance]=prior.distance.srv.Get();}
        ctx->PSSetShaderResources(0,16,inputs);
        ID3D11SamplerState *historySamplers[]={linear,point};
        ctx->PSSetSamplers(14,2,historySamplers);
        const D3D11_VIEWPORT viewport{0,0,float(w),float(h),0,1};
        ctx->RSSetViewports(1,&viewport);
        ctx->PSSetShader(pass.shader.Get(),nullptr,0);
        ctx->Draw(3,0);

        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        std::fill_n(inputs,16,nullptr);
        ctx->PSSetShaderResources(0,16,inputs);
        if (reuse && witnessShader && !pending && (travel>.000004f || turn>1e-8f) && GetTickCount64()>=nextWitness)
            measure(dev,ctx,witnessShader,fog,target);
        ID3D11SamplerState *worldSamplers[]={point,linear};
        ctx->PSSetSamplers(14,2,worldSamplers);
        ctx->UpdateSubresource(constants,0,nullptr,world,0,0);

        // The inverse-view basis is orthonormal. Transpose it and transform the eye.
        for (unsigned j=0;j<3;++j) {
            view[3][j]=0;
            for (unsigned i=0;i<3;++i) {
                view[i][j]=world[3+j][i];
                view[3][j]-=world[6][i]*view[i][j];
            }
        }
        view[3][3]=1;
        std::copy_n(world[6],3,eye);
        std::memcpy(projection,world,sizeof projection);
        depthScale=world[2][0]; mode=world[21][0]; map=scene;
        next^=1; written=true;
        return reuse?target.fog:fog;
    }

    void measure(ID3D11Device *dev,ID3D11DeviceContext *ctx,ID3D11PixelShader *shader,const Texture &raw,Frame &resolved) {
        nextWitness=GetTickCount64()+400;
        if (!witness) {
            const D3D11_QUERY_DESC query{D3D11_QUERY_OCCLUSION,0};
            const D3D11_BLEND_DESC blend{};
            if (FAILED(dev->CreateBlendState(&blend,&noWrites)) || FAILED(dev->CreateQuery(&query,&witness))) return;
        }
        LARGE_INTEGER tick{},frequency{};
        if (!QueryPerformanceFrequency(&frequency) || !QueryPerformanceCounter(&tick)) return;
        constexpr UINT64 ns=1000000000;
        submittedAt=UINT64(tick.QuadPart/frequency.QuadPart)*ns+UINT64(tick.QuadPart%frequency.QuadPart)*ns/frequency.QuadPart;
        ID3D11ShaderResourceView *inputs[]={raw.srv.Get(),resolved.fog.srv.Get()};
        ctx->OMSetRenderTargets(1,resolved.distance.rtv.GetAddressOf(),nullptr);
        ctx->OMSetBlendState(noWrites.Get(),nullptr,~0u);
        ctx->PSSetShaderResources(0,2,inputs);
        ctx->PSSetShader(shader,nullptr,0);
        ctx->Begin(witness.Get()); ctx->Draw(3,0); ctx->End(witness.Get());
        pending=true;
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        std::fill_n(inputs,2,nullptr);
        ctx->PSSetShaderResources(0,2,inputs);
    }
};

struct Targets {
    static bool depthFormats(DXGI_FORMAT format,DXGI_FORMAT &storage,DXGI_FORMAT &view) {
        switch(format) {
        case DXGI_FORMAT_R24G8_TYPELESS: case DXGI_FORMAT_D24_UNORM_S8_UINT:
            storage=DXGI_FORMAT_R24G8_TYPELESS; view=DXGI_FORMAT_R24_UNORM_X8_TYPELESS; return true;
        case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_D32_FLOAT:
            storage=DXGI_FORMAT_R32_TYPELESS; view=DXGI_FORMAT_R32_FLOAT; return true;
        case DXGI_FORMAT_R16_TYPELESS: case DXGI_FORMAT_D16_UNORM:
            storage=DXGI_FORMAT_R16_TYPELESS; view=DXGI_FORMAT_R16_UNORM; return true;
        default: return false;
        }
    }
    Texture scene, depth, resolved, raw, blurred, normals, fog,originalSamples,processed;
    FogHistory fogHistory;
    UINT w=0,h=0;
    DXGI_FORMAT colorFormat{},depthFormat{};
    DXGI_SAMPLE_DESC samples{};
    bool sceneTargetAttempted=false;

    bool halfTarget(ID3D11Device* d,Texture& texture){
        if(texture.rtv)return true;
        Texture next;
        constexpr auto format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        if(!next.create(d,std::max(1u,w/2),std::max(1u,h/2),format,format,{1,0},true))return false;
        texture=std::move(next);
        return true;
    }

    bool prepare(ID3D11Device *d, const D3D11_TEXTURE2D_DESC &color,
                 DXGI_FORMAT rtvFormat, const D3D11_TEXTURE2D_DESC &z,bool reuseMSAAColor=false) {
        if (color.Width!=z.Width || color.Height!=z.Height ||
            color.SampleDesc.Count!=z.SampleDesc.Count || color.ArraySize!=1 || z.ArraySize!=1 ||
            color.MipLevels!=1 || z.MipLevels!=1) return false;
        if (w==z.Width && h==z.Height && colorFormat==rtvFormat && depthFormat==z.Format &&
            samples.Count==z.SampleDesc.Count && samples.Quality==z.SampleDesc.Quality) {
            // A weather or back-buffer copy may have prepared the SRV first.
            if (reuseMSAAColor && samples.Count>1 && !sceneTargetAttempted) {
                sceneTargetAttempted=true;
                Texture bindable;
                if (bindable.create(d,w,h,rtvFormat,rtvFormat,{1,0},true)) scene=std::move(bindable);
            }
            return true;
        }
        DXGI_FORMAT storage,view;
        if (!depthFormats(z.Format,storage,view)) return false;
        Targets next;
        next.sceneTargetAttempted=reuseMSAAColor && z.SampleDesc.Count>1;
        if (next.sceneTargetAttempted &&
            !next.scene.create(d,z.Width,z.Height,rtvFormat,rtvFormat,{1,0},true)) next.scene=Texture{};
        if ((!next.scene.srv && !next.scene.create(d,z.Width,z.Height,rtvFormat,rtvFormat,{1,0},false)) ||
            !next.depth.create(d,z.Width,z.Height,storage,view,z.SampleDesc,false) ||
            (z.SampleDesc.Count>1 && !next.resolved.create(d,z.Width,z.Height,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true)) ||
            (z.SampleDesc.Count>1 && (!next.originalSamples.create(d,z.Width,z.Height,rtvFormat,rtvFormat,z.SampleDesc,false) ||
                                      !next.processed.create(d,z.Width,z.Height,rtvFormat,rtvFormat,{1,0},true)))) return false;
        next.w=z.Width; next.h=z.Height; next.colorFormat=rtvFormat; next.depthFormat=z.Format;
        next.samples=z.SampleDesc;
        *this=std::move(next);
        return true;
    }
};

struct ActorLighting {
    ID3D11ShaderResourceView *depth=nullptr,*tiles=nullptr,*cubes=nullptr;
    Texture *visibility=nullptr;
    ID3D11ShaderResourceView *receiverNormals=nullptr;
    ID3D11ShaderResourceView *menuPoint=nullptr;
    ID3D11ShaderResourceView *celestialSurface[4]{};
    ID3D11ShaderResourceView *historyMaps[3][3]{};
    struct FineSource {
        Texture *visibility=nullptr;
        ID3D11ShaderResourceView *depth=nullptr,*tiles=nullptr;
        const float (*rows)[4]=nullptr;
    } celestialFine[2];
};

struct CelestialFogLighting {
    struct Source {
        float direction[4]{},color[4]{};
        float gain=0,cap=0,authoredGain=0;
        float anisotropy[3]{},tint[3]{},tintMix=0;
        float matrix[4][4]{};
        ID3D11ShaderResourceView *farMap=nullptr;
        ID3D11ShaderResourceView *previousFar=nullptr;
        float previousTransform[4][4]{},previousWeight=0;
        uint64_t shadowRevision=0;
        float actorMatrix[4][4]{},actorTexel=0,actorRadius=0;
        ID3D11ShaderResourceView *actorDepth=nullptr,*actorTiles=nullptr;
        unsigned actorDraws=0;
    };
    Source source[2];
    unsigned count=0;
    ID3D11ShaderResourceView *moonFloor=nullptr;
    float floorMin=0;
    bool froxels=false;
};

struct Contact {
    std::unique_ptr<FamilyProfile> costs;
    ComPtr<ID3DDeviceContextState> state;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> msDepth,msColor,questRestore,questRestoreMS;
    ComPtr<ID3D11PixelShader> fogHistoryWitness;
    ComPtr<ID3D11Query> questQuery;
    UINT64 questSamples=0;
    bool questPending=false;
    ComPtr<ID3D11SamplerState> point,linear,wrap;
    ComPtr<ID3D11Buffer> constants,lamps;
    Pass ao,bounce,blur,composite,horizon,appearance,normals,fog,fogAmbient,actorShadow,actorUniform;
    Pass compositeNeutral;
    bool neutralUnavailable=false;
    ComPtr<ID3D11BlendState> writeAlpha,cloudBlend,bankBlend,lampFogBlend;
    Pass cloudSky,banks,banksAmbient,fogActor,banksActor;
    Pass authoredFog,authoredFogActor,authoredFogQuiet,authoredFogActorQuiet;
    Pass authoredFogActorTiled,authoredFogActorTiledQuiet;
    ComPtr<ID3D11PixelShader> fogActorMin4,fogActorMinGuard;
    struct FogActorTiles { Texture coarse,guard; };
    FogActorTiles fogActorTiles[2];
    bool useFogActorTiles=[] {
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"NORTHLIGHT_D3D11_FOG_TILES",value,2)==1 && value[0]==L'1';
    }();
    Pass lampFog,fogTemporal,fogSpatial,fogHorizontal,fogVertical;
    Pass moonFloor,moonFloorActor;
    FogFroxels<Pass,Texture> froxels;
    WaterFogMarch<Pass> waterMarch;
    ComPtr<ID3D11Query> prelitQuery;
    ComPtr<ID3D11BlendState> prelitProbeBlend;
    UINT64 prelitSamples=0;
    bool prelitPending=false;
    ComPtr<ID3D11Query> menuPointQuery;
    UINT64 menuPointSamples=0;
    bool menuPointPending=false;
    ComPtr<ID3D11Query> normalQuery[2];
    UINT64 normalSamples[2]{};
    bool normalPending[2]{};
    unsigned normalWitnessFrame=0;
    ComPtr<ID3D11Query> materialSpecularQuery;
    UINT64 materialSpecularSamples=0;
    bool materialSpecularPending=false;
    unsigned materialSpecularFrame=0;
    bool fogRendered=false,lampFogRendered=false,dualFogRendered=false,moonFloorRendered=false,dualSurfaceRendered=false;
    unsigned fogActorDraws[2]{};
    bool froxelFogRendered=false,froxelFogReused=false,froxelFogReprojected=false;
    bool waterFogRequested=false,waterFogScene=false;
    bool fogHistoryReused=false;
    bool reuseMSAAColor=[] {
        wchar_t value[2]{};
        return !(GetEnvironmentVariableW(L"NORTHLIGHT_D3D11_DIRECT_COMPOSITE",value,2)==1 && value[0]==L'0');
    }();
    unsigned intermediateColorCopies=0;
    unsigned method=0;
    Targets targets;

    bool selectAO(ID3D11Device *device,Pass &pass,unsigned quality) {
        switch (method) {
#include "d3d11_ao_dispatch.inl"
        default: return pass.create(device,bytes_AOOnly);
        }
    }

    const Pass &selectActorFilter(const float (&tuning)[4]) const {
        // An absent c115 bank uses the shader's legacy softness of 0.5.
        const bool uniform=tuning[3]==1 || (tuning[3]>.5f && tuning[1]==0);
        return uniform?actorUniform:actorShadow;
    }

    bool init(ID3D11Device1 *d,unsigned aoMethod=0,unsigned quality=0) {
        method=aoMethod;
        D3D11_BLEND_DESC blend{};
        blend.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALPHA;
        if (FAILED(d->CreateBlendState(&blend,&writeAlpha))) return false;
        auto &rt=blend.RenderTarget[0]; rt.BlendEnable=TRUE; rt.RenderTargetWriteMask=7;
        rt.SrcBlend=rt.SrcBlendAlpha=D3D11_BLEND_ONE; rt.DestBlend=rt.DestBlendAlpha=D3D11_BLEND_SRC_ALPHA;
        rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        if (FAILED(d->CreateBlendState(&blend,&cloudBlend)) || !cloudSky.create(d,bytes_WorldMoonCloudSky)) return false;
        rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL; rt.SrcBlendAlpha=D3D11_BLEND_ZERO;
        if (FAILED(d->CreateBlendState(&blend,&bankBlend)) || !banks.create(d,bytes_FogClouds) ||
            !banksAmbient.create(d,bytes_FogCloudsAmbient) || !fogActor.create(d,bytes_WorldFogActor) ||
            !banksActor.create(d,bytes_FogCloudsActor) || !authoredFog.create(d,bytes_ForeverFog) ||
            !authoredFogActor.create(d,bytes_ForeverFogActor) || !authoredFogQuiet.create(d,bytes_ForeverFogNoNoise) ||
            !authoredFogActorQuiet.create(d,bytes_ForeverFogActorNoNoise)) return false;
        rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED|D3D11_COLOR_WRITE_ENABLE_GREEN|D3D11_COLOR_WRITE_ENABLE_BLUE;
        rt.DestBlend=rt.DestBlendAlpha=D3D11_BLEND_ONE;
        if (FAILED(d->CreateBlendState(&blend,&lampFogBlend)) || !lampFog.create(d,bytes_LocalLampFog)) return false;
        if (!moonFloor.create(d,bytes_MoonFloorFog)) moonFloor.shader.Reset();
        if (!moonFloorActor.create(d,bytes_MoonFloorFogActor)) moonFloorActor.shader.Reset();
        if (!fogTemporal.create(d,bytes_ResolveFogHistory)) fogTemporal.shader.Reset();
        if (!fogSpatial.create(d,bytes_FilterFogEdges)) fogSpatial.shader.Reset();
        if (!fogHorizontal.create(d,bytes_FilterFogHorizontal)) fogHorizontal.shader.Reset();
        if (!fogVertical.create(d,bytes_FilterFogVertical)) fogVertical.shader.Reset();
        if (useFogActorTiles) {
            if (!authoredFogActorTiled.create(d,bytes_ForeverFogActorTiled)) authoredFogActorTiled.shader.Reset();
            if (!authoredFogActorTiledQuiet.create(d,bytes_ForeverFogActorTiledNoNoise)) authoredFogActorTiledQuiet.shader.Reset();
            d->CreatePixelShader(bytes_FogActorMin4,sizeof bytes_FogActorMin4,nullptr,&fogActorMin4);
            d->CreatePixelShader(bytes_FogActorMinGuard,sizeof bytes_FogActorMinGuard,nullptr,&fogActorMinGuard);
        }
        d->CreatePixelShader(bytes_WitnessFogHistory,sizeof bytes_WitnessFogHistory,nullptr,&fogHistoryWitness);
        const auto level=d->GetFeatureLevel();
        D3D11_BUFFER_DESC cb{};
        cb.ByteWidth=256*16; cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SAMPLER_DESC samp{};
        samp.AddressU=samp.AddressV=samp.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        samp.MaxLOD=D3D11_FLOAT32_MAX; samp.ComparisonFunc=D3D11_COMPARISON_NEVER;
        samp.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
        if (FAILED(d->CreateSamplerState(&samp,&point))) return false;
        samp.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        auto wrapping=samp; wrapping.AddressU=wrapping.AddressV=wrapping.AddressW=D3D11_TEXTURE_ADDRESS_WRAP;
        if (FAILED(d->CreateSamplerState(&wrapping,&wrap))) return false;
        D3D11_BUFFER_DESC lightCB=cb;
        lightCB.ByteWidth=sizeof(LampConstants);
        return SUCCEEDED(d->CreateSamplerState(&samp,&linear)) &&
               SUCCEEDED(d->CreateDeviceContextState(0,&level,1,D3D11_SDK_VERSION,__uuidof(ID3D11Device),nullptr,&state)) &&
               SUCCEEDED(d->CreateVertexShader(bytes_ScreenVS,sizeof bytes_ScreenVS,nullptr,&vs)) &&
               SUCCEEDED(d->CreatePixelShader(bytes_NearestDepth,sizeof bytes_NearestDepth,nullptr,&msDepth)) &&
               SUCCEEDED(d->CreatePixelShader(bytes_CompositeSamples,sizeof bytes_CompositeSamples,nullptr,&msColor)) &&
               SUCCEEDED(d->CreateBuffer(&cb,nullptr,&constants)) && SUCCEEDED(d->CreateBuffer(&lightCB,nullptr,&lamps)) &&
               selectAO(d,ao,quality) && bounce.create(d,bytes_AO) &&
               blur.create(d,bytes_AOBlurNoWater) && composite.create(d,bytes_Composite) &&
               horizon.create(d,bytes_HorizonComposite) && actorShadow.create(d,bytes_ActorShadow) &&
               actorUniform.create(d,bytes_ActorShadowUniform) && appearance.create(d,bytes_RegionalAppearance) &&
               normals.create(d,bytes_WorldNormalsNoDistance) && fog.create(d,bytes_WorldFog) && fogAmbient.create(d,bytes_WorldFogAmbient);
    }

    ID3D11ShaderResourceView *buildFogActorTiles(ID3D11Device *dev,ID3D11DeviceContext *ctx,unsigned source,
                                                ID3D11ShaderResourceView *depth) {
        if (!fogActorMin4 || !fogActorMinGuard) return nullptr;
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};
        depth->GetDesc(&view);
        if (view.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || view.Texture2D.MostDetailedMip) return nullptr;
        ComPtr<ID3D11Resource> resource;
        ComPtr<ID3D11Texture2D> texture;
        depth->GetResource(&resource);
        if (FAILED(resource.As(&texture))) return nullptr;
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        if (desc.Width!=1024 || desc.Height!=1024 || desc.SampleDesc.Count!=1) return nullptr;
        auto &tiles=fogActorTiles[source];
        if (!tiles.guard.rtv) {
            constexpr auto format=DXGI_FORMAT_R32_FLOAT;
            FogActorTiles allocated;
            if (!allocated.coarse.create(dev,256,256,format,format,{1,0},true) ||
                !allocated.guard.create(dev,64,64,format,format,{1,0},true)) return nullptr;
            tiles=std::move(allocated);
        }
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        ID3D11ShaderResourceView *empty[16]{};
        ctx->PSSetShaderResources(0,16,empty);
        auto reduce=[&](ID3D11ShaderResourceView *input,const Texture &target,ID3D11PixelShader *shader,float size) {
            const D3D11_VIEWPORT viewport{0,0,size,size,0,1};
            ctx->RSSetViewports(1,&viewport);
            ctx->OMSetRenderTargets(1,target.rtv.GetAddressOf(),nullptr);
            ctx->PSSetShaderResources(0,1,&input);
            ctx->PSSetShader(shader,nullptr,0);
            ctx->Draw(3,0);
        };
        reduce(depth,tiles.coarse,fogActorMin4.Get(),256);
        reduce(tiles.coarse.srv.Get(),tiles.guard,fogActorMinGuard.Get(),64);
        return tiles.guard.srv.Get();
    }

    bool render(ID3D11Device1 *dev, ID3D11DeviceContext1 *ctx, ID3D11RenderTargetView *rtv,
                ID3D11DepthStencilView *dsv, const float (&rows)[256][4],const float (*world)[4]=nullptr,
                const ComPtr<ID3D11ShaderResourceView> *luts=nullptr,const float *weights=nullptr,
                ID3D11ShaderResourceView *nearMap=nullptr,ID3D11ShaderResourceView *farMap=nullptr,
                const ComPtr<ID3D11ShaderResourceView> *probes=nullptr,ID3D11ShaderResourceView *field=nullptr,
                const LampConstants *lampValues=nullptr,ID3D11ShaderResourceView *pointCubes=nullptr,
                ID3D11SamplerState *pointCompare=nullptr,const CloudLayer *clouds=nullptr,ID3D11ShaderResourceView *fogNoise=nullptr,
                const ActorLighting *actors=nullptr,ID3D11ShaderResourceView *prelit=nullptr,ID3D11ShaderResourceView *rigid=nullptr,
                const CelestialFogLighting *celestialFog=nullptr,const char *fogHistoryMap=nullptr,bool witnessFogHistory=false,
                FogGpuProfile::Sample *fogProfile=nullptr,FrameCapture *fogCapture=nullptr) {
        FamilyPass timing(costs.get(),CostFamily::Other,"Scene and depth capture");
        fogRendered=lampFogRendered=dualFogRendered=moonFloorRendered=dualSurfaceRendered=false;
        std::fill_n(fogActorDraws,2,0u);
        froxelFogRendered=froxelFogReused=froxelFogReprojected=false;
        const bool retainWater=waterFogRequested;
        waterFogRequested=waterFogScene=false;
        waterMarch.clear();
        intermediateColorCopies=0;
        const bool previousFroxels=froxels.valid;
        froxels.valid=false;
        fogHistoryReused=false;
        pollWitness(ctx,questQuery.Get(),questPending,questSamples);
        pollWitness(ctx,prelitQuery.Get(),prelitPending,prelitSamples);
        ComPtr<ID3D11Resource> color,depth;
        rtv->GetResource(&color); dsv->GetResource(&depth);
        ComPtr<ID3D11Texture2D> ct,dt;
        if (FAILED(color.As(&ct)) || FAILED(depth.As(&dt))) return false;
        D3D11_TEXTURE2D_DESC cd{},zd{};
        ct->GetDesc(&cd); dt->GetDesc(&zd);
        D3D11_RENDER_TARGET_VIEW_DESC view{}; rtv->GetDesc(&view);
        if (!targets.prepare(dev,cd,view.Format,zd,reuseMSAAColor)) return false;
        const bool ambient=rows[1][2]>0 || rows[1][3]>0;
        const bool neutral=NorthlightEffectRegisters::contactInput(ambient,rows[2][2]>1.5f?2u:0u)==
                           NorthlightEffectRegisters::ContactInput::Neutral;
        if (neutral && !compositeNeutral.shader && !neutralUnavailable) {
            Pass next;
            if (next.create(dev,bytes_CompositeNeutral)) compositeNeutral=std::move(next);
            else neutralUnavailable=true;
        }
        const bool skipAmbient=neutral && compositeNeutral.shader;
        if (!skipAmbient && ((ambient && !targets.halfTarget(dev,targets.raw)) ||
                             !targets.halfTarget(dev,targets.blurred))) return false;
        ComPtr<ID3DDeviceContextState> saved;
        ctx->SwapDeviceContextState(state.Get(),&saved);
        ctx->ClearState();
        ctx->CopyResource(targets.depth.texture.Get(),dt.Get());
        const bool msaa=cd.SampleDesc.Count>1;
        const bool directColor=msaa&&reuseMSAAColor&&targets.scene.rtv;
        Texture* processed=&targets.processed;
        auto *output=msaa?processed->rtv.Get():rtv;
        // At 1x the AO input is already the opaque scene needed by both
        // refraction and quest restoration. Keep it separate from later
        // mutable snapshots only when a consumer needs the original.
        Texture* initialColor=&targets.scene;
        const auto retainOriginal=[&]() -> ID3D11ShaderResourceView* {
            auto &original=targets.originalSamples;
            if (!msaa) {
                if (!original.srv) {
                    Texture next;
                    if (!next.create(dev,cd.Width,cd.Height,view.Format,view.Format,{1,0},false)) return nullptr;
                    original=std::move(next);
                }
                initialColor=&original;
            }
            return original.srv.Get();
        };
        const auto snapshot=[&](bool initial=false) {
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ID3D11ShaderResourceView *empty[8]{};
            ctx->PSSetShaderResources(0,8,empty);
            if (msaa && initial) {
                ctx->CopyResource(targets.originalSamples.texture.Get(),ct.Get());
                ctx->ResolveSubresource(targets.scene.texture.Get(),0,ct.Get(),0,view.Format);
            } else {
                auto *destination=initial?initialColor:&targets.scene;
                ctx->CopyResource(destination->texture.Get(),msaa?processed->texture.Get():ct.Get());
                if (!initial) ++intermediateColorCopies;
            }
        };
        const auto nextColorTarget=[&] {
            processed=processed==&targets.scene?&targets.processed:&targets.scene;
            output=processed->rtv.Get();
        };
        if (world && field && (retainWater || (msaa && celestialFog && celestialFog->froxels)))
            waterFogScene=retainOriginal()!=nullptr;
        ID3D11ShaderResourceView *questSource=nullptr;
        if (prelit && world && world[195][3]>.5f) {
            if (msaa) {
                if (!questRestoreMS) dev->CreatePixelShader(bytes_QuestMarkerRestoreMS,sizeof bytes_QuestMarkerRestoreMS,nullptr,&questRestoreMS);
                if (questRestoreMS) questSource=retainOriginal();
            } else {
                if (!questRestore) dev->CreatePixelShader(bytes_QuestMarkerRestore,sizeof bytes_QuestMarkerRestore,nullptr,&questRestore);
                if (questRestore) questSource=retainOriginal();
            }
        }
        snapshot(true);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs.Get(),nullptr,0);
        auto *z=targets.depth.srv.Get();
        if (cd.SampleDesc.Count>1) {
            D3D11_VIEWPORT vp{0,0,float(cd.Width),float(cd.Height),0,1};
            ctx->RSSetViewports(1,&vp);
            ctx->OMSetRenderTargets(1,targets.resolved.rtv.GetAddressOf(),nullptr);
            ctx->PSSetShaderResources(0,1,&z);
            ctx->PSSetShader(msDepth.Get(),nullptr,0);
            ctx->Draw(3,0);
            z=targets.resolved.srv.Get();
        }
        ctx->UpdateSubresource(constants.Get(),0,nullptr,rows,0,0);
        ctx->PSSetConstantBuffers(0,1,constants.GetAddressOf());
        ID3D11SamplerState *samplers[]={linear.Get(),point.Get(),point.Get(),point.Get()};
        ctx->PSSetSamplers(0,4,samplers);
        const UINT w=cd.Width,h=cd.Height,hw=std::max(1u,w/2),hh=std::max(1u,h/2);
        if (!skipAmbient && ambient) {
            const bool indirect=rows[1][3]>0;
            timing.next(CostFamily::AoBloom,indirect?"Contact AO and bounce":"Contact AO");
            (indirect?bounce:ao).draw(ctx,targets.raw.rtv.Get(),hw,hh,initialColor->srv.Get(),z,nullptr);
            if (indirect && method) {
                ctx->OMSetBlendState(writeAlpha.Get(),nullptr,~0u);
                ao.draw(ctx,targets.raw.rtv.Get(),hw,hh,nullptr,z,nullptr);
                ctx->OMSetBlendState(nullptr,nullptr,~0u);
            }
            timing.next(CostFamily::AoBloom,"AO bilateral blur");
            blur.draw(ctx,targets.blurred.rtv.Get(),hw,hh,targets.raw.srv.Get(),z,targets.raw.srv.Get());
        } else if (!skipAmbient) {
            constexpr auto identity=NorthlightScreenNeutral::texels[NorthlightScreenNeutral::Ambient];
            const float clear[]={identity.rgb,identity.rgb,identity.rgb,identity.alpha};
            ctx->ClearRenderTargetView(targets.blurred.rtv.Get(),clear);
        }
        timing.next(CostFamily::AoBloom,"AO and bloom composite");
        (skipAmbient?compositeNeutral:composite).draw(ctx,output,w,h,initialColor->srv.Get(),z,
                                                     skipAmbient?nullptr:targets.blurred.srv.Get());
        const bool night=world && (world[19][0]>0 || world[19][1]>0 || world[19][2]>0);
        const bool specular=world && actors && actors->receiverNormals && (world[199][3]>0 || world[200][3]>0 || world[204][0]>0);
        const bool dualSurface=world && actors && world[205][0]>0;
        if (world && (world[34][3]>0 || world[88][3]>0 || nearMap || probes || field || lampValues || clouds || night || specular || dualSurface)) {
            timing.next(CostFamily::Other,"World inputs and normals");
            // Witness passes that use discard require the initialized output.
            const bool directWorld=directColor&&!(world[195][1]>.5f||world[196][1]>0||world[197][3]>0||world[204][2]>.5f);
            if (!directWorld) snapshot();
            auto *worldColor=directWorld?processed->srv.Get():targets.scene.srv.Get();
            ctx->UpdateSubresource(constants.Get(),0,nullptr,world,0,0);
            const bool needNormals=nearMap || probes || lampValues || clouds || night || specular || dualSurface;
            if (needNormals && !targets.normals.texture) {
                Texture texture;
                if (texture.create(dev,hw,hh,DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R16G16B16A16_FLOAT,{1,0},true))
                    targets.normals=std::move(texture);
            }
            if (needNormals && targets.normals.rtv)
                normals.draw(ctx,targets.normals.rtv.Get(),hw,hh,worldColor,z,nullptr);
            ID3D11ShaderResourceView *maps[]={nearMap,farMap,targets.normals.srv.Get(),actors?actors->depth:nullptr,actors?actors->tiles:nullptr};
            ID3D11SamplerState *worldSamplers[D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT];
            std::fill_n(worldSamplers,D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT,point.Get());
            worldSamplers[15]=linear.Get();
            ctx->PSSetSamplers(0,D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT,worldSamplers);
            const auto &actorFilter=selectActorFilter(world[115]);
            if (actors && actors->visibility) {
                timing.next(CostFamily::Shadows,"Actor visibility");
                actorFilter.draw(ctx,actors->visibility->rtv.Get(),hw,hh,nullptr,z,nullptr,nullptr,maps);
                ctx->OMSetRenderTargets(0,nullptr,nullptr);
                ctx->PSSetShaderResources(19,1,actors->visibility->srv.GetAddressOf());
            }
            if (dualSurface) {
                timing.next(CostFamily::Shadows,"Sun and moon visibility");
                ID3D11ShaderResourceView *visibility[2]{};
                bool changed=false;
                for (unsigned body=0;body<2;++body) {
                    const auto &source=actors->celestialFine[body];
                    if (!source.visibility) continue;
                    if (source.rows) {
                        float rows[256][4]; std::memcpy(rows,world,sizeof rows);
                        std::copy_n(world[206+body],3,rows[16]); std::memcpy(rows[68],source.rows,5*sizeof(rows[0]));
                        ctx->UpdateSubresource(constants.Get(),0,nullptr,rows,0,0);
                        ID3D11ShaderResourceView *fine[]={nullptr,nullptr,targets.normals.srv.Get(),source.depth,source.tiles};
                        actorFilter.draw(ctx,source.visibility->rtv.Get(),hw,hh,nullptr,z,nullptr,nullptr,fine);
                        ctx->OMSetRenderTargets(0,nullptr,nullptr);
                        changed=true;
                    }
                    visibility[body]=source.visibility->srv.Get();
                }
                if (changed) ctx->UpdateSubresource(constants.Get(),0,nullptr,world,0,0);
                ctx->PSSetShaderResources(36,2,visibility);
            }
            if (lampValues) {
                ctx->UpdateSubresource(lamps.Get(),0,nullptr,lampValues,0,0);
                ctx->PSSetConstantBuffers(1,1,lamps.GetAddressOf());
            }
            if (field) {
                timing.next(CostFamily::Fog,"Fog inputs and history");
                if (!targets.fog.texture) {
                    Texture texture;
                    if (texture.create(dev,hw,hh,DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R16G16B16A16_FLOAT,{1,0},true))
                        targets.fog=std::move(texture);
                }
                if (targets.fog.rtv) {
                    if (clouds) ctx->PSSetSamplers(10,1,wrap.GetAddressOf());
                    const bool authored=world[21][0]>=2;
                    const bool separateSources=celestialFog && celestialFog->count;
                    const unsigned count=separateSources?celestialFog->count:1;
                    float fogRows[256][4];
                    const auto prepareSource=[&](unsigned i,ID3D11ShaderResourceView *(&fogMaps)[5]) {
                        std::memcpy(fogRows,world,sizeof fogRows);
                        const auto *history=separateSources?&celestialFog->source[i]:nullptr;
                        ID3D11ShaderResourceView *previous=history && history->farMap && history->previousWeight>0?history->previousFar:nullptr;
                        fogRows[244][0]=previous?history->previousWeight:0;
                        if (previous) std::memcpy(fogRows[240],history->previousTransform,sizeof history->previousTransform);
                        ctx->PSSetShaderResources(47,1,&previous);
                        const float actorBounds[]={-1,-1,1,1};
                        std::copy_n(actorBounds,4,fogRows[66]);
                        if (!separateSources) {
                            fogMaps[1]=farMap;fogMaps[3]=farMap?maps[3]:nullptr;fogMaps[4]=farMap?maps[4]:nullptr;
                            return;
                        }
                        const auto &source=celestialFog->source[i];
                        fogMaps[1]=source.farMap;
                        fogMaps[3]=source.farMap?source.actorDepth:nullptr;
                        fogMaps[4]=source.farMap?source.actorTiles:nullptr;
                        std::copy_n(source.direction,4,fogRows[16]);std::copy_n(source.color,4,fogRows[17]);
                        fogRows[21][1]=source.gain;fogRows[21][2]=source.cap;
                        fogRows[27][0]=i?0.f:1.f;
                        // A zero projection exits fogShadowProjected as visible before using the SRV.
                        if (source.farMap) std::memcpy(fogRows[11],source.matrix,sizeof source.matrix);
                        else std::memset(fogRows[11],0,sizeof source.matrix);
                        fogRows[72][0]=fogMaps[3]?1.f:0.f;
                        if (fogMaps[3]) {
                            std::memcpy(fogRows[68],source.actorMatrix,sizeof source.actorMatrix);
                            fogRows[72][1]=source.actorTexel;fogRows[72][2]=source.actorRadius;
                        }
                        if (!authored) return;
                        std::copy_n(source.anisotropy,3,fogRows[122]);
                        if (!source.farMap) std::fill_n(fogRows[125],3,0.f);
                        fogRows[127][3]=source.authoredGain;
                        NorthlightImportedFog::tintLayers(fogRows+128,source.tint,source.tintMix);
                    };
                    const float froxelRange=world[117][3];
                    const bool useFroxels=authored && separateSources && celestialFog->froxels && froxels.prepare(dev,w,h,froxelRange);
                    using Filter=WaterFogMarch<Pass>::Filter;
                    const auto rememberMarch=[&](const Pass &pass,const float (*usedRows)[4],Filter filter=Filter::None) {
                        if (retainWater && waterFogScene && !useFroxels) waterMarch.remember(ctx,pass,usedRows,filter);
                    };
                    ID3D11ShaderResourceView *fogMaps[5]{};
                    uint64_t froxelKey=14695981039346656037ull;
                    bool shadowFading=false;
                    if (useFroxels) for (unsigned i=0;i<count;++i) {
                        const auto &source=celestialFog->source[i];
                        shadowFading|=source.farMap && source.previousFar && source.previousWeight>0;
                    }
                    bool cacheFroxels=useFroxels && !fogNoise && !clouds && !shadowFading;
                    if (cacheFroxels) for (unsigned i=0;i<count;++i) {
                        prepareSource(i,fogMaps);
                        const auto &source=celestialFog->source[i];
                        cacheFroxels&=!fogMaps[3] && (!source.farMap || source.shadowRevision!=0);
                        froxels.hashSource(froxelKey,fogRows,source.farMap,source.shadowRevision);
                    }
                    const bool consecutive=useFroxels && previousFroxels && !froxels.shadowFading && froxels.compatible(field,fogHistoryMap);
                    froxels.shadowFading=shadowFading;
                    const bool same=consecutive && cacheFroxels && froxels.previousKey==froxelKey;
                    froxelFogReused=same && !froxels.blended;
                    froxelFogReprojected=consecutive && !same && !shadowFading && froxels.tracksCamera(world);
                    if (fogProfile) {
                        fogProfile->mode=useFroxels?"froxel":authored?"authored":"regional";
                        fogProfile->sources=count;
                        fogProfile->mark(ctx,FogGpuProfile::MarchBegin);
                    }
                    timing.next(CostFamily::Fog,useFroxels?"Froxel atmosphere":authored?"Authored atmosphere":"Regional fog");
                    for (unsigned i=0;!froxelFogReused && i<count;++i) {
                        prepareSource(i,fogMaps);
                        const auto *source=separateSources?&celestialFog->source[i]:nullptr;
                        const bool actorFog=fogMaps[3]!=nullptr;
                        const bool authoredActor=actorFog && (fogRows[125][0]>0 || fogRows[125][1]>0 || fogRows[125][2]>0);
                        const bool directional=source?source->gain>0:farMap!=nullptr;
                        if (source && (authored?authoredActor && source->authoredGain>0:actorFog && directional))
                            fogActorDraws[source->direction[3]>.5f]=source->actorDraws;
                        const auto &floorPass=actorFog?moonFloorActor:moonFloor;
                        const bool useFloor=!authored && source && source->direction[3]>.5f && source->gain>0 && source->farMap &&
                            celestialFog->moonFloor && floorPass.shader;
                        if (useFloor) {
                            std::fill_n(fogRows[72]+1,3,1.f);
                            fogRows[65][0]=std::min(fogRows[65][0],celestialFog->floorMin-.25f);
                        }
                        if (useFroxels) {
                            froxels.grid(fogRows,froxelRange);
                            if (fogNoise) ctx->PSSetSamplers(14,1,wrap.GetAddressOf());
                            froxels.inject(ctx,constants.Get(),fogRows,i,authoredActor,lampFogBlend.Get(),fogMaps,field,
                                           clouds?clouds->atlas.Get():nullptr,fogNoise);
                            if (fogNoise) ctx->PSSetSamplers(14,1,point.GetAddressOf());
                            continue;
                        }
                        const auto &tiledPass=fogNoise?authoredFogActorTiled:authoredFogActorTiledQuiet;
                        ID3D11ShaderResourceView *paddedTiles=nullptr;
                        if (authored && actorFog && tiledPass.shader && tiledPass.shadows[4]>=0)
                            paddedTiles=buildFogActorTiles(dev,ctx,i,fogMaps[3]);
                        if (paddedTiles) {
                            fogMaps[4]=paddedTiles;
                            if (fogProfile) ++fogProfile->tiledSources;
                        }
                        ctx->UpdateSubresource(constants.Get(),0,nullptr,fogRows,0,0);
                        if (i) ctx->OMSetBlendState(lampFogBlend.Get(),nullptr,~0u);
                        if (authored) {
                            if (fogNoise) ctx->PSSetSamplers(14,1,wrap.GetAddressOf());
                            const auto &reference=fogNoise?(authoredActor?authoredFogActor:authoredFog):(authoredActor?authoredFogActorQuiet:authoredFogQuiet);
                            const auto &pass=paddedTiles?tiledPass:reference;
                            Texture witness;
                            constexpr auto format=DXGI_FORMAT_R16G16B16A16_FLOAT;
                            if (paddedTiles && i==0 && fogCapture && fogCapture->active &&
                                witness.create(dev,hw,hh,format,format,{1,0},true)) {
                                reference.draw(ctx,witness.rtv.Get(),hw,hh,nullptr,z,nullptr,nullptr,fogMaps,nullptr,field,nullptr,fogNoise);
                                fogCapture->save(dev,ctx,witness.rtv.Get(),"fog-march-before.frame");
                            }
                            pass.draw(ctx,targets.fog.rtv.Get(),hw,hh,nullptr,z,nullptr,nullptr,fogMaps,nullptr,field,nullptr,fogNoise);
                            if (witness.rtv) fogCapture->save(dev,ctx,targets.fog.rtv.Get(),"fog-march-after.frame");
                            rememberMarch(pass,fogRows);
                            if (fogNoise) ctx->PSSetSamplers(14,1,point.GetAddressOf());
                        } else {
                            const auto &pass=useFloor?floorPass:directional?(actorFog?fogActor:fog):fogAmbient;
                            pass.draw(ctx,targets.fog.rtv.Get(),hw,hh,useFloor?celestialFog->moonFloor:nullptr,z,nullptr,nullptr,
                                      fogMaps,nullptr,field,clouds?clouds->atlas.Get():nullptr);
                            rememberMarch(pass,fogRows);
                            moonFloorRendered|=useFloor;
                        }
                    }
                    if (useFroxels) {
                        prepareSource(0,fogMaps);froxels.grid(fogRows,froxelRange);
                        froxels.finish(ctx,constants.Get(),fogRows,froxelFogReused,froxelFogReprojected,
                            targets.fog.rtv.Get(),hw,hh,z,linear.Get(),point.Get());
                        froxels.record(fogRows,field,fogHistoryMap,cacheFroxels?froxelKey:0,froxelFogReprojected);
                        froxelFogRendered=true;
                    }
                    if (count>1) {ctx->OMSetBlendState(nullptr,nullptr,~0u);dualFogRendered=true;}
                    if (!authored && fogNoise) {
                        prepareSource(0,fogMaps);
                        const bool directional=fogRows[21][1]>0 && (separateSources || farMap);
                        const bool actorFog=fogMaps[3]!=nullptr;
                        NorthlightFogClouds::colour(world[26],world[25][3]>0,world[31][3],fogRows[26]);
                        fogRows[25][3]=1;
                        ctx->UpdateSubresource(constants.Get(),0,nullptr,fogRows,0,0);
                        ctx->PSSetSamplers(14,1,wrap.GetAddressOf());
                        ctx->OMSetBlendState(bankBlend.Get(),nullptr,~0u);
                        const auto &pass=directional?(actorFog?banksActor:banks):banksAmbient;
                        pass.draw(ctx,targets.fog.rtv.Get(),hw,hh,nullptr,z,nullptr,nullptr,
                            fogMaps,nullptr,field,clouds?clouds->atlas.Get():nullptr,fogNoise);
                        rememberMarch(pass,fogRows);
                        ctx->OMSetBlendState(nullptr,nullptr,~0u); ctx->PSSetSamplers(14,1,point.GetAddressOf());
                    }
                    if (fogProfile) fogProfile->mark(ctx,FogGpuProfile::MarchEnd);
                    timing.next(CostFamily::Fog,"Temporal and spatial fog filters");
                    ctx->UpdateSubresource(constants.Get(),0,nullptr,world,0,0);
                    if (clouds) ctx->PSSetSamplers(10,1,point.GetAddressOf());
                    const Texture *fogInput=&targets.fog;
                    if (!froxelFogRendered)
                        fogInput=&targets.fogHistory.resolve(dev,ctx,fogTemporal,constants.Get(),
                            point.Get(),linear.Get(),targets.fog,z,hw,hh,world,fogHistoryMap,!authored && fogNoise,
                            witnessFogHistory?fogHistoryWitness.Get():nullptr);
                    fogHistoryReused=fogInput!=&targets.fog;
                    const bool fixedDirections=fogHorizontal.shader && fogVertical.shader;
                    if (fogHistoryMap && (fixedDirections || fogSpatial.shader) && targets.halfTarget(dev,targets.blurred)) {
                        // Water replays the spatial filters against its own receiver depth.
                        if (!fixedDirections) std::memcpy(fogRows,world,sizeof fogRows);
                        const Texture *input=fogInput;
                        for (bool horizontal:{true,false}) {
                            const auto &filter=fixedDirections?(horizontal?fogHorizontal:fogVertical):fogSpatial;
                            if (!fixedDirections) {
                                fogRows[34][0]=horizontal?2.f:0.f;
                                fogRows[34][1]=horizontal?0.f:2.f;
                                ctx->UpdateSubresource(constants.Get(),0,nullptr,fogRows,0,0);
                            }
                            auto &target=horizontal?targets.blurred:targets.fog;
                            filter.draw(ctx,target.rtv.Get(),hw,hh,input->srv.Get(),z,nullptr);
                            rememberMarch(filter,fixedDirections?world:fogRows,horizontal?Filter::Horizontal:Filter::Vertical);
                            input=&targets.blurred;
                        }
                        if (!fixedDirections) ctx->UpdateSubresource(constants.Get(),0,nullptr,world,0,0);
                    } else if (fogHistoryReused) {
                        // Keep the unfiltered fallback writable for scattering from local lamps.
                        ctx->CopyResource(targets.fog.texture.Get(),fogInput->texture.Get());
                    }
                    if (lampValues && world[58][2]>0 && std::any_of(std::begin(lampValues->fogExtinction),
                        std::end(lampValues->fogExtinction),[](float sigma){return sigma>0;})) {
                        if (fogProfile) fogProfile->mark(ctx,FogGpuProfile::LampBegin);
                        timing.next(CostFamily::Fog,"Lamp scattering");
                        ctx->OMSetBlendState(lampFogBlend.Get(),nullptr,~0u);
                        lampFog.draw(ctx,targets.fog.rtv.Get(),hw,hh,nullptr,z,nullptr);
                        rememberMarch(lampFog,world);
                        ctx->OMSetBlendState(nullptr,nullptr,~0u);
                        if (fogProfile) fogProfile->mark(ctx,FogGpuProfile::LampEnd);
                        lampFogRendered=true;
                    }
                    ctx->OMSetRenderTargets(0,nullptr,nullptr);
                    ctx->PSSetShaderResources(16,1,targets.fog.srv.GetAddressOf());
                }
            }
            if (lampValues) {
                ctx->PSSetShaderResources(17,1,&pointCubes);
                if (actors) ctx->PSSetShaderResources(18,1,&actors->cubes);
                ctx->PSSetSamplers(11,1,point.GetAddressOf());
            }
            timing.next(CostFamily::Other,"World composite (shadows, lamps, GI, fog and haze)");
            if (clouds) ctx->PSSetSamplers(12,1,wrap.GetAddressOf());
            if ((!needNormals || targets.normals.srv) && (!field || targets.fog.srv)) {
                if (prelit) ctx->PSSetShaderResources(msaa?21:20,1,&prelit);
                if (rigid) ctx->PSSetShaderResources(msaa?23:22,1,&rigid);
                if (actors && actors->receiverNormals) ctx->PSSetShaderResources(msaa?27:26,1,&actors->receiverNormals);
                if (dualSurface) ctx->PSSetShaderResources(32,4,actors->celestialSurface);
                if (actors) for (unsigned source=0;source<(dualSurface?3u:1u);++source)
                    ctx->PSSetShaderResources(38+source*3,3,actors->historyMaps[source]);
                if (actors && actors->menuPoint) ctx->PSSetShaderResources(msaa?29:28,1,&actors->menuPoint);
                if (msaa && world[198][1]>0) ctx->PSSetShaderResources(30,1,targets.depth.srv.GetAddressOf());
                if (directWorld) nextColorTarget();
                horizon.draw(ctx,output,w,h,worldColor,z,nullptr,nullptr,maps,probes,nullptr,clouds?clouds->atlas.Get():nullptr);
                timing.next(CostFamily::Settings,"Receiver diagnostics",false);
                dualSurfaceRendered=dualSurface;
                if (actors && actors->menuPoint && !menuPointSamples) {
                    pollWitness(ctx,menuPointQuery.Get(),menuPointPending,menuPointSamples);
                    if (!menuPointPending && !menuPointSamples) {
                        if (!prelitProbeBlend) {
                            const D3D11_BLEND_DESC blend{};
                            dev->CreateBlendState(&blend,&prelitProbeBlend);
                        }
                        if (!menuPointQuery) {
                            const D3D11_QUERY_DESC query{D3D11_QUERY_OCCLUSION,0};
                            dev->CreateQuery(&query,&menuPointQuery);
                        }
                        if (menuPointQuery && prelitProbeBlend) {
                            timing.next(CostFamily::Settings,"Backdrop lighting diagnostic");
                            float witness[256][4]; std::memcpy(witness,world,sizeof witness); witness[197][3]=1;
                            ctx->UpdateSubresource(constants.Get(),0,nullptr,witness,0,0);
                            ctx->OMSetBlendState(prelitProbeBlend.Get(),nullptr,~0u);
                            ctx->Begin(menuPointQuery.Get()); ctx->Draw(3,0); ctx->End(menuPointQuery.Get());
                            menuPointPending=true;
                            ctx->OMSetBlendState(nullptr,nullptr,~0u);
                            ctx->UpdateSubresource(constants.Get(),0,nullptr,world,0,0);
                        }
                    }
                }
                if (prelit && !prelitPending && !prelitSamples) {
                    if (!prelitQuery) {
                        const D3D11_QUERY_DESC query{D3D11_QUERY_OCCLUSION,0};
                        const D3D11_BLEND_DESC blend{};
                        if (SUCCEEDED(dev->CreateBlendState(&blend,&prelitProbeBlend))) dev->CreateQuery(&query,&prelitQuery);
                    }
                    if (prelitQuery) {
                        timing.next(CostFamily::Settings,"Prelit diagnostic");
                        float witness[256][4];std::memcpy(witness,world,sizeof witness);witness[195][1]=1;
                        ctx->UpdateSubresource(constants.Get(),0,nullptr,witness,0,0);
                        ctx->OMSetBlendState(prelitProbeBlend.Get(),nullptr,~0u);
                        ctx->Begin(prelitQuery.Get());ctx->Draw(3,0);ctx->End(prelitQuery.Get());prelitPending=true;
                        ctx->OMSetBlendState(nullptr,nullptr,~0u);
                        ctx->UpdateSubresource(constants.Get(),0,nullptr,world,0,0);
                    }
                }
                if (actors && actors->receiverNormals) {
                    for (unsigned kind=0;kind<2;++kind)
                        pollWitness(ctx,normalQuery[kind].Get(),normalPending[kind],normalSamples[kind]);
                    if (!(normalWitnessFrame++%60) && (!normalSamples[0] || !normalSamples[1])) {
                        timing.next(CostFamily::Settings,"Receiver normal diagnostic");
                        if (!prelitProbeBlend) {
                            const D3D11_BLEND_DESC blend{};
                            dev->CreateBlendState(&blend,&prelitProbeBlend);
                        }
                        float witness[256][4];std::memcpy(witness,world,sizeof witness);
                        for (unsigned kind=0;kind<2 && prelitProbeBlend;++kind) {
                            if (normalSamples[kind] || normalPending[kind]) continue;
                            if (!normalQuery[kind]) {
                                const D3D11_QUERY_DESC query{D3D11_QUERY_OCCLUSION,0};
                                if (FAILED(dev->CreateQuery(&query,&normalQuery[kind]))) continue;
                            }
                            witness[196][1]=float(kind+1);
                            ctx->UpdateSubresource(constants.Get(),0,nullptr,witness,0,0);
                            ctx->OMSetBlendState(prelitProbeBlend.Get(),nullptr,~0u);
                            ctx->Begin(normalQuery[kind].Get());ctx->Draw(3,0);ctx->End(normalQuery[kind].Get());normalPending[kind]=true;
                        }
                        ctx->OMSetBlendState(nullptr,nullptr,~0u);
                        ctx->UpdateSubresource(constants.Get(),0,nullptr,world,0,0);
                    }
                }
                pollWitness(ctx,materialSpecularQuery.Get(),materialSpecularPending,materialSpecularSamples);
                if (specular && prelitProbeBlend && !materialSpecularSamples && !materialSpecularPending && !(materialSpecularFrame++%60)) {
                    if (!materialSpecularQuery) {
                        const D3D11_QUERY_DESC query{D3D11_QUERY_OCCLUSION,0};
                        dev->CreateQuery(&query,&materialSpecularQuery);
                    }
                    if (materialSpecularQuery) {
                        timing.next(CostFamily::Settings,"Specular diagnostic");
                        float witness[256][4];std::memcpy(witness,world,sizeof witness);witness[204][2]=1;
                        ctx->UpdateSubresource(constants.Get(),0,nullptr,witness,0,0);
                        ctx->OMSetBlendState(prelitProbeBlend.Get(),nullptr,~0u);
                        ctx->Begin(materialSpecularQuery.Get());ctx->Draw(3,0);ctx->End(materialSpecularQuery.Get());materialSpecularPending=true;
                        ctx->OMSetBlendState(nullptr,nullptr,~0u);
                        ctx->UpdateSubresource(constants.Get(),0,nullptr,world,0,0);
                    }
                }
                fogRendered=field!=nullptr;
            }
            if (clouds && clouds->artwork) {
                timing.next(CostFamily::Sky,"Moon clouds");
                ctx->PSSetSamplers(0,1,wrap.GetAddressOf());
                ctx->OMSetBlendState(cloudBlend.Get(),nullptr,~0u);
                cloudSky.draw(ctx,output,w,h,nullptr,z,nullptr,nullptr,nullptr,nullptr,nullptr,clouds->atlas.Get());
                ctx->OMSetBlendState(nullptr,nullptr,~0u);
            }
        }
        if (luts && weights) {
            timing.next(CostFamily::Sky,"Regional colour grading");
            if (!directColor) snapshot();
            auto *gradeColor=directColor?processed->srv.Get():targets.scene.srv.Get();
            if (directColor) nextColorTarget();
            float gradeRows[256][4]{};
            std::memcpy(gradeRows[1],weights,4*sizeof(float));
            ctx->UpdateSubresource(constants.Get(),0,nullptr,gradeRows,0,0);
            ID3D11SamplerState *gradeSamplers[]={linear.Get(),linear.Get(),linear.Get(),linear.Get()};
            ctx->PSSetSamplers(0,4,gradeSamplers);
            appearance.draw(ctx,output,w,h,gradeColor,nullptr,nullptr,luts);
        }
        if (msaa) {
            timing.next(CostFamily::Other,"MSAA colour resolve");
            D3D11_VIEWPORT viewport{0,0,float(w),float(h),0,1};
            ctx->RSSetViewports(1,&viewport); ctx->OMSetRenderTargets(1,&rtv,nullptr);
            ID3D11ShaderResourceView *src[]={targets.originalSamples.srv.Get(),processed->srv.Get()};
            ctx->PSSetShaderResources(1,2,src); ctx->PSSetShader(msColor.Get(),nullptr,0); ctx->Draw(3,0);
        }
        if (questSource) {
            timing.next(CostFamily::Other,"Quest marker restore");
            D3D11_VIEWPORT viewport{0,0,float(w),float(h),0,1};
            ctx->RSSetViewports(1,&viewport);ctx->OMSetRenderTargets(1,&rtv,nullptr);
            ID3D11ShaderResourceView *views[]={questSource,prelit};
            ctx->PSSetShaderResources(24,2,views);
            ctx->PSSetShader(msaa?questRestoreMS.Get():questRestore.Get(),nullptr,0);
            if (!questQuery) {
                const D3D11_QUERY_DESC query{D3D11_QUERY_OCCLUSION,0};
                dev->CreateQuery(&query,&questQuery);
            }
            const bool measure=questQuery && !questPending && !questSamples;
            if (measure) ctx->Begin(questQuery.Get());
            ctx->Draw(3,0);
            if (measure) {ctx->End(questQuery.Get());questPending=true;}
        }
        ctx->ClearState();
        ctx->SwapDeviceContextState(saved.Get(),nullptr);
        return true;
    }
};
}
