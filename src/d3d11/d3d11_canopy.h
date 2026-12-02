#pragma once
#include "../water/tree_canopy_textures.h"

namespace nl11 {
inline constexpr GUID canopyMip={0xe947ce1d,0xcb46,0x4595,{0x81,0xeb,0x3e,0x93,0xe6,0x47,0x19,0xf4}};

inline void forgetCanopy(ID3D11Resource *resource,unsigned mip) {
    UINT known=0,size=sizeof known;
    if (SUCCEEDED(resource->GetPrivateData(canopyMip,&size,&known)) && mip<=known)
        resource->SetPrivateData(canopyMip,0,nullptr);
}

inline void noteCanopy(ID3D11Resource *resource,DXGI_FORMAT format,unsigned width,unsigned height,
                       unsigned mip,const void *data,unsigned pitch) {
    unsigned fourcc=0;
    switch(format) {
    case DXGI_FORMAT_BC2_UNORM: case DXGI_FORMAT_BC2_UNORM_SRGB: case DXGI_FORMAT_BC2_TYPELESS: fourcc=0x33545844; break;
    case DXGI_FORMAT_BC3_UNORM: case DXGI_FORMAT_BC3_UNORM_SRGB: case DXGI_FORMAT_BC3_TYPELESS: fourcc=0x35545844; break;
    default:return;
    }
    width=std::max(1u,width>>mip); height=std::max(1u,height>>mip);
    if (!NorthlightTreeCanopy::matches(fourcc,width,height,static_cast<const unsigned char *>(data),(height+3)/4,pitch)) return;
    UINT known=0,size=sizeof known;
    if (FAILED(resource->GetPrivateData(canopyMip,&size,&known)) || mip<known)
        resource->SetPrivateData(canopyMip,sizeof mip,&mip);
}

inline bool canopyTexture(ID3D11ShaderResourceView *view) {
    if (!view) return false;
    ComPtr<ID3D11Resource> resource; view->GetResource(&resource);
    UINT known=0,size=sizeof known;
    return SUCCEEDED(resource->GetPrivateData(canopyMip,&size,&known));
}
}
