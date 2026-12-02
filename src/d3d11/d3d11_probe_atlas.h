#pragma once
#include "probe_cascade.h"
#include "probe_texture_upload.h"

namespace nl11 {
struct ProbeTextures {
    using Texel=std::array<float,4>;
    using Layers=std::array<std::vector<NorthlightGI::ProbeAtlasEntry>,NorthlightGI::ProbeCascadeCount>;
    unsigned atlasSize=0;
    NorthlightProbeActivation activation[NorthlightGI::ProbeCascadeCount];
    NorthlightProbeBlend::Mirror history[NorthlightGI::ProbeCascadeCount];
    ComPtr<ID3D11ShaderResourceView> maps[6];

    bool upload(ID3D11Device *d,const std::string &map,unsigned n,const Layers &banks,float seconds) {
        const unsigned layers=unsigned(banks.size());
        ComPtr<ID3D11Texture2D> textures[6];
        ComPtr<ID3D11ShaderResourceView> next[6];
        std::vector<Texel> pixels(size_t(n)*n*n*6*layers);
        for (unsigned i=0;i<6;++i) {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=n*n*(i==5?3:1); desc.Height=n*layers*(i==3?6:1);
            desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
            desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(d->CreateTexture2D(&desc,nullptr,&textures[i])) ||
                FAILED(d->CreateShaderResourceView(textures[i].Get(),nullptr,&next[i]))) return false;
        }
        for (unsigned level=0;level<layers;++level) {
            activation[level].begin(map,banks[level].size());
            history[level].begin(map,banks[level].size());
            history[level].publish(banks[level],seconds);
        }
        ComPtr<ID3D11DeviceContext> ctx;
        d->GetImmediateContext(&ctx);
        for (unsigned i=0;i<6;++i) {
            const unsigned width=n*n*(i==5?3:1),height=n*(i==3?6:1),pitch=width*sizeof(Texel);
            for (unsigned level=0;level<layers;++level) {
                auto *data=pixels.data()+level*width*height;
                if (i==5) NorthlightProbeUpload::previous(data,pitch,n,history[level]);
                else NorthlightProbeUpload::write(i,data,pitch,n,banks[level],history[level],activation[level],seconds,true,true);
            }
            ctx->UpdateSubresource(textures[i].Get(),0,nullptr,pixels.data(),pitch,0);
            maps[i]=std::move(next[i]);
        }
        atlasSize=n;
        return true;
    }
};
}
