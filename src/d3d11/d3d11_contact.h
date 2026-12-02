#pragma once
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstring>
#include "ScreenVS.h"
#include "NearestDepth.h"
#include "CompositeSamples.h"
#include "AOOnly.h"
#include "AO.h"
#include "d3d11_ao_variants.h"
#include "AOBlurNoWater.h"
#include "Composite.h"
#include "HorizonComposite.h"
#include "ActorShadow.h"
#include "RegionalAppearance.h"
#include "WorldNormalsNoDistance.h"
#include "WorldFog.h"
#include "WorldFogActor.h"
#include "WorldFogAmbient.h"
#include "ForeverFog.h"
#include "ForeverFogActor.h"
#include "ForeverFogNoNoise.h"
#include "ForeverFogActorNoNoise.h"
#include "WorldMoonCloudSky.h"
#include "FogClouds.h"
#include "FogCloudsActor.h"
#include "FogCloudsAmbient.h"
#ifdef small
#undef small // Windows RPC defines this name used by the wind's fine-scale coordinates.
#endif
#include "../sky/fog_clouds.h"

#include "d3d11_clouds.h"
namespace nl11 {
struct LampConstants { float position[128][4]{},colour[128][4]{}; int cube[128]{},actorCube[128]{}; };

struct Texture {
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11RenderTargetView> rtv;

    bool create(ID3D11Device *d, UINT w, UINT h, DXGI_FORMAT storage, DXGI_FORMAT view,
                DXGI_SAMPLE_DESC samples, bool renderable) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=w; desc.Height=h; desc.MipLevels=desc.ArraySize=1;
        desc.Format=storage; desc.SampleDesc=samples;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE | (renderable ? D3D11_BIND_RENDER_TARGET : 0);
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
        sv.Format=view;
        if (samples.Count>1) sv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2DMS;
        else { sv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D; sv.Texture2D.MipLevels=1; }
        return SUCCEEDED(d->CreateTexture2D(&desc,nullptr,&texture)) &&
               SUCCEEDED(d->CreateShaderResourceView(texture.Get(),&sv,&srv)) &&
               (!renderable || SUCCEEDED(d->CreateRenderTargetView(texture.Get(),nullptr,&rtv)));
    }
};

struct Targets {
    Texture scene, depth, resolved, raw, blurred, normals, fog,originalSamples,processed;
    UINT w=0,h=0;
    DXGI_FORMAT colorFormat{},depthFormat{};
    DXGI_SAMPLE_DESC samples{};

    bool prepare(ID3D11Device *d, const D3D11_TEXTURE2D_DESC &color,
                 DXGI_FORMAT rtvFormat, const D3D11_TEXTURE2D_DESC &z) {
        if (color.Width!=z.Width || color.Height!=z.Height ||
            color.SampleDesc.Count!=z.SampleDesc.Count || color.ArraySize!=1 || z.ArraySize!=1 ||
            color.MipLevels!=1 || z.MipLevels!=1) return false;
        if (w==z.Width && h==z.Height && colorFormat==rtvFormat && depthFormat==z.Format &&
            samples.Count==z.SampleDesc.Count && samples.Quality==z.SampleDesc.Quality) return true;
        DXGI_FORMAT storage,view;
        switch(z.Format) {
        case DXGI_FORMAT_R24G8_TYPELESS: case DXGI_FORMAT_D24_UNORM_S8_UINT:
            storage=DXGI_FORMAT_R24G8_TYPELESS; view=DXGI_FORMAT_R24_UNORM_X8_TYPELESS; break;
        case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_D32_FLOAT:
            storage=DXGI_FORMAT_R32_TYPELESS; view=DXGI_FORMAT_R32_FLOAT; break;
        case DXGI_FORMAT_R16_TYPELESS: case DXGI_FORMAT_D16_UNORM:
            storage=DXGI_FORMAT_R16_TYPELESS; view=DXGI_FORMAT_R16_UNORM; break;
        default: return false;
        }
        Targets next;
        const UINT halfW=std::max(1u,z.Width/2),halfH=std::max(1u,z.Height/2);
        constexpr auto ambient=DXGI_FORMAT_R16G16B16A16_FLOAT;
        if (!next.scene.create(d,z.Width,z.Height,rtvFormat,rtvFormat,{1,0},false) ||
            !next.depth.create(d,z.Width,z.Height,storage,view,z.SampleDesc,false) ||
            (z.SampleDesc.Count>1 && !next.resolved.create(d,z.Width,z.Height,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true)) ||
            (z.SampleDesc.Count>1 && (!next.originalSamples.create(d,z.Width,z.Height,rtvFormat,rtvFormat,z.SampleDesc,false) ||
                                      !next.processed.create(d,z.Width,z.Height,rtvFormat,rtvFormat,{1,0},true))) ||
            !next.raw.create(d,halfW,halfH,ambient,ambient,{1,0},true) ||
            !next.blurred.create(d,halfW,halfH,ambient,ambient,{1,0},true)) return false;
        next.w=z.Width; next.h=z.Height; next.colorFormat=rtvFormat; next.depthFormat=z.Format;
        next.samples=z.SampleDesc;
        *this=std::move(next);
        return true;
    }
};

