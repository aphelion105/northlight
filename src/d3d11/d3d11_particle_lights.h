#pragma once
#include "d3d11_contact.h"
#include "d3d11_predication.h"
#include "d3d11_sky_emission.h"
#include "particle_lights.h"
#include "ParticleLightCapture.h"
#include <chrono>
#include <string>
#include <unordered_map>

namespace nl11 {
// An invalidated particle capture can still have outstanding GPU writes.
// Retire its staging slot only after the event completes or fails.
template<class Packet> struct ParticleReadbacks {
    struct Slot { Packet packet; uint64_t frame=0; bool pending=false; };
    Slot slots[2];
    std::string map;
    uint64_t frame=1,lastPacket=0;

    bool selectMap(const char *current) {
        if (map==current) return false;
        map=current; lastPacket=0;
        for (auto &s:slots) s.frame=0;
        return true;
    }
    static bool busy(HRESULT status) {
        return status==S_FALSE || status==DXGI_ERROR_WAS_STILL_DRAWING;
    }
    template<class Query,class Copy>
    void finish(bool captured,const Query &query,const Copy &copy) {
        if (captured) {
            Slot *target=nullptr;
            for (auto &s:slots) {
                if (!s.pending) { target=&s; break; }
                // Last frame's event may have completed after publication.
                if (s.frame+1<frame && !busy(query(s.packet))) {
                    s.pending=false;
                    target=&s;
                }
            }
            if (target) {
                copy(target->packet);
                target->frame=frame; target->pending=true;
            }
        }
        ++frame;
    }
    template<class Query,class Read>
    bool sample(const Query &query,const Read &read) {
        for (unsigned age=1;age<=2;++age) for (auto &s:slots) {
            if (!s.pending || s.frame<=lastPacket || s.frame+age!=frame) continue;
            auto status=query(s.packet);
            if (status==S_OK) status=read(s.packet);
            if (busy(status)) continue;
            s.pending=false;
            if (status==S_OK) {lastPacket=s.frame;return true;}
        }
        return false;
    }
};

class MovingParticleLights {
    static constexpr UINT Width=128;
    static constexpr UINT Capacity=NorthlightParticleLights::DrawLimit*NorthlightParticleLights::TrianglesPerDraw*4;
    static constexpr UINT Height=Capacity/Width;
    struct Point { float world[3]; UINT address; };
    struct Batch { UINT first,count; bool sourceAlpha; };
    struct Packet {
        ComPtr<ID3D11Buffer> world;
        ComPtr<ID3D11Texture2D> color;
        ComPtr<ID3D11Query> ready;
        std::vector<Batch> batches;
    };
    ComPtr<ID3D11GeometryShader> geometry;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11BlendState> unblended;
    ComPtr<ID3D11Buffer> stream,constants;
    Texture atlas;
    ParticleReadbacks<Packet> readbacks;
    std::unordered_map<const void *,bool> positionProof;
    std::vector<Batch> batches;
    UINT used=0;
    uint64_t sampledFrame=0,publishedFrame=0;
    using Clock=std::chrono::steady_clock;
    Clock::time_point lastPublication{};

