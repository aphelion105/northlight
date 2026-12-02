#pragma once
#include "d3d11_prelit.h"
#include "d3d11_sky_emission.h"
#include "d3d11_spell_fog.h"
#include "QuestMarkerFog.h"

namespace nl11 {
struct QuestMarkers {
    struct Proof {
        uint64_t mesh;
        unsigned vertices,first,count;
        uint64_t texture;
        unsigned width,height,format,blend,tone;
    };
    struct Upload {uint64_t mesh;UINT stride,offset,instances;};
    static constexpr Proof proofs[]={
#include "d3d11_quest_markers_catalog.inl"
    };
    static constexpr GUID uploadTag={0xd5988f0f,0x0393,0x4ab3,{0x8c,0xa0,0x70,0x0b,0x2d,0xc3,0x39,0x96}};
    ComPtr<ID3D11GeometryShader> neutralFog;
    ComPtr<ID3D11BlendState> glowBlend;
    ComPtr<ID3D11BlendState> glowSource;
    unsigned reported=0;

    bool init(ID3D11Device *dev) {
        return SUCCEEDED(dev->CreateGeometryShader(bytes_QuestMarkerFog,sizeof bytes_QuestMarkerFog,nullptr,&neutralFog));
    }

    static uint64_t hashPositions(const unsigned char *data,unsigned stride,unsigned vertices) {
        uint64_t hash=14695981039346656037ull;
        for (unsigned v=0;v<vertices;++v)
            for (unsigned i=0;i<12;++i) hash=(hash^data[v*stride+i])*1099511628211ull;
        return hash;
    }
    static void upload(ID3D11Buffer *buffer,const D3D11_BUFFER_DESC &desc,const void *data,uint64_t offset,uint64_t size) {
        if (!(desc.BindFlags&D3D11_BIND_VERTEX_BUFFER) || !data || offset>=desc.ByteWidth) return;
        if (size==UINT64_MAX) size=desc.ByteWidth-offset;
        if (!size || size>desc.ByteWidth-offset) return;
        Upload previous{};UINT bytes=sizeof previous;
        if (SUCCEEDED(buffer->GetPrivateData(uploadTag,&bytes,&previous)) && offset+size>previous.offset)
            buffer->SetPrivateData(uploadTag,0,nullptr);
        for (unsigned stride:{48u,40u}) {
            uint64_t last=0;
            for (const auto &p:proofs) {
                if (p.mesh==last) continue;
                last=p.mesh;
                const auto block=p.vertices*stride;
                if (size%block || size/block>64 || hashPositions(static_cast<const unsigned char *>(data),stride,p.vertices)!=p.mesh) continue;
                const Upload proof{p.mesh,stride,UINT(offset),UINT(size/block)};
                buffer->SetPrivateData(uploadTag,sizeof proof,&proof);
                return;
            }
        }
    }
    static bool matches(const Proof &p,const Upload &upload,const DrawCall &draw,const SkyEmission::Identity &texture) {
        return p.mesh==upload.mesh && p.first*upload.instances==draw.first && p.count==draw.count && p.texture==texture.hash &&
               p.width==texture.w && p.height==texture.h && p.format==texture.format;
    }
    static bool blendMatches(unsigned mode,const D3D11_RENDER_TARGET_BLEND_DESC &rt) {
        if ((rt.RenderTargetWriteMask&7)!=7) return false;
        // The native fading passes also submit opaque and keyed materials with straight alpha.
        if (!rt.BlendEnable) return mode<=1;
        return (mode<=2 || mode==4) && rt.BlendOp==D3D11_BLEND_OP_ADD && rt.SrcBlend==D3D11_BLEND_SRC_ALPHA &&
            rt.DestBlend==(mode<=2?D3D11_BLEND_INV_SRC_ALPHA:D3D11_BLEND_ONE);
    }