struct ActorLighting {
    ID3D11ShaderResourceView *depth=nullptr,*tiles=nullptr,*cubes=nullptr;
    Texture *visibility=nullptr;
};

struct Pass {
    ComPtr<ID3D11PixelShader> shader;
    int scene=-1,depth=-1,ambient=-1;
    int grade[3]={-1,-1,-1};
    int shadows[5]={-1,-1,-1,-1,-1};
    int probes[6]={-1,-1,-1,-1,-1,-1};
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
            if (!strcmp(bind.Name,"FogResult") || !strcmp(bind.Name,"LampShadow") ||
                !strcmp(bind.Name,"ActorLampShadow") || !strcmp(bind.Name,"FineActorVisibility") ||
                !strcmp(bind.Name,"PrelitReceiver") || !strcmp(bind.Name,"PrelitReceiverSamples")) continue;
            if (bind.BindPoint>=16) return false;
            if (!strcmp(bind.Name,"Scene") || !strcmp(bind.Name,"AmbientLinear") || !strcmp(bind.Name,"HdrScene")) scene=bind.BindPoint;
            else if (!strcmp(bind.Name,"Depth") || !strcmp(bind.Name,"FinalDepth") || !strcmp(bind.Name,"HdrAux")) depth=bind.BindPoint;
            else if (!strcmp(bind.Name,"LensScene") || !strcmp(bind.Name,"Diffuse")) scene=bind.BindPoint;
            else if (!strcmp(bind.Name,"SnowMaterial") || !strcmp(bind.Name,"FrostMaterial")) ambient=bind.BindPoint;
            else if (!strcmp(bind.Name,"Ambient") || !strcmp(bind.Name,"HdrExtra")) ambient=bind.BindPoint;
            else if (!strcmp(bind.Name,"AppearanceDay")) grade[0]=bind.BindPoint;
            else if (!strcmp(bind.Name,"AppearanceDusk")) grade[1]=bind.BindPoint;
            else if (!strcmp(bind.Name,"AppearanceNight")) grade[2]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ShadowNear")) shadows[0]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ShadowFar")) shadows[1]=bind.BindPoint;
            else if (!strcmp(bind.Name,"NormalBuffer")) shadows[2]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ActorMap") || !strcmp(bind.Name,"FogActorMap")) shadows[3]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ActorTileMap")) shadows[4]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ProbeR")) probes[0]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ProbeG")) probes[1]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ProbeB")) probes[2]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ProbeVisibility")) probes[3]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ProbeMetadata")) probes[4]=bind.BindPoint;
            else if (!strcmp(bind.Name,"ProbePrevious")) probes[5]=bind.BindPoint;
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
        if (atlas) for (unsigned i=0;i<6;++i) if (probes[i]>=0) views[probes[i]]=atlas[i].Get();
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

struct Contact {
    ComPtr<ID3DDeviceContextState> state;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> msDepth,msColor;
    ComPtr<ID3D11SamplerState> point,linear,wrap;
    ComPtr<ID3D11Buffer> constants,lamps;
    Pass ao,bounce,blur,composite,horizon,appearance,normals,fog,fogAmbient,actorShadow;
    ComPtr<ID3D11BlendState> writeAlpha,cloudBlend,bankBlend;
    Pass cloudSky,banks,banksAmbient,fogActor,banksActor;
    Pass authoredFog,authoredFogActor,authoredFogQuiet,authoredFogActorQuiet;
    ComPtr<ID3D11Query> prelitQuery;
    ComPtr<ID3D11BlendState> prelitProbeBlend;
    UINT64 prelitSamples=0;
    bool prelitPending=false;
    bool fogRendered=false;
    unsigned method=0;
    Targets targets;

