#pragma once
#include "../water/tree_canopy_textures.h"

namespace nl11 {
inline constexpr GUID canopyMip={0xe947ce1d,0xcb46,0x4595,{0x81,0xeb,0x3e,0x93,0xe6,0x47,0x19,0xf4}};

struct CanopyMips { UINT matched=0,firstEligible=0; };

inline CanopyMips canopyMips(ID3D11Resource *resource) {
    CanopyMips known;
    UINT size=sizeof known;
    if (FAILED(resource->GetPrivateData(canopyMip,&size,&known)) || size!=sizeof known) return {};
    return known;
}

inline void forgetCanopy(ID3D11Resource *resource,unsigned mip) {
    if (mip>=32) return;
    auto known=canopyMips(resource);
    if (!known.matched) return;
    // Mip zero also invalidates a whole-resource copy. Drop all proof if the
    // updated mask cannot be stored, so a failed update cannot leave stale hits.
    if (!mip) known.matched=0;
    else if (known.matched&(1u<<mip)) known.matched&=~(1u<<mip);
    else return;
    if (!known.matched || FAILED(resource->SetPrivateData(canopyMip,sizeof known,&known)))
        resource->SetPrivateData(canopyMip,0,nullptr);
}

inline void noteCanopy(ID3D11Resource *resource,DXGI_FORMAT format,unsigned width,unsigned height,
                       unsigned mip,const void *data,unsigned pitch) {
    if (mip>=32) return;
    unsigned fourcc=0;
    switch(format) {
    case DXGI_FORMAT_BC2_UNORM: case DXGI_FORMAT_BC2_UNORM_SRGB: case DXGI_FORMAT_BC2_TYPELESS: fourcc=0x33545844; break;
    case DXGI_FORMAT_BC3_UNORM: case DXGI_FORMAT_BC3_UNORM_SRGB: case DXGI_FORMAT_BC3_TYPELESS: fourcc=0x35545844; break;
    default:return;
    }
    unsigned largest=std::max(width,height);
    width=std::max(1u,width>>mip); height=std::max(1u,height>>mip);
    if (!NorthlightTreeCanopy::matches(fourcc,width,height,static_cast<const unsigned char *>(data),(height+3)/4,pitch)) return;
    auto known=canopyMips(resource);
    if (!known.matched)
        while (largest>1024) { largest>>=1; ++known.firstEligible; }
    known.matched|=1u<<mip;
    resource->SetPrivateData(canopyMip,sizeof known,&known);
}

inline bool canopyTexture(ID3D11ShaderResourceView *view) {
    if (!view) return false;
    ComPtr<ID3D11Resource> resource; view->GetResource(&resource);
    if (!resource.Get()) return false;
    const auto known=canopyMips(resource.Get());
    if (!known.matched) return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC desc{}; view->GetDesc(&desc);
    if (desc.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D) return false;
    // A matching tail cannot identify unrelated replacement pixels at the
    // top of the view. Skip only levels too large for the canopy catalog.
    const UINT first=desc.Texture2D.MostDetailedMip;
    const UINT mip=std::max(first,known.firstEligible);
    return mip<32 && mip-first<desc.Texture2D.MipLevels && (known.matched&(1u<<mip));
}
}
