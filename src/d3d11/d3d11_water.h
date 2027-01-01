#pragma once
#include "settings/config.h"
#include "WaterDepth.h"
#include "WaterSamples.h"
#include "WaterFogSurface.h"
#include "TideglassDetail.h"
#include "TideglassSurface.h"
#include "TideglassUnderwater.h"
#include "TideglassSkyMemory.h"
#include "TideglassSkyExtend.h"
#include "TideglassFine.h"
#include "TideglassSlimeFine.h"
#include "tideglass_x64_liquid.h"
#include "water_fog_range.h"
#include "d3d11_liquid_tiles.h"
#include "d3d11_water_ground.h"
#include "../water/caustic_projection.h"
#include "../sky/caustic_cloud_light.h"
#include "TideglassCausticBounce.h"
#include "d3d11_water_mirror.h"
#include "d3d11_water_program.h"
#include "d3d11_shoreline.h"
#include "d3d11_water_contacts.h"
#include "d3d11_water_refraction.h"
#include "d3d11_water_waves.h"
#include "d3d11_water_under.h"
#include "d3d11_water_wakes.h"
#include "d3d11_liquid_surface.h"
#include "WaterMirror.h"
#include "WaterMirrorShore.h"
#include "WaterSmooth.h"
#include "RegionalSlime.h"
#include "d3d11_water_styles.h"
#include "../sky/celestial_context.h"
#include "../sky/celestial_profiles.h"
#include "../sky/weather_state.h"
#include "water_environment.h"
#include "world/owned_world_streaming.h"

