#pragma once
#include "ActorProject.h"
#include "ActorFineProject.h"
#include "ActorPointProject.h"
#include "GrassShadow.h"
#include "GrassShadowCutout.h"
#include "ActorMin4.h"
#include "MergeCasters.h"
#include "actor_shadow_map.h"
#include "point_light_shadow.h"
#include "shadow_pivot.h"

namespace nl11 {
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

inline bool opaqueActorDraw(ID3D11DeviceContext *ctx,ID3D11RenderTargetView *color,ID3D11DepthStencilView *worldDepth,
                            const float (*rows)[4],D3D11_VIEWPORT &viewport,ComPtr<ID3D11DepthStencilState> &z,UINT &ref,
                            bool tessellation=false,bool *grassBlended=nullptr) {
        D3D11_PRIMITIVE_TOPOLOGY topology;
        ctx->IAGetPrimitiveTopology(&topology);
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
        ComPtr<ID3D11BlendState> blend;
        ctx->OMGetBlendState(&blend,nullptr,nullptr);
        if (grassBlended) *grassBlended=false;
        if (blend) {
            D3D11_BLEND_DESC desc; blend->GetDesc(&desc);
            const auto &rt=desc.RenderTarget[0];
            if (grassBlended && !(rt.RenderTargetWriteMask&7)) return false;
            if (rt.BlendEnable) {
                if (!grassBlended || rt.SrcBlend!=D3D11_BLEND_SRC_ALPHA || rt.DestBlend!=D3D11_BLEND_INV_SRC_ALPHA ||
                    rt.BlendOp!=D3D11_BLEND_OP_ADD) return false;
                *grassBlended=true;
            }
        }
        ComPtr<ID3D11GeometryShader> gs;
        ctx->GSGetShader(&gs,nullptr,nullptr);
        if (gs) return false;
        ctx->OMGetDepthStencilState(&z,&ref);
        if (z) {
            D3D11_DEPTH_STENCIL_DESC desc; z->GetDesc(&desc);
            if (!desc.DepthEnable || (!desc.DepthWriteMask && !(grassBlended && *grassBlended))) return false;
        }
        UINT count=1;
        ctx->RSGetViewports(&count,&viewport);
        if (count!=1 || viewport.TopLeftX || viewport.TopLeftY || viewport.Width!=rows[33][0] || viewport.Height!=rows[33][1]) return false;
        return true;
}

struct ActorCasters {
    float radius=40;
    ComPtr<ID3D11GeometryShader> project,fineProject,pointProject;
    ComPtr<ID3D11PixelShader> merge,min4,grassBlend,grassCutout;
    ComPtr<ID3D11Buffer> camera;
    struct Map { ComPtr<ID3D11ShaderResourceView> view; ComPtr<ID3D11DepthStencilView> depth; };
    Map nearMap,fineMap;
    ComPtr<ID3D11RasterizerState> raster;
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
    static constexpr unsigned CubeSize=256,GroupSize=8;
    struct CubeGroup {
        ComPtr<ID3D11Buffer> constants;
        ComPtr<ID3D11DepthStencilView> depth;
    };
    std::vector<CubeGroup> groups;
    ComPtr<ID3D11ShaderResourceView> cubes;
    std::array<NorthlightLocalLights::Light,NorthlightPointShadow::MaxLights> capturedLights;
    unsigned cubeCount=0;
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
    bool init(ID3D11Device *d,bool detail=true,bool points=true) {
        D3D11_BUFFER_DESC cb{}; cb.ByteWidth=14*16; cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_RASTERIZER_DESC rs{}; rs.CullMode=D3D11_CULL_NONE; rs.FillMode=D3D11_FILL_SOLID; rs.DepthClipEnable=TRUE;
        if (detail && initMap(d,fineMap) && mid.create(d,256,256,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true) &&
            tiles.create(d,64,64,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true) &&
            SUCCEEDED(d->CreatePixelShader(bytes_ActorMin4,sizeof bytes_ActorMin4,nullptr,&min4)))
            d->CreateGeometryShader(bytes_ActorFineProject,sizeof bytes_ActorFineProject,nullptr,&fineProject);
        if (points) d->CreateGeometryShader(bytes_ActorPointProject,sizeof bytes_ActorPointProject,nullptr,&pointProject);
        d->CreatePixelShader(bytes_GrassShadow,sizeof bytes_GrassShadow,nullptr,&grassBlend);
        d->CreatePixelShader(bytes_GrassShadowCutout,sizeof bytes_GrassShadowCutout,nullptr,&grassCutout);
        return initMap(d,nearMap) && SUCCEEDED(d->CreateBuffer(&cb,nullptr,&camera)) &&
            SUCCEEDED(d->CreateRasterizerState(&rs,&raster)) && SUCCEEDED(d->CreateGeometryShader(bytes_ActorProject,sizeof bytes_ActorProject,nullptr,&project)) &&
            SUCCEEDED(d->CreatePixelShader(bytes_MergeCasters,sizeof bytes_MergeCasters,nullptr,&merge)) &&
            combined.create(d,1024,1024,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true);
    }
    bool ensureGroups(ID3D11DeviceContext *ctx,unsigned count) {
        const unsigned needed=(count+GroupSize-1)/GroupSize;
        if (needed<=groups.size()) return true;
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
        dv.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2DARRAY; dv.Texture2DArray.ArraySize=6*GroupSize;
        D3D11_BUFFER_DESC cb{}; cb.ByteWidth=GroupSize*16; cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        std::vector<CubeGroup> next(needed);
        for (unsigned i=0;i<needed;++i) {
            dv.Texture2DArray.FirstArraySlice=i*6*GroupSize;
            if (FAILED(dev->CreateDepthStencilView(texture.Get(),&dv,&next[i].depth)) ||
                FAILED(dev->CreateBuffer(&cb,nullptr,&next[i].constants))) return false;
        }
        groups=std::move(next); cubes=std::move(view);
        return true;
    }
    void begin(ID3D11DeviceContext *ctx,float (*rows)[4],const char *map,const float *direction,
               const NorthlightLocalLights::Light *lights,const NorthlightPointShadow::Picks &picks,const float *cascadeCenter,
               const CelestialFogLighting *fog,float (*fineOutput)[4]) {
        using NorthlightGI::Vec3;
        const Vec3 eye{rows[6][0],rows[6][1],rows[6][2]},sun{direction[0],direction[1],direction[2]};
        float transform[14][4]{};
        std::memcpy(transform,rows[3],64);
        const Vec3 center=cascadeCenter?Vec3(cascadeCenter[0],cascadeCenter[1],cascadeCenter[2]):eye;
        NorthlightWorldMath::shadowMatrix(center,sun,NorthlightShadowCascades::NearRadius,transform[4]);
        std::memcpy(nearProjection,transform[4],sizeof nearProjection);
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
        }
        std::copy_n(rows[1],3,transform[12]); transform[12][3]=radius;
        ctx->UpdateSubresource(camera.Get(),0,nullptr,transform,0,0);
        ctx->ClearDepthStencilView(nearMap.depth.Get(),D3D11_CLEAR_DEPTH,1,0);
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
        cubeCount=0;
        if (!pointProject) return;
        for (unsigned i=0;i<picks.count;++i) {
            const auto &light=lights[picks.index[i]];
            Vec3 offset=Vec3(light.position[0],light.position[1],light.position[2])-pivot;
            float reach=radius+light.attenuationEnd;
            if (!radius || NorthlightGI::dot(offset,offset)<=reach*reach) capturedLights[cubeCount++]=light;
        }
        if (!ensureGroups(ctx,cubeCount)) { cubeCount=0; return; }
        for (unsigned base=0;base<cubeCount;base+=GroupSize) {
            float lamps[GroupSize][4]{};
            for (unsigned j=0;j<GroupSize && base+j<cubeCount;++j) {
                const auto &l=capturedLights[base+j];
                std::copy_n(l.position,3,lamps[j]); lamps[j][3]=l.attenuationEnd;
            }
            const auto &g=groups[base/GroupSize];
            ctx->UpdateSubresource(g.constants.Get(),0,nullptr,lamps,0,0);
            ctx->ClearDepthStencilView(g.depth.Get(),D3D11_CLEAR_DEPTH,1,0);
        }
    }
    void bindPoints(const NorthlightLocalLights::Light *lights,const NorthlightPointShadow::Picks &picks,int (&slots)[128]) const {
        for (unsigned i=0;i<picks.count;++i) {
            const auto index=picks.index[i];
            for (unsigned j=0;j<cubeCount;++j) if (NorthlightPointShadow::sameCube(lights[index],capturedLights[j])) {
                slots[index]=j+1; break;
            }
        }
    }
    // Keep the posed native vertex shader and texture bindings. Stock detail doodads
    // use a coverage shader so their blended distance fade survives depth-only replay.
    bool capture(ID3D11DeviceContext1 *ctx,ID3D11RenderTargetView *color,ID3D11DepthStencilView *worldDepth,
                 const DrawCall &draw,float (*rows)[4],const char *map,const float *direction,
                 const NorthlightLocalLights::Light *lights,const NorthlightPointShadow::Picks &picks,bool first,
                 const float *cascadeCenter=nullptr,const CelestialFogLighting *fog=nullptr,bool grass=false) {
        D3D11_VIEWPORT previousViewport{}; ComPtr<ID3D11DepthStencilState> z; UINT ref=0;
        bool blended=false;
        if (!opaqueActorDraw(ctx,color,worldDepth,rows,previousViewport,z,ref,false,grass?&blended:nullptr)) return false;
        ComPtr<ID3D11PixelShader> nativePixel;
        ComPtr<ID3D11BlendState> nativeBlend; float blendFactor[4]{}; UINT sampleMask=0;
        if (grass) {
            auto *coverage=blended?grassBlend.Get():grassCutout.Get();
            ComPtr<ID3D11ShaderResourceView> diffuse; ComPtr<ID3D11Buffer> extra;
            ctx->PSGetShaderResources(0,1,&diffuse); ctx->PSGetConstantBuffers(1,1,&extra);
            if (!coverage || !diffuse || !extra) return false;
            ctx->PSGetShader(&nativePixel,nullptr,nullptr);
            ctx->OMGetBlendState(&nativeBlend,blendFactor,&sampleMask);
            ctx->OMSetBlendState(nullptr,nullptr,~0u);
            ctx->PSSetShader(coverage,nullptr,0);
        }
        ID3D11Buffer *previousBuffers[2]{};
        UINT offsets[2]{},lengths[2]{};
        ComPtr<ID3D11RasterizerState> previousRaster;
        ctx->GSGetConstantBuffers1(0,2,previousBuffers,offsets,lengths);
        ctx->RSGetState(&previousRaster);
        if (first) begin(ctx,rows,map,direction,lights,picks,cascadeCenter,fog,cascadeCenter?nullptr:rows+68);
        ctx->OMSetRenderTargets(0,nullptr,nearMap.depth.Get()); ctx->OMSetDepthStencilState(nullptr,0);
        ctx->GSSetShader(project.Get(),nullptr,0); ctx->GSSetConstantBuffers(0,1,camera.GetAddressOf());
        D3D11_VIEWPORT viewport{0,0,1024,1024,0,1};
        ctx->RSSetState(raster.Get()); ctx->RSSetViewports(1,&viewport);
        draw.submit(ctx);
        if (fineActive) {
            ctx->OMSetRenderTargets(0,nullptr,fineMap.depth.Get()); ctx->GSSetShader(fineProject.Get(),nullptr,0);
            draw.submit(ctx);
        }
        if (fogCasters[0].active || fogCasters[1].active) {
            ctx->GSSetShader(fineProject.Get(),nullptr,0);
            for (auto &caster:fogCasters) if (caster.active) {
                ctx->GSSetConstantBuffers(0,1,caster.camera.GetAddressOf());
                ctx->OMSetRenderTargets(0,nullptr,caster.map.depth.Get());
                draw.submit(ctx);
            }
        }
        if (cubeCount) {
            viewport.Width=viewport.Height=CubeSize; ctx->RSSetViewports(1,&viewport);
            ctx->GSSetShader(pointProject.Get(),nullptr,0);
            for (unsigned base=0;base<cubeCount;base+=GroupSize) {
                auto &g=groups[base/GroupSize];
                ctx->GSSetConstantBuffers(1,1,g.constants.GetAddressOf()); ctx->OMSetRenderTargets(0,nullptr,g.depth.Get());
                draw.submit(ctx);
            }
        }
        ctx->RSSetState(previousRaster.Get()); ctx->RSSetViewports(1,&previousViewport);
        ctx->GSSetShader(nullptr,nullptr,0); ctx->GSSetConstantBuffers1(0,2,previousBuffers,offsets,lengths);
        for (auto *buffer:previousBuffers) if (buffer) buffer->Release();
        ctx->OMSetDepthStencilState(z.Get(),ref); ctx->OMSetRenderTargets(1,&color,worldDepth);
        if (grass) {
            ctx->PSSetShader(nativePixel.Get(),nullptr,0);
            ctx->OMSetBlendState(nativeBlend.Get(),blendFactor,sampleMask);
        }
        return true;
    }
    void bindFog(CelestialFogLighting::Source &source,const float (*rows)[4],const float *direction,unsigned draws) const {
        const auto &caster=fogCasters[source.direction[3]>.5f];
        if (fineActive && std::equal(direction,direction+3,source.direction)) {
            source.actorDepth=fineMap.view.Get();source.actorTiles=tiles.srv.Get();
            std::memcpy(source.actorMatrix,rows[68],sizeof source.actorMatrix);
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