    static HRESULT completion(ID3D11DeviceContext1 *ctx,const Packet &packet) {
        return ctx->GetData(packet.ready.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
    }

    static bool intrinsic(const std::vector<char> &code) {
        ComPtr<ID3D11ShaderReflection> reflection;
        D3D11_SHADER_DESC desc{};
        if (FAILED(D3DReflect(code.data(),code.size(),IID_PPV_ARGS(&reflection))) || FAILED(reflection->GetDesc(&desc))) return false;
        for (UINT i=0;i<desc.BoundResources;++i) {
            D3D11_SHADER_INPUT_BIND_DESC resource{};
            if (FAILED(reflection->GetResourceBindingDesc(i,&resource)) ||
                (resource.Type!=D3D_SIT_CBUFFER && resource.Type!=D3D_SIT_TEXTURE && resource.Type!=D3D_SIT_SAMPLER)) return false;
        }
        for (UINT i=0;i<desc.InputParameters;++i) {
            D3D11_SIGNATURE_PARAMETER_DESC input{};
            if (FAILED(reflection->GetInputParameterDesc(i,&input))) return false;
            if (input.SystemValueType==D3D_NAME_POSITION && (input.ReadWriteMask&11)) return false;
        }
        return true;
    }
    HRESULT read(ID3D11DeviceContext1 *ctx,const Packet &packet,const float *eye) {
        D3D11_MAPPED_SUBRESOURCE positions{},colors{};
        auto status=ctx->Map(packet.world.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&positions);
        if (status!=S_OK) return status;
        status=ctx->Map(packet.color.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&colors);
        if (status!=S_OK) {
            ctx->Unmap(packet.world.Get(),0); return status;
        }
        const auto *points=static_cast<const Point *>(positions.pData);
        for (const auto &batch:packet.batches) for (UINT i=batch.first;i<batch.first+batch.count;i+=4) {
            NorthlightParticleLights::Sample light;
            float weight=0;
            for (UINT j=0;j<4;++j) {
                const Point &point=points[i+j];
                if (point.address!=i+j+1) continue;
                const UINT address=point.address-1;
                const auto *row=static_cast<const BYTE *>(colors.pData)+size_t(address/Width)*colors.RowPitch;
                const auto *pixel=reinterpret_cast<const uint16_t *>(row)+4*(address%Width);
                using DirectX::PackedVector::XMConvertHalfToFloat;
                const float intensity=batch.sourceAlpha?std::clamp(XMConvertHalfToFloat(pixel[3]),0.f,1.f):1.f;
                float rgb[3];
                for (unsigned c=0;c<3;++c) rgb[c]=std::clamp(XMConvertHalfToFloat(pixel[c])*intensity,0.f,16.f);
                const float strongest=NorthlightParticleLights::peak(rgb);
                if (!(strongest>0) || !std::isfinite(strongest)) continue;
                for (unsigned c=0;c<3;++c) {light.position[c]+=point.world[c]*strongest; light.rgb[c]+=rgb[c]*.25f;}
                weight+=strongest;
            }
            if (weight>0) {
                for (float &coordinate:light.position) coordinate/=weight;
                lights.observe(light,eye);
            }
        }
        ctx->Unmap(packet.color.Get(),0); ctx->Unmap(packet.world.Get(),0);
        return S_OK;
    }
public:
    NorthlightParticleLights::Frame lights;
    void observeMap(const char *map) {
        if (!readbacks.selectMap(map)) return;
        used=0; batches.clear();
        lights.reset(); publishedFrame=sampledFrame=0;
    }
    bool reported=false;

    bool init(ID3D11Device *dev) {
        const D3D11_SO_DECLARATION_ENTRY fields[]={{0,"EMITTERWORLD",0,0,3,0},{0,"EMITTERADDRESS",0,0,1,0}};
        const UINT stride=sizeof(Point);
        if (FAILED(dev->CreateGeometryShaderWithStreamOutput(bytes_ParticleLightCapture,sizeof bytes_ParticleLightCapture,
                fields,2,&stride,1,0,nullptr,&geometry))) return false;
        D3D11_BUFFER_DESC b{}; b.ByteWidth=Capacity*sizeof(Point); b.BindFlags=D3D11_BIND_STREAM_OUTPUT;
        if (FAILED(dev->CreateBuffer(&b,nullptr,&stream))) return false;
        b={}; b.ByteWidth=6*16; b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(dev->CreateBuffer(&b,nullptr,&constants))) return false;
        constexpr auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
        if (!atlas.create(dev,Width,Height,fmt,fmt,{1,0},true)) return false;
        D3D11_TEXTURE2D_DESC t{}; atlas.texture->GetDesc(&t);
        t.Usage=D3D11_USAGE_STAGING; t.BindFlags=0; t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        b={}; b.ByteWidth=Capacity*sizeof(Point); b.Usage=D3D11_USAGE_STAGING; b.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        const D3D11_QUERY_DESC query{D3D11_QUERY_EVENT,0};
        for (auto &slot:readbacks.slots) {
            auto &p=slot.packet;
            if (FAILED(dev->CreateBuffer(&b,nullptr,&p.world)) ||
                FAILED(dev->CreateTexture2D(&t,nullptr,&p.color)) || FAILED(dev->CreateQuery(&query,&p.ready))) return false;
        }
        D3D11_RASTERIZER_DESC rs{}; rs.FillMode=D3D11_FILL_SOLID; rs.CullMode=D3D11_CULL_NONE; rs.DepthClipEnable=TRUE;
        D3D11_BLEND_DESC bs{}; bs.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        return SUCCEEDED(dev->CreateRasterizerState(&rs,&raster)) && SUCCEEDED(dev->CreateBlendState(&bs,&unblended));
    }
    bool capture(ID3D11Device *dev,ID3D11DeviceContext1 *ctx,ID3D11RenderTargetView *world,ID3D11DepthStencilView *worldDepth,
                 const DrawCall &draw,const float (&rows)[256][4],float sign,const char *map,
                 const std::vector<char> &code,SkyEmission &identity,unsigned sampled) {
        using namespace NorthlightParticleLights;
        observeMap(map);
        if (!geometry || !world || !worldDepth || !identity.catalog.size() || draw.instances!=1 || !sign ||
            !(rows[1][0]>0 && rows[1][1]>0) ||
            draw.count<3 || draw.count>12288 || batches.size()==DrawLimit) return false;
        D3D11_PRIMITIVE_TOPOLOGY topology; ctx->IAGetPrimitiveTopology(&topology);
        UINT triangles=0;
        if (topology==D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST && draw.count%3==0) triangles=draw.count/3;
        else if (topology==D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP) triangles=draw.count-2;
        if (!triangles) return false;
        ComPtr<ID3D11BlendState> blend; float factors[4]; UINT mask;
        ctx->OMGetBlendState(&blend,factors,&mask);
        if (!blend || !mask) return false;
        D3D11_BLEND_DESC bs{}; blend->GetDesc(&bs); const auto &rt=bs.RenderTarget[0];
        if (bs.AlphaToCoverageEnable || !rt.BlendEnable || rt.BlendOp!=D3D11_BLEND_OP_ADD || (rt.RenderTargetWriteMask&7)!=7 ||
            (rt.DestBlend!=D3D11_BLEND_ONE && rt.DestBlend!=D3D11_BLEND_INV_SRC_ALPHA) ||
            (rt.SrcBlend!=D3D11_BLEND_ONE && rt.SrcBlend!=D3D11_BLEND_SRC_ALPHA)) return false;
        ComPtr<ID3D11RenderTargetView> color;
        ID3D11RenderTargetView *views[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{}; ComPtr<ID3D11DepthStencilView> depth;
        ctx->OMGetRenderTargets(UINT(std::size(views)),views,&depth); color.Attach(views[0]);
        bool extra=false;
        for (unsigned i=1;i<std::size(views);++i) if (views[i]) { extra=true; views[i]->Release(); }
        if (color.Get()!=world || depth.Get()!=worldDepth || extra) return false;
        ComPtr<ID3D11DepthStencilState> state; ctx->OMGetDepthStencilState(&state,nullptr);
        D3D11_DEPTH_STENCIL_DESC ds{}; if (state) state->GetDesc(&ds);
        if (!ds.DepthEnable || ds.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ZERO || ds.StencilEnable ||
            (ds.DepthFunc!=D3D11_COMPARISON_LESS && ds.DepthFunc!=D3D11_COMPARISON_LESS_EQUAL)) return false;
        D3D11_VIEWPORT viewport{}; UINT viewportCount=1; ctx->RSGetViewports(&viewportCount,&viewport);
        if (viewportCount!=1 || viewport.TopLeftX!=0 || viewport.TopLeftY!=0 || viewport.Width!=rows[33][0] ||
            viewport.Height!=rows[33][1] || viewport.MinDepth>=.999f || !identity.glow(dev,ctx,sampled)) return false;
        auto [proof,fresh]=positionProof.try_emplace(code.data(),false);
        if (fresh) proof->second=intrinsic(code);
        if (!proof->second) return false;
        ComPtr<ID3D11GeometryShader> gs; ctx->GSGetShader(&gs,nullptr,nullptr);
        ComPtr<ID3D11HullShader> hs; ctx->HSGetShader(&hs,nullptr,nullptr);
        ComPtr<ID3D11DomainShader> domain; ctx->DSGetShader(&domain,nullptr,nullptr);
        if (gs || hs || domain || hasPredication(ctx)) return false;
        ID3D11Buffer *so[D3D11_SO_BUFFER_SLOT_COUNT]{};
        ctx->SOGetTargets(D3D11_SO_BUFFER_SLOT_COUNT,so);
        bool occupied=false; for (auto *b:so) if (b) { occupied=true; b->Release(); }
        if (occupied) return false;
        if (!used) {
            static const Point empty[Capacity]{};
            const float black[4]{}; ctx->ClearRenderTargetView(atlas.rtv.Get(),black);
            ctx->UpdateSubresource(stream.Get(),0,nullptr,empty,0,0);
        }
        const UINT step=(triangles+TrianglesPerDraw-1)/TrianglesPerDraw;
        const UINT count=((triangles+step-1)/step)*4;
        struct {float view[16],projection[4]; UINT tile[4];} data{};
        std::memcpy(data.view,rows[3],64);
        data.projection[0]=rows[1][0]; data.projection[1]=rows[1][1]; data.projection[2]=sign; data.projection[3]=MaxDistance;
        data.tile[0]=used; data.tile[1]=Width; data.tile[2]=Height; data.tile[3]=step;
        ComPtr<ID3D11Buffer> oldCB; UINT first=0,length=0;
        ctx->GSGetConstantBuffers1(2,1,&oldCB,&first,&length);
        ComPtr<ID3D11RasterizerState> oldRaster; ctx->RSGetState(&oldRaster);
        ctx->UpdateSubresource(constants.Get(),0,nullptr,&data,0,0);
        UINT offset=used*sizeof(Point); ctx->SOSetTargets(1,stream.GetAddressOf(),&offset);
        D3D11_VIEWPORT captureViewport{0,0,float(Width),float(Height),0,1};
        ctx->RSSetState(raster.Get()); ctx->RSSetViewports(1,&captureViewport);
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(1,atlas.rtv.GetAddressOf(),nullptr,0,D3D11_KEEP_UNORDERED_ACCESS_VIEWS,nullptr,nullptr);
        ctx->OMSetBlendState(unblended.Get(),nullptr,~0u);
        ctx->GSSetConstantBuffers(2,1,constants.GetAddressOf()); ctx->GSSetShader(geometry.Get(),nullptr,0);
        draw.submit(ctx);
        ctx->SOSetTargets(0,nullptr,nullptr); ctx->GSSetShader(nullptr,nullptr,0);
        ctx->GSSetConstantBuffers1(2,1,oldCB.GetAddressOf(),&first,&length);
        ctx->RSSetState(oldRaster.Get()); ctx->RSSetViewports(1,&viewport);
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(1,&world,worldDepth,0,D3D11_KEEP_UNORDERED_ACCESS_VIEWS,nullptr,nullptr);
        ctx->OMSetBlendState(blend.Get(),factors,mask);
        batches.push_back({used,count,rt.SrcBlend==D3D11_BLEND_SRC_ALPHA}); used+=count;
        return true;
    }
    void finish(ID3D11DeviceContext1 *ctx) {
        readbacks.finish(used!=0,[ctx](const Packet &p){return completion(ctx,p);},[&](Packet &p) {
            UnpredicatedCopy scope{ctx};
            D3D11_BOX bytes{0,0,0,UINT(used*sizeof(Point)),1,1};
            ctx->CopySubresourceRegion(p.world.Get(),0,0,0,0,stream.Get(),0,&bytes);
            ctx->CopyResource(p.color.Get(),atlas.texture.Get()); ctx->End(p.ready.Get());
            p.batches.swap(batches);
        });
        used=0; batches.clear();
    }
    // Polling a query must not advance the light clock. Prefer the latest
    // completed packet and never replay an older packet after a newer one.
    bool sample(ID3D11DeviceContext1 *ctx,const char *map,const float *eye) {
        observeMap(map);
        const auto frame=readbacks.frame;
        if (sampledFrame==frame) return true;
        if (publishedFrame==frame) return false;
        lights.nextFrame();
        if (!readbacks.sample([ctx](const Packet &p){return completion(ctx,p);},
                              [&](const Packet &p){return read(ctx,p,eye);})) return false;
        sampledFrame=frame;
        return true;
    }
    void publish(ID3D11DeviceContext1 *ctx,const char *map,const float *eye,const std::vector<NorthlightLocalLights::Light> &fixed,
                 const NorthlightLocalLights::Light *native,unsigned nativeCount,NorthlightLocalLightSelection::Tracker &selection,
                 Clock::time_point now=Clock::now()) {
        sample(ctx,map,eye);
        const auto frame=readbacks.frame;
        if (publishedFrame==frame) return;
        const float elapsed=publishedFrame && publishedFrame+1==frame ? std::chrono::duration<float>(now-lastPublication).count() : 0.f;
        lastPublication=now; publishedFrame=frame;
        lights.publish(native,nativeCount,fixed,eye,selection,elapsed);
    }
};
}