namespace nl11 {
struct LiquidTargets {
    Texture magmaDepth;
    Texture coverage,nearest,before,after,detail,slopes,shaded;
    Texture reflection,hit,shoreReflection;
    Texture halo,haloSamples,medium,mediumScratch;
    bool captureHaloSamples(ID3D11Device *dev,ID3D11DeviceContext *ctx,ID3D11RenderTargetView *color) {
        if (!haloSamples.srv && !haloSamples.create(dev,w,h,format,format,samples,false)) return false;
        ComPtr<ID3D11Resource> source;color->GetResource(&source);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CopyResource(haloSamples.texture.Get(),source.Get());
        return true;
    }
    // Refraction needs the raw opaque scene. Keep the fogged pre-liquid colour
    // in before for exposed sand. The MSAA world composite has finished using processed.
    ID3D11ShaderResourceView *refractionSource(ID3D11DeviceContext *ctx,const Targets &world,bool hostFog) const {
        if (!hostFog) return before.srv.Get();
        if (samples.Count==1) return world.originalSamples.srv.Get();
        ctx->ResolveSubresource(world.processed.texture.Get(),0,world.originalSamples.texture.Get(),0,format);
        return world.processed.srv.Get();
    }
    bool prepareFog(ID3D11Device *d,bool spatial) {
        const auto half=DXGI_FORMAT_R16G16B16A16_FLOAT;
        const auto hw=std::max(1u,w/2),hh=std::max(1u,h/2);
        return (shaded.rtv || shaded.create(d,w,h,format,format,{1,0},true)) &&
            (medium.rtv || medium.create(d,hw,hh,half,half,{1,0},true)) &&
            (!spatial || mediumScratch.rtv || mediumScratch.create(d,hw,hh,half,half,{1,0},true));
    }
    UINT mirrorWidth=0,mirrorHeight=0;
    bool prepareMirror(ID3D11Device *d,unsigned percent) {
        const auto width=std::max(1u,(w*percent+99)/100),height=std::max(1u,(h*percent+99)/100);
        if (width==mirrorWidth && height==mirrorHeight) return true;
        Texture color,metadata;
        const auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
        if (!color.create(d,width,height,fmt,fmt,{1,0},true) || !metadata.create(d,width,height,fmt,fmt,{1,0},true)) return false;
        reflection=std::move(color); hit=std::move(metadata); mirrorWidth=width; mirrorHeight=height;
        return true;
    }
    UINT w=0,h=0;
    DXGI_FORMAT format{};
    DXGI_SAMPLE_DESC samples{};
    bool prepare(ID3D11Device *device,const Targets &world) {
        if (w==world.w && h==world.h && format==world.colorFormat &&
            samples.Count==world.samples.Count && samples.Quality==world.samples.Quality) return true;
        LiquidTargets next;
        next.w=world.w; next.h=world.h; next.format=world.colorFormat; next.samples=world.samples;
        auto create=[&](Texture &t,DXGI_FORMAT f,bool rtv,DXGI_SAMPLE_DESC sample={1,0}) {
            return t.create(device,next.w,next.h,f,f,sample,rtv);
        };
        const bool ms=next.samples.Count>1;
        if (!create(next.coverage,DXGI_FORMAT_R32_FLOAT,true,next.samples) ||
            !create(next.before,next.format,false) || !create(next.after,next.format,true) ||
            !create(next.detail,DXGI_FORMAT_R16G16B16A16_FLOAT,true) || !create(next.slopes,DXGI_FORMAT_R16G16B16A16_FLOAT,true) ||
            (ms && (!create(next.nearest,DXGI_FORMAT_R32_FLOAT,true) || !create(next.shaded,next.format,true)))) return false;
        *this=std::move(next); return true;
    }
};

struct Water {
    WaterProgram detail,surface,fine,underwater,mirror,skyMemory,skyExtend,slimeFine;
    WaterProgram mirrorShore,smooth;
    Pass fogSurface;
    WaterRefraction refraction;
    WaterWaves waves;
    UnderwaterSurface underside;
    UnderwaterAir air;
    WaterProgram slimeProgram,lavaProgram,lamps,halo,glow,regionalSlime;
    LiquidTextures textures;
    LavaPatterns lava;
    LiquidSurface material=LiquidSurface::Water;
    unsigned reportedSurfaces=0;
    bool groundActive=false,reportedGround=false,foggedSurface=false;
    bool filteredSurface=false;
    bool underwaterFoamApplied=false;
    float underwaterAirWeight=0;
    UINT64 underwaterMirrorHits=0;
    Texture skyHistory[2];
    int skyRead=-1;
    WaterMirrorScene scenery,actors;
    WaterShips ships;
    ComPtr<ID3D11Query> mirrorQuery;
    UINT64 mirrorHits=0;
    bool mirrorPending=false,mirroredFrame=false;
    ULONGLONG lastWaterDraw=0;
    ULONGLONG startedAt=GetTickCount64();
    bool foreverCelestial=false;
    bool celestialEffects=true;
    NorthlightCelestialProfiles::Profile lightProfile;
    WaterEnvironmentLight surfaceLight{};
    float lightWeights[2]={1,0};
    static float regionalSlimeSpeed(const Config &cfg,unsigned zone) {
        return cfg.slimeRippleSpeed*(1.f-.25f*cfg.slimeStrengthFor(zone));
    }
    WaterEnvironmentLight directionalLight(const NorthlightWmoContext::Lighting &sky,float transmission) {
        NorthlightCelestial::Context orbit;
        float direction[3];std::copy_n(sky.lightDirection,3,direction);
        bool moon=false;
        lightWeights[0]=1;lightWeights[1]=0;
        if (NorthlightCelestial::fromWorldClock(sky.dayFraction,map.c_str(),orbit)) {
            NorthlightCelestial::resolveRendererSky(orbit,sky.direct,foreverCelestial,map.c_str());
            if (celestialEffects) NorthlightCelestialProfiles::applyDiscSize(lightProfile,sky.direct,orbit);
            moon=orbit.moonWeight>orbit.sunWeight;
            lightWeights[0]=orbit.sunWeight;lightWeights[1]=orbit.moonWeight;
            std::copy_n(moon?orbit.moon.direction:orbit.sun.direction,3,direction);
            NorthlightCelestial::clampLightElevation(direction);
        }
        return water::NativeWaterLight(direction,sky.packedDirect,moon,transmission);
    }
    bool wantsMirror() const {
        const auto &cfg=settings.Get();
        return cfg.enable && cfg.surface && cfg.screenReflections && cfg.reflectionScenery && cfg.reflectionProducer!=2;
    }
    NorthlightTideglassX64::Wakes wakes;
    LiquidTiles liquids;
    WaterStyles styles;
    bool regionalStyle=false;
    WaterGround ground,farGround;
    Shoreline shoreline;
    bool wantsShore() const {
        const auto &cfg=settings.Get();
        if (!lastWaterDraw || !shoreline.over || !ground.shoreCurrent || !cfg.enable || !cfg.surface ||
            cfg.shoreWaves<=0 || submerged() || cfg.reflectionView || cfg.reflectionDebug ||
            cfg.refractionDebug || cfg.seabedDebug) return false;
        const float strength=ConfigFile::WaterStyle(cfg).waveStrength;
        return strength>1.e-4f && ground.shoreMinDepth<=.4f+.4f*std::max(1.f,strength);
    }
    WaterContacts contacts;
    WaterSplashes splashes;
    bool reportedSplash=false;
    WaterFrameValues transport{};
    WaterHostLiquidKind cameraKind=WaterHostLiquidUnknown;
    unsigned zone=0;
    float cameraDepth=0;
    std::string map;
    Texture path,level;
    ConfigFile settings;
    LiquidTargets targets;
    ComPtr<ID3D11PixelShader> depth,samples;
    ComPtr<ID3D11BlendState> nearest,rgb,add,slimeBlend,bounceBlend;
    WaterProgram bounce;
    ComPtr<ID3D11ShaderResourceView> causticMaps[2],causticActor;
    float causticProjection[6][4]{},causticFine[3][4]{};
    struct Coverage {ComPtr<ID3D11Query> query;bool waiting=false;UINT64 visible=0;};
    Coverage coverage[unsigned(LiquidSurface::Fel)+1];
    Coverage regionalCoverage;
    bool reportedRegional=false,regionalWitness=false;
    bool init(ID3D11Device *device,const std::string &config) {
        settings.Load(config);
        contacts.init(device);
        splashes.init(device);
        shoreline.init(device);
        refraction.init(device);
        underside.init(device);
        mirrorShore.init(device,bytes_WaterMirrorShore);
        if (!smooth.init(device,bytes_WaterSmooth)) return false;
        fogSurface.create(device,bytes_WaterFogSurface);
        fine.init(device,bytes_TideglassFine);slimeFine.init(device,bytes_TideglassSlimeFine);
        slimeProgram.init(device,bytes_TideglassSlime);
        lavaProgram.init(device,bytes_TideglassLava);
        const auto root=std::filesystem::path(config).parent_path();
        ships.cache=root/"world-cache";
        liquids.open(root/"northlight-liquids-d3d11.bin");
        styles.open(root/"northlight-liquid-styles-d3d11.bin");
        regionalSlime.init(device,bytes_RegionalSlime);
        wchar_t witness[2]{};
        regionalWitness=GetEnvironmentVariableW(L"NORTHLIGHT_D3D11_REGIONAL_SLIME_WITNESS",witness,2)==1 && witness[0]==L'1';
        D3D11_QUERY_DESC query{D3D11_QUERY_OCCLUSION,0};
        for (auto &kind:coverage) device->CreateQuery(&query,&kind.query);
        device->CreateQuery(&query,&regionalCoverage.query);
        device->CreateQuery(&query,&mirrorQuery);
        D3D11_BLEND_DESC blend{};
        auto &rt=blend.RenderTarget[0]; rt.BlendEnable=TRUE;
        rt.SrcBlend=rt.DestBlend=rt.SrcBlendAlpha=rt.DestBlendAlpha=D3D11_BLEND_ONE;
        rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_MIN; rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED;
        if (FAILED(device->CreateBlendState(&blend,&nearest))) return false;
        rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;rt.RenderTargetWriteMask=7;
        if (FAILED(device->CreateBlendState(&blend,&add))) return false;
        rt.SrcBlend=D3D11_BLEND_DEST_COLOR;
        if (FAILED(device->CreateBlendState(&blend,&bounceBlend)) || !bounce.init(device,bytes_TideglassCausticBounce)) return false;
        rt.SrcBlend=D3D11_BLEND_SRC_ALPHA;rt.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
        if (FAILED(device->CreateBlendState(&blend,&slimeBlend))) return false;
        rt.BlendEnable=FALSE; rt.RenderTargetWriteMask=7;
        return SUCCEEDED(device->CreateBlendState(&blend,&rgb)) && detail.init(device,bytes_TideglassDetail) &&
            surface.init(device,bytes_TideglassSurface) && mirror.init(device,bytes_WaterMirror) && skyMemory.init(device,bytes_TideglassSkyMemory) &&
            skyExtend.init(device,bytes_TideglassSkyExtend) && underwater.init(device,bytes_TideglassUnderwater) && lamps.init(device,bytes_TideglassLamps) &&
            halo.init(device,bytes_TideglassHalo) && glow.init(device,bytes_TideglassGlow) &&
            level.create(device,1,1,DXGI_FORMAT_R32G32B32A32_FLOAT,DXGI_FORMAT_R32G32B32A32_FLOAT,{1,0},false) &&
            path.create(device,kWaterBoatTrailPoints,kWaterMaxBoats,DXGI_FORMAT_R32G32B32A32_FLOAT,DXGI_FORMAT_R32G32B32A32_FLOAT,{1,0},false) &&
            SUCCEEDED(device->CreatePixelShader(bytes_WaterDepth,sizeof bytes_WaterDepth,nullptr,&depth)) &&
            SUCCEEDED(device->CreatePixelShader(bytes_WaterSamples,sizeof bytes_WaterSamples,nullptr,&samples));
    }
    void observe(const char *world,const float *eye) {
        causticMaps[0].Reset();causticMaps[1].Reset();causticActor.Reset();
        using namespace NorthlightTideglassX64;
        if (map!=world) { wakes.reset(); contacts.reset();splashes.packets.clear(); scenery.reset(); actors.reset(); ships.reset(); skyRead=-1; air.capturedAt=0; lastWaterDraw=0; map=world; }
        const auto now=GetTickCount64();
        splashes.expire(now*.001);
        if (lastWaterDraw && now-lastWaterDraw>5000) {
            scenery.reset();actors.reset();ships.reset();contacts.reset();splashes.rings={};skyRead=-1;lastWaterDraw=0;
        }
        // An old region may finish packing after the camera leaves the water.
        if (!scenery.submitted && scenery.pending.valid() && scenery.pending.wait_for(std::chrono::seconds(0))==std::future_status::ready)
            scenery.pending={};
        ships.count=0;
        transport.boatCount=0; cameraDepth=0; cameraKind=WaterHostLiquidUnknown;regionalStyle=false;
        if (!settings.Get().enable) return;
        float archiveDepth=0;
        const auto archiveKind=WaterHostLiquidKind(liquids.sample(map,eye,archiveDepth));
        if (settings.Get().underwater) {cameraKind=archiveKind;cameraDepth=archiveDepth;}
        if (settings.Get().slime && regionalSlime.shader && liquids.window.cells) {
            styles.select(map,eye);regionalStyle=styles.possible(eye);
        }
        const auto base=NorthlightX64World::worldImage().base;
        if (base) {
            const auto &layout=waterLayout();
            Inputs input;
            if (layout.liquid && settings.Get().underwater) {
                unsigned id=0;
                if (read(base+layout.cameraType,id) && id) readCameraLiquid(base,layout,liquidTypes(base,layout),input);
            }
            if (layout.liquid && input.camera!=WaterHostLiquidUnknown) {cameraDepth=input.depth;cameraKind=input.camera;}
            if (layout.ships) {
                readShips(base,layout,input);
                std::copy_n(eye,3,transport.cameraPosition);
                wakes.sample(input,GetTickCount(),transport);
            }
            const auto &cfg=settings.Get();
            if (wantsMirror() || (cfg.underwater && cfg.underwaterScenery && cfg.screenReflections))
                ships.observe(base,layout,input,eye);
        }
        if (regionalStyle && cameraKind==WaterHostLiquidWater && cameraDepth>0 && archiveKind==WaterHostLiquidWater) {
            const auto bath=liquids.window.sample(eye[0],eye[1],eye[2],true);
            if (bath.style && styles.frame.ShareAt(eye,bath.style-1)>=.5) cameraKind=WaterHostLiquidSlime;
        }
    }
    bool submerged() const {
        return cameraDepth>0 && (cameraKind==WaterHostLiquidWater || cameraKind==WaterHostLiquidSlime);
    }
    void copyColor(ID3D11DeviceContext *ctx,ID3D11RenderTargetView *color,Texture &out) {
        ComPtr<ID3D11Resource> src; color->GetResource(&src);
        if (targets.samples.Count>1) ctx->ResolveSubresource(out.texture.Get(),0,src.Get(),0,targets.format);
        else ctx->CopyResource(out.texture.Get(),src.Get());
    }
    static LiquidStyle weathered(LiquidStyle style,const float *fog,float amount) {
        const auto luma=[](const float *rgb){return .2126f*rgb[0]+.7152f*rgb[1]+.0722f*rgb[2];};
        const float fogLuma=std::max(luma(fog),.001f);
        for (auto *rgb:{style.shallowColor,style.deepColor,style.abyssColor}) {
            const float light=luma(rgb);
            for (unsigned i=0;i<3;++i) {
                const float muted=light+(fog[i]/fogLuma*light-light)*.35f;
                rgb[i]=(rgb[i]+(muted-rgb[i])*amount)*(1-.15f*amount);
            }
        }
        return style;
    }
    bool capture(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,ID3D11RenderTargetView *color,
                 ID3D11DepthStencilView *worldDepth,const DrawCall &draw,bool first) {
        const auto &cfg=settings.Get();
        if (!cfg.enable || !renderer.targets.w || (material==LiquidSurface::Water && !cfg.surface && !submerged() && !regionalStyle) ||
            (material==LiquidSurface::Slime && (!cfg.slime || !slimeProgram.shader)) ||
            ((material==LiquidSurface::Lava || material==LiquidSurface::Fel) && (!cfg.lava || !lavaProgram.shader))) return false;
        ID3D11RenderTargetView *bound[8]{}; ComPtr<ID3D11DepthStencilView> z;
        ctx->OMGetRenderTargets(8,bound,&z);
        bool matches=bound[0]==color && z.Get()==worldDepth;
        for (unsigned i=0;i<8;++i) {
            if (i && bound[i]) matches=false;
            if (bound[i]) bound[i]->Release();
        }
        if (!matches || !targets.prepare(dev,renderer.targets)) return false;
        if (material==LiquidSurface::Water && !submerged()) renderer.waterFogRequested=true;
        if (first) shoreline.captured=material==LiquidSurface::Water && shoreline.matches(color,worldDepth);
        ComPtr<ID3D11PixelShader> ps; ctx->PSGetShader(&ps,nullptr,nullptr);
        ComPtr<ID3D11BlendState> blend;
        float factor[4]; UINT mask; ctx->OMGetBlendState(&blend,factor,&mask);
        ctx->OMSetRenderTargets(1,targets.coverage.rtv.GetAddressOf(),nullptr);
        if (first) {
            copyColor(ctx,color,targets.before);
            const float farPlane[]={1,1,1,1}; ctx->ClearRenderTargetView(targets.coverage.rtv.Get(),farPlane);
        }
        ctx->OMSetBlendState(nearest.Get(),nullptr,mask); ctx->PSSetShader(depth.Get(),nullptr,0);
        draw.submit(ctx);
        ctx->PSSetShader(ps.Get(),nullptr,0); ctx->OMSetBlendState(blend.Get(),factor,mask);
        ctx->OMSetRenderTargets(1,&color,worldDepth);
        return true;
    }
    void bindCausticActor(ID3D11DeviceContext1 *ctx,float (*c)[4]) const {
        if (!causticActor) return;
        c[186][1]=-1;
        std::memcpy(c+187,causticFine,sizeof(causticFine));
        ctx->PSSetShaderResources(32,1,causticActor.GetAddressOf());
    }
    void drawCaustics(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,ID3D11RenderTargetView *color,
                      const float (*world)[4],const NorthlightWmoContext::Lighting &sky,const NorthlightWeather::State &weather,
                      const std::shared_ptr<const NorthlightGI::BVH> &geometry,ID3D11ShaderResourceView *nearMap,
                      ID3D11ShaderResourceView *farMap,const ActorLighting &actors) {
        const auto &twilight=actors.celestialSurface;
        const auto &cfg=settings.Get();
        if (!cfg.enable || cfg.caustics<=0 || !nearMap || !farMap) return;
        const float storm=std::clamp(NorthlightWeather::stormWeight(weather,true),0.f,1.f);
        const auto light=directionalLight(sky,1-storm);
        // A twilight cascade must travel with the matrix for the same body.
        const unsigned first=light.moon?2:0;
        const bool dual=world[205][0]>.5f && twilight[first] && twilight[first+1];
        causticMaps[0]=dual?twilight[first]:nearMap;
        causticMaps[1]=dual?twilight[first+1]:farMap;
        const unsigned row=dual?208+4*first:7;
        for (unsigned i=0;i<2;++i) NorthlightCaustics::projection(causticProjection+3*i,world[row+4*i],world[6]);
        // A shared twilight near map reuses the primary inset. An independent
        // cascade without fine casters must never borrow the other body's map.
        const auto &fine=actors.celestialFine[first/2];
        causticActor=dual ? (fine.visibility ? (fine.rows ? fine.depth : actors.depth) : nullptr) : actors.depth;
        if (causticActor)
            NorthlightCaustics::actorProjection(causticFine,dual && fine.rows ? fine.rows[0] : world[68],world[6]);
        if (!cfg.surface || submerged() || !liquids.window.cells || !bounce.shader) return;
        float c[256][4]{};
        if (!ground.update(dev,ctx,map,world[6],liquids.window,geometry,c) || !ground.causticBed()) return;
        auto &t=renderer.targets;
        auto *depthView=t.samples.Count>1?t.resolved.srv.Get():t.depth.srv.Get();
        if (!depthView) return;
        const float n=world[0][2],f=world[0][3],span=1/world[2][0],minZ=world[1][3];
        c[0][2]=float(t.w);c[0][3]=float(t.h);
        std::copy_n(world[0],2,c[1]);std::copy_n(world[1],2,c[2]);
        c[3][0]=minZ+span*f/(f-n);c[3][1]=-n*span*f/(f-n);c[3][2]=minZ+span;c[3][3]=1;
        std::memcpy(c[4],world[3],64);c[8][3]=1;
        c[9][0]=cfg.testSeconds>=0?cfg.testSeconds:float((GetTickCount64()-startedAt)%3600000)*.001f;
        std::copy_n(light.direction,3,c[11]);c[11][3]=light.visibility;
        c[15][2]=1;c[15][3]=cfg.waveSpeed;
        c[20][3]=cfg.caustics*NorthlightCaustics::cloudGain(world[160],world[6],light.direction);
        std::copy_n(c[26],3,c[57]);
        std::memcpy(c+58,causticProjection,sizeof(causticProjection));
        c[64][0]=-1;c[64][1]=1;c[64][2]=1;
        const auto range=NorthlightWater::fogRange(world[25][0],world[25][1],f);
        c[64][3]=(1-(1-storm)*std::clamp((range.end-200.f)/600.f,0.f,1.f))*cfg.overcastWater;
        ComPtr<ID3DDeviceContextState> previous;
        ctx->SwapDeviceContextState(renderer.state.Get(),&previous);ctx->ClearState();
        const D3D11_VIEWPORT viewport{0,0,float(t.w),float(t.h),0,1};
        ctx->RSSetViewports(1,&viewport);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
        bindCausticActor(ctx,c);
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
        ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        ID3D11SamplerState *samplers[16];std::fill_n(samplers,16,renderer.point.Get());
        ctx->PSSetSamplers(0,16,samplers);
        ID3D11ShaderResourceView *inputs[29]={nullptr,depthView,nullptr,causticMaps[0].Get(),causticMaps[1].Get()};
        inputs[7]=ground.causticBed();
        ctx->OMSetRenderTargets(1,&color,nullptr);ctx->OMSetBlendState(bounceBlend.Get(),nullptr,~0u);
        bounce.bind(ctx,inputs);ctx->Draw(3,0);
        ctx->ClearState();ctx->SwapDeviceContextState(previous.Get(),nullptr);
    }

