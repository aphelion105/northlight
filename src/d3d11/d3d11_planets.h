#pragma once
#include "celestial_disc_texture_match.h"
#include "celestial_disc.h"
#include "PlanetSurface.h"
#include "d3d11_glare.h"
#include "d3d11_predication.h"

namespace nl11 {
struct Planets {
    struct Body { std::vector<NorthlightCelestialDisc::MatchMip> original; ComPtr<ID3D11ShaderResourceView> art; };
    Body bodies[2];
    ComPtr<ID3D11PixelShader> shader;
    PlanetGlare glare;
    NorthlightCelestialProfiles::Profile profile;
    unsigned reported=0;
    bool skyBand=false;
    void init(ID3D11Device *d,const std::filesystem::path &root) {
        if (FAILED(d->CreatePixelShader(bytes_PlanetSurface,sizeof bytes_PlanetSurface,nullptr,&shader))) return;
        glare.init(d);
        using namespace NorthlightCelestialDisc;
        for (int i=0;i<2;++i) {
            std::string base=NorthlightFiles::pathUtf8(root/"world-cache"/"celestial"/(i?"moon":"sun"));
            NorthlightCelestialDisc::Texture t;
            if (!loadMatch(base+".fcm",bodies[i].original) || !loadTexture(base+".fct",t)) continue;
            if (i) softenMoonRim(t);
            std::vector<NorthlightCelestialDisc::Texture> mips;
            mips.emplace_back(std::move(t));
            while (mips.back().width>1 || mips.back().height>1) mips.push_back(halve(mips.back()));
            std::vector<D3D11_SUBRESOURCE_DATA> data;
            for (const auto &m:mips) data.push_back({m.rgba.data(),m.width*4,0});
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=mips[0].width; desc.Height=mips[0].height; desc.MipLevels=UINT(data.size()); desc.ArraySize=1;
            desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count=1;
            desc.Usage=D3D11_USAGE_IMMUTABLE; desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            ComPtr<ID3D11Texture2D> texture;
            if (SUCCEEDED(d->CreateTexture2D(&desc,data.data(),&texture)))
                d->CreateShaderResourceView(texture.Get(),nullptr,&bodies[i].art);
        }
    }
    int identify(ID3D11Device *d,ID3D11DeviceContext *ctx,ID3D11ShaderResourceView *srv) {
        if (!srv) return -1;
        ComPtr<ID3D11Resource> res; srv->GetResource(&res);
        constexpr GUID identity={0x939955dd,0x7074,0x488a,{0xaa,0x43,0x23,0xb6,0x60,0xe7,0xa0,0x12}};
        struct Cached { uint64_t version; int index; } cached{};
        UINT size=sizeof cached.version; uint64_t version=0;
        const bool versioned=SUCCEEDED(res->GetPrivateData(materialVersion,&size,&version));
        size=sizeof cached;
        if (versioned && SUCCEEDED(res->GetPrivateData(identity,&size,&cached)) && cached.version==version) return cached.index;
        ComPtr<ID3D11Texture2D> tex;
        if (FAILED(res.As(&tex))) return -1;
        D3D11_TEXTURE2D_DESC desc; tex->GetDesc(&desc);
        int body=-1;
        if (desc.Width==desc.Height && desc.ArraySize==1 && desc.Width<=512 && desc.SampleDesc.Count==1) {
            UINT level=0,w=desc.Width;
            while (w>64 && level+1<desc.MipLevels) { ++level; w=std::max(1u,w/2); }
            NorthlightCelestialDisc::MatchView m{w,w,0,nullptr,0};
            UINT pitch=w*4,rows=w;
            switch (desc.Format) {
            case DXGI_FORMAT_BC1_TYPELESS: case DXGI_FORMAT_BC1_UNORM: m.format=0x31545844; break;
            case DXGI_FORMAT_BC2_TYPELESS: case DXGI_FORMAT_BC2_UNORM: m.format=0x33545844; break;
            case DXGI_FORMAT_BC3_TYPELESS: case DXGI_FORMAT_BC3_UNORM: m.format=0x35545844; break;
            case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_TYPELESS: m.format=21; break;
            case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_TYPELESS: m.format=21; break;
            default: m.format=0; break;
            }
            if (m.format>22) { rows=(w+3)/4; pitch=rows*(m.format==0x31545844?8:16); }
            bool compatible=false;
            for (const auto& candidate:bodies) if (candidate.art)
                for (const auto& ref:candidate.original) if (ref.width==w && ref.height==w) { compatible=true; break; }
            if (w>=8 && w<=128 && m.format && compatible) {
                // Map can still succeed when predication skips the copy. Retry this miss later.
                if (hasPredication(ctx)) return -1;
                D3D11_TEXTURE2D_DESC staging=desc;
                staging.Width=staging.Height=w; staging.MipLevels=1; staging.BindFlags=staging.MiscFlags=0;
                staging.Usage=D3D11_USAGE_STAGING; staging.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                ComPtr<ID3D11Texture2D> tmp;
                if (FAILED(d->CreateTexture2D(&staging,nullptr,&tmp))) return -1;
                ctx->CopySubresourceRegion(tmp.Get(),0,0,0,0,tex.Get(),level,nullptr);
                D3D11_MAPPED_SUBRESOURCE read{};
                if (FAILED(ctx->Map(tmp.Get(),0,D3D11_MAP_READ,0,&read))) return -1;
                if (!read.pData || read.RowPitch<pitch) { ctx->Unmap(tmp.Get(),0); return -1; }
                m.bytes=static_cast<const uint8_t*>(read.pData); m.pitch=read.RowPitch;
                m.size=size_t(rows-1)*read.RowPitch+pitch;
                m.rgbaOrder=desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM || desc.Format==DXGI_FORMAT_R8G8B8A8_TYPELESS;
                for (int i=0;i<2;++i) if (bodies[i].art && NorthlightCelestialDisc::matches(m,bodies[i].original)) { body=i; break; }
                ctx->Unmap(tmp.Get(),0);
            }
        }
        if (versioned || SUCCEEDED(res->SetPrivateData(materialVersion,sizeof version,&version))) {
            cached={version,body}; res->SetPrivateData(identity,sizeof cached,&cached);
        }
        return body;
    }
    int draw(ID3D11Device *d,ID3D11DeviceContext1 *ctx,const DrawCall &call,ID3D11Buffer *constants,bool hdr,float weatherGain) {
        if (!skyBand || (!bodies[0].art && !bodies[1].art) || !call.indexed || (call.count!=4 && call.count!=6) || call.instances!=1) return -1;
        D3D11_PRIMITIVE_TOPOLOGY topology; ctx->IAGetPrimitiveTopology(&topology);
        if (topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP) return -1;
        ComPtr<ID3D11ShaderResourceView> srv; ctx->PSGetShaderResources(0,1,&srv);
        int i=identify(d,ctx,srv.Get());
        if (i<0) return -1;
        glare.anchor(ctx,call,i);
        float c[256][4]{};
        std::copy_n(profile.disc[i],3,c[0]); c[0][3]=profile.gain[i];
        c[1][0]=float(i); c[1][1]=hdr?1.f:0.f; c[1][2]=weatherGain;
        ComPtr<ID3D11PixelShader> ps; ctx->PSGetShader(&ps,nullptr,nullptr);
        UINT start=0,len=0; ComPtr<ID3D11Buffer> old; ctx->PSGetConstantBuffers1(0,1,&old,&start,&len);
        ctx->UpdateSubresource(constants,0,nullptr,c,0,0); ctx->PSSetConstantBuffers(0,1,&constants);
        ctx->PSSetShaderResources(0,1,bodies[i].art.GetAddressOf()); ctx->PSSetShader(shader.Get(),nullptr,0);
        call.submit(ctx);
        ctx->PSSetShaderResources(0,1,srv.GetAddressOf()); ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->PSSetConstantBuffers1(0,1,old.GetAddressOf(),&start,&len); return i;
    }
};
}
