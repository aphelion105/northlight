#pragma once
#include <d3d9.h>
#include <memory>
#include "probe_atlas_layout.h"
#include "probe_detail_volume.h"
#include "probe_texture_upload.h"
#include "probe_atlas_patch.h"
#include "world_probe_atlas_profile.h"

class NorthlightWorldProbeAtlas {
    using Atlas=std::vector<NorthlightGI::ProbeAtlasEntry>;
    using Detail=NorthlightGI::DetailProbeVolume;
    static constexpr unsigned Layers=NorthlightGI::ProbeCascadeCount;
    static constexpr unsigned Channels=NorthlightGI::ProbeAtlasChannels;

public:
    struct UploadWork {
        unsigned blendedSlots=0;
        bool current=false,previous=false,coarseReused=false;
        uint64_t uploadBytes=0;
        std::array<uint64_t,7> channelBytes{};
    };

    NorthlightWorldProbeAtlas()=default;
    NorthlightWorldProbeAtlas(const NorthlightWorldProbeAtlas&)=delete;
    NorthlightWorldProbeAtlas& operator=(const NorthlightWorldProbeAtlas&)=delete;
    ~NorthlightWorldProbeAtlas(){releaseTextures();}

    IDirect3DTexture9* channel(unsigned i)const{return current_[i];}
    IDirect3DTexture9* previous()const{return previous_;}
    IDirect3DTexture9* localVisibility()const{return local_;}
    IDirect3DTexture9* detail()const{return detailReady_?detail_:nullptr;}
    std::array<float,8> detailWindow()const{return detailWindow_;}

    // Optional on low-memory devices. A lost or refused texture leaves both
    // regular probe cascades usable and never displays an old window.
    template<class Permit>
    uint64_t uploadDetail(IDirect3DDevice9* d,const std::shared_ptr<const Detail>& bank,float now,const Permit& permit){
        if(detailReady_&&bank&&uploadedDetail_.lock()==bank)return 0;
        detailReady_=false;
        uploadedDetail_.reset();
        if(!bank){drop(detail_);return 0;}
        if(!detail_&&(!permit(Detail::Bytes)||FAILED(allocate(d,Detail::Width,Detail::Height,D3DFMT_A16B16G16R16F,detail_))))return 0;
        D3DLOCKED_RECT lock{};
        if(FAILED(detail_->LockRect(0,&lock,nullptr,0)))return 0;
        const auto row=Detail::Width*sizeof(Detail::Texel);
        for(unsigned y=0;y<Detail::Height;++y)
            std::memcpy(static_cast<uint8_t*>(lock.pBits)+size_t(y)*lock.Pitch,bank->pixels.data()+size_t(y)*Detail::Width,row);
        if(FAILED(detail_->UnlockRect(0))){drop(detail_);return 0;}
        detailWindow_=bank->window(now);
        uploadedDetail_=bank;
        detailReady_=true;
        return Detail::Bytes;
    }

    template<class Visit> void visitTextures(const Visit& visit)const{
        for(auto* texture:current_)visit(texture);
        visit(previous_);
        visit(local_);
        if(detail_)visit(detail_);
    }

    void accountMirror(NorthlightMemoryFootprint::Counter& cpu)const{
        localMirror_.accountMemory(cpu);
        cpu.vector(NorthlightMemoryFootprint::Probes,metadataScratch_);
        channelProfile_.accountMemory(cpu);
    }

    void releaseTextures(){
        drop(detail_);detailReady_=false;uploadedDetail_.reset();
        uploadedCoarse_.reset();
        channelProfile_.reset();
        std::vector<float>().swap(metadataScratch_);
        for(auto*& texture:current_)drop(texture);
        drop(previous_);
        drop(local_);
        invalidateCoefficientUploads();
        resetVisibility();
    }

    template<class Log> void profileChannels(const UploadWork& work,const Log& log){
        const unsigned n=NorthlightGI::probeLayout().atlas;
        for(unsigned i=0;i<Channels;++i)channelProfile_.record(i,current_[i],n,work.channelBytes[i],log);
        channelProfile_.record(5,previous_,n,work.channelBytes[5],log);
        channelProfile_.record(6,local_,n,work.channelBytes[6],log);
    }
    void resetChannelProfile(){channelProfile_.reset();}

