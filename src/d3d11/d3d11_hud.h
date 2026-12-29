#pragma once
#include "HudEncoded.h"
#include "d3d11_family_profile.h"

namespace nl11 {
struct HdrHud {
    ComPtr<ID3D11PixelShader> encoded;
    bool init(ID3D11Device *d) {
        return SUCCEEDED(d->CreatePixelShader(bytes_HudEncoded,sizeof bytes_HudEncoded,nullptr,&encoded));
    }
    template<class Draw> bool draw(ID3D11DeviceContext1 *ctx,ID3D11RenderTargetView *world,
                                   ID3D11Resource *back,const Draw &call,FamilyProfile *costs=nullptr) const {
        ComPtr<ID3D11RenderTargetView> out,extra;
        ID3D11RenderTargetView *views[2]{};
        ctx->OMGetRenderTargets(2,views,nullptr); out.Attach(views[0]); extra.Attach(views[1]);
        if (!out || extra) return false;
        ComPtr<ID3D11Resource> dest; out->GetResource(&dest);
        if (dest.Get()!=back && out.Get()!=world) return false;
        ComPtr<ID3D11BlendState> blend; ctx->OMGetBlendState(&blend,nullptr,nullptr);
        if (blend) {
            D3D11_BLEND_DESC state; blend->GetDesc(&state);
            const auto &rt=state.RenderTarget[0];
            if (rt.BlendEnable) {
                if (rt.BlendOp!=D3D11_BLEND_OP_ADD ||
                    (rt.SrcBlend!=D3D11_BLEND_SRC_ALPHA && rt.SrcBlend!=D3D11_BLEND_ONE) ||
                    (rt.DestBlend!=D3D11_BLEND_INV_SRC_ALPHA && rt.DestBlend!=D3D11_BLEND_ONE && rt.DestBlend!=D3D11_BLEND_ZERO)) return false;
            }
        }
        D3D11_RENDER_TARGET_VIEW_DESC view; out->GetDesc(&view);
        if (view.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
            (view.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D && view.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2DMS)) return false;
        // The graded FP16 destination already uses the native UI transfer.
        // Leave the game's source factors, depth test and sample mask intact.
        FamilyPass timing(costs,CostFamily::Hdr,"Encoded HUD draws");
        ComPtr<ID3D11PixelShader> native;
        ctx->PSGetShader(&native,nullptr,nullptr);
        ctx->PSSetShader(encoded.Get(),nullptr,0);
        call.submit(ctx); ctx->PSSetShader(native.Get(),nullptr,0);
        return true;
    }
};
}
