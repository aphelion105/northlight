#pragma once
#include <filesystem>
#include <fstream>

namespace nl11 {
// A benchmark requests one frame after world entry. Preserve raw FP16 for HDR inspection.
struct FrameCapture {
    std::filesystem::path dir,request;
    bool active=false,finished=false;
    unsigned polls=0;
    void init() {
        wchar_t value[32768];
        auto n=GetEnvironmentVariableW(L"NORTHLIGHT_D3D11_FRAME_CAPTURE",value,32768);
        if (n && n<32768) { dir=value; request=dir/"capture.request"; }
    }
    void advance() {
        if (active) { active=false; finished=true; }
        if (!finished && !dir.empty() && ++polls%16==0)
            active=GetFileAttributesW(request.c_str())!=INVALID_FILE_ATTRIBUTES;
    }
    void save(ID3D11Device *d,ID3D11DeviceContext *ctx,ID3D11RenderTargetView *view,const char *name,bool checkpoint=false) {
        if ((!active && !checkpoint) || dir.empty() || !view) return;
        ComPtr<ID3D11Resource> res; ComPtr<ID3D11Texture2D> texture;
        view->GetResource(&res); if (FAILED(res.As(&texture))) return;
        D3D11_RENDER_TARGET_VIEW_DESC v; view->GetDesc(&v);
        D3D11_TEXTURE2D_DESC desc; texture->GetDesc(&desc);
        UINT stride=4;
        switch (v.Format) {
        case DXGI_FORMAT_R16G16B16A16_FLOAT: stride=8; break;
        case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: break;
        default: return;
        }
        desc.BindFlags=desc.MiscFlags=0; desc.MipLevels=desc.ArraySize=1; desc.Format=v.Format;
        ComPtr<ID3D11Texture2D> resolved;
        if (desc.SampleDesc.Count>1) {
            desc.SampleDesc={1,0}; desc.Usage=D3D11_USAGE_DEFAULT; desc.CPUAccessFlags=0;
            if (FAILED(d->CreateTexture2D(&desc,nullptr,&resolved))) return;
            ctx->ResolveSubresource(resolved.Get(),0,texture.Get(),0,desc.Format);
        }
        desc.Usage=D3D11_USAGE_STAGING; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging; if (FAILED(d->CreateTexture2D(&desc,nullptr,&staging))) return;
        ctx->CopyResource(staging.Get(),resolved?resolved.Get():texture.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{}; if (FAILED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped))) return;
        std::ofstream out(dir/name,std::ios::binary);
        UINT header[]={desc.Width,desc.Height,UINT(v.Format)}; out.write(reinterpret_cast<char*>(header),sizeof header);
        for (UINT y=0;y<desc.Height;++y)
            out.write(static_cast<const char*>(mapped.pData)+size_t(y)*mapped.RowPitch,desc.Width*stride);
        ctx->Unmap(staging.Get(),0);
    }
};
}
