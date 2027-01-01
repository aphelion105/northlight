#pragma once
#include "ActorProject.h"
#include "ActorFineProject.h"
#include "ActorPointProject.h"
#include "ActorAlphaProject.h"
#include "ActorAlphaFine.h"
#include "ActorAlphaPoint.h"
#include "ActorAlphaDepth.h"
#include "detail_shadow_policy.h"
#include "GrassShadow.h"
#include "GrassShadowCutout.h"
#include "ActorMin4.h"
#include "MergeCasters.h"
#include "actor_shadow_map.h"
#include "actor_shadow_bias.h"
#include "point_shadow_schedule.h"
#include "d3d11_shadow_statistics.h"
#include "resource_retry.h"
#include "static_shadow_scene.h"
#include "shadow_pivot.h"
#include "actor_draw_policy.h"
#include "effect_registers.h"
#include "atmosphere_parameters.h"

namespace nl11 {
// Tag the actual pixel shader, never a texture or a model. Unknown shaders
// and stock variants with an additional cutout keep all native varyings.
constexpr GUID actorVertexAlpha={0x49810b38,0xc0ad,0x4695,{0x9c,0x69,0xb4,0xa0,0x39,0x9b,0x98,0x0b}};
inline bool vertexAlphaShader(uint64_t hash) {
    switch (hash) {
#include "d3d11_actor_coverage.inl"
        default:return false;
    }
}

struct DrawCall {
    UINT count,instances,first,firstInstance;
    INT base;
    bool indexed;
    void *observer=nullptr;
    void (*observe)(void *,ID3D11DeviceContext *,const DrawCall &)=nullptr;
    void *normalOwner=nullptr;
    bool (*normalDraw)(void *,ID3D11DeviceContext *,const DrawCall &)=nullptr;
    bool materialNormal=false;
    void submitNative(ID3D11DeviceContext *ctx) const {
        if (indexed) ctx->DrawIndexedInstanced(count,instances,first,base,firstInstance);
        else ctx->DrawInstanced(count,instances,first,firstInstance);
    }
    void submit(ID3D11DeviceContext *ctx) const {
        if (observe) observe(observer,ctx,*this);
        if (normalDraw && normalDraw(normalOwner,ctx,*this)) return;
        submitNative(ctx);
    }
};

inline D3D11_RENDER_TARGET_BLEND_DESC actorBlend(ID3D11DeviceContext *ctx) {
    ComPtr<ID3D11BlendState> state;
    ctx->OMGetBlendState(&state,nullptr,nullptr);
    D3D11_BLEND_DESC desc{};
    if (state) state->GetDesc(&desc);
    else desc.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    return desc.RenderTarget[0];
}

inline bool worldSurfaceDraw(ID3D11DeviceContext *ctx,ID3D11RenderTargetView *color,ID3D11DepthStencilView *worldDepth,
                            const float (*rows)[4],D3D11_VIEWPORT &viewport,ComPtr<ID3D11DepthStencilState> &z,UINT &ref,
                            bool additive,bool tessellation=false,bool *grassBlended=nullptr,D3D11_PRIMITIVE_TOPOLOGY *primitive=nullptr) {
        D3D11_PRIMITIVE_TOPOLOGY topology;
        ctx->IAGetPrimitiveTopology(&topology);
        if (primitive) *primitive=topology;
        if (topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST && topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP &&
            !(tessellation && topology==D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST)) return false;
        ID3D11RenderTargetView *bound[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
        ComPtr<ID3D11DepthStencilView> currentDepth;
        ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,bound,&currentDepth);
        bool singleTarget=bound[0]==color && currentDepth.Get()==worldDepth;
        for (size_t i=0;i<D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;++i) {
            if (i && bound[i]) singleTarget=false;
            if (bound[i]) bound[i]->Release();
        }
        if (!singleTarget) return false;
        const auto rt=actorBlend(ctx);
        const bool grassFade=grassBlended && rt.BlendEnable && (rt.RenderTargetWriteMask&7) &&
            NorthlightDetailShadow::straightAlpha(true,rt.SrcBlend==D3D11_BLEND_SRC_ALPHA,
                rt.DestBlend==D3D11_BLEND_INV_SRC_ALPHA,rt.BlendOp==D3D11_BLEND_OP_ADD);
        if (grassBlended) *grassBlended=grassFade;
        if (additive) {
            if (!rt.BlendEnable || !(rt.RenderTargetWriteMask&7) || rt.BlendOp!=D3D11_BLEND_OP_ADD ||
                rt.DestBlend!=D3D11_BLEND_ONE || (rt.SrcBlend!=D3D11_BLEND_ONE && rt.SrcBlend!=D3D11_BLEND_SRC_ALPHA)) return false;
        } else if (rt.BlendEnable && !grassFade) return false;
        ComPtr<ID3D11GeometryShader> gs;
        ctx->GSGetShader(&gs,nullptr,nullptr);
        if (gs) return false;
        ctx->OMGetDepthStencilState(&z,&ref);
        bool depthWrite=true; // Null state is the D3D11 default, with depth writes enabled.
        if (z) {
            D3D11_DEPTH_STENCIL_DESC desc; z->GetDesc(&desc);
            if (!desc.DepthEnable) return false;
            depthWrite=desc.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ZERO;
        }
        if (additive && depthWrite) return false;
        if (!additive && !grassFade && NorthlightActorDraw::surface(depthWrite,rt.BlendEnable,rt.RenderTargetWriteMask)!=NorthlightActorDraw::Surface::Opaque) return false;
        UINT count=1;
        ctx->RSGetViewports(&count,&viewport);
        if (count!=1 || viewport.TopLeftX || viewport.TopLeftY || viewport.Width!=rows[33][0] || viewport.Height!=rows[33][1]) return false;
        return true;
}
inline bool opaqueActorDraw(ID3D11DeviceContext *ctx,ID3D11RenderTargetView *color,ID3D11DepthStencilView *worldDepth,
                            const float (*rows)[4],D3D11_VIEWPORT &viewport,ComPtr<ID3D11DepthStencilState> &z,UINT &ref,
                            bool tessellation=false,bool *grassBlended=nullptr,D3D11_PRIMITIVE_TOPOLOGY *primitive=nullptr) {
    return worldSurfaceDraw(ctx,color,worldDepth,rows,viewport,z,ref,false,tessellation,grassBlended,primitive);
}

// One original draw owns the proof, including a failed proof. Stream output
// restores the same bindings before the shadow passes consume it. Receiver
// normals run after material substitution and must query their own state.
struct ActorDrawState {
    ID3D11DeviceContext1 *ctx;
    ID3D11RenderTargetView *color;
    ID3D11DepthStencilView *worldDepth;
    float (*rows)[4];
    bool grass=false;
    D3D11_VIEWPORT viewport{};
    ComPtr<ID3D11DepthStencilState> z;
    UINT ref=0;
    D3D11_PRIMITIVE_TOPOLOGY topology{};
    bool blended=false,checked=false,accepted=false;
    bool eligible() {
        if (!checked) {
            accepted=opaqueActorDraw(ctx,color,worldDepth,rows,viewport,z,ref,false,grass?&blended:nullptr,&topology);
            checked=true;
        }
        return accepted;
    }
};

struct ActorCasters {
    float radius=40;
    unsigned attachedShadowInner=0;
    ComPtr<ID3D11GeometryShader> project,fineProject,pointProject,alphaProject,alphaFine,alphaPoint;
    ComPtr<ID3D11PixelShader> alphaDepth;
    ComPtr<ID3D11PixelShader> merge,min4,grassBlend,grassCutout;
    ComPtr<ID3D11Buffer> camera;
    struct Map { ComPtr<ID3D11ShaderResourceView> view; ComPtr<ID3D11DepthStencilView> depth; };
    Map nearMap,fineMap;
    ComPtr<ID3D11RasterizerState> raster,nearRaster,fineRaster;
    Texture combined,mid,tiles,visibility;
    UINT visibilityWidth=0,visibilityHeight=0;
    bool fineActive=false;
    NorthlightShadowPivot::OrbitEstimate<NorthlightGI::Vec3> orbit;
    NorthlightGI::Vec3 anchor;
    std::string anchorMap;
    float pivotDistance=12;
    float nearProjection[4][4]{};
    float fineRows[5][4]{};
    struct FogCaster {
        Map map;
        ComPtr<ID3D11Buffer> camera;
        NorthlightGI::Vec3 anchor;
        float matrix[4][4]{};
        bool active=false,attempted=false;
    } fogCasters[2];
    static constexpr unsigned CubeSize=256,GroupSize=8,AlphaGroupSize=32;
    struct CubeLight {
        static constexpr unsigned MaxCorners=16;
        float lamp[4]{},lower[4]{},upper[4]{},corners[MaxCorners][4]{};
        void set(const NorthlightLocalLights::Light &light,const StaticShadow::Snapshot *scene,unsigned gap=0) {
            upper[3]=NorthlightPointShadow::attachedInner(light,gap);
            lower[3]=0;
            std::copy_n(light.position,3,lamp);
            lamp[3]=light.attenuationEnd;
            if (!scene) return;
            // The native actor replay can draw a placed lantern again after the
            // static pass has excluded its own glass. Use the same source tag.
            const auto owners=scene->lampOwners.find(light.sourceId);
            unsigned count=0;
            for (auto it=owners.first;it!=owners.second;++it) {
                const auto [index,material]=it->second;
                const auto &placement=scene->placements[index];
                const auto &model=*scene->models.at(placement.modelKey);
                for (const auto &batch:model.batches) if (batch.material==material) {
                    if (batch.firstIndex+size_t(batch.indexCount)>model.indexCount()) return;
                    for (size_t j=0;j<batch.indexCount;++j) {
                        const auto id=model.indexAt(batch.firstIndex+j);
                        if (id>=model.vertexCount()) return;
                        const auto v=model.vertexAt(id);
                        const auto p=StaticShadow::transformPoint(placement,{v.x,v.y,v.z});
                        const float xyz[]={p.x,p.y,p.z};
                        unsigned k=0;
                        while (k<count && !std::equal(xyz,xyz+3,corners[k])) ++k;
                        if (k<count) continue;
                        // Keep the shadow on ambiguous or complex geometry.
                        if (count==MaxCorners) return;
                        for (unsigned axis=0;axis<3;++axis) {
                            corners[count][axis]=xyz[axis];
                            lower[axis]=count?std::min(lower[axis],xyz[axis]):xyz[axis];
                            upper[axis]=count?std::max(upper[axis],xyz[axis]):xyz[axis];
                        }
                        ++count;
                    }
                }
            }
            lower[3]=float(count);
        }
    };
    static_assert(sizeof(CubeLight)==19*16);
    struct CubeGroup {
        ComPtr<ID3D11Buffer> constants;
        ComPtr<ID3D11DepthStencilView> depth;
    };
    std::vector<CubeGroup> groups,alphaGroups;
    ComPtr<ID3D11ShaderResourceView> cubes;
    std::array<NorthlightLocalLights::Light,NorthlightPointShadow::MaxLights> capturedLights;
    unsigned cubeCount=0,pointRefreshMs=0,pointBudgetMs=0;
    NorthlightPointShadow::HeldCubeBatch batchCubes;
    ShadowStatistics pointStats;
    std::string cubeMap;
    uint64_t cubeRevision=0;
    // The full array is bound for compact draws. Individual DSVs clear
    // just the refreshed slices so a neighbour's cached depth survives.
    ComPtr<ID3D11DepthStencilView> arrayDepth;
    std::array<ComPtr<ID3D11DepthStencilView>,NorthlightPointShadow::MaxLights> cubeDepth;
    bool sliceViews(ID3D11DeviceContext *ctx) {
        ComPtr<ID3D11Resource> resource;
        ComPtr<ID3D11Device> device;
        D3D11_DEPTH_STENCIL_VIEW_DESC desc{};
        desc.Format=DXGI_FORMAT_D16_UNORM;
        desc.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
        const auto create=[&](unsigned first,unsigned count,ComPtr<ID3D11DepthStencilView> &view) {
            if (view) return true;
            if (!resource) { cubes->GetResource(&resource);ctx->GetDevice(&device); }
            desc.Texture2DArray.FirstArraySlice=first*6;
            desc.Texture2DArray.ArraySize=count*6;
            return SUCCEEDED(device->CreateDepthStencilView(resource.Get(),&desc,&view));
        };
        if (!create(0,unsigned(groups.size())*GroupSize,arrayDepth)) return false;
        for (unsigned i=0;i<batchCubes.count;++i) {
            const unsigned slot=batchCubes.physical[batchCubes.draw[i]];
            if (!create(slot,1,cubeDepth[slot])) return false;
        }
        return true;
    }
    static bool initMap(ID3D11Device *d,Map &map) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=desc.Height=1024; desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R32_TYPELESS; desc.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
        D3D11_DEPTH_STENCIL_VIEW_DESC dv{}; dv.Format=DXGI_FORMAT_D32_FLOAT; dv.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{}; sv.Format=DXGI_FORMAT_R32_FLOAT;
        sv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D; sv.Texture2D.MipLevels=1;
        ComPtr<ID3D11Texture2D> texture;
        return SUCCEEDED(d->CreateTexture2D(&desc,nullptr,&texture)) && SUCCEEDED(d->CreateDepthStencilView(texture.Get(),&dv,&map.depth)) &&
            SUCCEEDED(d->CreateShaderResourceView(texture.Get(),&sv,&map.view));
    }
    bool init(ID3D11Device *d,bool detail=true,bool points=true,bool directional=true) {
        D3D11_BUFFER_DESC cb{}; cb.ByteWidth=14*16; cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_RASTERIZER_DESC rs{}; rs.CullMode=D3D11_CULL_NONE; rs.FillMode=D3D11_FILL_SOLID; rs.DepthClipEnable=TRUE;
        if (FAILED(d->CreateRasterizerState(&rs,&raster))) return false;
        rs.SlopeScaledDepthBias=NorthlightActorShadowMap::slopeBias(false);
        if (directional && FAILED(d->CreateRasterizerState(&rs,&nearRaster))) return false;
        rs.SlopeScaledDepthBias=NorthlightActorShadowMap::slopeBias(true);
        if (directional && detail && SUCCEEDED(d->CreateRasterizerState(&rs,&fineRaster)) && initMap(d,fineMap) && mid.create(d,256,256,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true) &&
            tiles.create(d,64,64,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true) &&
            SUCCEEDED(d->CreatePixelShader(bytes_ActorMin4,sizeof bytes_ActorMin4,nullptr,&min4)))
            d->CreateGeometryShader(bytes_ActorFineProject,sizeof bytes_ActorFineProject,nullptr,&fineProject);
        if (points) d->CreateGeometryShader(bytes_ActorPointProject,sizeof bytes_ActorPointProject,nullptr,&pointProject);
        if (SUCCEEDED(d->CreateGeometryShader(bytes_ActorAlphaProject,sizeof bytes_ActorAlphaProject,nullptr,&alphaProject)) &&
            SUCCEEDED(d->CreateGeometryShader(bytes_ActorAlphaFine,sizeof bytes_ActorAlphaFine,nullptr,&alphaFine)) &&
            SUCCEEDED(d->CreatePixelShader(bytes_ActorAlphaDepth,sizeof bytes_ActorAlphaDepth,nullptr,&alphaDepth)) && points)
            d->CreateGeometryShader(bytes_ActorAlphaPoint,sizeof bytes_ActorAlphaPoint,nullptr,&alphaPoint);
        d->CreatePixelShader(bytes_GrassShadow,sizeof bytes_GrassShadow,nullptr,&grassBlend);
        d->CreatePixelShader(bytes_GrassShadowCutout,sizeof bytes_GrassShadowCutout,nullptr,&grassCutout);
        if (FAILED(d->CreateBuffer(&cb,nullptr,&camera))) return false;
        if (!directional) return pointProject!=nullptr;
        return initMap(d,nearMap) &&
            SUCCEEDED(d->CreateGeometryShader(bytes_ActorProject,sizeof bytes_ActorProject,nullptr,&project)) &&
            SUCCEEDED(d->CreatePixelShader(bytes_MergeCasters,sizeof bytes_MergeCasters,nullptr,&merge)) &&
            combined.create(d,1024,1024,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true);
    }
    NorthlightResourceGrowth cubeGrowth;
    bool ensureGroups(ID3D11DeviceContext *ctx,unsigned count) {
        const unsigned needed=(count+GroupSize-1)/GroupSize;
        if (needed<=groups.size()) return true;
        return cubeGrowth.grow(needed,GetTickCount64,[&]{ return createGroups(ctx,count,needed); });
    }
    bool createGroups(ID3D11DeviceContext *ctx,unsigned count,unsigned needed) {
        ComPtr<ID3D11Device> dev; ctx->GetDevice(&dev);
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=desc.Height=CubeSize; desc.MipLevels=desc.SampleDesc.Count=1;
        desc.ArraySize=6*GroupSize*needed; desc.Format=DXGI_FORMAT_R16_TYPELESS;
        desc.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE; desc.MiscFlags=D3D11_RESOURCE_MISC_TEXTURECUBE;
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{}; srv.Format=DXGI_FORMAT_R16_UNORM;
        srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURECUBEARRAY; srv.TextureCubeArray.MipLevels=1; srv.TextureCubeArray.NumCubes=needed*GroupSize;
        ComPtr<ID3D11Texture2D> texture; ComPtr<ID3D11ShaderResourceView> view;
        if (FAILED(dev->CreateTexture2D(&desc,nullptr,&texture)) || FAILED(dev->CreateShaderResourceView(texture.Get(),&srv,&view))) return false;
        D3D11_DEPTH_STENCIL_VIEW_DESC dv{}; dv.Format=DXGI_FORMAT_D16_UNORM;
        dv.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
        const auto makeGroups=[&](unsigned width,std::vector<CubeGroup> &result) {
            D3D11_BUFFER_DESC cb{}; cb.ByteWidth=width*sizeof(CubeLight); cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
            for (unsigned base=0;base<count;base+=width) {
                dv.Texture2DArray.FirstArraySlice=base*6;
                dv.Texture2DArray.ArraySize=std::min(width*6,desc.ArraySize-base*6);
                auto &group=result.emplace_back();
                if (FAILED(dev->CreateDepthStencilView(texture.Get(),&dv,&group.depth)) ||
                    FAILED(dev->CreateBuffer(&cb,nullptr,&group.constants))) return false;
            }
            return true;
        };
        std::vector<CubeGroup> next,wide;
        if (!makeGroups(GroupSize,next)) return false;
        // Both views address the same texture. Failure to allocate a wide
        // view only disables batching. No cubes or fallback programs change.
        if (alphaPoint) {
            try {
                if (!makeGroups(AlphaGroupSize,wide)) wide.clear();
            } catch (const std::bad_alloc &) { wide.clear(); }
        }
        groups=std::move(next); alphaGroups=std::move(wide); cubes=std::move(view);
        return true;
    }
    void begin(ID3D11DeviceContext *ctx,float (*rows)[4],const char *map,const float *direction,
               const NorthlightLocalLights::Light *lights,const NorthlightPointShadow::Picks &picks,const float *cascadeCenter,
               const CelestialFogLighting *fog,float (*fineOutput)[4],const StaticShadow::Snapshot *scene=nullptr,
               uint32_t now=GetTickCount()) {
        using NorthlightGI::Vec3;
        const Vec3 eye{rows[6][0],rows[6][1],rows[6][2]},sun{direction[0],direction[1],direction[2]};
        float transform[14][4]{};
        std::memcpy(transform,rows[3],64);
        const Vec3 center=cascadeCenter?Vec3(cascadeCenter[0],cascadeCenter[1],cascadeCenter[2]):eye;
        if (nearMap.depth) {
            NorthlightWorldMath::shadowMatrix(center,sun,NorthlightShadowCascades::NearRadius,transform[4]);
            std::memcpy(nearProjection,transform[4],sizeof nearProjection);
            ctx->ClearDepthStencilView(nearMap.depth.Get(),D3D11_CLEAR_DEPTH,1,0);
        }
        const UINT w=UINT(rows[33][2]),h=UINT(rows[33][3]);
        if (fineProject && w && h && (w!=visibilityWidth || h!=visibilityHeight)) {
            ComPtr<ID3D11Device> dev; ctx->GetDevice(&dev);
            Texture next;
            if (next.create(dev.Get(),w,h,DXGI_FORMAT_R16_FLOAT,DXGI_FORMAT_R16_FLOAT,{1,0},true)) {
                visibility=std::move(next); visibilityWidth=w; visibilityHeight=h;
            }
        }
        fineActive=fineProject && w && h && visibilityWidth==w && visibilityHeight==h;
        const bool continuous=anchorMap==map;
        if (!continuous) { orbit.reset(); pivotDistance=12; anchorMap=map; }
        Vec3 forward=NorthlightGI::normalized(Vec3(rows[5][0],rows[5][1],rows[5][2])*rows[1][2]);
        orbit.update(eye,forward,pivotDistance);
        const auto pivot=eye+forward*pivotDistance;
        std::copy_n(&pivot.x,3,transform[13]);
        if (fineActive) {
            anchor=NorthlightActorShadowMap::leash(anchor,continuous,pivot,sun);
            NorthlightActorShadowMap::matrix(anchor,pivot,sun,transform[8]);
            std::memcpy(fineRows,transform[8],64);
            fineRows[4][0]=1; fineRows[4][1]=1.f/NorthlightActorShadowMap::Size; fineRows[4][2]=NorthlightActorShadowMap::Radius;
            if (fineOutput) std::memcpy(fineOutput,fineRows,sizeof fineRows);
            ctx->ClearDepthStencilView(fineMap.depth.Get(),D3D11_CLEAR_DEPTH,1,0);
        } else if (fineOutput) fineOutput[4][0]=0;
        std::copy_n(rows[1],3,transform[12]); transform[12][3]=radius;
        ctx->UpdateSubresource(camera.Get(),0,nullptr,transform,0,0);
        bool hadFog[2];
        for (unsigned i=0;i<2;++i) {hadFog[i]=fogCasters[i].active;fogCasters[i].active=false;}
        if (fog && fineProject) for (unsigned i=0;i<fog->count;++i) {
            const auto &source=fog->source[i];
            if (!(source.gain>0 || source.authoredGain>0) ||
                (fineActive && std::equal(direction,direction+3,source.direction))) continue;
            const unsigned body=source.direction[3]>.5f;
            auto &caster=fogCasters[body];
            if (!caster.attempted) {
                caster.attempted=true;
                ComPtr<ID3D11Device> dev;ctx->GetDevice(&dev);
                D3D11_BUFFER_DESC cb{};cb.ByteWidth=sizeof transform;cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
                if (initMap(dev.Get(),caster.map)) dev->CreateBuffer(&cb,nullptr,&caster.camera);
            }
            if (!caster.camera) continue;
            const Vec3 fogDirection{source.direction[0],source.direction[1],source.direction[2]};
            caster.anchor=NorthlightActorShadowMap::leash(caster.anchor,continuous && hadFog[body],pivot,fogDirection);
            NorthlightActorShadowMap::matrix(caster.anchor,pivot,fogDirection,transform[8]);
            std::memcpy(caster.matrix,transform[8],sizeof caster.matrix);
            ctx->UpdateSubresource(caster.camera.Get(),0,nullptr,transform,0,0);
            ctx->ClearDepthStencilView(caster.map.depth.Get(),D3D11_CLEAR_DEPTH,1,0);
            caster.active=true;
        }
        pointStats.startFrame();
        cubeCount=batchCubes.count=0;
        if (!pointProject || !picks.count) { batchCubes.reset(); return; }
        // Only the world composite reads these cubes. The sampler uses
        // the same camera rows and only samples inside the light sphere.
        // Keep the full set on an unknown camera or a menu projection.
        namespace R=NorthlightEffectRegisters;
        const auto view=NorthlightLocalLightScissor::view(rows[R::InverseView],rows[R::Lighting],
            rows[R::ImageAndClip][2],NorthlightAtmosphere::LampNear,UINT(rows[R::TargetSize][0]),UINT(rows[R::TargetSize][1]));
        for (unsigned i=0;i<picks.count;++i) {
            const auto &light=lights[picks.index[i]];
            if (cascadeCenter && !NorthlightPointShadow::visible(light,&view)) continue;
            Vec3 offset=Vec3(light.position[0],light.position[1],light.position[2])-pivot;
            float reach=radius+light.attenuationEnd;
            if (!radius || NorthlightGI::dot(offset,offset)<=reach*reach) capturedLights[cubeCount++]=light;
        }
        const auto capacity=groups.size();
        if (!ensureGroups(ctx,cubeCount)) { cubeCount=0; batchCubes.reset(); return; }
        if (capacity!=groups.size()) {
            arrayDepth.Reset();
            for (auto &view:cubeDepth) view.Reset();
            batchCubes.reset();
        }
        const uint64_t revision=scene?scene->geometryRevision:0;
        if (!map || cubeMap!=map || cubeRevision!=revision) {
            batchCubes.reset();
            cubeMap=map?map:"";cubeRevision=revision;
        }
        batchCubes.prepare(capturedLights.data(),cubeCount,now,pointRefreshMs,cascadeCenter?pointBudgetMs:0);
        if (batchCubes.count<cubeCount && batchCubes.count && !sliceViews(ctx))
            batchCubes.contiguous(cubeCount);
        const bool packed=batchCubes.count<cubeCount;
        for (unsigned base=0;base<batchCubes.count;base+=AlphaGroupSize) {
            CubeLight lamps[AlphaGroupSize]{};
            const auto count=std::min(AlphaGroupSize,batchCubes.count-base);
            for (unsigned j=0;j<count;++j) {
                const auto pick=batchCubes.draw[base+j];
                lamps[j].set(capturedLights[pick],scene,attachedShadowInner);
                if (packed) {
                    const unsigned slot=batchCubes.physical[pick];
                    // Glass corners use xyz only. Zero w keeps group-local indexing.
                    lamps[j].corners[0][3]=float(slot+1);
                    ctx->ClearDepthStencilView(cubeDepth[slot].Get(),D3D11_CLEAR_DEPTH,1,0);
                }
            }
            if (!alphaGroups.empty())
                ctx->UpdateSubresource(alphaGroups[base/AlphaGroupSize].constants.Get(),0,nullptr,lamps,0,0);
            for (unsigned j=0;j<count;j+=GroupSize) {
                const auto &g=groups[(base+j)/GroupSize];
                ctx->UpdateSubresource(g.constants.Get(),0,nullptr,&lamps[j],0,0);
                if (!packed) ctx->ClearDepthStencilView(g.depth.Get(),D3D11_CLEAR_DEPTH,1,0);
            }
        }
    }
    void bindPoints(const NorthlightLocalLights::Light *lights,const NorthlightPointShadow::Picks &picks,
                    int (&slots)[128],float (&origin)[128][4]) const {
        for (unsigned i=0;i<picks.count;++i) {
            const auto index=picks.index[i];
            for (unsigned j=0;j<cubeCount;++j) if (NorthlightPointShadow::sameCube(lights[index],capturedLights[j])) {
                const unsigned slot=batchCubes.physical[j];
                slots[index]=slot+1;
                const auto &published=batchCubes.history[slot].light;
                if (batchCubes.count<cubeCount && !NorthlightPointShadow::sameCube(lights[index],published)) {
                    std::copy_n(published.position,3,origin[index]);
                    origin[index][3]=1;
                }
                break;
            }
        }
    }
    // Shadow projections for one posed draw can share the original
    // output-merger and GS bindings. Always restore before the game draw,
    // including failed or partially initialized twilight passes.
    struct Batch {
        ActorDrawState &state;
        ID3D11Buffer *previousBuffers[2]{};
        UINT offsets[2]{},lengths[2]{};
        ComPtr<ID3D11RasterizerState> previousRaster;
        ComPtr<ID3D11PixelShader> nativePixel;
        ComPtr<ID3D11BlendState> nativeBlend;
        float blendFactor[4]{};
        UINT sampleMask=0;
        bool bound=false,verifiedAlpha=false,alphaBound=false;
        explicit Batch(ActorDrawState &draw):state(draw) {}
        Batch(const Batch &)=delete;
        Batch &operator=(const Batch &)=delete;
        bool bind(ActorCasters &owner) {
            if (!state.eligible()) return false;
            auto *ctx=state.ctx;
            if (state.grass) {
                auto *coverage=state.blended?owner.grassBlend.Get():owner.grassCutout.Get();
                if (!coverage) return false;
                if (!bound) {
                    ComPtr<ID3D11ShaderResourceView> diffuse; ComPtr<ID3D11Buffer> extra;
                    ctx->PSGetShaderResources(0,1,&diffuse); ctx->PSGetConstantBuffers(1,1,&extra);
                    if (!diffuse || !extra) return false;
                    ctx->PSGetShader(&nativePixel,nullptr,nullptr);
                    ctx->OMGetBlendState(&nativeBlend,blendFactor,&sampleMask);
                    ctx->OMSetBlendState(nullptr,nullptr,~0u);
                }
                ctx->PSSetShader(coverage,nullptr,0);
            }
            if (!bound) {
                if (!state.grass && owner.alphaDepth) {
                    ctx->PSGetShader(&nativePixel,nullptr,nullptr);
                    UINT bytes=sizeof verifiedAlpha;
                    if (!nativePixel || FAILED(nativePixel->GetPrivateData(actorVertexAlpha,&bytes,&verifiedAlpha)) ||
                        bytes!=sizeof verifiedAlpha) verifiedAlpha=false;
                }
                ctx->GSGetConstantBuffers1(0,2,previousBuffers,offsets,lengths);
                ctx->RSGetState(&previousRaster);
                ctx->OMSetDepthStencilState(nullptr,0);
                bound=true;
            }
            return true;
        }
        bool selectCoverage(const ActorCasters &owner) {
            const bool use=verifiedAlpha && owner.alphaDepth &&
                (!owner.cubeCount || (owner.alphaPoint && !owner.alphaGroups.empty()));
            if (use!=alphaBound) {
                state.ctx->PSSetShader(use?owner.alphaDepth.Get():nativePixel.Get(),nullptr,0);
                alphaBound=use;
            }
            return use;
        }
        ~Batch() {
            if (!bound) return;
            auto *ctx=state.ctx;
            ctx->RSSetState(previousRaster.Get()); ctx->RSSetViewports(1,&state.viewport);
            ctx->GSSetShader(nullptr,nullptr,0); ctx->GSSetConstantBuffers1(0,2,previousBuffers,offsets,lengths);
            for (auto *buffer:previousBuffers) if (buffer) buffer->Release();
            ctx->OMSetDepthStencilState(state.z.Get(),state.ref); ctx->OMSetRenderTargets(1,&state.color,state.worldDepth);
            if (state.grass || alphaBound) ctx->PSSetShader(nativePixel.Get(),nullptr,0);
            if (state.grass) {
                ctx->OMSetBlendState(nativeBlend.Get(),blendFactor,sampleMask);
            }
        }
    };
    bool capture(ID3D11DeviceContext1 *ctx,ID3D11RenderTargetView *color,ID3D11DepthStencilView *worldDepth,
                 const DrawCall &draw,float (*rows)[4],const char *map,const float *direction,
                 const NorthlightLocalLights::Light *lights,const NorthlightPointShadow::Picks &picks,bool first,
                 const float *cascadeCenter=nullptr,const CelestialFogLighting *fog=nullptr,bool grass=false) {
        ActorDrawState state{ctx,color,worldDepth,rows,grass};
        Batch batch(state);
        return capture(batch,draw,map,direction,lights,picks,first,cascadeCenter,fog);
    }
    bool capture(Batch &batch,const DrawCall &draw,const char *map,const float *direction,
                 const NorthlightLocalLights::Light *lights,const NorthlightPointShadow::Picks &picks,bool first,
                 const float *cascadeCenter=nullptr,const CelestialFogLighting *fog=nullptr,const StaticShadow::Snapshot *scene=nullptr,
                 bool primary=true) {
        if (!batch.bind(*this)) return false;
        auto *ctx=batch.state.ctx;
        auto *rows=batch.state.rows;
        // Both primary and twilight projections use the scene centre. Only the
        // primary owns the frame's detail matrix and sampling parameters.
        if (first) begin(ctx,rows,map,direction,lights,picks,cascadeCenter,fog,primary?rows+68:nullptr,scene);
        const bool compact=batch.selectCoverage(*this);
        auto *fine=compact?alphaFine.Get():fineProject.Get();
        ctx->GSSetConstantBuffers(0,1,camera.GetAddressOf());
        D3D11_VIEWPORT viewport{0,0,1024,1024,0,1};
        if (nearMap.depth) {
            ctx->OMSetRenderTargets(0,nullptr,nearMap.depth.Get());
            ctx->GSSetShader(compact?alphaProject.Get():project.Get(),nullptr,0);
            ctx->RSSetState(batch.state.grass?raster.Get():nearRaster.Get()); ctx->RSSetViewports(1,&viewport);
            draw.submit(ctx);
        }
        if (fineActive) {
            if (!batch.state.grass) ctx->RSSetState(fineRaster.Get());
            ctx->OMSetRenderTargets(0,nullptr,fineMap.depth.Get()); ctx->GSSetShader(fine,nullptr,0);
            draw.submit(ctx);
        }
        if ((!batch.state.grass || !nearMap.depth) && (cubeCount || fogCasters[0].active || fogCasters[1].active))
            ctx->RSSetState(raster.Get());
        if (fogCasters[0].active || fogCasters[1].active) {
            ctx->GSSetShader(fine,nullptr,0);
            for (auto &caster:fogCasters) if (caster.active) {
                ctx->GSSetConstantBuffers(0,1,caster.camera.GetAddressOf());
                ctx->OMSetRenderTargets(0,nullptr,caster.map.depth.Get());
                draw.submit(ctx);
            }
        }
        if (batchCubes.count) {
            viewport.Width=viewport.Height=CubeSize; ctx->RSSetViewports(1,&viewport);
            ctx->GSSetShader(compact?alphaPoint.Get():pointProject.Get(),nullptr,0);
            const auto &views=compact?alphaGroups:groups;
            const unsigned width=compact?AlphaGroupSize:GroupSize;
            auto *query=pointStats.begin(ctx);
            for (unsigned base=0;base<batchCubes.count;base+=width) {
                const auto &g=views[base/width];
                ctx->GSSetConstantBuffers(1,1,g.constants.GetAddressOf());
                ctx->OMSetRenderTargets(0,nullptr,batchCubes.count<cubeCount?arrayDepth.Get():g.depth.Get());
                draw.submit(ctx);
            }
            if (query) ctx->End(query);
        }
        return true;
    }
    void bindFog(CelestialFogLighting::Source &source,const float *direction,unsigned draws) const {
        const auto &caster=fogCasters[source.direction[3]>.5f];
        if (fineActive && std::equal(direction,direction+3,source.direction)) {
            source.actorDepth=fineMap.view.Get();source.actorTiles=tiles.srv.Get();
            std::memcpy(source.actorMatrix,fineRows,sizeof source.actorMatrix);
        } else if (caster.active) {
            source.actorDepth=caster.map.view.Get();
            std::memcpy(source.actorMatrix,caster.matrix,sizeof source.actorMatrix);
        }
        if (source.actorDepth) {
            source.actorTexel=1.f/NorthlightActorShadowMap::Size;
            source.actorRadius=NorthlightActorShadowMap::Radius;
            source.actorDraws=draws;
        }
    }
    ID3D11ShaderResourceView *combine(ID3D11DeviceContext *ctx,ID3D11VertexShader *fullscreen,ID3D11ShaderResourceView *staticMap) {
        ctx->ClearState();
        D3D11_VIEWPORT viewport{0,0,1024,1024,0,1};
        ctx->RSSetViewports(1,&viewport);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->OMSetRenderTargets(1,combined.rtv.GetAddressOf(),nullptr);
        ctx->VSSetShader(fullscreen,nullptr,0); ctx->PSSetShader(merge.Get(),nullptr,0);
        ID3D11ShaderResourceView *sources[]={staticMap,nearMap.view.Get()}; ctx->PSSetShaderResources(0,2,sources);
        ctx->Draw(3,0);
        if (fineActive) {
            auto *source=fineMap.view.Get();
            ctx->PSSetShader(min4.Get(),nullptr,0);
            for (auto *target:{&mid,&tiles}) {
                viewport.Width=viewport.Height=viewport.Width/4; ctx->RSSetViewports(1,&viewport);
                ctx->OMSetRenderTargets(1,target->rtv.GetAddressOf(),nullptr); ctx->PSSetShaderResources(0,1,&source);
                ctx->Draw(3,0); source=target->srv.Get();
            }
        }
        return combined.srv.Get();
    }
};
}
