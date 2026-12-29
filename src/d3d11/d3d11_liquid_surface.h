#pragma once
#include "d3d11_material_cache.h"
#include "d3d11_predication.h"
#include "liquid_texture_identity.h"
#include "TideglassSlime.h"
#include "TideglassLava.h"
#include "TideglassCells.h"
#include "TideglassSlope.h"
#include "TideglassNoise.h"
#include "TideglassFoam.h"
#include "TideglassFlow.h"
#include "TideglassHalo.h"
#include "TideglassGlow.h"
#include "TideglassLamps.h"

namespace nl11 {
using NorthlightLiquidTexture::LiquidSurface;
using NorthlightLiquidTexture::identifyLiquidMip;
// Magma can arrive between terrain and the first opaque models. Save
// its coverage until the world composite. Only a proven native depth
// writer can own a tie with final world depth. Do not mix the two modes.
inline bool canDeferMagma(ID3D11DeviceContext *ctx,ID3D11RenderTargetView *color,const Targets &world,
                          bool first,bool &writesDepth) {
    if (!world.w || !color) return false;
    ComPtr<ID3D11DepthStencilState> state;
    ctx->OMGetDepthStencilState(&state,nullptr);
    if (!state) return false; // Default depth state writes Z.
    D3D11_DEPTH_STENCIL_DESC depth{};
    state->GetDesc(&depth);
    if (depth.StencilEnable || !depth.DepthEnable) return false;
    const bool writer=depth.DepthWriteMask==D3D11_DEPTH_WRITE_MASK_ALL;
    if (writer && (world.samples.Count!=1 || depth.DepthFunc!=D3D11_COMPARISON_LESS_EQUAL ||
        (world.depthFormat!=DXGI_FORMAT_R24G8_TYPELESS && world.depthFormat!=DXGI_FORMAT_D24_UNORM_S8_UINT &&
         world.depthFormat!=DXGI_FORMAT_R32_TYPELESS && world.depthFormat!=DXGI_FORMAT_D32_FLOAT))) return false;
    if (!first) return writer==writesDepth;
    writesDepth=writer;
    // The composite prepares the contact targets later. Refuse a stale
    // size, format or sample layout across resize and MSAA switches.
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture2D> texture;
    color->GetResource(&resource);
    if (FAILED(resource.As(&texture))) return false;
    D3D11_TEXTURE2D_DESC desc{};
    D3D11_RENDER_TARGET_VIEW_DESC view{};
    texture->GetDesc(&desc);
    color->GetDesc(&view);
    return desc.MipLevels==1 && desc.ArraySize==1 && desc.Width==world.w && desc.Height==world.h &&
        view.Format==world.colorFormat && desc.SampleDesc.Count==world.samples.Count &&
        desc.SampleDesc.Quality==world.samples.Quality;
}
struct LiquidTextures {
    ComPtr<ID3D11Resource> source;
    ComPtr<ID3D11Texture2D> readback;
    DXGI_FORMAT format{};
    uint64_t submitted=0;
    LiquidSurface identify(ID3D11Device *dev,ID3D11DeviceContext *ctx) {
        constexpr GUID key={0x780147c6,0xc50b,0x4e47,{0xb3,0x33,0x2d,0x62,0x93,0xe0,0x41,0x3f}};
        struct Match {uint64_t version; LiquidSurface kind;};
        if (source) {
            D3D11_MAPPED_SUBRESOURCE mapped{};
            const auto status=ctx->Map(readback.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped);
            if (status==S_OK) {
                uint64_t current=0;UINT bytes=sizeof current;
                const bool valid=SUCCEEDED(source->GetPrivateData(materialVersion,&bytes,&current)) && current==submitted;
                const bool bc=format==DXGI_FORMAT_BC1_TYPELESS || format==DXGI_FORMAT_BC2_TYPELESS || format==DXGI_FORMAT_BC3_TYPELESS;
                const unsigned pitch=format==DXGI_FORMAT_BC1_TYPELESS?32u:64u;
                uint64_t hash=14695981039346656037ull;
                for (unsigned y=0;y<(bc?4u:16u);++y) {
                    const auto *row=static_cast<const uint8_t*>(mapped.pData)+size_t(y)*mapped.RowPitch;
                    for (unsigned x=0;x<pitch;++x) {
                        const unsigned channel=format==DXGI_FORMAT_B8G8R8A8_TYPELESS && (x&1)==0?x^2:x;
                        hash=(hash^row[channel])*1099511628211ull;
                    }
                }
                ctx->Unmap(readback.Get(),0);
                Match loaded{submitted,identifyLiquidMip(hash)};
                if (valid) source->SetPrivateData(key,sizeof loaded,&loaded);
            }
            if (status!=DXGI_ERROR_WAS_STILL_DRAWING) source.Reset();
        }
        ComPtr<ID3D11ShaderResourceView> srv;ctx->PSGetShaderResources(0,1,&srv);
        if (!srv) return LiquidSurface::Unknown;
        ComPtr<ID3D11Resource> resource;srv->GetResource(&resource);
        uint64_t version=0;UINT size=sizeof version;
        const bool versioned=SUCCEEDED(resource->GetPrivateData(materialVersion,&size,&version));
        Match match{};size=sizeof match;
        if (versioned && SUCCEEDED(resource->GetPrivateData(key,&size,&match)) && match.version==version) return match.kind;
        if (source) return LiquidSurface::Unknown;
        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(resource.As(&texture))) return LiquidSurface::Unknown;
        D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);
        if (desc.Width!=desc.Height || desc.ArraySize!=1 || desc.SampleDesc.Count!=1) return LiquidSurface::Unknown;
        UINT mip=0;
        while ((desc.Width>>mip)>16 && mip+1<desc.MipLevels) ++mip;
        if ((desc.Width>>mip)!=16) return LiquidSurface::Unknown;
        switch (desc.Format) {
        case DXGI_FORMAT_BC1_UNORM:case DXGI_FORMAT_BC1_UNORM_SRGB:case DXGI_FORMAT_BC1_TYPELESS:desc.Format=DXGI_FORMAT_BC1_TYPELESS;break;
        case DXGI_FORMAT_BC2_UNORM:case DXGI_FORMAT_BC2_UNORM_SRGB:case DXGI_FORMAT_BC2_TYPELESS:desc.Format=DXGI_FORMAT_BC2_TYPELESS;break;
        case DXGI_FORMAT_BC3_UNORM:case DXGI_FORMAT_BC3_UNORM_SRGB:case DXGI_FORMAT_BC3_TYPELESS:desc.Format=DXGI_FORMAT_BC3_TYPELESS;break;
        case DXGI_FORMAT_R8G8B8A8_UNORM:case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:case DXGI_FORMAT_R8G8B8A8_TYPELESS:desc.Format=DXGI_FORMAT_R8G8B8A8_TYPELESS;break;
        case DXGI_FORMAT_B8G8R8A8_UNORM:case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:case DXGI_FORMAT_B8G8R8A8_TYPELESS:desc.Format=DXGI_FORMAT_B8G8R8A8_TYPELESS;break;
        default:return LiquidSurface::Unknown;
        }
        // A skipped copy would attribute the previous staging contents to this resource.
        if (hasPredication(ctx)) return LiquidSurface::Unknown;
        if (!versioned && FAILED(resource->SetPrivateData(materialVersion,sizeof version,&version))) return LiquidSurface::Unknown;
        if (!readback || format!=desc.Format) {
            readback.Reset();format=desc.Format;
            desc.Width=desc.Height=16;desc.MipLevels=1;desc.BindFlags=desc.MiscFlags=0;
            desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if (FAILED(dev->CreateTexture2D(&desc,nullptr,&readback))) return LiquidSurface::Unknown;
        }
        ctx->CopySubresourceRegion(readback.Get(),0,0,0,0,texture.Get(),mip,nullptr);
        source=resource;submitted=version;
        return LiquidSurface::Unknown;
    }
};