    bool selectAO(ID3D11Device *device,Pass &pass,unsigned quality) {
        switch (method) {
#include "d3d11_ao_dispatch.inl"
        default: return pass.create(device,bytes_AOOnly);
        }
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
               horizon.create(d,bytes_HorizonComposite) && actorShadow.create(d,bytes_ActorShadow) && appearance.create(d,bytes_RegionalAppearance) &&
               normals.create(d,bytes_WorldNormalsNoDistance) && fog.create(d,bytes_WorldFog) && fogAmbient.create(d,bytes_WorldFogAmbient);
    }

    bool render(ID3D11Device1 *dev, ID3D11DeviceContext1 *ctx, ID3D11RenderTargetView *rtv,
                ID3D11DepthStencilView *dsv, const float (&rows)[256][4],const float (*world)[4]=nullptr,
                const ComPtr<ID3D11ShaderResourceView> *luts=nullptr,const float *weights=nullptr,
                ID3D11ShaderResourceView *nearMap=nullptr,ID3D11ShaderResourceView *farMap=nullptr,
                const ComPtr<ID3D11ShaderResourceView> *probes=nullptr,ID3D11ShaderResourceView *field=nullptr,
                const LampConstants *lampValues=nullptr,ID3D11ShaderResourceView *pointCubes=nullptr,
                ID3D11SamplerState *pointCompare=nullptr,const CloudLayer *clouds=nullptr,ID3D11ShaderResourceView *fogNoise=nullptr,
                const ActorLighting *actors=nullptr,ID3D11ShaderResourceView *prelit=nullptr) {
        fogRendered=false;
        if (prelitPending && ctx->GetData(prelitQuery.Get(),&prelitSamples,sizeof prelitSamples,D3D11_ASYNC_GETDATA_DONOTFLUSH)==S_OK)
            prelitPending=false;
        ComPtr<ID3D11Resource> color,depth;
        rtv->GetResource(&color); dsv->GetResource(&depth);
        ComPtr<ID3D11Texture2D> ct,dt;
        if (FAILED(color.As(&ct)) || FAILED(depth.As(&dt))) return false;
        D3D11_TEXTURE2D_DESC cd{},zd{};
        ct->GetDesc(&cd); dt->GetDesc(&zd);
        D3D11_RENDER_TARGET_VIEW_DESC view{}; rtv->GetDesc(&view);
        if (!targets.prepare(dev,cd,view.Format,zd)) return false;
        ComPtr<ID3DDeviceContextState> saved;
        ctx->SwapDeviceContextState(state.Get(),&saved);
        ctx->ClearState();
        ctx->CopyResource(targets.depth.texture.Get(),dt.Get());
        const bool msaa=cd.SampleDesc.Count>1;
        auto *output=msaa?targets.processed.rtv.Get():rtv;
        const auto snapshot=[&](bool initial=false) {
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ID3D11ShaderResourceView *empty[8]{};
            ctx->PSSetShaderResources(0,8,empty);
            if (msaa && initial) {
                ctx->CopyResource(targets.originalSamples.texture.Get(),ct.Get());
                ctx->ResolveSubresource(targets.scene.texture.Get(),0,ct.Get(),0,view.Format);
            } else if (msaa) ctx->CopyResource(targets.scene.texture.Get(),targets.processed.texture.Get());
            else ctx->CopyResource(targets.scene.texture.Get(),ct.Get());
        };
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
        if (rows[1][2]>0 || rows[1][3]>0) {
            const bool indirect=rows[1][3]>0;
            (indirect?bounce:ao).draw(ctx,targets.raw.rtv.Get(),hw,hh,targets.scene.srv.Get(),z,nullptr);
            if (indirect && method) {
                ctx->OMSetBlendState(writeAlpha.Get(),nullptr,~0u);
                ao.draw(ctx,targets.raw.rtv.Get(),hw,hh,nullptr,z,nullptr);
                ctx->OMSetBlendState(nullptr,nullptr,~0u);
            }
            blur.draw(ctx,targets.blurred.rtv.Get(),hw,hh,targets.raw.srv.Get(),z,targets.raw.srv.Get());
        } else {
            const float neutral[]={0,0,0,1};
            ctx->ClearRenderTargetView(targets.blurred.rtv.Get(),neutral);
        }
        composite.draw(ctx,output,w,h,targets.scene.srv.Get(),z,targets.blurred.srv.Get());
        const bool night=world && (world[19][0]>0 || world[19][1]>0 || world[19][2]>0);
        if (world && (world[34][3]>0 || nearMap || probes || field || lampValues || clouds || night)) {
            snapshot();
            ctx->UpdateSubresource(constants.Get(),0,nullptr,world,0,0);
            const bool needNormals=nearMap || probes || lampValues || clouds || night;
            if (needNormals && !targets.normals.texture) {
                Texture texture;
                if (texture.create(dev,hw,hh,DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R16G16B16A16_FLOAT,{1,0},true))
                    targets.normals=std::move(texture);
            }
            if (needNormals && targets.normals.rtv)
                normals.draw(ctx,targets.normals.rtv.Get(),hw,hh,targets.scene.srv.Get(),z,nullptr);
            ID3D11ShaderResourceView *maps[]={nearMap,farMap,targets.normals.srv.Get(),actors?actors->depth:nullptr,actors?actors->tiles:nullptr};
            ID3D11SamplerState *worldSamplers[D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT];
            std::fill_n(worldSamplers,D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT,point.Get());
            worldSamplers[15]=linear.Get();
            ctx->PSSetSamplers(0,D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT,worldSamplers);
            if (actors && actors->visibility) {
                actorShadow.draw(ctx,actors->visibility->rtv.Get(),hw,hh,nullptr,z,nullptr,nullptr,maps);
                ctx->OMSetRenderTargets(0,nullptr,nullptr);
                ctx->PSSetShaderResources(19,1,actors->visibility->srv.GetAddressOf());
            }
            if (field) {
                if (!targets.fog.texture) {
                    Texture texture;
                    if (texture.create(dev,hw,hh,DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R16G16B16A16_FLOAT,{1,0},true))
                        targets.fog=std::move(texture);
                }
                if (targets.fog.rtv) {
                    if (clouds) ctx->PSSetSamplers(10,1,wrap.GetAddressOf());
                    const bool authored=world[21][0]>=2, actorFog=farMap && actors && actors->depth;
                    if (authored) {
                        const bool actorShadow=actorFog && (world[125][0]>0 || world[125][1]>0 || world[125][2]>0);
                        if (fogNoise) ctx->PSSetSamplers(14,1,wrap.GetAddressOf());
                        const auto &pass=fogNoise?(actorShadow?authoredFogActor:authoredFog):(actorShadow?authoredFogActorQuiet:authoredFogQuiet);
                        pass.draw(ctx,targets.fog.rtv.Get(),hw,hh,nullptr,z,nullptr,nullptr,maps,nullptr,field,nullptr,fogNoise);
                        if (fogNoise) ctx->PSSetSamplers(14,1,point.GetAddressOf());
                    } else {
                        (farMap?(actorFog?fogActor:fog):fogAmbient).draw(ctx,targets.fog.rtv.Get(),hw,hh,nullptr,z,nullptr,nullptr,maps,nullptr,field,
                                                    clouds?clouds->atlas.Get():nullptr);
                    }
                    if (!authored && fogNoise) {
                        float bankRows[256][4];
                        std::memcpy(bankRows,world,sizeof bankRows);
                        NorthlightFogClouds::colour(world[26],world[25][3]>0,world[31][3],bankRows[26]);
                        bankRows[25][3]=1;
                        ctx->UpdateSubresource(constants.Get(),0,nullptr,bankRows,0,0);
                        ctx->PSSetSamplers(14,1,wrap.GetAddressOf());
                        ctx->OMSetBlendState(bankBlend.Get(),nullptr,~0u);
                        (farMap && world[21][1]>0?(actors && actors->depth?banksActor:banks):banksAmbient).draw(ctx,targets.fog.rtv.Get(),hw,hh,nullptr,z,nullptr,nullptr,
                            maps,nullptr,field,clouds?clouds->atlas.Get():nullptr,fogNoise);
                        ctx->OMSetBlendState(nullptr,nullptr,~0u); ctx->PSSetSamplers(14,1,point.GetAddressOf());
                        ctx->UpdateSubresource(constants.Get(),0,nullptr,world,0,0);
                    }
                    if (clouds) ctx->PSSetSamplers(10,1,point.GetAddressOf());
                    ctx->OMSetRenderTargets(0,nullptr,nullptr);
                    ctx->PSSetShaderResources(16,1,targets.fog.srv.GetAddressOf());
                }
            }
            if (lampValues) {
                ctx->PSSetShaderResources(17,1,&pointCubes);
                if (actors) ctx->PSSetShaderResources(18,1,&actors->cubes);
                ctx->PSSetSamplers(11,1,&pointCompare);
                ctx->UpdateSubresource(lamps.Get(),0,nullptr,lampValues,0,0);
                ctx->PSSetConstantBuffers(1,1,lamps.GetAddressOf());
            }
            if (clouds) ctx->PSSetSamplers(12,1,wrap.GetAddressOf());
            if ((!needNormals || targets.normals.srv) && (!field || targets.fog.srv)) {
                if (prelit) ctx->PSSetShaderResources(msaa?21:20,1,&prelit);
                horizon.draw(ctx,output,w,h,targets.scene.srv.Get(),z,nullptr,nullptr,maps,probes,nullptr,clouds?clouds->atlas.Get():nullptr);
                if (prelit && !prelitPending && !prelitSamples) {
                    if (!prelitQuery) {
                        const D3D11_QUERY_DESC query{D3D11_QUERY_OCCLUSION,0};
                        const D3D11_BLEND_DESC blend{};
                        if (SUCCEEDED(dev->CreateBlendState(&blend,&prelitProbeBlend))) dev->CreateQuery(&query,&prelitQuery);
                    }
                    if (prelitQuery) {
                        float witness[256][4];std::memcpy(witness,world,sizeof witness);witness[255][1]=1;
                        ctx->UpdateSubresource(constants.Get(),0,nullptr,witness,0,0);
                        ctx->OMSetBlendState(prelitProbeBlend.Get(),nullptr,~0u);
                        ctx->Begin(prelitQuery.Get());ctx->Draw(3,0);ctx->End(prelitQuery.Get());prelitPending=true;
                        ctx->OMSetBlendState(nullptr,nullptr,~0u);
                        ctx->UpdateSubresource(constants.Get(),0,nullptr,world,0,0);
                    }
                }
                fogRendered=field!=nullptr;
            }
            if (clouds && clouds->artwork) {
                ctx->PSSetSamplers(0,1,wrap.GetAddressOf());
                ctx->OMSetBlendState(cloudBlend.Get(),nullptr,~0u);
                cloudSky.draw(ctx,output,w,h,nullptr,z,nullptr,nullptr,nullptr,nullptr,nullptr,clouds->atlas.Get());
                ctx->OMSetBlendState(nullptr,nullptr,~0u);
            }
        }
        if (luts && weights) {
            snapshot();
            float gradeRows[256][4]{};
            std::memcpy(gradeRows[1],weights,4*sizeof(float));
            ctx->UpdateSubresource(constants.Get(),0,nullptr,gradeRows,0,0);
            ID3D11SamplerState *gradeSamplers[]={linear.Get(),linear.Get(),linear.Get(),linear.Get()};
            ctx->PSSetSamplers(0,4,gradeSamplers);
            appearance.draw(ctx,output,w,h,targets.scene.srv.Get(),nullptr,nullptr,luts);
        }
        if (msaa) {
            D3D11_VIEWPORT viewport{0,0,float(w),float(h),0,1};
            ctx->RSSetViewports(1,&viewport); ctx->OMSetRenderTargets(1,&rtv,nullptr);
            ID3D11ShaderResourceView *src[]={targets.originalSamples.srv.Get(),targets.processed.srv.Get()};
            ctx->PSSetShaderResources(1,2,src); ctx->PSSetShader(msColor.Get(),nullptr,0); ctx->Draw(3,0);
        }
        ctx->ClearState();
        ctx->SwapDeviceContextState(saved.Get(),nullptr);
        return true;
    }
};
}