    bool compose(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,ID3D11RenderTargetView *color,
                 const float (*world)[4],const NorthlightWmoContext::Lighting &sky,bool under=false,bool hasSurface=true,
                 const std::shared_ptr<const NorthlightGI::BVH> &geometry={},const float (*skyPalette)[3]=nullptr,
                 const NorthlightWeather::State &weather={},
                 const std::shared_ptr<const NorthlightGI::BVH> &moving={},const LampConstants *selected=nullptr,
                 bool magmaWritesDepth=false,bool *heatMask=nullptr) {
        const auto &cfg=settings.Get();
        mirroredFrame=foggedSurface=filteredSurface=underwaterFoamApplied=false;
        underwaterAirWeight=0;
        if (!cfg.underwater || weather.kind!=air.weather) air.capturedAt=0;
        if (!cfg.enable || (under && !cfg.underwater) || !targets.prepare(dev,renderer.targets)) return false;
        FamilyPass timing(renderer.costs.get(),CostFamily::Tideglass,"Liquid inputs, ground and caustics");
        const bool magma=!under && (material==LiquidSurface::Lava || material==LiquidSurface::Fel);
        const bool reflect=!under && !magma && wantsMirror() && targets.prepareMirror(dev,cfg.reflectionResolution);
        const bool slime=under?cameraKind==WaterHostLiquidSlime:material==LiquidSurface::Slime;
        const bool sharedFoam=under && !slime && underside.foam.shader && underside.shared.shader &&
                              (cfg.sharedUnderwaterFoam || (cfg.underwaterScenery && cfg.screenReflections));
        const bool underMirror=under && cfg.underwaterScenery && cfg.screenReflections &&
            (slime?underside.slimeMirror.shader!=nullptr:(sharedFoam && underside.waterMirror.shader)) &&
            underside.prepare(dev,targets.w,targets.h,cfg.reflectionResolution);
        const bool cached=(reflect || underMirror) && scenery.acquire(dev,geometry,world[6],cfg.reflectionSceneryDetails);
        const bool animated=(reflect || underMirror) && actors.acquire(dev,moving);
        const bool regular=!magma && !slime;
        const bool shadeBase=!regular || cfg.surface;
        const float slimeSpeed=regionalSlimeSpeed(cfg,zone);
        float c[256][4]{};
        auto set=[&](unsigned slot,float x,float y,float z,float w) {c[slot][0]=x;c[slot][1]=y;c[slot][2]=z;c[slot][3]=w;};
        auto colorRow=[&](unsigned slot,const float *src,float w) {std::copy_n(src,3,c[slot]);c[slot][3]=w;};
        const float n=world[0][2],f=world[0][3],span=1/world[2][0],minZ=world[1][3];
        set(0,0,0,float(targets.w),float(targets.h)); set(1,world[0][0],world[0][1],0,0);
        set(2,world[1][0],world[1][1],0,0); set(3,minZ+span*f/(f-n),-n*span*f/(f-n),minZ+span,1);
        std::memcpy(c[4],world[3],64); c[8][3]=1;
        for (int i=0;i<3;++i) for (int j=0;j<3;++j) {
            c[16+i][j]=world[3+j][i]; c[19][j]-=world[6][i]*c[16+i][j];
        }
        c[19][3]=1;
        const float time=shoreline.seconds>=0?shoreline.seconds:
            cfg.testSeconds>=0?cfg.testSeconds:float((GetTickCount64()-startedAt)%3600000)*.001f;
        const float rain=cfg.testRain>=0?cfg.testRain:(weather.kind==NorthlightWeather::Kind::Rain?weather.intensity:0.f);
        const float storm=std::clamp(NorthlightWeather::stormWeight(weather,true),0.f,1.f);
        NorthlightWmoContext::rgb(sky.packedDirect,c[12]);NorthlightWmoContext::rgb(sky.packedAmbient,c[13]);
        c[12][3]=c[13][3]=1;colorRow(14,world[26],1);
        const auto [start,end]=NorthlightWater::fogRange(world[25][0],world[25][1],f);
        const bool froxelFog=renderer.froxelFogRendered && renderer.froxels.valid;
        const bool paintWater=regular && !under && shadeBase && hasSurface &&
            !cfg.reflectionView && !cfg.reflectionDebug && !cfg.refractionDebug && !cfg.seabedDebug;
        const bool hostFog=paintWater &&
            renderer.fogRendered && (froxelFog || !renderer.waterMarch.steps.empty()) &&
            renderer.waterFogScene && fogSurface.shader && targets.prepareFog(dev,renderer.waterMarch.spatial);
        // A world volume retaining the distance segment uses the observed sky.
        // The Tideglass palette and wave moments belong to its own atmosphere.
        const bool palette=!under && cfg.waterAtmosphere && skyPalette && !hostFog;
        const auto light=directionalLight(sky,palette?1-storm:1.f);
        // Surface and submerged caustics share cSunColor.w, including frames without shadow maps.
        const float caustics=regular && cfg.caustics>0
            ? cfg.caustics*NorthlightCaustics::cloudGain(world[160],world[6],light.direction) : cfg.caustics;
        const float daylight=lightWeights[0];
        surfaceLight=light;
        colorRow(11,light.direction,light.visibility);
        colorRow(30,cfg.twilightShallowColor,NorthlightTideglassX64::goldenHour(sky.dayFraction));
        const float overcast=(1-(1-storm)*std::clamp((end-200.f)/600.f,0.f,1.f))*cfg.overcastWater;
        c[31][0]=float(cfg.seabedDebug);c[31][1]=float(hostFog);c[31][3]=overcast;
        const auto style=magma?cfg.slimeStyle:slime?ConfigFile::SlimeStyle(cfg,zone):weathered(ConfigFile::WaterStyle(cfg),c[14],overcast);
        auto surfaceStyle=[&](const LiquidStyle &s,bool isSlime,bool groundReady) {
            set(9,time,s.waveStrength,s.foamStrength,s.clarity);set(10,s.reflection,cfg.specular,s.stockTint,float(cfg.screenReflections));
            set(15,start,end,palette?1.f:1-storm,s.waveSpeed);colorRow(20,light.colour,caustics);
            colorRow(21,s.shallowColor,f);colorRow(22,s.deepColor,s.gradientDepth);
            set(23,cfg.underwaterVisibility,s.foamDepth,s.stockRelief,daylight);
            colorRow(24,s.foamColor,s.foamGlow);set(25,s.surfaceTransmission,s.insideBrightness,s.nearReflection,cfg.reflectionRamp);
            c[27][2]=cfg.scatter*s.rippleResponse;c[27][3]=s.waveCrestShape;colorRow(28,s.abyssColor,s.abyssDepth);
            set(32,s.surfaceDeepness,float(light.moon),rain,cfg.rainRingStrength);
            set(33,cfg.surfaceBlur,cfg.surfaceVeil,isSlime?(groundReady?cfg.slimeShoreWaves:0):s.waveCrestSharpness,
                isSlime?s.bodyGlow:cfg.openWaterFoam);
            if (isSlime) for (int i=0;i<3;++i) c[20][i]*=s.shallowColor[i];
        };
        c[27][0]=c[27][1]=1;
        const bool groundReady=ground.update(dev,ctx,map,world[6],liquids.window,geometry,c);
        const bool farReady=magma && farGround.update(dev,ctx,map,world[6],liquids.window,geometry,c,true);
        groundActive=groundReady;
        surfaceStyle(style,slime && !under,groundReady);
        const bool regional=!under && regular && regionalStyle && styles.bind(dev,ctx,liquids.window,c);
        if (!under && !shadeBase && !regional) return false;
        if (under) {
            const float height=world[6][2]+cameraDepth;
            const float row[]={height,1,0,0};
            ctx->UpdateSubresource(level.texture.Get(),0,nullptr,row,sizeof row,0);
            set(29,slime?cfg.slimeWindow:cfg.underwaterWindow,float(cfg.underwaterDebug),
                   slime?cfg.slimeGlancingMirror:cfg.underwaterGlancingMirror,slime?1.f:0.f);
            const bool nativeSurface=hasSurface && material==(slime?LiquidSurface::Slime:LiquidSurface::Water);
            const float observed=!slime && hasSurface?air.weight(c[7],c[11],weather,GetTickCount64()):0;
            set(67,1,height,nativeSurface?2.f:0.f,observed);
            const auto underwaterLight=TideglassUnderwater::lighting(!slime,cameraDepth,style.gradientDepth,
                cfg.underwaterDaylight?c[23][3]:0.f);
            set(65,float(underMirror),height,float(underside.width),float(underside.height));
            set(66,f/(f-n),-n*f/(f-n),underwaterLight.daylight,underwaterLight.distanceAsDepth);
            if (slime) {
                c[23][0]=cfg.slimeVisibility;
                colorRow(30,cfg.slimeInsideColor,1); colorRow(28,cfg.slimeInsideDeepColor,style.abyssDepth);
            }
        }
        c[101][0]=float(material==LiquidSurface::Fel);
        c[101][1]=float(magma && magmaWritesDepth);
        c[45][3]=-1; set(47,float(cfg.refractionDebug),cfg.waterSceneExposure,palette?4.f:0.f,1+cfg.openWaterCrestFoam);
        set(89,cfg.waterWaveMomentSamples*.5f,cfg.waveCrestShape,0,0);
        set(48,0,float(cfg.reflectionSurfaceFlat),float(cfg.reflectionView),0);
        set(55,0,0,float(cfg.reflectionScenery),0); set(56,0,cfg.reflectionWarp,cfg.reflectionBendReach,0);
        c[46][3]=float(cfg.reflectionDebug);
        NorthlightWater::surfaceFog(world[25][0],world[25][1],world[25][2]).controls(cfg,c[88]);
        if (palette) {
            skyRead=-1;
            c[45][0]=2;
            set(80,float(cfg.waterAtmosphere==1),0,std::max(f,1.f),std::log(.35f));
            const float rayStep=2*(std::abs(c[4][2]/(c[0][2]*c[2][0]))+std::abs(c[5][2]/(c[0][3]*c[2][1])));
            set(81,light.angularRadius,rayStep,0,float(cfg.waterHorizonBlend));
            for (int i=0;i<6;++i) colorRow(82+i,skyPalette[i],1);
        }
        ID3D11ShaderResourceView *shipModels=nullptr;
        if (reflect || underMirror) {
            shipModels=ships.bind(dev,world[6],c+102);
            using Reach=water::world::OwnedWorldRegion;
            const auto distance=cfg.reflectionDistance;
            set(100,cached?float(scenery.nodes):0,distance==water::ReflectionDistance::Far?Reach::ExtendedWaterReach:
                distance==water::ReflectionDistance::Short?Reach::ShortWaterFarReach:Reach::WaterFarReach,animated?float(actors.nodes):0,0);
            if (reflect) set(46,float(targets.mirrorWidth),float(targets.mirrorHeight),1,float(cfg.reflectionDebug));
        }
        ComPtr<ID3DDeviceContextState> saved;
        ctx->SwapDeviceContextState(renderer.state.Get(),&saved); ctx->ClearState();
        copyColor(ctx,color,targets.after);
        D3D11_VIEWPORT vp{0,0,float(targets.w),float(targets.h),0,1};
        ctx->RSSetViewports(1,&vp); ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
        const bool moments=palette && regular && shadeBase && waves.prepare(dev,ctx);
        if (moments) {
            c[47][2]+=8.f;
            ctx->RSSetViewports(1,&vp);
        }
        if (magma) {
            if (!lava.prepare(dev,ctx,renderer)) {ctx->ClearState();ctx->SwapDeviceContextState(saved.Get(),nullptr);return false;}
            ctx->RSSetViewports(1,&vp);
        }
        auto *waterDepth=targets.coverage.srv.Get(); const bool ms=targets.samples.Count>1;
        auto *refractionScene=targets.refractionSource(ctx,renderer.targets,hostFog);
        if (ms && hasSurface) {
            ctx->OMSetRenderTargets(1,targets.nearest.rtv.GetAddressOf(),nullptr); ctx->PSSetShader(renderer.msDepth.Get(),nullptr,0);
            ctx->PSSetShaderResources(0,1,&waterDepth); ctx->Draw(3,0);
            waterDepth=targets.nearest.srv.Get();
        }
        if (regular && cfg.caustics>0 && causticMaps[0] && causticMaps[1]) {
            std::memcpy(c+180,causticProjection,sizeof(causticProjection));
            c[186][0]=1;
            ID3D11ShaderResourceView *maps[]={causticMaps[0].Get(),causticMaps[1].Get()};
            ctx->PSSetShaderResources(30,2,maps);
            bindCausticActor(ctx,c);
        }
        uploadBoatPaths(ctx,path,transport,c);
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0); ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        ID3D11SamplerState *samplers[16]; std::fill_n(samplers,16,renderer.point.Get()); samplers[2]=renderer.linear.Get();
        samplers[7]=samplers[8]=renderer.linear.Get();
        ctx->PSSetSamplers(0,16,samplers);
        ID3D11ShaderResourceView *inputs[29]={waterDepth,ms?renderer.targets.resolved.srv.Get():renderer.targets.depth.srv.Get(),
                                             refractionScene,targets.after.srv.Get()};
        inputs[16]=transport.boatCount?path.srv.Get():nullptr;
        if (groundReady) {inputs[7]=ground.bed.srv.Get();inputs[8]=ground.shore.srv.Get();}
        if (farReady) {inputs[25]=farGround.bed.srv.Get();ctx->PSSetSamplers(4,1,renderer.linear.GetAddressOf());}
        if (hasSurface && (cfg.ripples || magma || (!under && !slime && !splashes.packets.empty()))) {
            timing.next(CostFamily::Tideglass,"Ripples, contacts and splashes");
            const double now=GetTickCount64()*.001;
            const auto medium=magma?2u:slime?1u:0u;
            const bool field=contacts.update(dev,ctx,renderer,c,inputs,medium,now,cfg.ripples?cfg.rippleStrength*style.rippleResponse:0.f,
                                             slime?slimeSpeed:2.8f,medium?0.f:cfg.shoreWaves);
            if (!under && !medium && splashes.draw(dev,ctx,renderer,c,now,cfg.rainRings,inputs[7],inputs[4])) inputs[9]=splashes.rings.srv.Get();
            if (field || inputs[9]) {
                ctx->RSSetViewports(1,&vp);
                ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
                samplers[6]=samplers[9]=renderer.linear.Get();ctx->PSSetSamplers(0,16,samplers);
            }
        }
        const bool lavaHalo=magma && LavaPatterns::prepareHalo(dev,targets.w,targets.h,targets.halo);
        const D3D11_VIEWPORT haloView{0,0,float(std::max(1u,targets.w/4)),float(std::max(1u,targets.h/4)),0,1};
        if (lavaHalo) {
            float original[4];std::copy_n(c[9],4,original);
            set(9,1.f/haloView.Width,4,0,0);ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
            ctx->RSSetViewports(1,&haloView);ctx->OMSetRenderTargets(1,targets.halo.rtv.GetAddressOf(),nullptr);
            halo.bind(ctx,inputs);ctx->Draw(3,0);ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ctx->GenerateMips(targets.halo.srv.Get());inputs[24]=targets.halo.srv.Get();
            std::copy_n(original,4,c[9]);ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);ctx->RSSetViewports(1,&vp);
        }
        if (cfg.underwater && !under && regular && shadeBase && !map.empty() && coverage[unsigned(LiquidSurface::Water)].visible) {
            air.remember(dev,ctx,renderer.constants.Get(),c,inputs,targets.after.srv.Get(),f,weather,GetTickCount64());
            ctx->RSSetViewports(1,&vp);
        }
        if (!under && !magma && !palette) {
            const int next=skyRead==0?1:0;
            auto &target=skyHistory[next];
            const auto format=DXGI_FORMAT_R16G16B16A16_FLOAT;
            if (target.rtv || target.create(dev,2,8,format,format,{1,0},true)) {
                D3D11_VIEWPORT skyView{0,0,2,8,0,1};
                ctx->RSSetViewports(1,&skyView); ctx->OMSetRenderTargets(1,target.rtv.GetAddressOf(),nullptr);
                inputs[18]=skyRead>=0?skyHistory[skyRead].srv.Get():nullptr;
                float mirrorGrid[4];std::copy_n(c[46],4,mirrorGrid);
                set(46,inputs[4]?1.f:0.f,1.f/f,0,0);
                ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
                inputs[2]=targets.after.srv.Get(); // Observe the visible sky while refraction keeps its pre-fog scene.
                skyMemory.bind(ctx,inputs); ctx->Draw(3,0);
                inputs[2]=refractionScene;
                std::copy_n(mirrorGrid,4,c[46]);
                skyRead=next; c[45][3]=0; inputs[5]=target.srv.Get();
                auto &extended=skyHistory[1-next];
                if (extended.rtv || extended.create(dev,2,8,format,format,{1,0},true)) {
                    ctx->OMSetRenderTargets(1,extended.rtv.GetAddressOf(),nullptr);
                    inputs[18]=target.srv.Get();skyExtend.bind(ctx,inputs);ctx->Draw(3,0);
                    skyRead=1-next;inputs[5]=extended.srv.Get();
                }
                ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
                ctx->RSSetViewports(1,&vp);
            }
        }
        if (reflect || underMirror) {
            ID3D11ShaderResourceView *sceneViews[]={cached?scenery.view.Get():nullptr,animated?actors.view.Get():nullptr,shipModels};
            ctx->PSSetShaderResources(20,UINT(std::size(sceneViews)),sceneViews);
        }
        if (under) {
            timing.next(CostFamily::Tideglass,"Underwater shading and scenery");
            inputs[4]=level.srv.Get();inputs[17]=c[67][2]>0?waterDepth:nullptr;
            if (c[67][3]>0) inputs[5]=air.observation.srv.Get();
            if (!hasSurface) inputs[2]=inputs[3];
            if (underMirror) {
                underside.drawMirror(ctx,inputs,underwaterMirrorHits);
                ctx->RSSetViewports(1,&vp);
            }
            if (sharedFoam) {
                inputs[0]=inputs[17];
                ctx->OMSetRenderTargets(1,targets.detail.rtv.GetAddressOf(),nullptr);
                underside.foam.bind(ctx,inputs);ctx->Draw(3,0);
                inputs[10]=targets.detail.srv.Get();
            }
            inputs[0]=inputs[1];
            if (ms) {
                ComPtr<ID3D11Resource> src; color->GetResource(&src);
                ctx->CopyResource(renderer.targets.originalSamples.texture.Get(),src.Get());
            }
            auto *out=ms?renderer.targets.processed.rtv.Get():color;
            ctx->OMSetRenderTargets(1,&out,nullptr); ctx->OMSetBlendState(rgb.Get(),nullptr,~0u);
            auto &materialProgram=underMirror?(slime?underside.slimeMirror:underside.waterMirror):
                                  sharedFoam?underside.shared:underwater;
            materialProgram.bind(ctx,inputs);ctx->Draw(3,0);
            underwaterFoamApplied=sharedFoam;
            underwaterAirWeight=c[67][3];
            if (ms) {
                ctx->OMSetRenderTargets(1,&color,nullptr);
                ID3D11ShaderResourceView *views[]={renderer.targets.originalSamples.srv.Get(),renderer.targets.processed.srv.Get()};
                ctx->PSSetShaderResources(1,2,views); ctx->PSSetShader(renderer.msColor.Get(),nullptr,0); ctx->Draw(3,0);
            }
            ctx->ClearState(); ctx->SwapDeviceContextState(saved.Get(),nullptr);
            return true;
        }
        if (regular && shadeBase) {
            timing.next(CostFamily::Tideglass,"Wave detail");
            waves.drawDetail(ctx,targets.detail.rtv.Get(),targets.slopes.rtv.Get(),inputs,detail,moments);
            inputs[10]=targets.detail.srv.Get(); inputs[11]=targets.slopes.srv.Get();
        }
        if (reflect) {
            timing.next(CostFamily::Tideglass,"Water reflections");
            D3D11_VIEWPORT reduced{0,0,float(targets.mirrorWidth),float(targets.mirrorHeight),0,1};
            ctx->RSSetViewports(1,&reduced);
            ID3D11RenderTargetView *outputs[]={targets.reflection.rtv.Get(),targets.hit.rtv.Get()};
            const float clear[4]{};
            for (auto *target:outputs) ctx->ClearRenderTargetView(target,clear);
            ctx->OMSetRenderTargets(2,outputs,nullptr);
            mirror.bind(ctx,inputs);
            if (mirrorPending && ctx->GetData(mirrorQuery.Get(),&mirrorHits,sizeof mirrorHits,D3D11_ASYNC_GETDATA_DONOTFLUSH)==S_OK)
                mirrorPending=false;
            const bool measure=mirrorQuery && !mirrorPending && !mirrorHits;
            if (measure) ctx->Begin(mirrorQuery.Get());
            ctx->Draw(3,0);
            if (measure) { ctx->End(mirrorQuery.Get()); mirrorPending=true; }
            mirroredFrame=true;
            inputs[12]=targets.reflection.srv.Get(); inputs[13]=targets.hit.srv.Get();
            ctx->RSSetViewports(1,&vp);
            if (cfg.reflectionSceneryShoreEdge && mirrorShore.shader &&
                (targets.mirrorWidth!=targets.w || targets.mirrorHeight!=targets.h)) {
                const auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
                if (targets.shoreReflection.rtv || targets.shoreReflection.create(dev,targets.w,targets.h,fmt,fmt,{1,0},true)) {
                    ctx->OMSetRenderTargets(1,targets.shoreReflection.rtv.GetAddressOf(),nullptr);
                    mirrorShore.bind(ctx,inputs);ctx->Draw(3,0);
                    ctx->OMSetRenderTargets(0,nullptr,nullptr);inputs[12]=targets.shoreReflection.srv.Get();
                }
            }
        }
        timing.next(CostFamily::Tideglass,magma?"Magma surface":slime?"Slime surface":"Surface shading and refraction");
        if (regular && shadeBase && refraction.draw(dev,ctx,renderer,targets.w,targets.h,inputs)) {
            c[46][2]+=2;
            ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);ctx->RSSetViewports(1,&vp);
            samplers[14]=samplers[15]=renderer.linear.Get();ctx->PSSetSamplers(0,16,samplers);
        }
        auto *output=ms || hostFog?targets.shaded.rtv.Get():color;
        if (ms || hostFog) ctx->CopyResource(targets.shaded.texture.Get(),targets.after.texture.Get());
        ctx->OMSetRenderTargets(1,&output,nullptr); ctx->OMSetBlendState(rgb.Get(),nullptr,~0u);
        if (magma) {
            for (int i=0;i<5;++i) inputs[19+i]=lava.layers[i].srv.Get();
            lava.bindSamplers(ctx);
            lavaProgram.bind(ctx,inputs);
            // Preserve only fragments accepted by the lava shader. Other liquid
            // batches reuse coverage before the final world image is ready.
            auto &mask=targets.magmaDepth;
            if (heatMask && (mask.rtv || mask.create(dev,targets.w,targets.h,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true))) {
                const float farPlane[]={1,1,1,1};
                if (!*heatMask) ctx->ClearRenderTargetView(mask.rtv.Get(),farPlane);
                ID3D11RenderTargetView *outputs[]={output,mask.rtv.Get()};
                ctx->OMSetRenderTargets(2,outputs,nullptr);
                *heatMask=true;
            }
        } else {
            auto &standard=slime?slimeProgram:moments?waves.moments:surface;
            auto &highlight=slime?slimeFine:moments?waves.fine:fine;
            (cfg.fineHighlights && cfg.specular>0 && highlight.shader?highlight:standard).bind(ctx,inputs);
        }
        auto &visible=coverage[unsigned(material)];
        if (visible.waiting && ctx->GetData(visible.query.Get(),&visible.visible,sizeof visible.visible,D3D11_ASYNC_GETDATA_DONOTFLUSH)==S_OK)
            visible.waiting=false;
        const bool measure=shadeBase && visible.query && !visible.visible && !visible.waiting;
        if (measure) ctx->Begin(visible.query.Get());
        if (shadeBase) { ctx->Draw(3,0);filteredSurface=moments; }
        if (measure) { ctx->End(visible.query.Get()); visible.waiting=true; }
        if (shadeBase && regular && cfg.fineHighlights && cfg.specular>0 && selected && selected->position[0][3]>0 &&
            !cfg.reflectionView && !cfg.refractionDebug && !cfg.seabedDebug && !cfg.reflectionDebug) {
            for (unsigned i=0;i<4;++i) {
                std::copy_n(selected->position[i],4,c[91+i]);std::copy_n(selected->colour[i],4,c[95+i]);
            }
            ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);ctx->OMSetBlendState(add.Get(),nullptr,~0u);
            lamps.bind(ctx,inputs);ctx->Draw(3,0);ctx->OMSetBlendState(rgb.Get(),nullptr,~0u);
        }
        if (regional) {
            const auto s=ConfigFile::SlimeStyle(cfg,zone);
            surfaceStyle(s,true,groundReady);
            // Lamp colours share the same rows as the first regional light.
            styles.bind(dev,ctx,liquids.window,c);
            inputs[4]=inputs[6]=nullptr;
            c[26][3]=0;
            if (cfg.ripples && contacts.update(dev,ctx,renderer,c,inputs,1,GetTickCount64()*.001,
                                               cfg.rippleStrength*s.rippleResponse,slimeSpeed,0)) {
                ctx->RSSetViewports(1,&vp);ctx->PSSetSamplers(0,16,samplers);
            }
            inputs[28]=styles.regions.srv.Get();
            ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
            ctx->OMSetRenderTargets(1,&output,nullptr);ctx->OMSetBlendState(slimeBlend.Get(),nullptr,~0u);
            regionalSlime.bind(ctx,inputs);
            auto &q=regionalCoverage;
            if (q.waiting && ctx->GetData(q.query.Get(),&q.visible,sizeof q.visible,D3D11_ASYNC_GETDATA_DONOTFLUSH)==S_OK)
                q.waiting=false;
            const bool measure=q.query && !q.visible && !q.waiting;
            if (measure && regionalWitness) {
                c[147][0]=1;ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
                ctx->Begin(q.query.Get());ctx->Draw(3,0);ctx->End(q.query.Get());q.waiting=true;
                c[147][0]=0;ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
            }
            if (measure && !regionalWitness) ctx->Begin(q.query.Get());
            ctx->Draw(3,0);
            if (measure && !regionalWitness) {ctx->End(q.query.Get());q.waiting=true;}
            ctx->OMSetBlendState(rgb.Get(),nullptr,~0u);
        }
        if (hostFog) {
            timing.next(CostFamily::Tideglass,"Water fog");
            // The opaque world was integrated before liquid draws. Resolve the same
            // current-frame volume with the water receiver endpoint for this surface.
            float fogRows[256][4];std::memcpy(fogRows,world,sizeof fogRows);
            const auto hw=std::max(1u,targets.w/2),hh=std::max(1u,targets.h/2);
            if (froxelFog) {
                auto &volume=renderer.froxels;
                volume.grid(fogRows,world[117][3]);
                ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,fogRows,0,0);
                ctx->OMSetBlendState(nullptr,nullptr,~0u);
                ctx->PSSetSamplers(0,1,renderer.linear.GetAddressOf());ctx->PSSetSamplers(1,1,renderer.point.GetAddressOf());
                volume.resolve.draw(ctx,targets.medium.rtv.Get(),hw,hh,volume.atlas[volume.result].srv.Get(),waterDepth,nullptr);
            } else {
                renderer.waterMarch.draw(ctx,renderer.constants.Get(),renderer.lamps.Get(),waterDepth,targets.medium,targets.mediumScratch,hw,hh);
            }
            fogRows[157][3]=float(ms);
            ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,fogRows,0,0);
            ctx->PSSetSamplers(1,1,renderer.point.GetAddressOf());
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ctx->PSSetShaderResources(16,1,targets.medium.srv.GetAddressOf());
            ID3D11ShaderResourceView *colourAndDepth[]={targets.shaded.srv.Get(),inputs[1]};
            ctx->PSSetShaderResources(36,2,colourAndDepth);
            ctx->OMSetBlendState(rgb.Get(),nullptr,~0u);
            fogSurface.draw(ctx,ms?targets.after.rtv.Get():color,targets.w,targets.h,nullptr,waterDepth,nullptr);
            foggedSurface=true;
        }
        auto *painted=hostFog?&targets.after:&targets.shaded;
        if (paintWater && cfg.antiAliasing) {
            timing.next(CostFamily::Tideglass,"Water edge smoothing");
            // Fog can leave the shaded surface bound as a texture. Reuse the two
            // single-sample targets, then restore exact sample coverage below.
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ID3D11ShaderResourceView *empty[38]{};
            ctx->PSSetShaderResources(0,UINT(std::size(empty)),empty);
            auto *next=hostFog?&targets.shaded:&targets.after;
            if (!ms) {
                copyColor(ctx,color,targets.after);
                painted=&targets.after;
            }
            c[101][2]=float(ms);
            ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
            ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
            ctx->PSSetSamplers(0,3,samplers);
            ctx->RSSetViewports(1,&vp);
            ID3D11ShaderResourceView *source[]={waterDepth,inputs[1],painted->srv.Get()};
            smooth.bind(ctx,source);
            auto *target=ms?next->rtv.Get():color;
            ctx->OMSetBlendState(rgb.Get(),nullptr,~0u);
            ctx->OMSetRenderTargets(1,&target,nullptr);
            ctx->Draw(3,0);
            painted=next;
        }
        if (ms) {
            ctx->OMSetRenderTargets(1,&color,nullptr);
            ID3D11ShaderResourceView *coverage[]={painted->srv.Get(),targets.coverage.srv.Get(),renderer.targets.depth.srv.Get()};
            ctx->PSSetShaderResources(2,3,coverage); ctx->PSSetShader(samples.Get(),nullptr,0); ctx->Draw(3,0);
        }
        if (!under && regular && hasSurface && shadeBase && groundReady && shoreline.captured &&
            shoreline.frameColor==color && wantsShore()) {
            timing.next(CostFamily::Tideglass,"Shoreline");
            // Fog, regional slime and the MSAA resolve all borrow the surface constant buffer and slots.
            surfaceStyle(style,false,true);
            NorthlightTideglass::groundFieldRows(c,ground.origin);
            c[255][3]=float(shoreline.dryDrawn);
            ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
            ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
            ctx->PSSetSamplers(0,16,samplers);
            ctx->RSSetViewports(1,&vp);
            inputs[2]=targets.before.srv.Get();
            shoreline.draw(ctx,color,shoreline.terrainDepth.srv.Get(),targets.coverage.srv.Get(),
                           renderer.targets.depth.srv.Get(),inputs,ms);
            shoreline.dryDrawn=true;
            shoreline.seconds=time;
        }
        if (lavaHalo && (!ms || targets.captureHaloSamples(dev,ctx,color))) {
            timing.next(CostFamily::Tideglass,"Magma glow");
            set(9,1.f/haloView.Width,1.f/haloView.Height,4,.5f*vp.Height*world[1][1]);
            set(91,c[101][0],0,0,0);ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
            ctx->PSSetSamplers(3,1,lava.haloFilter.GetAddressOf());
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            if (ms) {
                // Keep the opaque MSAA source intact for subsequent water batches.
                ctx->ResolveSubresource(renderer.targets.processed.texture.Get(),0,targets.haloSamples.texture.Get(),0,targets.format);
            }
            auto *target=ms?renderer.targets.processed.rtv.Get():color;ctx->OMSetRenderTargets(1,&target,nullptr);
            glow.bind(ctx,inputs);ctx->Draw(3,0);
            if (ms) {
                ctx->OMSetRenderTargets(1,&color,nullptr);
                ID3D11ShaderResourceView *blend[]={targets.haloSamples.srv.Get(),renderer.targets.processed.srv.Get()};
                ctx->PSSetShaderResources(1,2,blend);ctx->PSSetShader(renderer.msColor.Get(),nullptr,0);ctx->Draw(3,0);
            }
        }
        ctx->ClearState(); ctx->SwapDeviceContextState(saved.Get(),nullptr);
        return true;
    }
};
}
