#pragma once
#include "d3d11_actor.h"
#include <unordered_map>

namespace nl11 {
struct ReceiverNormals {
    Texture target;
    D3D11_TEXTURE2D_DESC dims{};
    ID3D11RenderTargetView *frameColor=nullptr;
    ID3D11DepthStencilView *frameDepth=nullptr;
    std::unordered_map<ID3D11BlendState *,std::pair<ComPtr<ID3D11BlendState>,ComPtr<ID3D11BlendState1>>> blendStates;
    unsigned draws[2]{};
    void frame() {frameColor=nullptr;frameDepth=nullptr;draws[0]=draws[1]=0;}

    bool draw(ID3D11Device1 *dev,ID3D11DeviceContext *ctx,const DrawCall &call,ID3D11RenderTargetView *world,
              ID3D11DepthStencilView *worldDepth,const float (*rows)[4],ID3D11VertexShader *vertex,ID3D11PixelShader *pixel) {
        if (!call.materialNormal && (!vertex || !pixel)) return false;
        D3D11_VIEWPORT viewport{};
        ComPtr<ID3D11DepthStencilState> state;
        UINT stencil=0;
        // The extra MRT uses the real depth/clip test of this opaque draw.
        if (!opaqueActorDraw(ctx,world,worldDepth,rows,viewport,state,stencil,call.materialNormal)) return false;
        ComPtr<ID3D11BlendState> blend;float factor[4];UINT coverage=0;ctx->OMGetBlendState(&blend,factor,&coverage);
        ID3D11BlendState *normalBlend=nullptr;
        if (blend) {
            D3D11_BLEND_DESC output{};blend->GetDesc(&output);
            if ((output.RenderTarget[0].RenderTargetWriteMask&7)!=7) return false;
            const auto &rt=output.RenderTarget[1];
            if (output.IndependentBlendEnable && (rt.BlendEnable || rt.RenderTargetWriteMask!=15)) {
                auto &entry=blendStates[blend.Get()];
                if (!entry.second) {
                    ComPtr<ID3D11BlendState1> source;if (FAILED(blend.As(&source))) return false;
                    D3D11_BLEND_DESC1 desc{};source->GetDesc1(&desc);
                    desc.RenderTarget[1]=desc.RenderTarget[0];
                    desc.RenderTarget[1].LogicOpEnable=FALSE;
                    desc.RenderTarget[1].RenderTargetWriteMask=15;
                    if (FAILED(dev->CreateBlendState1(&desc,&entry.second))) return false;
                    entry.first=blend;
                }
                normalBlend=entry.second.Get();
            }
        }
        if (world!=frameColor || worldDepth!=frameDepth) {
            D3D11_RENDER_TARGET_VIEW_DESC view{};world->GetDesc(&view);
            if (view.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2DMS &&
                (view.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D || view.Texture2D.MipSlice)) return false;
            ComPtr<ID3D11Resource> resource;world->GetResource(&resource);
            ComPtr<ID3D11Texture2D> texture;
            if (FAILED(resource.As(&texture))) return false;
            D3D11_TEXTURE2D_DESC next{};texture->GetDesc(&next);
            if (next.ArraySize!=1 || next.SampleDesc.Count>8) return false;
            if (!target.rtv || next.Width!=dims.Width || next.Height!=dims.Height ||
                next.SampleDesc.Count!=dims.SampleDesc.Count || next.SampleDesc.Quality!=dims.SampleDesc.Quality) {
                Texture fresh;
                const auto format=DXGI_FORMAT_R16G16B16A16_FLOAT;
                if (!fresh.create(dev,next.Width,next.Height,format,format,next.SampleDesc,true)) return false;
                target=std::move(fresh);dims=next;
            }
            const float zero[4]{};ctx->ClearRenderTargetView(target.rtv.Get(),zero);
            frameColor=world;frameDepth=worldDepth;
        }
        ComPtr<ID3D11VertexShader> oldVertex;
        ComPtr<ID3D11PixelShader> oldPixel;
        if (!call.materialNormal) {
            ctx->VSGetShader(&oldVertex,nullptr,nullptr);ctx->PSGetShader(&oldPixel,nullptr,nullptr);
            ctx->VSSetShader(vertex,nullptr,0);ctx->PSSetShader(pixel,nullptr,0);
        }
        ID3D11RenderTargetView *views[]{world,target.rtv.Get()};
        if (normalBlend) ctx->OMSetBlendState(normalBlend,factor,coverage);
        ctx->OMSetRenderTargets(2,views,worldDepth);
        call.submitNative(ctx);
        ctx->OMSetRenderTargets(1,views,worldDepth);
        if (normalBlend) ctx->OMSetBlendState(blend.Get(),factor,coverage);
        if (!call.materialNormal) {
            ctx->VSSetShader(oldVertex.Get(),nullptr,0);ctx->PSSetShader(oldPixel.Get(),nullptr,0);
        }
        ++draws[call.materialNormal];
        return true;
    }

    ID3D11ShaderResourceView *view(ID3D11RenderTargetView *world,ID3D11DepthStencilView *depth) const {
        return world==frameColor && depth==frameDepth?target.srv.Get():nullptr;
    }
};
}