struct LavaPatterns {
    static bool prepareHalo(ID3D11Device *d,UINT w,UINT h,Texture &halo) {
        if (halo.rtv) return true;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=std::max(1u,w/4);desc.Height=std::max(1u,h/4);desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;desc.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
        Texture next;
        if (FAILED(d->CreateTexture2D(&desc,nullptr,&next.texture)) || FAILED(d->CreateShaderResourceView(next.texture.Get(),nullptr,&next.srv)) ||
            FAILED(d->CreateRenderTargetView(next.texture.Get(),nullptr,&next.rtv))) return false;
        halo=std::move(next);return true;
    }
    Texture layers[5]; // Crust, noise, foam, random and flow.
    ComPtr<ID3D11SamplerState> wrap,pattern,randomWrap,haloFilter;
    void bindSamplers(ID3D11DeviceContext *ctx) const {
        ID3D11SamplerState *stages[]={pattern.Get(),pattern.Get(),pattern.Get(),randomWrap.Get(),wrap.Get(),haloFilter.Get()};
        ctx->PSSetSamplers(9,UINT(std::size(stages)),stages);
    }
    bool prepare(ID3D11Device *dev,ID3D11DeviceContext *ctx,Contact &renderer) {
        if (layers[4].srv) return true;
        WaterProgram programs[5];
        if (!programs[0].init(dev,bytes_TideglassCells) || !programs[1].init(dev,bytes_TideglassSlope) ||
            !programs[2].init(dev,bytes_TideglassNoise) || !programs[3].init(dev,bytes_TideglassFoam) ||
            !programs[4].init(dev,bytes_TideglassFlow)) return false;
        Texture table,plates,ready[5];
        const auto rgba=DXGI_FORMAT_R8G8B8A8_UNORM;
        auto random=[&](Texture &target,unsigned size,uint32_t state) {
            if (!target.create(dev,size,size,rgba,rgba,{1,0},false)) return false;
            std::vector<uint8_t> data(size*size*4);
            for (auto &byte:data) {
                state+=0x6d2b79f5u;uint32_t t=(state^(state>>15))*(1u|state);
                t=(t+((t^(t>>7))*(61u|t)))^t;byte=uint8_t((t^(t>>14))>>24);
            }
            ctx->UpdateSubresource(target.texture.Get(),0,nullptr,data.data(),size*4,0);return true;
        };
        if (!random(table,256,67603) || !random(ready[3],64,1337)) return false;
        D3D11_SAMPLER_DESC sampler{};sampler.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_WRAP;sampler.MaxLOD=D3D11_FLOAT32_MAX;
        sampler.ComparisonFunc=D3D11_COMPARISON_NEVER;
        if (!wrap && FAILED(dev->CreateSamplerState(&sampler,&wrap))) return false;
        sampler.Filter=D3D11_FILTER_ANISOTROPIC;sampler.MaxAnisotropy=4;
        if (!pattern && FAILED(dev->CreateSamplerState(&sampler,&pattern))) return false;
        sampler.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
        if (!randomWrap && FAILED(dev->CreateSamplerState(&sampler,&randomWrap))) return false;
        sampler.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        if (!haloFilter && FAILED(dev->CreateSamplerState(&sampler,&haloFilter))) return false;
        Texture *outputs[]={&plates,&ready[0],&ready[1],&ready[2],&ready[4]};
        for (unsigned i=0;i<5;++i) {
            unsigned size=(i==2 || i==4)?512:1024;
            auto format=i==4?DXGI_FORMAT_R16G16B16A16_FLOAT:rgba;
            auto &target=*outputs[i];
            D3D11_TEXTURE2D_DESC desc{};desc.Width=desc.Height=size;desc.ArraySize=desc.SampleDesc.Count=1;
            desc.Format=format;desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
            const bool mips=i>0 && i<4;
            desc.MipLevels=mips?0:1;desc.MiscFlags=mips?D3D11_RESOURCE_MISC_GENERATE_MIPS:0;
            if (FAILED(dev->CreateTexture2D(&desc,nullptr,&target.texture)) ||
                FAILED(dev->CreateShaderResourceView(target.texture.Get(),nullptr,&target.srv)) ||
                FAILED(dev->CreateRenderTargetView(target.texture.Get(),nullptr,&target.rtv))) return false;
            D3D11_VIEWPORT vp{0,0,float(size),float(size),0,1};ctx->RSSetViewports(1,&vp);
            float c[256][4]{};c[0][0]=1.f/size;ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
            ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
            ctx->PSSetSamplers(0,1,wrap.GetAddressOf());ctx->PSSetSamplers(1,1,renderer.point.GetAddressOf());
            ID3D11ShaderResourceView *inputs[27]{};inputs[25]=i==1?plates.srv.Get():nullptr;inputs[26]=table.srv.Get();
            ctx->OMSetRenderTargets(1,target.rtv.GetAddressOf(),nullptr);programs[i].bind(ctx,inputs);ctx->Draw(3,0);
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            if (mips) ctx->GenerateMips(target.srv.Get());
        }
        for (int i=0;i<5;++i) layers[i]=std::move(ready[i]);
        return true;
    }
};
}
