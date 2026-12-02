#pragma once
#include "d3d11_actor.h"
#include "../world/receiver_light_bank.h"

namespace nl11 {
enum class ReceiverKind { Ordinary, BakedWmo, RigidRoom };
inline ReceiverKind receiverKind(uint64_t signature) {
    switch (signature) {
#include "d3d11_prelit_ids.inl"
    default:return ReceiverKind::Ordinary;
    }
}

struct PrelitReceivers {
    static constexpr auto format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    ComPtr<ID3D11BlendState> coverage[2];
    ComPtr<ID3D11DepthStencilState> readDepth[8];
    Texture mask,rigidMask;
    D3D11_TEXTURE2D_DESC dims{};
    ID3D11RenderTargetView *recordColor=nullptr;
    ID3D11DepthStencilView *recordDepth=nullptr;
    bool active=false,invalid=false,rigidActive=false,questActive=false;
    unsigned marked=0;

    static bool replayable(const void *code,size_t size) {
        ComPtr<ID3D11ShaderReflection> reflection;
        D3D11_SHADER_DESC desc{};
        if (FAILED(D3DReflect(code,size,IID_PPV_ARGS(&reflection))) || FAILED(reflection->GetDesc(&desc))) return false;
        for (UINT i=0;i<desc.BoundResources;++i) {
            D3D11_SHADER_INPUT_BIND_DESC resource{};
            if (FAILED(reflection->GetResourceBindingDesc(i,&resource))) return false;
            switch (resource.Type) {
            case D3D_SIT_UAV_RWTYPED: case D3D_SIT_UAV_RWSTRUCTURED: case D3D_SIT_UAV_RWBYTEADDRESS:
            case D3D_SIT_UAV_APPEND_STRUCTURED: case D3D_SIT_UAV_CONSUME_STRUCTURED: case D3D_SIT_UAV_RWSTRUCTURED_WITH_COUNTER:
                return false;
            default: break;
            }
        }
        for (UINT i=0;i<desc.OutputParameters;++i) {
            D3D11_SIGNATURE_PARAMETER_DESC output{};
            if (SUCCEEDED(reflection->GetOutputParameterDesc(i,&output)) && !_stricmp(output.SemanticName,"SV_Target") &&
                !output.SemanticIndex && output.ComponentType==D3D_REGISTER_COMPONENT_FLOAT32 && (output.Mask&7)==7) return true;
        }
        return false;
    }

