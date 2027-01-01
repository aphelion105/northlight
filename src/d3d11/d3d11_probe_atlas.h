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
    bool uploadDetail(ID3D11Device* device,const std::shared_ptr<const Detail>& bank,float now){
        auto& view=maps[Channels+1];
        if(view&&bank&&bank==lastDetail.lock())return true;
        view.Reset();lastDetail.reset();detailWindow={};
        if(!bank)return true;
        if(bank->pixels.size()!=size_t(Detail::Width)*Detail::Height)return false;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=Detail::Width;desc.Height=Detail::Height;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;desc.Usage=D3D11_USAGE_IMMUTABLE;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{bank->pixels.data(),UINT(Detail::Width*sizeof(Detail::Texel)),0};
        ComPtr<ID3D11Texture2D> texture;
        if(FAILED(device->CreateTexture2D(&desc,&data,&texture))||
           FAILED(device->CreateShaderResourceView(texture.Get(),nullptr,&view)))return false;
        detailWindow=bank->window(now);lastDetail=bank;
        return true;
    }
    ComPtr<ID3D11Texture2D> textures[Channels+1];
    Layers uploaded;
    std::string uploadedMap;
    uint64_t serial=0;
#ifdef NORTHLIGHT_D3D11_PROBE_UPDATES_TEST
    unsigned updateCalls=0;
    uint64_t updateBytes=0;
#endif

    // The single solve future reads these CPU banks. Only its consumer can
    // replace them, after pending.get() has joined the worker.
    void compare(Delta& delta,const std::string& map,const Layers& banks)const{
        // This atlas has no local visibility texture.
        delta.compare<false>(serial,uploadedMap,uploaded[0],&uploaded[1],map,banks[0],&banks[1]);
    }

    bool upload(ID3D11Device *d,const std::string &map,unsigned n,Layers banks,float seconds,const Delta& delta={}) {
        for(const auto& bank:banks)if(!n||bank.size()!=size_t(n)*n*n)return false;
        // A dense publication can repack into its resident layout on the
        // same immediate context. A mismatched nonzero base is a stale
        // patch and still requires a fresh, independent texture set.
        const bool sameLayout=serial&&atlasSize==n&&uploadedMap==map;
        const bool patch=sameLayout&&delta.matches(serial);
        const bool reuse=sameLayout&&(!delta.baseSerial||patch);
        const uint64_t nextSerial=serial+1;
        std::string nextMap=map;
        ComPtr<ID3D11Texture2D> fresh[Channels+1];
        ComPtr<ID3D11ShaderResourceView> next[Channels+1];
        const auto sizeFor=[&](unsigned i){
            return i==Channels?NorthlightGI::probePreviousSize(n,Levels):NorthlightGI::probeChannelSize(n,i,Levels);
        };
        if(!reuse)for(unsigned i=0;i<=Channels;++i){
            const auto size=sizeFor(i);
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=size.width;desc.Height=size.height;
            desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
            desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            if(FAILED(d->CreateTexture2D(&desc,nullptr,&fresh[i]))||
               FAILED(d->CreateShaderResourceView(fresh[i].Get(),nullptr,&next[i])))return false;
        }
        // A run must stay within a physical row of one z slice. The delta
        // visits slots in ascending order, so all channels share the same runs.
        // Bound each plane to 16 boxes. Beyond that use the full layer.
        constexpr unsigned MaxRuns=16;
        struct Rows {unsigned count=0,width[MaxRuns]{};};
        Rows rows[Levels];
        size_t scratch=patch?0:banks[0].size();
        if(patch)for(unsigned level=0;level<Levels;++level){
            auto& row=rows[level];
            unsigned previous=0;
            for(unsigned slot:delta.slots[level]){
                if(!row.count||slot!=previous+1||slot%n==0){
                    if(++row.count>MaxRuns)break;
                }
                const unsigned width=++row.width[row.count-1];
                if(width>1&&width>scratch)scratch=width;
                previous=slot;
            }
            if(row.count>MaxRuns)scratch=banks[level].size();
        }
        // All six moment rows, or the largest complete layer on overflow.
        std::vector<Texel> pixels(scratch*6);
        serial=0;
        for(unsigned level=0;level<Levels;++level){
            activation[level].begin(map,banks[level].size());
            history[level].begin(map,banks[level].size());
        }
        ComPtr<ID3D11DeviceContext> ctx;
        d->GetImmediateContext(&ctx);
        const auto update=[&](ID3D11Texture2D* texture,const D3D11_BOX& box,const void* source,unsigned pitch){
#ifdef NORTHLIGHT_D3D11_PROBE_UPDATES_TEST
            ++updateCalls;
            updateBytes+=uint64_t(box.right-box.left)*(box.bottom-box.top)*sizeof(Texel);
#endif
            ctx->UpdateSubresource(texture,0,&box,source,pitch,0);
        };
        for(unsigned level=0;level<Levels;++level){
            const NorthlightProbeUpload::Layer layer{banks[level],history[level],activation[level]};
            layer.publish(level,seconds,patch?&delta:nullptr);
            const size_t changes=delta.slots[level].size();
            for(unsigned i=0;i<=Channels;++i){
                if(patch&&(!changes||!NorthlightProbeUpload::needsPatch(i,delta,history[level].currentDirty(),
                                                                        history[level].previousDirty())))continue;
                auto* texture=reuse?textures[i].Get():fresh[i].Get();
                const auto size=sizeFor(i);
                const unsigned height=size.height/Levels;
                const unsigned planes=i==3?6:i==Channels?3:1;
                if(patch&&rows[level].count<=MaxRuns){
                    // Layer::patch emits all planes of a slot before the next
                    // slot. Consume each temporary value before it expires.
                    unsigned run=0,offset=0,plane=0;
                    layer.patch(i,level,n,seconds,delta,[&](unsigned x,unsigned y,const float* value){
                        const unsigned width=rows[level].width[run];
                        if(width==1)update(texture,{x,y,0,x+1,y+1,1},value,sizeof(Texel));
                        else{
                            Texel* row=pixels.data()+plane*width;
                            std::memcpy(&row[offset],value,sizeof(Texel));
                            if(offset+1==width)update(texture,{x-offset,y,0,x+1,y+1,1},row,width*sizeof(Texel));
                        }
                        if(++plane==planes){
                            plane=0;
                            if(++offset==width){offset=0;++run;}
                        }
                    });
                }else{
                    const unsigned pitch=size.width*sizeof(Texel);
                    layer.pack(i,pixels.data(),pitch,n,seconds);
                    const D3D11_BOX box{0,level*height,0,size.width,(level+1)*height,1};
                    update(texture,box,pixels.data(),pitch);
                }
            }
            layer.complete();
        }
        if(!reuse)for(unsigned i=0;i<=Channels;++i){
            textures[i]=std::move(fresh[i]);maps[i]=std::move(next[i]);
        }
        uploaded=std::move(banks);uploadedMap=std::move(nextMap);
        atlasSize=n;serial=nextSerial;
        return true;
    }
};
}