    void resetVisibility(){patchBase_=0;localMirror_.reset();}
    void resetHistory(){
        detailReady_=false;uploadedDetail_.reset();
        patchBase_=0;
        uploadedCoarse_.reset();
        activation_.reset();
        blend_.reset();
        coarseActivation_.reset();
        coarseBlend_.reset();
    }

    void validateRetained(){
        if(detail_&&!matches(detail_,Detail::Width,Detail::Height,D3DFMT_A16B16G16R16F))drop(detail_);
        detailReady_=false;uploadedDetail_.reset();
        patchBase_=0;
        uploadedCoarse_.reset();
        const unsigned n=NorthlightGI::probeLayout().atlas;
        for(unsigned i=0;i<Channels;++i)
            if(current_[i]&&!matches(current_[i],n*n,channelHeight(n,i),D3DFMT_A32B32G32R32F))drop(current_[i]);
        if(previous_&&!matches(previous_,n*n*3,n*Layers,D3DFMT_A32B32G32R32F))drop(previous_);
        const auto local=NorthlightGI::LocalProbeVisibility::atlas(n,Layers);
        if(local_&&!matches(local_,local.width,local.height,D3DFMT_A16B16G16R16F)){
            drop(local_);
            resetVisibility();
        }
    }

    template<class Permit,class Required,class Log>
    bool create(IDirect3DDevice9* d,const Permit& permit,const Required& required,const Log& log){
        const unsigned n=NorthlightGI::probeLayout().atlas;
        for(unsigned i=0;i<Channels;++i)if(!current_[i]){
            const UINT height=channelHeight(n,i);
            if(!permit(uint64_t(n)*n*height*16)||!required(allocate(d,n*n,height,D3DFMT_A32B32G32R32F,current_[i]),"GI probe texture"))return false;
            if(i<3)invalidateCoefficientUploads();
            else metadataReady_[i-3]=false;
        }
        if(!local_){
            const auto layout=NorthlightGI::LocalProbeVisibility::atlas(n,Layers);
            if(!permit(uint64_t(layout.width)*layout.height*8)||!required(allocate(d,layout.width,layout.height,D3DFMT_A16B16G16R16F,local_),"GI local visibility texture"))return false;
            resetVisibility();
            log("GI local visibility atlas=%ux%u probes=%llu bytesPerProbe=648 staticGeometryOnly=1",layout.width,layout.height,(unsigned long long)(uint64_t(n)*n*n*Layers));
        }
        if(previous_)return true;
        if(!permit(uint64_t(n)*n*3*n*Layers*16))return false;
        const HRESULT hr=allocate(d,n*n*3,n*Layers,D3DFMT_A32B32G32R32F,previous_);
        if(hr==E_OUTOFMEMORY||hr==D3DERR_OUTOFVIDEOMEMORY)return required(hr,"GI probe blend texture");
        if(FAILED(hr)){
            static bool logged=false;
            if(!logged){logged=true;log("GI probe blend texture unavailable; same-key probe re-publication switches instantly");}
        }else invalidateCoefficientUploads();
        return true;
    }

