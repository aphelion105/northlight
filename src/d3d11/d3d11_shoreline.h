#pragma once
#include "d3d11_actor.h"
#include "d3d11_water_program.h"
#include "TideglassShore.h"
#include "TideglassShoreMS.h"
#include "TideglassShorePuddles.h"

namespace nl11 {
struct Shoreline {
    WaterProgram single,multi,puddles;
    ComPtr<ID3D11BlendState> over;
    Texture terrainDepth;
    ComPtr<ID3D11DepthStencilView> surface;
    D3D11_TEXTURE2D_DESC dims{};
    ID3D11RenderTargetView *frameColor=nullptr;
    ID3D11DepthStencilView *frameDepth=nullptr;
    bool captured=false,dryDrawn=false;
    float seconds=-1;

    bool init(ID3D11Device *dev) {
        if (!single.init(dev,bytes_TideglassShore) || !multi.init(dev,bytes_TideglassShoreMS) ||
            !puddles.init(dev,bytes_TideglassShorePuddles)) return false;
        D3D11_BLEND_DESC blend{};
        auto &rt=blend.RenderTarget[0];
        rt.BlendEnable=TRUE;
        rt.SrcBlend=rt.SrcBlendAlpha=D3D11_BLEND_ONE;
        rt.DestBlend=rt.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED|D3D11_COLOR_WRITE_ENABLE_GREEN|D3D11_COLOR_WRITE_ENABLE_BLUE;
        return SUCCEEDED(dev->CreateBlendState(&blend,&over));
    }
    void frame() {
        frameColor=nullptr;frameDepth=nullptr;
        captured=dryDrawn=false;
        seconds=-1;
    }
    bool matches(ID3D11RenderTargetView *color,ID3D11DepthStencilView *depth) const {
        return surface && color==frameColor && depth==frameDepth && color && depth;
    }
    bool prepare(ID3D11Device *dev,ID3D11DeviceContext *ctx,ID3D11RenderTargetView *color,ID3D11DepthStencilView *depth) {
        if (matches(color,depth)) return true;
        frame();
        D3D11_DEPTH_STENCIL_VIEW_DESC ds{};
        depth->GetDesc(&ds);
        if (ds.Flags || (ds.ViewDimension!=D3D11_DSV_DIMENSION_TEXTURE2DMS &&
            (ds.ViewDimension!=D3D11_DSV_DIMENSION_TEXTURE2D || ds.Texture2D.MipSlice))) return false;
        ComPtr<ID3D11Resource> resource;depth->GetResource(&resource);
        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(resource.As(&texture))) return false;
        D3D11_TEXTURE2D_DESC next{};texture->GetDesc(&next);
        if (next.ArraySize!=1 || next.MipLevels!=1) return false;
        if (!surface || dims.Width!=next.Width || dims.Height!=next.Height || dims.Format!=next.Format ||
            dims.SampleDesc.Count!=next.SampleDesc.Count || dims.SampleDesc.Quality!=next.SampleDesc.Quality) {
            DXGI_FORMAT storage,view;
            Texture fresh;
            ComPtr<ID3D11DepthStencilView> dsv;
            if (!Targets::depthFormats(ds.Format,storage,view) ||
                !fresh.create(dev,next.Width,next.Height,storage,view,next.SampleDesc,false,true) ||
                FAILED(dev->CreateDepthStencilView(fresh.texture.Get(),&ds,&dsv))) return false;
            terrainDepth=std::move(fresh);surface=std::move(dsv);dims=next;
        }
        ctx->ClearDepthStencilView(surface.Get(),D3D11_CLEAR_DEPTH,1,0);
        frameColor=color;frameDepth=depth;
        return true;
    }

    // Replay only opaque landscape with the native vertex transform and rasterizer.
    // The later equality test uses the final opaque depth, including all actors and props.
    void record(ID3D11Device *dev,ID3D11DeviceContext *ctx,const DrawCall &draw,
                ID3D11RenderTargetView *color,ID3D11DepthStencilView *depth,const float (*world)[4]) {
        D3D11_VIEWPORT viewport{};
        ComPtr<ID3D11DepthStencilState> state;
        UINT stencil=0;
        if (!over || !color || !depth || !opaqueActorDraw(ctx,color,depth,world,viewport,state,stencil) ||
            !prepare(dev,ctx,color,depth)) return;
        ComPtr<ID3D11PixelShader> pixel;ctx->PSGetShader(&pixel,nullptr,nullptr);
        ctx->OMSetRenderTargets(0,nullptr,surface.Get());
        ctx->OMSetDepthStencilState(nullptr,0);
        ctx->PSSetShader(nullptr,nullptr,0);
        draw.submitNative(ctx);
        ctx->PSSetShader(pixel.Get(),nullptr,0);
        ctx->OMSetDepthStencilState(state.Get(),stencil);
        ctx->OMSetRenderTargets(1,&color,depth);
    }

    void draw(ID3D11DeviceContext *ctx,ID3D11RenderTargetView *color,ID3D11ShaderResourceView *terrain,
              ID3D11ShaderResourceView *liquid,ID3D11ShaderResourceView *opaque,
              ID3D11ShaderResourceView *const *inputs,bool ms) const {
        if (!over || !terrain || !liquid || !opaque || !inputs[2] || !inputs[7] || !inputs[8]) return;
        ctx->OMSetRenderTargets(1,&color,nullptr);
        ctx->OMSetBlendState(over.Get(),nullptr,~0u);
        ID3D11ShaderResourceView *views[]{terrain,liquid,opaque};
        ctx->PSSetShaderResources(ms?33:30,3,views);
        (ms?multi:single).bind(ctx,inputs);
        ctx->Draw(3,0);
    }
};
}
