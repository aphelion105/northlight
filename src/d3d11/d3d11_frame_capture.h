#pragma once
#include <filesystem>
#include <fstream>
#include <DirectXPackedVector.h>

namespace nl11 {
// A benchmark requests one frame after world entry. Preserve raw FP16 for HDR inspection.
struct FrameCapture {
    std::filesystem::path dir,request;
    bool active=false,finished=false,menu=false,menuFinished=false;
    unsigned polls=0;
    static bool visibleDifference(const std::vector<uint8_t> &a,const std::vector<uint8_t> &b,DXGI_FORMAT format) {
        if (a.size()!=b.size()) return false;
        if (format==DXGI_FORMAT_R16G16B16A16_FLOAT) {
            using DirectX::PackedVector::XMConvertHalfToFloat;
            for (size_t i=0;i+7<a.size();i+=8) for (unsigned c=0;c<3;++c) {
                uint16_t x,y;std::memcpy(&x,a.data()+i+c*2,2);std::memcpy(&y,b.data()+i+c*2,2);
                if (std::abs(XMConvertHalfToFloat(x)-XMConvertHalfToFloat(y))>.002f) return true;
            }
        } else {
            for (size_t i=0;i+3<a.size();i+=4) for (unsigned c=0;c<3;++c)
                if (std::abs(int(a[i+c])-int(b[i+c]))>1) return true;
        }
        return false;
    }
    void init() {
        wchar_t value[32768];
        auto n=GetEnvironmentVariableW(L"NORTHLIGHT_D3D11_FRAME_CAPTURE",value,32768);
        if (n && n<32768) { dir=value; request=dir/"capture.request"; }
    }
    void advance() {
        if (active) { active=false; finished=true; }
        if (menu) { menu=false; menuFinished=true; }
        if (!finished && !dir.empty() && ++polls%16==0) {
            active=GetFileAttributesW(request.c_str())!=INVALID_FILE_ATTRIBUTES;
            if (!active && !menuFinished)
                menu=GetFileAttributesW((dir/"menu.request").c_str())!=INVALID_FILE_ATTRIBUTES;
        }
    }
    void save(ID3D11Device *d,ID3D11DeviceContext *ctx,ID3D11RenderTargetView *view,const char *name,bool checkpoint=false,
              std::vector<uint8_t> *pixels=nullptr) {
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
        const auto rowBytes=size_t(desc.Width)*stride;
        if (pixels) pixels->resize(rowBytes*desc.Height);
        for (UINT y=0;y<desc.Height;++y) {
            const auto *row=static_cast<const char*>(mapped.pData)+size_t(y)*mapped.RowPitch;
            out.write(row,rowBytes);
            if (pixels) std::memcpy(pixels->data()+y*rowBytes,row,rowBytes);
        }
        ctx->Unmap(staging.Get(),0);
    }
};
}