    template<class Check>
    bool upload(const std::string& map,const Atlas& fine,const std::shared_ptr<const Atlas>& coarseBank,float now,
                UploadWork& work,const Check& check,bool countBytes=false,uint64_t serial=0,
                const NorthlightGI::ProbeAtlasDelta* delta=nullptr){
        const unsigned n=NorthlightGI::probeLayout().atlas;
        // CoarseProbeLayer publishes a fresh immutable bank for every change.
        // Fine-only updates leave the distant blend and activation times intact.
        // Clear the certificate before any write so a failed upload cannot reuse it.
        const bool sameCoarse=previous_&&coarseBank&&uploadedCoarse_.lock()==coarseBank&&
            uploadedMap_==map&&metadataReady_[0]&&metadataReady_[1]&&
            !coarseBlend_.currentDirty()&&!coarseBlend_.previousDirty();
        const bool patch=delta&&delta->matches(patchBase_)&&uploadedMap_==map&&previous_;
        patchBase_=0;
        uploadedCoarse_.reset();
        if(fine.size()!=NorthlightGI::probeLayout().atlasSize()||(coarseBank&&coarseBank->size()!=fine.size()))return false;
        // A missing distant bank is already empty on a matching base. Only
        // materialize it if the full packer or the visibility mirror needs it.
        const bool checkVisibility=!patch||delta->visibility;
        const std::vector<unsigned>* visibilitySlots=nullptr;
#if defined(_WIN32) && !defined(_WIN64)
        if(patch&&delta->visibility&&!delta->visibilitySlots.empty()&&delta->visibilitySlots.size()<=fine.size()/4)
            visibilitySlots=&delta->visibilitySlots;
#endif
        const Atlas empty(coarseBank||!checkVisibility||visibilitySlots?0:fine.size());
        const auto& coarse=coarseBank?*coarseBank:empty;
        if(checkVisibility&&!uploadVisibility(n,fine,coarse,visibilitySlots,check,countBytes?&work.channelBytes[6]:nullptr))return false;
        work.uploadBytes+=work.channelBytes[6];
        activation_.begin(map);
        coarseActivation_.begin(map);
        blend_.begin(map);
        coarseBlend_.begin(map);
        const NorthlightProbeUpload::Layer layers[]={{fine,blend_,activation_},{coarse,coarseBlend_,coarseActivation_}};
        if(previous_){
            work.blendedSlots=layers[0].publish(0,now,patch?delta:nullptr);
            if(!sameCoarse)work.blendedSlots+=layers[1].publish(1,now,patch?delta:nullptr);
        }
        work.current=!previous_||blend_.currentDirty()||coarseBlend_.currentDirty();
        work.previous=previous_&&(blend_.previousDirty()||coarseBlend_.previousDirty());
        if(patch){
            if(!uploadPatch(n,layers,now,*delta,work,check,countBytes)){
                invalidateCoefficientUploads();
                metadataReady_[0]=metadataReady_[1]=false;
                return false;
            }
        }else if(!uploadFull(n,layers,now,sameCoarse,work,check,countBytes))return false;
        if(previous_){
            uploadedMap_=map;
            uploadedCoarse_=coarseBank;
            patchBase_=serial;
        }
        work.coarseReused=sameCoarse;
        return true;
    }

private:
    template<class Check>
    bool uploadFull(unsigned n,const NorthlightProbeUpload::Layer (&layers)[Layers],float now,bool sameCoarse,UploadWork& work,
                    const Check& check,bool countBytes){
        for(unsigned i=work.current?0:3;i<Channels;++i){
            auto write=[&](unsigned level,void* bits,size_t pitch){
                layers[level].pack(i,bits,pitch,n,now,previous_!=nullptr);
            };
            const unsigned width=n*n,rows=channelHeight(n,i)/Layers;
            uint64_t bytes=0;
            if(i<3){
                if(!uploadLayers(current_[i],width,rows,!previous_||blend_.currentDirty(),!previous_||coarseBlend_.currentDirty(),write,check,bytes))return false;
            }else if(!uploadMetadata(i,width,rows,sameCoarse,write,check,bytes))return false;
            if(countBytes){work.channelBytes[i]=bytes;work.uploadBytes+=bytes;}
        }
        if(work.current&&previous_){blend_.currentUploaded();coarseBlend_.currentUploaded();}
        if(work.previous){
            auto write=[&](unsigned level,void* bits,size_t pitch){layers[level].pack(Channels,bits,pitch,n,now);};
            uint64_t bytes=0;
            if(!uploadLayers(previous_,n*n*3,n,blend_.previousDirty(),coarseBlend_.previousDirty(),write,check,bytes))return false;
            if(countBytes){work.channelBytes[5]=bytes;work.uploadBytes+=bytes;}
            blend_.previousUploaded();
            coarseBlend_.previousUploaded();
        }
        return true;
    }

