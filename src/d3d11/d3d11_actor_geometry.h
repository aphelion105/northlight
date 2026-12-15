#pragma once
#include "d3d11_actor.h"
#include "ActorProbeCapture.h"
#include <future>

namespace nl11 {
// GPU stream output preserves the posed positions. A small depth atlas records
// which samples survive the native pixel shader. Only completed copies reach the CPU.
class ActorGeometry {
    static constexpr unsigned Side=256,Capacity=Side*Side/4;
    struct Vertex { NorthlightGI::Vec3 p; uint32_t rgb; };
    struct Batch { unsigned first,count; };
    struct Packet { std::vector<Vertex> vertices; std::vector<uint16_t> coverage; std::vector<Batch> batches; };
    ComPtr<ID3D11GeometryShader> captureGS;
    ComPtr<ID3D11Buffer> stream,staging,constants;
    ComPtr<ID3D11Texture2D> samples,copy;
    ComPtr<ID3D11DepthStencilView> depth;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11Query> fence;
    std::future<std::shared_ptr<const NorthlightGI::BVH>> pending;
    std::shared_ptr<const NorthlightGI::BVH> published;
    std::string packetMap,residentMap;
    std::vector<Batch> batches;
    unsigned used=0;
    bool reading=false,recording=false;
    ULONGLONG due=0;

