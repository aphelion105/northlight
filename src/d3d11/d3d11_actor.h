#pragma once
#include "ActorProject.h"
#include "ActorFineProject.h"
#include "ActorPointProject.h"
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
    void submitNative(ID3D11DeviceContext *ctx) const {
        if (indexed) ctx->DrawIndexedInstanced(count,instances,first,base,firstInstance);
        else ctx->DrawInstanced(count,instances,first,firstInstance);
    }
    void submit(ID3D11DeviceContext *ctx) const {
        if (observe) observe(observer,ctx,*this);
        submitNative(ctx);
    }
};

inline bool opaqueActorDraw(ID3D11DeviceContext *ctx,ID3D11RenderTargetView *color,ID3D11DepthStencilView *worldDepth,
                            const float (*rows)[4],D3D11_VIEWPORT &viewport,ComPtr<ID3D11DepthStencilState> &z,UINT &ref) {
        D3D11_PRIMITIVE_TOPOLOGY topology;
        ctx->IAGetPrimitiveTopology(&topology);
        if (topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST && topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP) return false;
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
        if (blend) { D3D11_BLEND_DESC desc; blend->GetDesc(&desc); if (desc.RenderTarget[0].BlendEnable) return false; }
        ComPtr<ID3D11GeometryShader> gs;
        ctx->GSGetShader(&gs,nullptr,nullptr);
        if (gs) return false;
        ctx->OMGetDepthStencilState(&z,&ref);
        if (z) { D3D11_DEPTH_STENCIL_DESC desc; z->GetDesc(&desc); if (!desc.DepthEnable || !desc.DepthWriteMask) return false; }
        UINT count=1;
        ctx->RSGetViewports(&count,&viewport);
        if (count!=1 || viewport.TopLeftX || viewport.TopLeftY || viewport.Width!=rows[33][0] || viewport.Height!=rows[33][1]) return false;
        return true;
}

struct ActorCasters {
    float radius=40;
    ComPtr<ID3D11GeometryShader> project,fineProject,pointProject;
    ComPtr<ID3D11PixelShader> merge,min4;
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
    bool init(ID3D11Device *d,bool detail=true) {
        D3D11_BUFFER_DESC cb{}; cb.ByteWidth=14*16; cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_RASTERIZER_DESC rs{}; rs.CullMode=D3D11_CULL_NONE; rs.FillMode=D3D11_FILL_SOLID; rs.DepthClipEnable=TRUE;
        if (detail && initMap(d,fineMap) && mid.create(d,256,256,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true) &&
            tiles.create(d,64,64,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true) &&
            SUCCEEDED(d->CreatePixelShader(bytes_ActorMin4,sizeof bytes_ActorMin4,nullptr,&min4)))
            d->CreateGeometryShader(bytes_ActorFineProject,sizeof bytes_ActorFineProject,nullptr,&fineProject);
        d->CreateGeometryShader(bytes_ActorPointProject,sizeof bytes_ActorPointProject,nullptr,&pointProject);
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
               const NorthlightLocalLights::Light *lights,const NorthlightPointShadow::Picks &picks) {
        using NorthlightGI::Vec3;
        const Vec3 eye{rows[6][0],rows[6][1],rows[6][2]},sun{direction[0],direction[1],direction[2]};
        float transform[14][4]{};
        std::memcpy(transform,rows[3],64);
        NorthlightWorldMath::shadowMatrix(eye,sun,NorthlightShadowCascades::NearRadius,transform[4]);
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
            std::memcpy(rows[68],transform[8],64);
            rows[72][0]=1; rows[72][1]=1.f/NorthlightActorShadowMap::Size; rows[72][2]=NorthlightActorShadowMap::Radius;
            ctx->ClearDepthStencilView(fineMap.depth.Get(),D3D11_CLEAR_DEPTH,1,0);
        }
        std::copy_n(rows[1],3,transform[12]); transform[12][3]=radius;
        ctx->UpdateSubresource(camera.Get(),0,nullptr,transform,0,0);
        ctx->ClearDepthStencilView(nearMap.depth.Get(),D3D11_CLEAR_DEPTH,1,0);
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
    // The game owns IA, VS, PS and all material bindings, including the alpha test.
    // Only reproject genuine opaque world draws on the primary colour/depth pair.
    bool capture(ID3D11DeviceContext1 *ctx,ID3D11RenderTargetView *color,ID3D11DepthStencilView *worldDepth,
                 const DrawCall &draw,float (*rows)[4],const char *map,const float *direction,
                 const NorthlightLocalLights::Light *lights,const NorthlightPointShadow::Picks &picks,bool first) {
        D3D11_VIEWPORT previousViewport{}; ComPtr<ID3D11DepthStencilState> z; UINT ref=0;
        if (!opaqueActorDraw(ctx,color,worldDepth,rows,previousViewport,z,ref)) return false;
        ID3D11Buffer *previousBuffers[2]{};
        UINT offsets[2]{},lengths[2]{};
        ComPtr<ID3D11RasterizerState> previousRaster;
        ctx->GSGetConstantBuffers1(0,2,previousBuffers,offsets,lengths);
        ctx->RSGetState(&previousRaster);
        if (first) begin(ctx,rows,map,direction,lights,picks);
        ctx->OMSetRenderTargets(0,nullptr,nearMap.depth.Get()); ctx->OMSetDepthStencilState(nullptr,0);
        ctx->GSSetShader(project.Get(),nullptr,0); ctx->GSSetConstantBuffers(0,1,camera.GetAddressOf());
        D3D11_VIEWPORT viewport{0,0,1024,1024,0,1};
        ctx->RSSetState(raster.Get()); ctx->RSSetViewports(1,&viewport);
        draw.submit(ctx);
        if (fineActive) {
            ctx->OMSetRenderTargets(0,nullptr,fineMap.depth.Get()); ctx->GSSetShader(fineProject.Get(),nullptr,0);
            draw.submit(ctx);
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
        return true;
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