    // Managed textures retain all unchanged texels. Compare the packed
    // output too, since an SH change need not change every color or history.
    template<class Check>
    bool uploadPatch(unsigned n,const NorthlightProbeUpload::Layer (&layers)[Layers],float now,const NorthlightGI::ProbeAtlasDelta& delta,
                     UploadWork& work,const Check& check,bool countBytes){
        for(unsigned channel=work.current?0:3;channel<=Channels;++channel){
            const bool history=channel==Channels;
            if(!NorthlightProbeUpload::needsPatch(channel,delta,work.current,work.previous))continue;
            auto* texture=history?previous_:current_[channel];
            D3DLOCKED_RECT lock{};
            if(!check(texture->LockRect(0,&lock,nullptr,D3DLOCK_NO_DIRTY_UPDATE),"probe patch upload"))return false;
            const auto size=history?NorthlightGI::probePreviousSize(n,Layers):NorthlightGI::probeChannelSize(n,channel,Layers);
            NorthlightProbeUpload::DirtyRect area{size.width,size.height,0,0};
            auto put=[&](unsigned x,unsigned y,const float* value){
                auto* dst=static_cast<char*>(lock.pBits)+size_t(y)*lock.Pitch+size_t(x)*16;
                if(NorthlightProbeTexels::same(dst,value))return;
                std::memcpy(dst,value,16);
                area.include(x,y);
            };
            for(unsigned level=0;level<Layers;++level)layers[level].patch(channel,level,n,now,delta,put);
            if(!check(texture->UnlockRect(0),"probe patch unlock"))return false;
            if(!area.right)continue;
            const RECT dirty{LONG(area.left),LONG(area.top),LONG(area.right),LONG(area.bottom)};
            if(!check(texture->AddDirtyRect(&dirty),"probe patch dirty"))return false;
            if(countBytes){
                work.channelBytes[channel]=uint64_t(dirty.right-dirty.left)*(dirty.bottom-dirty.top)*16;
                work.uploadBytes+=work.channelBytes[channel];
            }
        }
        for(const auto& layer:layers)layer.complete();
        return true;
    }

    friend struct WorldScreenEffectsTest;
    static unsigned channelHeight(unsigned n,unsigned i){return NorthlightGI::probeChannelHeight(n,i,Layers);}
    static void drop(IDirect3DTexture9*& texture){if(texture){texture->Release();texture=nullptr;}}
    static HRESULT allocate(IDirect3DDevice9* d,UINT w,UINT h,D3DFORMAT format,IDirect3DTexture9*& texture){
        const HRESULT hr=d->CreateTexture(w,h,1,0,format,D3DPOOL_MANAGED,&texture,nullptr);
        if(FAILED(hr))drop(texture);
        return hr;
    }
    static bool matches(IDirect3DTexture9* texture,UINT w,UINT h,D3DFORMAT format){
        D3DSURFACE_DESC desc{};
        return SUCCEEDED(texture->GetLevelDesc(0,&desc))&&desc.Width==w&&desc.Height==h&&desc.Format==format&&desc.Pool==D3DPOOL_MANAGED;
    }
    void invalidateCoefficientUploads(){blend_.invalidateUploads();coarseBlend_.invalidateUploads();}

    template<class Write,class Check>
    static bool uploadLayers(IDirect3DTexture9* texture,unsigned width,unsigned rows,bool fine,bool coarse,
                             const Write& write,const Check& check,uint64_t& bytes){
        const unsigned begin=fine?0:1,end=coarse?2:1;
        const RECT rect={0,LONG(begin*rows),LONG(width),LONG(end*rows)};
        D3DLOCKED_RECT lock{};
        if(!check(texture->LockRect(0,&lock,&rect,0),"probe upload"))return false;
        for(unsigned level=begin;level<end;++level)
            write(level,static_cast<char*>(lock.pBits)+size_t(level-begin)*rows*lock.Pitch,size_t(lock.Pitch));
        if(!check(texture->UnlockRect(0),"probe unlock"))return false;
        bytes=uint64_t(end-begin)*rows*width*16;
        return true;
    }