    bool init(ID3D11Device1 *dev) {
        D3D11_BLEND_DESC blend{};
        auto &target=blend.RenderTarget[0];target.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        target.SrcBlend=target.SrcBlendAlpha=target.DestBlend=target.DestBlendAlpha=D3D11_BLEND_ZERO;
        target.BlendOp=target.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        for (unsigned i=0;i<2;++i) {
            target.BlendEnable=!i;
            if (FAILED(dev->CreateBlendState(&blend,&coverage[i]))) return false;
        }
        return true;
    }
    void frame() {active=invalid=rigidActive=questActive=false;marked=0;recordColor=nullptr;recordDepth=nullptr;}
    void invalidate() {if (active) invalid=true;}
    bool prepare(ID3D11Device1 *dev,ID3D11DepthStencilView *worldDepth) {
        D3D11_DEPTH_STENCIL_VIEW_DESC view{};worldDepth->GetDesc(&view);
        if (view.Flags || (view.ViewDimension!=D3D11_DSV_DIMENSION_TEXTURE2DMS &&
            (view.ViewDimension!=D3D11_DSV_DIMENSION_TEXTURE2D || view.Texture2D.MipSlice))) return false;
        ComPtr<ID3D11Texture2D> texture;ComPtr<ID3D11Resource> res;worldDepth->GetResource(&res);
        if (FAILED(res.As(&texture))) return false;
        D3D11_TEXTURE2D_DESC next{};texture->GetDesc(&next);
        if (next.ArraySize!=1 || next.SampleDesc.Count>8) return false;
        if (mask.srv && dims.Width==next.Width && dims.Height==next.Height && dims.SampleDesc.Count==next.SampleDesc.Count &&
            dims.SampleDesc.Quality==next.SampleDesc.Quality) return true;
        Texture tex;
        if (!tex.create(dev,next.Width,next.Height,format,format,next.SampleDesc,true)) return false;
        mask=std::move(tex);rigidMask={};dims=next;return true;
    }
    void observe(ID3D11Device1 *dev,ID3D11DeviceContext *ctx,const DrawCall &call,ID3D11RenderTargetView *world,
                 ID3D11DepthStencilView *worldDepth,bool authored,bool replayable,bool rigid=false,bool quest=false) {
        if (active && (recordColor!=world || recordDepth!=worldDepth)) frame();
        if (invalid || !call.count || !call.instances || (!authored && !active && !quest)) return;
        ID3D11RenderTargetView *views[8]{};
        ComPtr<ID3D11DepthStencilView> depth;
        ctx->OMGetRenderTargets(8,views,&depth);
        bool extra=false;
        const bool same=views[0]==world;
        for (unsigned i=0;i<8;++i) if (views[i]) {extra|=i!=0;views[i]->Release();}
        if (depth.Get()!=worldDepth) return;
        ComPtr<ID3D11DepthStencilState> state;
        UINT stencil=0;ctx->OMGetDepthStencilState(&state,&stencil);
        D3D11_DEPTH_STENCIL_DESC z{};
        if (state) state->GetDesc(&z);
        else {z.DepthEnable=TRUE;z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;z.DepthFunc=D3D11_COMPARISON_LESS;}
        const bool writesDepth=z.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ZERO;
        if (!z.DepthEnable || (!z.DepthWriteMask && !quest)) return;
        if (!same || extra || !replayable || z.StencilEnable || z.DepthFunc<D3D11_COMPARISON_NEVER || z.DepthFunc>D3D11_COMPARISON_ALWAYS) {
            invalidate();return;
        }
        ComPtr<ID3D11BlendState> blend;
        float factor[4];UINT samples;ctx->OMGetBlendState(&blend,factor,&samples);
        if (blend) {
            D3D11_BLEND_DESC blendDesc{};blend->GetDesc(&blendDesc);
            const auto &rt=blendDesc.RenderTarget[0];
            if (!(rt.RenderTargetWriteMask&7) || !samples) return;
            if (blendDesc.AlphaToCoverageEnable) {invalidate();return;}
            authored=authored && !rt.BlendEnable && (rt.RenderTargetWriteMask&7)==7;
        }
        if (!authored && !active && !quest) return;
        ComPtr<ID3D11GeometryShader> geometry;ctx->GSGetShader(&geometry,nullptr,nullptr);
        if (geometry && !quest) {invalidate();return;}
        auto &read=readDepth[unsigned(z.DepthFunc)-1];
        if (!read) {
            z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
            if (FAILED(dev->CreateDepthStencilState(&z,&read))) {invalidate();return;}
        }
        if (!active) {
            if (!prepare(dev,worldDepth)) return;
            const float zero[4]{};ctx->ClearRenderTargetView(mask.rtv.Get(),zero);
            active=true;recordColor=world;recordDepth=worldDepth;
        }
        // Use the final native coverage before its depth commit. Every later opaque
        // owner updates the same private labels, including an equal-depth overwrite.
        ctx->OMSetDepthStencilState(read.Get(),0);
        const auto replay=[&](Texture &target,bool label) {
            ctx->OMSetRenderTargets(1,target.rtv.GetAddressOf(),worldDepth);
            ctx->OMSetBlendState(coverage[label].Get(),nullptr,samples);
            call.submitNative(ctx);
        };
        rigid=authored && rigid;
        if (rigid && !rigidActive) {
            if (rigidMask.rtv || rigidMask.create(dev,dims.Width,dims.Height,format,format,dims.SampleDesc,true)) {
                const float zero[4]{};ctx->ClearRenderTargetView(rigidMask.rtv.Get(),zero);
                rigidActive=true;
            } else authored=false;
        }
        replay(mask,authored || quest);
        if (rigidActive && (!quest || writesDepth)) replay(rigidMask,rigid);
        ctx->OMSetRenderTargets(1,&world,worldDepth);
        ctx->OMSetDepthStencilState(state.Get(),stencil);
        ctx->OMSetBlendState(blend.Get(),factor,samples);
        marked+=unsigned(authored);
        questActive|=quest;
    }
    ID3D11ShaderResourceView *view(ID3D11RenderTargetView *world,ID3D11DepthStencilView *depth) const {
        return active && !invalid && world==recordColor && depth==recordDepth?mask.srv.Get():nullptr;
    }
};
}