    static std::shared_ptr<const NorthlightGI::BVH> build(Packet packet) {
        using namespace NorthlightGI;
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        WorldScene scene;
        const unsigned indices[4][3]={{0,3,5},{3,1,4},{5,4,2},{3,4,5}};
        for (const auto batch:packet.batches) {
            WorldMaterial mat;
            mat.width=std::min(256u,batch.count*4); mat.height=(batch.count*4+mat.width-1)/mat.width;
            mat.rgba.resize(size_t(mat.width)*mat.height*4,255);
            mat.alphaCutoff=0; mat.addressU=mat.addressV=3; mat.albedo={1,1,1};
            unsigned material=unsigned(scene.materials.size()),before=unsigned(scene.triangles.size());
            for (unsigned i=0;i<batch.count;++i) {
                const auto *v=packet.vertices.data()+4*(batch.first+i);
                const auto *coverage=packet.coverage.data()+4*(batch.first+i);
                if (std::all_of(coverage,coverage+4,[](uint16_t z){return z==65535;})) continue;
                const Vec3 normal=normalized(cross(v[1].p-v[0].p,v[2].p-v[0].p));
                if (!std::isfinite(dot(normal,normal)) || dot(normal,normal)<.5f) continue;
                Vec3 points[]={v[0].p,v[1].p,v[2].p,(v[0].p+v[1].p)*.5f,(v[1].p+v[2].p)*.5f,(v[2].p+v[0].p)*.5f};
                for (unsigned j=0;j<4;++j) if (coverage[j]!=65535) {
                    unsigned pixel=4*i+j; auto *rgba=mat.rgba.data()+pixel*4;
                    rgba[0]=uint8_t(v[j].rgb); rgba[1]=uint8_t(v[j].rgb>>8); rgba[2]=uint8_t(v[j].rgb>>16);
                    float u=(float(pixel%mat.width)+.5f)/mat.width,w=(float(pixel/mat.width)+.5f)/mat.height;
                    unsigned start=unsigned(scene.vertices.size());
                    for (unsigned index:indices[j]) scene.vertices.push_back({points[index],normal,u,w});
                    scene.triangles.push_back({start,start+1,start+2,material});
                }
            }
            if (scene.triangles.size()!=before) scene.materials.push_back(std::move(mat));
        }
        if (scene.triangles.empty()) return {};
        auto result=std::make_shared<BVH>(); std::string error;
        return result->build(std::move(scene),error)?result:nullptr;
    }
    void poll(ID3D11DeviceContext1 *ctx,const char *map) {
        if (pending.valid() && pending.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            try {
                auto mesh=pending.get();
                if (packetMap==map) { published=std::move(mesh); residentMap=map; }
            } catch (const std::exception &) { published.reset(); }
        }
        if (!reading || ctx->GetData(fence.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK) return;
        reading=false;
        if (packetMap!=map) return;
        Packet packet; packet.batches=std::move(batches);
        packet.vertices.resize(used*4); packet.coverage.resize(used*4);
        D3D11_MAPPED_SUBRESOURCE data{};
        if (FAILED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&data))) return;
        std::memcpy(packet.vertices.data(),data.pData,packet.vertices.size()*sizeof(Vertex)); ctx->Unmap(staging.Get(),0);
        if (FAILED(ctx->Map(copy.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&data))) return;
        for (unsigned i=0;i<used*4;i+=Side)
            std::memcpy(packet.coverage.data()+i,static_cast<const char*>(data.pData)+size_t(i/Side)*data.RowPitch,
                        std::min(Side,used*4-i)*sizeof(uint16_t));
        ctx->Unmap(copy.Get(),0);
        try { pending=std::async(std::launch::async,build,std::move(packet)); } catch (const std::system_error &) {}
    }
public:
    bool init(ID3D11Device *dev) {
        D3D11_SO_DECLARATION_ENTRY fields[]={{0,"ACTORWORLD",0,0,3,0},{0,"ACTORCOLOR",0,0,1,0}};
        const UINT stride=sizeof(Vertex);
        if (FAILED(dev->CreateGeometryShaderWithStreamOutput(bytes_ActorProbeCapture,sizeof bytes_ActorProbeCapture,
                fields,2,&stride,1,0,nullptr,&captureGS))) return false;
        D3D11_BUFFER_DESC buf{}; buf.ByteWidth=Capacity*4*sizeof(Vertex); buf.BindFlags=D3D11_BIND_STREAM_OUTPUT;
        if (FAILED(dev->CreateBuffer(&buf,nullptr,&stream))) return false;
        buf.Usage=D3D11_USAGE_STAGING; buf.BindFlags=0; buf.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if (FAILED(dev->CreateBuffer(&buf,nullptr,&staging))) return false;
        buf={}; buf.ByteWidth=6*16; buf.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_TEXTURE2D_DESC desc{}; desc.Width=desc.Height=Side; desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R16_TYPELESS; desc.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        D3D11_DEPTH_STENCIL_VIEW_DESC dv{}; dv.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D; dv.Format=DXGI_FORMAT_D16_UNORM;
        if (FAILED(dev->CreateBuffer(&buf,nullptr,&constants)) || FAILED(dev->CreateTexture2D(&desc,nullptr,&samples)) ||
            FAILED(dev->CreateDepthStencilView(samples.Get(),&dv,&depth))) return false;
        desc.Usage=D3D11_USAGE_STAGING; desc.BindFlags=0; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
        D3D11_RASTERIZER_DESC rs{}; rs.FillMode=D3D11_FILL_SOLID; rs.CullMode=D3D11_CULL_NONE; rs.DepthClipEnable=TRUE;
        return SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&copy)) && SUCCEEDED(dev->CreateQuery(&q,&fence)) &&
               SUCCEEDED(dev->CreateRasterizerState(&rs,&raster));
    }
    std::shared_ptr<const NorthlightGI::BVH> sceneFor(const char *map) const { return residentMap==map?published:nullptr; }
    void startFrame(ID3D11DeviceContext1 *ctx,const char *map,ULONGLONG now) {
        poll(ctx,map);
        if (residentMap!=map) published.reset();
        if (reading || pending.valid() || recording || now<due) return;
        recording=true; packetMap=map; used=0; batches.clear();
        ctx->ClearDepthStencilView(depth.Get(),D3D11_CLEAR_DEPTH,1,0);
        due=now+250;
    }
    void finish(ID3D11DeviceContext1 *ctx) {
        if (!recording) return;
        recording=false;
        if (!used) { published.reset(); residentMap=packetMap; return; }
        D3D11_BOX usedBytes{0,0,0,UINT(used*4*sizeof(Vertex)),1,1};
        ctx->CopySubresourceRegion(staging.Get(),0,0,0,0,stream.Get(),0,&usedBytes);
        ctx->CopyResource(copy.Get(),samples.Get()); ctx->End(fence.Get()); reading=true;
    }
    bool capture(ID3D11DeviceContext1 *ctx,ID3D11RenderTargetView *color,ID3D11DepthStencilView *worldDepth,const DrawCall &draw,
                 float (*rows)[4],unsigned uvRoute,bool textured,float range=64) {
        ActorDrawState state{ctx,color,worldDepth,rows};
        return capture(state,draw,uvRoute,textured,range);
    }
    bool capture(ActorDrawState &state,const DrawCall &draw,unsigned uvRoute,bool textured,float range=64) {
        if (!recording || draw.instances!=1 || !draw.count || draw.count%3 || draw.count/3>Capacity-used) return false;
        if (state.grass || !state.eligible() || state.topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST) return false;
        auto *ctx=state.ctx;
        const auto *rows=state.rows;
        ID3D11Buffer *so[D3D11_SO_BUFFER_SLOT_COUNT]{}; ctx->SOGetTargets(D3D11_SO_BUFFER_SLOT_COUNT,so);
        bool occupied=false; for (auto *b:so) if (b) { occupied=true; b->Release(); }
        if (occupied) return false;
        ComPtr<ID3D11Buffer> oldCB; UINT first=0,length=0; ctx->GSGetConstantBuffers1(2,1,&oldCB,&first,&length);
        ComPtr<ID3D11ShaderResourceView> oldView,diffuse;
        ComPtr<ID3D11SamplerState> oldFilter,filter; ComPtr<ID3D11RasterizerState> oldRS;
        ctx->GSGetShaderResources(0,1,&oldView); ctx->GSGetSamplers(0,1,&oldFilter);
        if (textured) { ctx->PSGetShaderResources(0,1,&diffuse); ctx->PSGetSamplers(0,1,&filter); }
        ctx->RSGetState(&oldRS);
        struct {float inverse[16],proj[4]; unsigned tile[4];} c{};
        std::memcpy(c.inverse,rows[3],64); std::copy_n(rows[1],3,c.proj); c.proj[3]=range;
        c.tile[0]=used; c.tile[1]=Side; c.tile[2]=uvRoute;
        if (diffuse) {
            D3D11_SHADER_RESOURCE_VIEW_DESC view; diffuse->GetDesc(&view);
            if (view.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D) {
                auto format=view.Format;
                bool srgb=format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
                    format==DXGI_FORMAT_B8G8R8X8_UNORM_SRGB || format==DXGI_FORMAT_BC1_UNORM_SRGB ||
                    format==DXGI_FORMAT_BC2_UNORM_SRGB || format==DXGI_FORMAT_BC3_UNORM_SRGB || format==DXGI_FORMAT_BC7_UNORM_SRGB;
                c.tile[3]=srgb?2:1;
            } else diffuse.Reset();
        }
        ctx->UpdateSubresource(constants.Get(),0,nullptr,&c,0,0);
        UINT offset=used*4*sizeof(Vertex); ctx->SOSetTargets(1,stream.GetAddressOf(),&offset);
        D3D11_VIEWPORT vp{0,0,float(Side),float(Side),0,1}; ctx->RSSetViewports(1,&vp); ctx->RSSetState(raster.Get());
        ctx->OMSetRenderTargets(0,nullptr,depth.Get()); ctx->OMSetDepthStencilState(nullptr,0);
        ctx->GSSetConstantBuffers(2,1,constants.GetAddressOf()); ctx->GSSetShader(captureGS.Get(),nullptr,0);
        ctx->GSSetShaderResources(0,1,diffuse.GetAddressOf()); ctx->GSSetSamplers(0,1,filter.GetAddressOf());
        draw.submit(ctx);
        ctx->SOSetTargets(0,nullptr,nullptr); ctx->GSSetShader(nullptr,nullptr,0);
        ctx->GSSetConstantBuffers1(2,1,oldCB.GetAddressOf(),&first,&length);
        ctx->GSSetShaderResources(0,1,oldView.GetAddressOf()); ctx->GSSetSamplers(0,1,oldFilter.GetAddressOf());
        ctx->RSSetState(oldRS.Get()); ctx->RSSetViewports(1,&state.viewport);
        ctx->OMSetRenderTargets(1,&state.color,state.worldDepth); ctx->OMSetDepthStencilState(state.z.Get(),state.ref);
        batches.push_back({used,draw.count/3}); used+=draw.count/3;
        return true;
    }
};
}
