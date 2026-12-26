#pragma once
#include "d3d11_prelit.h"
#include "WorldNameMark.h"
#include "TextDepthMark.h"
#include "TextDepthMarkMS.h"
#include "WorldNameRestore.h"
#include "WorldNameRestoreMS.h"

namespace nl11 {
struct WorldNames {
    PrelitReceivers labels,text;
    Texture saved;
    D3D11_TEXTURE2D_DESC dims{};
    ComPtr<ID3D11PixelShader> mark,restore[2],textMark[2];
    ComPtr<ID3D11DepthStencilState> visible;
    ComPtr<ID3D11Buffer> display;
    bool debug=false,reportedVisible=false,pending=false;
    ComPtr<ID3D11Query> witness;
    UINT64 visibleSamples=0;

    bool init(ID3D11Device1 *dev) {
        D3D11_DEPTH_STENCIL_DESC depth{};depth.DepthEnable=TRUE;depth.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
        D3D11_BUFFER_DESC cb{};cb.ByteWidth=16;cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        return labels.init(dev) && text.init(dev) &&
            SUCCEEDED(dev->CreatePixelShader(bytes_TextDepthMark,sizeof bytes_TextDepthMark,nullptr,&textMark[0])) &&
            SUCCEEDED(dev->CreatePixelShader(bytes_TextDepthMarkMS,sizeof bytes_TextDepthMarkMS,nullptr,&textMark[1])) && SUCCEEDED(dev->CreateDepthStencilState(&depth,&visible)) &&
            SUCCEEDED(dev->CreateBuffer(&cb,nullptr,&display)) &&
            SUCCEEDED(dev->CreatePixelShader(bytes_WorldNameMark,sizeof bytes_WorldNameMark,nullptr,&mark)) &&
            SUCCEEDED(dev->CreatePixelShader(bytes_WorldNameRestore,sizeof bytes_WorldNameRestore,nullptr,&restore[0])) &&
            SUCCEEDED(dev->CreatePixelShader(bytes_WorldNameRestoreMS,sizeof bytes_WorldNameRestoreMS,nullptr,&restore[1]));
    }

