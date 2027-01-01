#pragma once
#ifdef small
#undef small // Windows RPC headers define this name before the portable fog code.
#endif
#include "settings_schema.h"
#include "grade_lut_binding.h"
#include <future>

namespace nl11 {
struct Appearance {
    NorthlightCelestialProfiles::Table profiles;
    NorthlightGradeLut::Worker worker;
    NorthlightGradeLut::Requests requests;
    NorthlightTone::BakeKeys uploaded{};
    uint64_t serial=0;
    ComPtr<ID3D11ShaderResourceView> volumes[3];
    bool loaded=false;

    explicit Appearance(const std::filesystem::path &root,const NorthlightCelestialProfiles::Table *preview=nullptr) {
        if (preview) { profiles=*preview; loaded=true; return; }
        std::string error;
        loaded=NorthlightCelestialProfiles::load(NorthlightFiles::pathUtf8(root/"celestial-profiles.ini"),profiles,error)
            && NorthlightSettings::applyAppearancePreset(profiles,root);
    }

    bool prepare(ID3D11Device *d,const NorthlightCelestialProfiles::Profile &p,
                 const NorthlightTone::TimeWeights &clock,float (&weights)[4]) {
        const auto keys=NorthlightTone::makeBakeKeys(p.grade,p.toneStrength);
        const auto &result=requests.resolve(worker,keys);
        if (!result) return false;
        if (serial!=result->serial) {
            constexpr UINT n=NorthlightTone::CubeSize;
            D3D11_TEXTURE3D_DESC desc{n,n,n,1,DXGI_FORMAT_R16G16B16A16_UNORM,D3D11_USAGE_IMMUTABLE,D3D11_BIND_SHADER_RESOURCE,0,0};
            ComPtr<ID3D11ShaderResourceView> next[3];
            for (unsigned i=0;i<3;++i) if (const auto &volume=result->volumes[i]) {
                const auto binding=NorthlightGradeLut::binding(*result,i,uploaded,volumes[i].Get()!=nullptr);
                if (!binding.upload) {
                    next[i]=binding.source==i?volumes[i]:next[binding.source];
                    continue;
                }
                ComPtr<ID3D11Texture3D> texture;
                D3D11_SUBRESOURCE_DATA pixels{volume->rgba.data(),n*8,n*n*8};
                if (FAILED(d->CreateTexture3D(&desc,&pixels,&texture)) ||
                    FAILED(d->CreateShaderResourceView(texture.Get(),nullptr,&next[i]))) return false;
            }
            for (unsigned i=0;i<3;++i) volumes[i]=std::move(next[i]);
            uploaded=keys;
            serial=result->serial;
        }
        weights[0]=volumes[0]?clock.day:0;
        weights[1]=volumes[1]?clock.dusk:0;
        weights[2]=volumes[2]?clock.night:0;
        return weights[0]+weights[1]+weights[2]>0;
    }
};
}
