#pragma once
#include "d3d11_contact.h"
#include "d3d11_actor.h"
#include "../shadows/shadow_blob_model.h"

namespace nl11 {
struct NativeBlobShadow {
    static constexpr GUID identity={0x4ab13653,0x9619,0x48bc,{0xa5,0xa5,0x47,0x50,0x27,0xd7,0x5a,0x1d}};
    bool enabled=true,reported=false;
    unsigned strength=50;
    ComPtr<ID3D11ShaderResourceView> faint;

    void configure(bool show,unsigned percent) {
        if (enabled!=show || strength!=percent) reported=false;
        enabled=show;
        if (strength!=percent) { strength=percent; faint.Reset(); }
    }

    unsigned level(bool detailed) const { return enabled?(detailed?strength:100):0; }

    static void invalidate(ID3D11Resource *resource) {
        bool known=false; UINT bytes=sizeof known;
        if (SUCCEEDED(resource->GetPrivateData(identity,&bytes,&known))) resource->SetPrivateData(identity,0,nullptr);
    }

    static bool matches(DXGI_FORMAT format,const void *texels,size_t pitch) {
        const bool packed=format==DXGI_FORMAT_B5G5R5A1_UNORM;
        if (!packed && format!=DXGI_FORMAT_B8G8R8A8_UNORM && format!=DXGI_FORMAT_R8G8B8A8_UNORM) return false;
        const size_t width=packed?64:128;
        if (!texels || pitch<width || pitch>SIZE_MAX/32) return false;
        uint64_t hash=14695981039346656037ull;
        const auto *pixels=static_cast<const uint8_t *>(texels);
        for (size_t y=0;y<32;++y) for (size_t x=0;x<width;++x) hash=(hash^pixels[y*pitch+x])*1099511628211ull;
        // Stock Textures/ShadowBlob.blp, decoded through the 8-bit and A1R5G5B5 upload paths.
        return hash==(packed?0x18cb0e531af43024ull:0x0a0d747ab332019bull);
    }

    static void upload(ID3D11Resource *resource,DXGI_FORMAT format,unsigned width,unsigned height,
                       const void *texels,size_t pitch) {
        if (width!=32 || height!=32 || !matches(format,texels,pitch)) return;
        const bool blob=true;
        resource->SetPrivateData(identity,sizeof blob,&blob);
    }

    static bool modulates(const D3D11_RENDER_TARGET_BLEND_DESC &rt) {
        return rt.BlendEnable && rt.BlendOp==D3D11_BLEND_OP_ADD && (rt.RenderTargetWriteMask&7) &&
            ((rt.SrcBlend==D3D11_BLEND_DEST_COLOR && rt.DestBlend==D3D11_BLEND_ZERO) ||
             (rt.SrcBlend==D3D11_BLEND_ZERO && rt.DestBlend==D3D11_BLEND_SRC_COLOR));
    }

    bool prepare(ID3D11Device *dev) {
        if (faint) return true;
        const auto levels=NorthlightShadowBlobModel::faintMipChain(strength);
        D3D11_SUBRESOURCE_DATA data[6]{};
        for (UINT i=0;i<6;++i) {data[i].pSysMem=levels[i].data();data[i].SysMemPitch=(32u>>i)*4;}
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=desc.Height=32;desc.MipLevels=6;desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.Usage=D3D11_USAGE_IMMUTABLE;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> texture;
        return SUCCEEDED(dev->CreateTexture2D(&desc,data,&texture)) && SUCCEEDED(dev->CreateShaderResourceView(texture.Get(),nullptr,&faint));
    }

    bool draw(ID3D11Device *dev,ID3D11DeviceContext1 *ctx,const DrawCall &call,ID3D11RenderTargetView *world,
              ID3D11DepthStencilView *worldDepth,bool detailed) {
        const unsigned amount=level(detailed);
        if (amount>=100 || !world || !worldDepth || !call.indexed || !call.count || call.count>768 || call.instances!=1) return false;
        ComPtr<ID3D11ShaderResourceView> original;
        ctx->PSGetShaderResources(0,1,&original);
        if (!original) return false;
        ComPtr<ID3D11Resource> resource;original->GetResource(&resource);
        bool blob=false; UINT bytes=sizeof blob;
        if (!resource || FAILED(resource->GetPrivateData(identity,&bytes,&blob)) || !blob) return false;
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};original->GetDesc(&view);
        if (view.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || view.Texture2D.MostDetailedMip) return false;
        ComPtr<ID3D11BlendState> blend;ctx->OMGetBlendState(&blend,nullptr,nullptr);
        D3D11_BLEND_DESC bs{}; if (blend) blend->GetDesc(&bs);
        if (bs.AlphaToCoverageEnable || !modulates(bs.RenderTarget[0])) return false;
        ComPtr<ID3D11DepthStencilState> state;ctx->OMGetDepthStencilState(&state,nullptr);
        D3D11_DEPTH_STENCIL_DESC depth{};if (state) state->GetDesc(&depth);
        if (!state || (depth.DepthEnable && depth.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ZERO) ||
            (depth.StencilEnable && depth.StencilWriteMask)) return false;
        ID3D11RenderTargetView *targets[2]{};ComPtr<ID3D11DepthStencilView> actualDepth;
        ctx->OMGetRenderTargets(2,targets,&actualDepth);
        ComPtr<ID3D11RenderTargetView> color,extra;color.Attach(targets[0]);extra.Attach(targets[1]);
        if (color.Get()!=world || actualDepth.Get()!=worldDepth || extra) return false;
        if (!amount) return true;
        if (!prepare(dev)) return false;
        ctx->PSSetShaderResources(0,1,faint.GetAddressOf());
        call.submit(ctx);
        ctx->PSSetShaderResources(0,1,original.GetAddressOf());
        return true;
    }
};
}
