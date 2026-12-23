#pragma once
#include "probe_cascade.h"
#include "probe_atlas_patch.h"
#include "probe_detail_volume.h"

namespace nl11 {
struct ProbeTextures {
    using Texel=NorthlightProbeTexels::Texel;
    using Delta=NorthlightGI::ProbeAtlasDelta;
    static constexpr unsigned Levels=NorthlightGI::ProbeCascadeCount,Channels=NorthlightGI::ProbeAtlasChannels;
    using Layers=std::array<Delta::Atlas,Levels>;
    unsigned atlasSize=0;
    NorthlightProbeActivation activation[Levels];
    NorthlightProbeBlend::Mirror history[Levels];
    ComPtr<ID3D11ShaderResourceView> maps[Channels+2];
    using Detail=NorthlightGI::DetailProbeVolume;
    std::weak_ptr<const Detail> lastDetail;
    std::array<float,8> detailWindow{};
    void uploadDetail(ID3D11Device* device,const std::shared_ptr<const Detail>& bank,float now){
        auto& view=maps[Channels+1];
        if(view&&bank&&bank==lastDetail.lock())return;
        view.Reset();lastDetail.reset();
        if(!bank)return;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=Detail::Width;desc.Height=Detail::Height;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;desc.Usage=D3D11_USAGE_IMMUTABLE;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{bank->pixels.data(),UINT(Detail::Width*sizeof(Detail::Texel)),0};
        ComPtr<ID3D11Texture2D> texture;
        if(FAILED(device->CreateTexture2D(&desc,&data,&texture))||
           FAILED(device->CreateShaderResourceView(texture.Get(),nullptr,&view)))return;
        detailWindow=bank->window(now);lastDetail=bank;
    }
    ComPtr<ID3D11Texture2D> textures[Channels+1];
    Layers uploaded;
    std::string uploadedMap;
    uint64_t serial=0;

    // The single solve future reads these CPU banks. Only its consumer can
    // replace them, after pending.get() has joined the worker.
    void compare(Delta& delta,const std::string& map,const Layers& banks)const{
        delta.compare(serial,uploadedMap,uploaded[0],&uploaded[1],map,banks[0],&banks[1]);
    }

    bool upload(ID3D11Device *d,const std::string &map,unsigned n,Layers banks,float seconds,const Delta& delta={}) {
        for(const auto& bank:banks)if(!n||bank.size()!=size_t(n)*n*n)return false;
        const bool patch=delta.matches(serial)&&atlasSize==n&&uploadedMap==map;
        const uint64_t nextSerial=serial+1;
        std::string nextMap=map;
        ComPtr<ID3D11Texture2D> fresh[Channels+1];
        ComPtr<ID3D11ShaderResourceView> next[Channels+1];
        const auto sizeFor=[&](unsigned i){
            return i==Channels?NorthlightGI::probePreviousSize(n,Levels):NorthlightGI::probeChannelSize(n,i,Levels);
        };
        if(!patch)for(unsigned i=0;i<=Channels;++i){
            const auto size=sizeFor(i);
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=size.width;desc.Height=size.height;
            desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
            desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            if(FAILED(d->CreateTexture2D(&desc,nullptr,&fresh[i]))||
               FAILED(d->CreateShaderResourceView(fresh[i].Get(),nullptr,&next[i])))return false;
        }
        // Keep the number of immediate-context updates bounded. For a larger
        // change pack the affected layer in one box instead of one per texel.
        constexpr unsigned MaxBoxes=16;
        std::vector<Texel> pixels;
        if(!patch||delta.slots[0].size()>MaxBoxes/6||delta.slots[1].size()>MaxBoxes/6)
            pixels.resize(size_t(n)*n*n*6);
        serial=0;
        for(unsigned level=0;level<Levels;++level){
            activation[level].begin(map,banks[level].size());
            history[level].begin(map,banks[level].size());
        }
        ComPtr<ID3D11DeviceContext> ctx;
        d->GetImmediateContext(&ctx);
        for(unsigned level=0;level<Levels;++level){
            const NorthlightProbeUpload::Layer layer{banks[level],history[level],activation[level]};
            layer.publish(level,seconds,patch?&delta:nullptr);
            const size_t changes=delta.slots[level].size();
            for(unsigned i=0;i<=Channels;++i){
                if(patch&&(!changes||!NorthlightProbeUpload::needsPatch(i,delta,history[level].currentDirty(),
                                                                        history[level].previousDirty())))continue;
                auto* texture=patch?textures[i].Get():fresh[i].Get();
                const auto size=sizeFor(i);
                const unsigned height=size.height/Levels;
                if(patch&&changes*(i==3?6:i==Channels?3:1)<=MaxBoxes){
                    layer.patch(i,level,n,seconds,delta,[&](unsigned x,unsigned y,const float* value){
                        const D3D11_BOX box{x,y,0,x+1,y+1,1};
                        ctx->UpdateSubresource(texture,0,&box,value,sizeof(Texel),0);
                    });
                }else{
                    const unsigned pitch=size.width*sizeof(Texel);
                    layer.pack(i,pixels.data(),pitch,n,seconds);
                    const D3D11_BOX box{0,level*height,0,size.width,(level+1)*height,1};
                    ctx->UpdateSubresource(texture,0,&box,pixels.data(),pitch,0);
                }
            }
            layer.complete();
        }
        if(!patch)for(unsigned i=0;i<=Channels;++i){
            textures[i]=std::move(fresh[i]);maps[i]=std::move(next[i]);
        }
        uploaded=std::move(banks);uploadedMap=std::move(nextMap);
        atlasSize=n;serial=nextSerial;
        return true;
    }
};
}
