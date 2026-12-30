#pragma once
#include "d3d11_material_cache.h"
#include "SkyEmission.h"
#include "SkyEmissionMS.h"
#include "aurora_asset_data.h"
#include "aurora_material_candidates.h"
#include "aurora_emission.h"
#include "emission_catalog.h"
#include "sky_material_catalog.h"
#include "d3d11_angular_sky.h"
#include "texture_identity.h"

namespace nl11 {
// The original material runs once with its own VS, textures, alpha test and
// rasterization. Only its proven additive sky output receives the shared
// aurora radiance transfer. No translated shader combiner is approximated.
struct SkyEmission {
    // The client leaves unused textures bound across material changes. Reflect
    // once at shader creation so a stale flame cannot turn a banner into light.
    static unsigned sampledTextures(const void *code,size_t size) {
        ComPtr<ID3D11ShaderReflection> reflection;
        D3D11_SHADER_DESC desc{};
        if (!code || !size || FAILED(D3DReflect(code,size,IID_PPV_ARGS(&reflection))) ||
            FAILED(reflection->GetDesc(&desc))) return 0;
        unsigned slots=0;
        for (UINT i=0;i<desc.BoundResources;++i) {
            D3D11_SHADER_INPUT_BIND_DESC resource{};
            if (FAILED(reflection->GetResourceBindingDesc(i,&resource))) return 0;
            if (resource.Type!=D3D_SIT_TEXTURE) continue;
            for (UINT slot=resource.BindPoint;slot<2 && slot-resource.BindPoint<resource.BindCount;++slot)
                slots|=1u<<slot;
        }
        return slots;
    }
    bool glow(ID3D11Device *dev,ID3D11DeviceContext *ctx,unsigned sampled) {
        for (UINT slot:{0u,1u}) {
            if (!(sampled&(1u<<slot))) continue;
            ComPtr<ID3D11ShaderResourceView> view;
            ctx->PSGetShaderResources(slot,1,&view);
            const auto kind=identify(dev,ctx,view.Get()).kind;
            if ((kind&NorthlightEmission::Glow) && !(kind&NorthlightEmission::SkyLightning)) return true;
        }
        return false;
    }
    struct Identity {uint64_t version=0,hash=0;unsigned format=0,w=0,h=0,kind=0;uint64_t rgba=0;};
    NorthlightEmission::Catalog catalog;
    ComPtr<ID3D11PixelShader> shader,multisampled;
    ComPtr<ID3D11BlendState> captureBlend,sourceBlend,outputBlend;
    Texture native;
    AngularSky angular;
    unsigned batch=~0u;
    unsigned strength=100,reported=0;
    bool forever=false;
    bool init(ID3D11Device *dev,const std::filesystem::path &root) {
        catalog.read(root/"northlight-emission.bin");
        D3D11_BLEND_DESC desc{}; desc.RenderTarget[0].RenderTargetWriteMask=15;
        return SUCCEEDED(dev->CreateBlendState(&desc,&captureBlend)) &&
            SUCCEEDED(dev->CreatePixelShader(bytes_SkyEmission,sizeof bytes_SkyEmission,nullptr,&shader)) &&
            SUCCEEDED(dev->CreatePixelShader(bytes_SkyEmissionMS,sizeof bytes_SkyEmissionMS,nullptr,&multisampled)) && angular.init(dev);
    }
    Identity identify(ID3D11Device *dev,ID3D11DeviceContext *ctx,ID3D11ShaderResourceView *view) {
        Identity result;
        if (!view) return result;
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{}; view->GetDesc(&sv);
        if (sv.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || !sv.Texture2D.MipLevels) return result;
        const auto catalogKind=[&](const Identity &image) {
            return catalog.identify(image.hash,image.w,image.h,image.format) |
                   (image.rgba?catalog.identify(image.rgba,image.w,image.h,0):0u);
        };
        constexpr GUID key={0x8d8a5d88,0x451f,0x41d3,{0xb9,0x49,0x12,0xc8,0x09,0x22,0xf2,0xd5}};
        // The immutable SRV owns the mip range and format interpretation. Writes to
        // any subresource advance the shared resource version for all its views.
        ComPtr<ID3D11Resource> resource; view->GetResource(&resource);
        UINT bytes=sizeof result.version;
        const bool versioned=SUCCEEDED(resource->GetPrivateData(materialVersion,&bytes,&result.version));
        Identity old; bytes=sizeof old;
        if (versioned && SUCCEEDED(view->GetPrivateData(key,&bytes,&old)) && old.version==result.version) {
            old.kind=catalogKind(old);
            return old;
        }
        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(resource.As(&texture))) return result;
        D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
        const UINT first=sv.Texture2D.MostDetailedMip;
        if (first>=desc.MipLevels || desc.ArraySize!=1 || desc.SampleDesc.Count!=1 ||
            (desc.BindFlags&(D3D11_BIND_RENDER_TARGET|D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_UNORDERED_ACCESS))) return result;
        bool rgba=false;
        switch(sv.Format) {
        case DXGI_FORMAT_BC1_UNORM: case DXGI_FORMAT_BC1_UNORM_SRGB: result.format=NorthlightTextureIdentity::DXT1; break;
        case DXGI_FORMAT_BC2_UNORM: case DXGI_FORMAT_BC2_UNORM_SRGB: result.format=NorthlightTextureIdentity::DXT3; break;
        case DXGI_FORMAT_BC3_UNORM: case DXGI_FORMAT_BC3_UNORM_SRGB: result.format=NorthlightTextureIdentity::DXT5; break;
        case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
            rgba=true; result.format=21; break;
        case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
            result.format=21; break;
        default: return result;
        }
        // Shared catalogs identify a small uploaded mip, independent of the
        // native texture quality setting. Stay inside the visible subresource range.
        const UINT end=first+std::min(sv.Texture2D.MipLevels,desc.MipLevels-first);
        const int picked=NorthlightTextureIdentity::pickMip(desc.Width,desc.Height,end,first);
        UINT level=first;
        if (picked<0) {
            // Rejected: keep the dimensions of the mip the old code stopped at.
            while (level+1<end && std::max(desc.Width>>level,desc.Height>>level)>32) ++level;
            result.w=std::max(1u,desc.Width>>level); result.h=std::max(1u,desc.Height>>level);
            return result;
        }
        level=UINT(picked);
        result.w=std::max(1u,desc.Width>>level); result.h=std::max(1u,desc.Height>>level);
        // Predication can skip CopySubresourceRegion while Map still succeeds.
        // Defer this miss so unwritten staging data never becomes the view's identity.
        if (hasPredication(ctx)) return {};
        const bool cacheable=versioned || SUCCEEDED(resource->SetPrivateData(materialVersion,sizeof result.version,&result.version));
        auto staging=desc; staging.Width=result.w; staging.Height=result.h; staging.MipLevels=1;
        staging.BindFlags=staging.MiscFlags=0; staging.Usage=D3D11_USAGE_STAGING; staging.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> copy;
        if (FAILED(dev->CreateTexture2D(&staging,nullptr,&copy))) return result;
        ctx->CopySubresourceRegion(copy.Get(),0,0,0,0,texture.Get(),level,nullptr);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&mapped))) return result;
        const UINT rows=result.format==21?result.h:(result.h+3)/4;
        const auto shared=NorthlightTextureIdentity::identify(static_cast<const uint8_t*>(mapped.pData),size_t(rows)*mapped.RowPitch,
                                                              result.format,result.w,result.h,!rgba,mapped.RowPitch);
        result.hash=shared.hash; result.rgba=shared.rgba;
        ctx->Unmap(copy.Get(),0);
        result.kind=catalogKind(result);
        if (cacheable) view->SetPrivateData(key,sizeof result,&result);
        return result;
    }
    static unsigned auroraBatch(const Identity &a,const Identity &b,unsigned first,unsigned count) {
        if (!NorthlightAuroraNative::candidate(a.hash,a.format,a.w,a.h)) return ~0u;
        // The translated renderer can bind its green missing-texture image in
        // the second sampler. In this case only an unambiguous authored draw
        // range with an exact primary identity can supply the batch.
        const bool missingSecondary=b.format==21 && b.w==8 && b.h==8 && b.hash==0xc07782b19c579525ull;
        unsigned matched=~0u;
        for (unsigned i=0;i<std::size(NorthlightAuroraNative::AssetBatches);++i) {
            const auto &candidate=NorthlightAuroraNative::AssetBatches[i];
            if (candidate.firstTexture!=a.hash || candidate.first!=first || candidate.primitives*3!=count ||
                (!missingSecondary && candidate.secondTexture!=b.hash)) continue;
            if (matched!=~0u) return ~0u;
            matched=i;
        }
        return matched;
    }
    static constexpr unsigned Stars=8;
    unsigned kind(ID3D11Device *dev,ID3D11DeviceContext *ctx,const DrawCall &call,bool sampledStar=false) {
        batch=~0u;
        if (!call.indexed || !call.count || call.count>12288 || call.instances!=1) return 0;
        ComPtr<ID3D11ShaderResourceView> views[2];
        ctx->PSGetShaderResources(0,1,&views[0]); ctx->PSGetShaderResources(1,1,&views[1]);
        const auto a=identify(dev,ctx,views[0].Get());
        if (a.kind&NorthlightEmission::SkyLightning) return 2;
        if (sampledStar && call.count%3==0 &&
            NorthlightSkyComposition::starMaterial(a.hash,a.format,a.w,a.h,call.count/3)) return Stars;
        if (!NorthlightAuroraNative::candidate(a.hash,a.format,a.w,a.h)) return 0;
        const auto b=identify(dev,ctx,views[1].Get());
        batch=auroraBatch(a,b,call.first,call.count);
        return batch==~0u?0:1;
    }
    bool render(ID3D11Device *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,const DrawCall &call,
                const NorthlightAurora::Style &style,bool hdr,unsigned family,float legacyExpansion=0.f) {
        if (!family) return false;
        const auto display=family==1?NorthlightAuroraSource::display(style):NorthlightAuroraSource::Display{};
        if (!display.changed() && (!hdr || (family==1 && !style.enabled))) return false;
        ComPtr<ID3D11RenderTargetView> color; ComPtr<ID3D11DepthStencilView> depth;
        if (!skyDrawTargets(dev,ctx,color,depth) || !color) return false;
        ComPtr<ID3D11BlendState> blend; float factors[4]{}; UINT mask;
        ctx->OMGetBlendState(&blend,factors,&mask);
        D3D11_BLEND_DESC bs{}; if (blend) blend->GetDesc(&bs);
        const auto &rt=bs.RenderTarget[0];
        const bool over=hdr && family==Stars && rt.SrcBlend==D3D11_BLEND_SRC_ALPHA && rt.DestBlend==D3D11_BLEND_INV_SRC_ALPHA;
        if (bs.AlphaToCoverageEnable || !rt.BlendEnable || rt.BlendOp!=D3D11_BLEND_OP_ADD || (!over && rt.DestBlend!=D3D11_BLEND_ONE) ||
            (rt.SrcBlend!=D3D11_BLEND_ONE && rt.SrcBlend!=D3D11_BLEND_SRC_ALPHA)) return false;
        if (blend!=sourceBlend) {
            bs.RenderTarget[0].RenderTargetWriteMask&=7;
            ComPtr<ID3D11BlendState> next;
            if (FAILED(dev->CreateBlendState(&bs,&next))) return false;
            sourceBlend=blend; outputBlend=std::move(next);
        }
        ComPtr<ID3D11DepthStencilState> zs; ctx->OMGetDepthStencilState(&zs,nullptr);
        D3D11_DEPTH_STENCIL_DESC z{}; if (zs) zs->GetDesc(&z);
        if (depth && (!zs || (z.DepthEnable && z.DepthWriteMask) || (z.StencilEnable && z.StencilWriteMask))) return false;
        ComPtr<ID3D11Resource> resource; color->GetResource(&resource);
        ComPtr<ID3D11Texture2D> target;
        if (FAILED(resource.As(&target))) return false;
        D3D11_TEXTURE2D_DESC desc{},old{}; target->GetDesc(&desc); if (native.texture) native.texture->GetDesc(&old);
        constexpr auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
        if (old.Width!=desc.Width || old.Height!=desc.Height || old.SampleDesc.Count!=desc.SampleDesc.Count || old.SampleDesc.Quality!=desc.SampleDesc.Quality) {
            Texture next;
            if (!next.create(dev,desc.Width,desc.Height,fmt,fmt,desc.SampleDesc,true)) return false;
            native=std::move(next);
        }
        const float clear[4]{}; ctx->ClearRenderTargetView(native.rtv.Get(),clear);
        ctx->OMSetRenderTargets(1,native.rtv.GetAddressOf(),depth.Get());
        ctx->OMSetBlendState(captureBlend.Get(),factors,mask); call.submit(ctx);
        ctx->OMSetRenderTargets(1,color.GetAddressOf(),depth.Get()); ctx->OMSetBlendState(blend.Get(),factors,mask);
        ComPtr<ID3DDeviceContextState> previous; ctx->SwapDeviceContextState(renderer.state.Get(),&previous); ctx->ClearState();
        float c[256][4]{}; std::copy(display.emission.begin(),display.emission.end(),c[0]);
        c[0][3]=display.intensity;
        c[1][0]=hdr && family==1?NorthlightAuroraSource::hdrGain(legacyExpansion):1.f;
        c[1][1]=hdr?(family==1?NorthlightAuroraSource::AdditivePair:1.f):0.f;
        c[1][2]=hdr && family==Stars?1.f:0.f;
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0); ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        ctx->PSSetShaderResources(desc.SampleDesc.Count>1?1:0,1,native.srv.GetAddressOf());
        ctx->VSSetShader(renderer.vs.Get(),nullptr,0); ctx->PSSetShader(desc.SampleDesc.Count>1?multisampled.Get():shader.Get(),nullptr,0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D11_VIEWPORT vp{0,0,float(desc.Width),float(desc.Height),0,1}; ctx->RSSetViewports(1,&vp);
        // Preserve scene alpha; the world alpha carries receiver ownership.
        ctx->OMSetBlendState(outputBlend.Get(),factors,mask);
        ctx->OMSetRenderTargets(1,color.GetAddressOf(),nullptr); ctx->Draw(3,0);
        ctx->ClearState(); ctx->SwapDeviceContextState(previous.Get(),nullptr); return true;
    }
};
}