    // Managed locks expose the previous packed texels. Compare one cascade at a
    // time and dirty only the enclosing rectangle, with no second persistent atlas.
    template<class Write,class Check>
    bool uploadMetadata(unsigned channel,unsigned width,unsigned rows,bool sameCoarse,const Write& write,const Check& check,uint64_t& bytes){
        bool& ready=metadataReady_[channel-3];
        auto* texture=current_[channel];
        const size_t rowBytes=size_t(width)*16;
        if(ready){
            const size_t required=size_t(width)*rows*4;
            try{if(metadataScratch_.size()<required)metadataScratch_.resize(required);}
            catch(const std::bad_alloc&){ready=false;}
        }
        if(!ready){
            ready=uploadLayers(texture,width,rows,true,true,write,check,bytes);
            return ready;
        }
        ready=false; // A failed unlock or dirty notification requires full initialization on retry.
        D3DLOCKED_RECT lock{};
        if(!check(texture->LockRect(0,&lock,nullptr,D3DLOCK_NO_DIRTY_UPDATE),"probe metadata upload"))return false;
        RECT dirty={LONG(width),LONG(rows*Layers),0,0};
        for(unsigned level=0;level<(sameCoarse?1u:Layers);++level){
            write(level,metadataScratch_.data(),rowBytes);
            for(unsigned y=0;y<rows;++y){
                const LONG atlasRow=LONG(level*rows+y);
                auto* target=static_cast<char*>(lock.pBits)+size_t(atlasRow)*lock.Pitch;
                const auto* source=reinterpret_cast<const char*>(metadataScratch_.data())+size_t(y)*rowBytes;
                if(!std::memcmp(target,source,rowBytes))continue;
                unsigned left=0,right=width;
                while(!std::memcmp(target+size_t(left)*16,source+size_t(left)*16,16))++left;
                while(right>left+1&&!std::memcmp(target+size_t(right-1)*16,source+size_t(right-1)*16,16))--right;
                std::memcpy(target+size_t(left)*16,source+size_t(left)*16,size_t(right-left)*16);
                dirty.left=std::min(dirty.left,LONG(left));dirty.right=std::max(dirty.right,LONG(right));
                dirty.top=std::min(dirty.top,atlasRow);dirty.bottom=std::max(dirty.bottom,atlasRow+1);
            }
        }
        if(!check(texture->UnlockRect(0),"probe metadata unlock"))return false;
        if(dirty.right){
            if(!check(texture->AddDirtyRect(&dirty),"probe metadata dirty"))return false;
            bytes=uint64_t(dirty.right-dirty.left)*(dirty.bottom-dirty.top)*16;
        }
        ready=true;
        return true;
    }

    template<class Check> bool uploadVisibility(unsigned n,const Atlas& fine,const Atlas& coarse,const std::vector<unsigned>* visibilitySlots,
                                                const Check& check,uint64_t* bytes){
        if(!visibilitySlots&&!localMirror_.changed(fine,coarse))return true;
        if(!local_||!localMirror_.prepare(fine.size()*Layers))return false;
        D3DLOCKED_RECT lock{};
        if(!check(local_->LockRect(0,&lock,nullptr,D3DLOCK_NO_DIRTY_UPDATE),"probe local visibility upload"))return false;
        const auto dirty=localMirror_.write(lock.pBits,size_t(lock.Pitch),n,fine,Layers,coarse,visibilitySlots);
        const RECT rect={LONG(dirty.left),LONG(dirty.top),LONG(dirty.right),LONG(dirty.bottom)};
        if(check(local_->UnlockRect(0),"probe local visibility unlock")&&
           (!dirty.right||check(local_->AddDirtyRect(&rect),"probe local visibility dirty"))){
            if(bytes&&dirty.right)*bytes+=uint64_t(dirty.right-dirty.left)*(dirty.bottom-dirty.top)*8;
            return true;
        }
        resetVisibility();
        return false;
    }

    IDirect3DTexture9* current_[Channels]={};
    IDirect3DTexture9 *previous_=nullptr,*local_=nullptr;
    NorthlightProbeActivation activation_,coarseActivation_;
    NorthlightProbeBlend::Mirror blend_,coarseBlend_;
    NorthlightProbeUpload::LocalVisibilityMirror localMirror_;
    NorthlightProbeAtlasProfile channelProfile_;
    std::weak_ptr<const Atlas> uploadedCoarse_;
    IDirect3DTexture9* detail_=nullptr;
    bool detailReady_=false;
    std::array<float,8> detailWindow_{};
    std::weak_ptr<const Detail> uploadedDetail_;
    uint64_t patchBase_=0;
    std::string uploadedMap_;
    bool metadataReady_[2]{};
    std::vector<float> metadataScratch_;
};