    unsigned draw(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,const DrawCall &call,ID3D11RenderTargetView *world,
                  ID3D11DepthStencilView *worldDepth,UINT width,UINT height,const float *range,SkyEmission &textures,
                  SpellFog &fog,SpellFog::Variant *variant,PrelitReceivers *prelit,bool replayable) {
        if (!call.indexed || call.instances!=1 || call.firstInstance || call.base || !call.count || call.count>4608) return 0;
        ComPtr<ID3D11Buffer> vertices;UINT stride=0,offset=0;
        ctx->IAGetVertexBuffers(0,1,&vertices,&stride,&offset);
        Upload upload{};UINT bytes=sizeof upload;
        if (!vertices || FAILED(vertices->GetPrivateData(uploadTag,&bytes,&upload)) || stride!=upload.stride || offset!=upload.offset) return 0;
        const auto batch=[&](const Proof &p){return p.mesh==upload.mesh && p.first*upload.instances==call.first && p.count==call.count;};
        if (std::none_of(std::begin(proofs),std::end(proofs),batch)) return 0;
        D3D11_PRIMITIVE_TOPOLOGY topology{};
        ctx->IAGetPrimitiveTopology(&topology);
        D3D11_VIEWPORT viewport{};UINT count=1;ctx->RSGetViewports(&count,&viewport);
        if (topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST || count!=1 || viewport.TopLeftX || viewport.TopLeftY ||
            viewport.Width!=width || viewport.Height!=height || viewport.MinDepth!=range[0] || viewport.MaxDepth!=range[2]) return 0;
        ComPtr<ID3D11DepthStencilView> depth;
        ID3D11RenderTargetView *targets[8]{};
        ctx->OMGetRenderTargets(8,targets,&depth);
        bool worldTarget=targets[0]==world && depth.Get()==worldDepth;
        for (unsigned i=0;i<8;++i) if (targets[i]) {worldTarget&=i==0;targets[i]->Release();}
        if (!worldTarget) return 0;
        ComPtr<ID3D11GeometryShader> gs;
        ComPtr<ID3D11HullShader> hs;
        ComPtr<ID3D11DomainShader> ds;
        ComPtr<ID3D11Predicate> predicate;
        ctx->GSGetShader(&gs,nullptr,nullptr);ctx->HSGetShader(&hs,nullptr,nullptr);ctx->DSGetShader(&ds,nullptr,nullptr);
        ctx->GetPredication(&predicate,nullptr);
        if (gs || hs || ds || predicate) return 0;
        ID3D11Buffer *stream[4]{};ctx->SOGetTargets(4,stream);
        bool hasStream=false;
        for (auto *buffer:stream) if (buffer) {buffer->Release();hasStream=true;}
        if (hasStream) return 0;
        ComPtr<ID3D11BlendState> blend;float factor[4];UINT samples=0;
        ctx->OMGetBlendState(&blend,factor,&samples);
        D3D11_BLEND_DESC bs{};
        if (blend) blend->GetDesc(&bs); else bs.RenderTarget[0].RenderTargetWriteMask=15;
        if (bs.AlphaToCoverageEnable || !samples) return 0;
        ComPtr<ID3D11ShaderResourceView> view;
        ctx->PSGetShaderResources(0,1,&view);
        const auto image=textures.identify(dev,ctx,view.Get());
        const auto *proof=std::find_if(std::begin(proofs),std::end(proofs),[&](const Proof &p){
            return matches(p,upload,call,image) && blendMatches(p.blend,bs.RenderTarget[0]);
        });
        if (proof==std::end(proofs)) return 0;
        if (prelit && variant && replayable) {
            SpellFog::Binding label;
            if (fog.bind(dev,ctx,*variant,bs.RenderTarget[0].BlendEnable?-5:-4,label))
                prelit->observe(dev,ctx,call,world,worldDepth,false,true,false,true);
        }
        ctx->GSSetShader(neutralFog.Get(),nullptr,0);
        SpellFog::Binding tone;
        bool changed=proof->tone>1 && variant && fog.bind(dev,ctx,*variant,-int(proof->tone),tone);
        const bool additive=changed && proof->tone==3 && proof->blend==2;
        if (additive) {
            if (glowSource!=blend) {
                glowSource=blend;glowBlend.Reset();bs.RenderTarget[0].DestBlend=D3D11_BLEND_ONE;
                dev->CreateBlendState(&bs,&glowBlend);
            }
            if (glowBlend) ctx->OMSetBlendState(glowBlend.Get(),factor,samples);
        }
        call.submitNative(ctx);
        if (additive && glowBlend) ctx->OMSetBlendState(blend.Get(),factor,samples);
        ctx->GSSetShader(nullptr,nullptr,0);
        return changed?proof->tone:1;
    }
};
}
