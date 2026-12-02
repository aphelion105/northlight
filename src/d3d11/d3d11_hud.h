#pragma once
#include "HudBegin.h"
#include "HudEnd.h"
#include "HudBeginMS.h"
#include "HudEndMS.h"
#include "HudStraight.h"
#include "HudPremultiplied.h"

namespace nl11 {
struct HdrHud {
    ComPtr<ID3D11PixelShader> begin[2],end[2],straight,premultiplied;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11Resource> resource;
    Texture copy;
    D3D11_TEXTURE2D_DESC desc{};
    bool init(ID3D11Device *d) {
        auto shader=[&](auto &out,const auto &bytes){return SUCCEEDED(d->CreatePixelShader(bytes,sizeof bytes,nullptr,&out));};
        return shader(begin[0],bytes_HudBegin) && shader(begin[1],bytes_HudBeginMS) &&
            shader(end[0],bytes_HudEnd) && shader(end[1],bytes_HudEndMS) &&
            shader(straight,bytes_HudStraight) && shader(premultiplied,bytes_HudPremultiplied);
    }
    void transfer(ID3D11DeviceContext1 *ctx,Contact &renderer,bool opening) {
        ComPtr<ID3DDeviceContextState> previous;
        ctx->SwapDeviceContextState(renderer.state.Get(),&previous); ctx->ClearState();
        const bool ms=desc.SampleDesc.Count>1;
        ctx->CopyResource(copy.texture.Get(),resource.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
        ctx->PSSetShader(opening?begin[ms].Get():end[ms].Get(),nullptr,0);
        ctx->PSSetShaderResources(ms?1:0,1,copy.srv.GetAddressOf());
        D3D11_VIEWPORT vp{0,0,float(desc.Width),float(desc.Height),0,1};
        ctx->RSSetViewports(1,&vp); ctx->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
        ctx->Draw(3,0); ctx->ClearState(); ctx->SwapDeviceContextState(previous.Get(),nullptr);
    }
    void finish(ID3D11DeviceContext1 *ctx,Contact &renderer) {
        if (target) { transfer(ctx,renderer,false); target.Reset(); resource.Reset(); }
    }
    template<class Draw> bool draw(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,
            ID3D11RenderTargetView *world,ID3D11Resource *back,const Draw &call) {
        ComPtr<ID3D11RenderTargetView> out,extra;
        ID3D11RenderTargetView *views[2]{};
        ctx->OMGetRenderTargets(2,views,nullptr); out.Attach(views[0]); extra.Attach(views[1]);
        if (!out || extra) return false;
        ComPtr<ID3D11Resource> dest; out->GetResource(&dest);
        if (dest.Get()!=back && out.Get()!=world) return false;
        ComPtr<ID3D11BlendState> blend; ctx->OMGetBlendState(&blend,nullptr,nullptr);
        bool premult=false;
        if (blend) {
            D3D11_BLEND_DESC state; blend->GetDesc(&state);
            const auto &rt=state.RenderTarget[0];
            if (rt.BlendEnable) {
                if (rt.BlendOp!=D3D11_BLEND_OP_ADD ||
                    (rt.SrcBlend!=D3D11_BLEND_SRC_ALPHA && rt.SrcBlend!=D3D11_BLEND_ONE) ||
                    (rt.DestBlend!=D3D11_BLEND_INV_SRC_ALPHA && rt.DestBlend!=D3D11_BLEND_ONE && rt.DestBlend!=D3D11_BLEND_ZERO)) return false;
                premult=rt.SrcBlend==D3D11_BLEND_ONE && rt.DestBlend==D3D11_BLEND_INV_SRC_ALPHA;
            }
        }
        if (out!=target) {
            finish(ctx,renderer);
            D3D11_RENDER_TARGET_VIEW_DESC view; out->GetDesc(&view);
            if (view.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
                (view.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D && view.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2DMS)) return false;
            ComPtr<ID3D11Texture2D> tex; if (FAILED(dest.As(&tex))) return false;
            D3D11_TEXTURE2D_DESC next; tex->GetDesc(&next);
            if (next.MipLevels!=1 || next.ArraySize!=1) return false;
            if (!copy.srv || next.Width!=desc.Width || next.Height!=desc.Height ||
                next.SampleDesc.Count!=desc.SampleDesc.Count || next.SampleDesc.Quality!=desc.SampleDesc.Quality) {
                Texture replacement;
                if (!replacement.create(dev,next.Width,next.Height,view.Format,view.Format,next.SampleDesc,false)) return false;
                copy=std::move(replacement); desc=next;
            }
            resource=dest; target=out; transfer(ctx,renderer,true);
        }
        ComPtr<ID3D11PixelShader> native;
        ctx->PSGetShader(&native,nullptr,nullptr);
        ctx->PSSetShader(premult?premultiplied.Get():straight.Get(),nullptr,0);
        call.submit(ctx); ctx->PSSetShader(native.Get(),nullptr,0);
        return true;
    }
};
}
