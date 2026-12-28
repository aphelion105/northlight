#pragma once
#include "d3d11_contact.h"
#include "d3d11_sky_emission.h"
#include "HdrWorldEmission.h"
#include "HdrWorldEmissionMS.h"
#include "HdrWorldAlphaEmission.h"
#include "HdrWorldAlphaEmissionMS.h"

namespace nl11 {
struct WorldEmission {
    ComPtr<ID3D11PixelShader> shader[2];
    ComPtr<ID3D11PixelShader> alphaShader[2];
    ComPtr<ID3D11BlendState> captureAlpha[2][2],outputAlpha[16];
    ComPtr<ID3D11BlendState> captureOpacity[2][16];
    D3D11_TEXTURE2D_DESC desc{};
    Texture before,after;

    bool init(ID3D11Device *dev) {
        return SUCCEEDED(dev->CreatePixelShader(bytes_HdrWorldEmission,sizeof bytes_HdrWorldEmission,nullptr,&shader[0])) &&
               SUCCEEDED(dev->CreatePixelShader(bytes_HdrWorldEmissionMS,sizeof bytes_HdrWorldEmissionMS,nullptr,&shader[1])) &&
               SUCCEEDED(dev->CreatePixelShader(bytes_HdrWorldAlphaEmission,sizeof bytes_HdrWorldAlphaEmission,nullptr,&alphaShader[0])) &&
               SUCCEEDED(dev->CreatePixelShader(bytes_HdrWorldAlphaEmissionMS,sizeof bytes_HdrWorldAlphaEmissionMS,nullptr,&alphaShader[1]));
    }
    bool prepareAlpha(ID3D11Device *dev,const D3D11_BLEND_DESC &native,bool squared,
                      ID3D11BlendState **capture,ID3D11BlendState **output) {
        const auto &rt=native.RenderTarget[0];
        const auto nativeMask=rt.RenderTargetWriteMask&D3D11_COLOR_WRITE_ENABLE_ALL;
        auto mask=nativeMask;
        if (mask&D3D11_COLOR_WRITE_ENABLE_ALPHA) {
            if (rt.BlendOpAlpha!=D3D11_BLEND_OP_ADD) return false;
            if (squared || (rt.SrcBlendAlpha==D3D11_BLEND_ZERO && rt.DestBlendAlpha==D3D11_BLEND_ONE))
                mask&=~D3D11_COLOR_WRITE_ENABLE_ALPHA;
            else if (rt.SrcBlendAlpha!=D3D11_BLEND_ONE || rt.DestBlendAlpha!=D3D11_BLEND_INV_SRC_ALPHA)
                return false;
        }
        const bool coverage=native.AlphaToCoverageEnable!=FALSE;
        auto &source=squared?captureOpacity[coverage][nativeMask]:captureAlpha[coverage][rt.SrcBlend==D3D11_BLEND_SRC_ALPHA];
        auto &dest=outputAlpha[mask];
        if (!source) {
            D3D11_BLEND_DESC blend{}; blend.AlphaToCoverageEnable=native.AlphaToCoverageEnable;
            if (squared) {blend.IndependentBlendEnable=TRUE; blend.RenderTarget[0]=rt;}
            auto &layer=blend.RenderTarget[squared?1:0]; layer=rt;
            layer.BlendOpAlpha=D3D11_BLEND_OP_ADD; layer.SrcBlendAlpha=D3D11_BLEND_ONE; layer.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
            layer.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
            if (FAILED(dev->CreateBlendState(&blend,&source))) return false;
        }
        if (!dest) {
            D3D11_BLEND_DESC blend{}; blend.RenderTarget[0].RenderTargetWriteMask=mask;
            if (FAILED(dev->CreateBlendState(&blend,&dest))) return false;
        }
        *capture=source.Get(); *output=dest.Get();
        return true;
    }
    bool source(ID3D11Device *dev,ID3D11DeviceContext *ctx,SkyEmission &identity) {
        for (UINT slot:{0u,1u}) {
            ComPtr<ID3D11ShaderResourceView> view;
            ctx->PSGetShaderResources(slot,1,&view);
            const auto kind=identity.identify(dev,ctx,view.Get()).kind;
            if ((kind&NorthlightEmission::Glow) && !(kind&NorthlightEmission::SkyLightning)) return true;
        }
        return false;
    }
    struct NoOpacity { ID3D11PixelShader *operator()() const { return nullptr; } };
    template<class Draw,class Opacity=NoOpacity> bool draw(ID3D11Device *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,
                                    ID3D11RenderTargetView *world,ID3D11DepthStencilView *worldDepth,
                                    SkyEmission &identity,const Draw &call,Opacity lookup={},bool *nativeSquaredDraw=nullptr) {
        if (!shader[0] || !shader[1] || !world || !worldDepth || !identity.catalog.size()) return false;
        ComPtr<ID3D11BlendState> blend;
        float factor[4]; UINT sampleMask;
        ctx->OMGetBlendState(&blend,factor,&sampleMask);
        if (!blend) return false;
        D3D11_BLEND_DESC bs{}; blend->GetDesc(&bs);
        const auto &rt=bs.RenderTarget[0];
        const bool alpha=rt.DestBlend==D3D11_BLEND_INV_SRC_ALPHA;
        const bool squared=alpha && (rt.RenderTargetWriteMask&D3D11_COLOR_WRITE_ENABLE_ALPHA) &&
            rt.SrcBlend==D3D11_BLEND_SRC_ALPHA && rt.SrcBlendAlpha==D3D11_BLEND_SRC_ALPHA &&
            rt.DestBlendAlpha==D3D11_BLEND_INV_SRC_ALPHA && rt.BlendOpAlpha==D3D11_BLEND_OP_ADD;
        if (!rt.BlendEnable || rt.BlendOp!=D3D11_BLEND_OP_ADD || (!alpha && rt.DestBlend!=D3D11_BLEND_ONE) ||
            (rt.SrcBlend!=D3D11_BLEND_ONE && rt.SrcBlend!=D3D11_BLEND_SRC_ALPHA) || !(rt.RenderTargetWriteMask&7)) return false;
        ComPtr<ID3D11RenderTargetView> color;
        ID3D11RenderTargetView *views[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
        ComPtr<ID3D11DepthStencilView> depth;
        ctx->OMGetRenderTargets(UINT(std::size(views)),views,&depth); color.Attach(views[0]);
        bool extra=false;
        for (unsigned i=1;i<std::size(views);++i) if (views[i]) {extra=true; views[i]->Release();}
        if (color.Get()!=world || depth.Get()!=worldDepth || extra) return false;
        D3D11_VIEWPORT viewport{}; UINT count=1;
        ctx->RSGetViewports(&count,&viewport);
        if (count!=1 || viewport.MinDepth>=.999f) return false;

        ComPtr<ID3D11Resource> target; world->GetResource(&target);
        ComPtr<ID3D11Texture2D> tex;
        if (FAILED(target.As(&tex))) return false;
        D3D11_TEXTURE2D_DESC next{}; tex->GetDesc(&next);
        constexpr auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
        if (next.Format!=fmt || next.MipLevels!=1 || next.ArraySize!=1 || !source(dev,ctx,identity)) return false;
        ID3D11PixelShader *opacity=nullptr;
        if (squared) {
            ComPtr<ID3D11UnorderedAccessView> occupied;
            ctx->OMGetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,1,1,&occupied);
            if (occupied || !(opacity=lookup())) return false;
        }
        ID3D11BlendState *capture=nullptr,*output=nullptr;
        if (alpha && (!alphaShader[0] || !alphaShader[1] || !prepareAlpha(dev,bs,squared,&capture,&output))) return false;
        FamilyPass timing(renderer.costs.get(),CostFamily::Hdr,"World emission");
        if (desc.Width!=next.Width || desc.Height!=next.Height || desc.SampleDesc.Count!=next.SampleDesc.Count ||
            desc.SampleDesc.Quality!=next.SampleDesc.Quality) {
            Texture saved,drawn;
            if (!saved.create(dev,next.Width,next.Height,fmt,fmt,next.SampleDesc,false) ||
                !drawn.create(dev,next.Width,next.Height,fmt,fmt,next.SampleDesc,true)) return false;
            before=std::move(saved); after=std::move(drawn); desc=next;
        }
        ctx->CopyResource(before.texture.Get(),target.Get());
        ComPtr<ID3D11PixelShader> nativePixel;
        ComPtr<ID3D11Buffer> nativeFog;
        UINT fogStart=0,fogCount=0;
        bool replacePixel=false;
        if (alpha) {
            const float clear[4]{}; ctx->ClearRenderTargetView(after.rtv.Get(),clear);
            if (squared) {
                ID3D11RenderTargetView *layers[]={world,after.rtv.Get()};
                ctx->OMSetRenderTargetsAndUnorderedAccessViews(2,layers,depth.Get(),0,D3D11_KEEP_UNORDERED_ACCESS_VIEWS,nullptr,nullptr);
                ctx->PSGetShader(&nativePixel,nullptr,nullptr);
                replacePixel=nativePixel.Get()!=opacity;
                if (replacePixel) {
                    // This derivative also supports SpellFog. A native draw has no medium.
                    ctx->PSGetConstantBuffers1(13,1,&nativeFog,&fogStart,&fogCount);
                    ID3D11Buffer *none=nullptr; ctx->PSSetConstantBuffers(13,1,&none);
                    ctx->PSSetShader(opacity,nullptr,0);
                }
            } else ctx->OMSetRenderTargets(1,after.rtv.GetAddressOf(),depth.Get());
            ctx->OMSetBlendState(capture,factor,sampleMask);
        }
        call.submit(ctx);
        if (alpha) {
            if (squared) ctx->OMSetRenderTargetsAndUnorderedAccessViews(1,&world,depth.Get(),0,D3D11_KEEP_UNORDERED_ACCESS_VIEWS,nullptr,nullptr);
            else ctx->OMSetRenderTargets(1,&world,depth.Get());
            ctx->OMSetBlendState(blend.Get(),factor,sampleMask);
        }
        if (replacePixel) {
            ctx->PSSetShader(nativePixel.Get(),nullptr,0);
            ctx->PSSetConstantBuffers1(13,1,nativeFog.GetAddressOf(),&fogStart,&fogCount);
        }
        ComPtr<ID3DDeviceContextState> previous;
        ctx->SwapDeviceContextState(renderer.state.Get(),&previous); ctx->ClearState();
        if (!alpha) ctx->CopyResource(after.texture.Get(),target.Get());
        const bool ms=desc.SampleDesc.Count>1;
        ID3D11ShaderResourceView *images[]={before.srv.Get(),after.srv.Get()};
        ctx->PSSetShaderResources(ms?2:0,2,images);
        ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
        ctx->PSSetShader((alpha?alphaShader[ms]:shader[ms]).Get(),nullptr,0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D11_VIEWPORT full{0,0,float(desc.Width),float(desc.Height),0,1};
        if (alpha) ctx->OMSetBlendState(output,nullptr,~0u);
        ctx->RSSetViewports(1,&full); ctx->OMSetRenderTargets(1,&world,nullptr); ctx->Draw(3,0);
        ctx->ClearState(); ctx->SwapDeviceContextState(previous.Get(),nullptr);
        if (nativeSquaredDraw) *nativeSquaredDraw=squared;
        return true;
    }
};
}