    static bool matches(ID3D11DeviceContext *ctx,const float *wrow,ID3D11RenderTargetView *world,
                        ID3D11DepthStencilView *worldDepth,UINT width,UINT height) {
        if (!world || !worldDepth || !wrow || !std::all_of(wrow,wrow+4,[](float n){return std::isfinite(n);}) ||
            std::abs(wrow[0])+std::abs(wrow[1])+std::abs(wrow[2])<.001f) return false;
        return worldTarget(ctx,world,worldDepth,width,height);
    }
    static bool worldTarget(ID3D11DeviceContext *ctx,ID3D11RenderTargetView *world,
                            ID3D11DepthStencilView *worldDepth,UINT width,UINT height) {
        if (!world || !worldDepth) return false;
        ComPtr<ID3D11RenderTargetView> color;ComPtr<ID3D11DepthStencilView> depth;
        ctx->OMGetRenderTargets(1,&color,&depth);
        if (world!=color.Get() || worldDepth!=depth.Get()) return false;
        D3D11_VIEWPORT viewport{};UINT count=1;ctx->RSGetViewports(&count,&viewport);
        if (count!=1 || viewport.TopLeftX || viewport.TopLeftY || viewport.Width!=width || viewport.Height!=height) return false;
        ComPtr<ID3D11DepthStencilState> state;ctx->OMGetDepthStencilState(&state,nullptr);
        if (state) {
            D3D11_DEPTH_STENCIL_DESC z{};state->GetDesc(&z);
            if (!z.DepthEnable || !z.DepthWriteMask || z.StencilEnable ||
                (z.DepthFunc!=D3D11_COMPARISON_LESS && z.DepthFunc!=D3D11_COMPARISON_LESS_EQUAL)) return false;
        }
        ComPtr<ID3D11BlendState> blend;ctx->OMGetBlendState(&blend,nullptr,nullptr);
        if (!blend) return false;
        D3D11_BLEND_DESC bs{};blend->GetDesc(&bs);const auto &rt=bs.RenderTarget[0];
        return !bs.AlphaToCoverageEnable && rt.BlendEnable && (rt.RenderTargetWriteMask&7) &&
            rt.SrcBlend==D3D11_BLEND_SRC_ALPHA && rt.DestBlend==D3D11_BLEND_INV_SRC_ALPHA && rt.BlendOp==D3D11_BLEND_OP_ADD;
    }
    void capture(ID3D11Device1 *dev,ID3D11DeviceContext *ctx,const DrawCall &draw,
                 ID3D11RenderTargetView *world,ID3D11DepthStencilView *depth) {
        ComPtr<ID3D11PixelShader> native;ctx->PSGetShader(&native,nullptr,nullptr);
        ctx->PSSetShader(mark.Get(),nullptr,0);
        labels.observe(dev,ctx,draw,world,depth,false,true,false,true);
        ctx->PSSetShader(native.Get(),nullptr,0);
    }
    void captureText(ID3D11Device1 *dev,ID3D11DeviceContext *ctx,const DrawCall &draw,
                     ID3D11RenderTargetView *world,ID3D11DepthStencilView *depth) {
        text.frame();
        text.observe(dev,ctx,draw,world,depth,false,true,false,true);
        auto *coverage=text.view(world,depth);
        if (!coverage) return;
        ComPtr<ID3D11PixelShader> native;ctx->PSGetShader(&native,nullptr,nullptr);
        ComPtr<ID3D11ShaderResourceView> savedView;ctx->PSGetShaderResources(3,1,&savedView);
        ctx->PSSetShader(textMark[text.dims.SampleDesc.Count>1].Get(),nullptr,0);
        ctx->PSSetShaderResources(3,1,&coverage);
        labels.observe(dev,ctx,draw,world,depth,false,true,false,true);
        ctx->PSSetShaderResources(3,1,savedView.GetAddressOf());
        ctx->PSSetShader(native.Get(),nullptr,0);
    }
    bool snapshot(ID3D11Device1 *dev,ID3D11DeviceContext *ctx,ID3D11RenderTargetView *world,ID3D11DepthStencilView *depth) {
        if (!labels.view(world,depth)) return false;
        ComPtr<ID3D11Resource> res;world->GetResource(&res);ComPtr<ID3D11Texture2D> texture;
        if (FAILED(res.As(&texture))) return false;
        D3D11_TEXTURE2D_DESC next{};texture->GetDesc(&next);
        D3D11_RENDER_TARGET_VIEW_DESC view{};world->GetDesc(&view);
        if (next.MipLevels!=1 || next.ArraySize!=1) return false;
        if (!saved.srv || next.Width!=dims.Width || next.Height!=dims.Height || view.Format!=dims.Format ||
            next.SampleDesc.Count!=dims.SampleDesc.Count || next.SampleDesc.Quality!=dims.SampleDesc.Quality) {
            Texture replacement;
            if (!replacement.create(dev,next.Width,next.Height,view.Format,view.Format,next.SampleDesc,false)) return false;
            saved=std::move(replacement);dims=next;dims.Format=view.Format;
        }
        ctx->CopyResource(saved.texture.Get(),texture.Get());
        return true;
    }
    void finish(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,ID3D11RenderTargetView *world,
                ID3D11DepthStencilView *depth,bool final) {
        auto *mask=labels.view(world,depth);
        if (!mask || !saved.srv) return;
        ComPtr<ID3DDeviceContextState> previous;ctx->SwapDeviceContextState(renderer.state.Get(),&previous);ctx->ClearState();
        D3D11_VIEWPORT viewport{0,0,float(dims.Width),float(dims.Height),0,1};ctx->RSSetViewports(1,&viewport);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(renderer.vs.Get(),nullptr,0);ctx->PSSetShader(restore[dims.SampleDesc.Count>1].Get(),nullptr,0);
        const unsigned settings[]={unsigned(final && debug),0,0,0};ctx->UpdateSubresource(display.Get(),0,nullptr,settings,0,0);
        ctx->PSSetConstantBuffers(3,1,display.GetAddressOf());ID3D11ShaderResourceView *src[]={saved.srv.Get(),mask};
        ctx->PSSetShaderResources(2,2,src);ctx->OMSetDepthStencilState(visible.Get(),0);ctx->OMSetRenderTargets(1,&world,depth);
        if (pending && ctx->GetData(witness.Get(),&visibleSamples,sizeof visibleSamples,D3D11_ASYNC_GETDATA_DONOTFLUSH)==S_OK) pending=false;
        if (!witness && final) {D3D11_QUERY_DESC q{D3D11_QUERY_OCCLUSION,0};dev->CreateQuery(&q,&witness);}
        const bool measure=final && witness && !pending && !visibleSamples;
        if (measure) ctx->Begin(witness.Get());
        ctx->Draw(3,0);
        if (measure) {ctx->End(witness.Get());pending=true;}
        ctx->ClearState();ctx->SwapDeviceContextState(previous.Get(),nullptr);
    }
};
}
