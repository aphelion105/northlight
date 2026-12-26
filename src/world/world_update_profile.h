#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>

// Device-owned frame history. Workers only append fixed-size lifecycle events.
// Every timestamp uses the same monotonic clock as the renderer's Present rows.
class NorthlightWorldUpdateProfile {
public:
    using U=unsigned long long;
    enum Count {WorldCalls,WorldSkipped,Stage,PagesTouched,PagesCompleted,PagesReused,PageBytes,MaterialBytes,MeshNs,Commits,
        Requests,ActorRequests,Activations,Uploads,AtlasBytes,AtlasNs,FirstUses,
        ColdFaces,ResizedFaces,MovedFaces,MeshFaces,DynamicFaces,
        FogUpdates,FogReuses,FogComparisons,FogCamera,FogLighting,FogMedium,FogShadow,FogField,FogVariant,Counts};
    enum FogGroup {Camera,Lighting,Medium,Shadow,Field,Variant,FogGroups};
    using FogKeys=std::array<U,FogGroups>;
    static constexpr U HashSeed=14695981039346656037ull;
    struct Frame {
        std::array<U,Counts> n{};
        U endNs=0,build=0,generation=0,request=0,serial=0,dropped=0;
        size_t lastPage=SIZE_MAX;
        unsigned number=0;
        bool valid=false,reported=false;
    };
    struct Timer {
        U* ns;
        U start;
        explicit Timer(U* dest):ns(dest),start(dest?NorthlightStream::nowNs():0){}
        ~Timer(){if(ns)*ns+=NorthlightStream::nowNs()-start;}
    };
    static bool requested(){
        const char* value=std::getenv("NORTHLIGHT_PROFILE_UPDATES");
        return value&&value[0]=='1'&&!value[1];
    }
    static void hash(U& key,const void* p,size_t n){
        const auto* bytes=static_cast<const unsigned char*>(p);
        for(size_t i=0;i<n;++i){key^=bytes[i];key*=1099511628211ull;}
    }
#if defined(_WIN32) && !defined(_WIN64)
    // Retain the exact input bytes instead of multiplying a 64-bit FNV
    // accumulator for every byte on x86. An oversized future layout disables
    // reuse. Diagnostic group hashes keep their original representation.
    struct VolumeKey {
        std::array<unsigned char,1024> bytes{};
        size_t used=0;
        bool operator==(const VolumeKey& other)const{
            return used<=bytes.size()&&used==other.used&&!std::memcmp(bytes.data(),other.bytes.data(),used);
        }
        bool operator!=(const VolumeKey& other)const{return !(*this==other);}
    };
    static void hash(VolumeKey& key,const void* p,size_t n){
        if(key.used>key.bytes.size()||n>key.bytes.size()-key.used){
            key.used=key.bytes.size()+1;
            return;
        }
        std::memcpy(key.bytes.data()+key.used,p,n);
        key.used+=n;
    }
    static VolumeKey volumeSeed(){return {};}
#else
    using VolumeKey=U;
    static VolumeKey volumeSeed(){return HashSeed;}
#endif
    void fog(Frame& f,const FogKeys& keys,bool reused){
        ++f.n[reused?FogReuses:FogUpdates];
        if(fogKnown_){
            ++f.n[FogComparisons];
            for(unsigned i=0;i<FogGroups;++i)f.n[FogCamera+i]+=keys[i]!=fogKeys_[i];
        }
        fogKeys_=keys;fogKnown_=true;
    }
    struct Event {
        const char *family,*name;
        U id=0,serial=0,build=0,generation=0,bytes=0,related=0;
        unsigned reason=0,waitMs=0,partial=0;
    };
    void event(Event e,const Frame* frame=nullptr){
        if(!enabled_.load(std::memory_order_relaxed))return;
        std::lock_guard<std::mutex> lock(eventMutex_);
        if(!enabled_.load(std::memory_order_relaxed))return;
        if(eventCount_==events_.size()){++dropped_;return;}
        events_[eventCount_++]={e,NorthlightStream::nowNs(),frame?frame->number:0,frame!=nullptr};
    }
    Frame* begin(unsigned number,U device,bool enabled){
        if(!enabled){if(enabled_)reset("disabled");return nullptr;}
        if(!enabled_){
            device_=device;
            ++epoch_;
            enabled_.store(true,std::memory_order_relaxed);
            logf("WORLD_UPDATE event=epoch device=%llu epoch=%u rendererFrame=%u monotonicNs=%llu",device_,epoch_,number,U(NorthlightStream::nowNs()));
        }
        if(current_&&current_->number==number)return current_;
        if(current_)finish();
        auto& f=frames_[number%frames_.size()];
        f={};f.valid=true;f.number=number;current_=&f;
        return current_;
    }
    void finish(){
        if(!current_)return;
        Frame& f=*current_;
        f.endNs=NorthlightStream::nowNs();
        f.dropped=drain();f.n[WorldSkipped]=!f.n[WorldCalls];
        if(f.n[Stage]){
            logf("MESH_UPDATE event=stage device=%llu epoch=%u rendererFrame=%u rendererFrameKnown=1 monotonicNs=%llu buildId=%llu meshGeneration=%llu pagesTouched=%llu pagesCompleted=%llu pagesReused=%llu pageBytes=%llu materialBytes=%llu deviceCpuNs=%llu commits=%llu",
                device_,epoch_,f.number,f.endNs,f.build,f.generation,f.n[PagesTouched],f.n[PagesCompleted],f.n[PagesReused],f.n[PageBytes],f.n[MaterialBytes],f.n[MeshNs],f.n[Commits]);
        }
        if(!windowFrames_)first_=f.number;
        ++windowFrames_;last_=f.number;
        window_.build=f.build;window_.generation=f.generation;window_.request=f.request;window_.serial=f.serial;
        for(unsigned i=0;i<Counts;++i)window_.n[i]+=f.n[i];
        current_=nullptr;
        if(windowFrames_==120)flushWindow("period");
    }
    void report(unsigned number){
        if(!enabled_)return;
        Frame& f=frames_[number%frames_.size()];
        if(f.valid&&f.number==number&&f.endNs){
            if(!f.reported){f.reported=true;write("frame",f,number,number,1,"retained");}
        }else{
            auto& missing=missing_[number%missing_.size()];
            if(missing==U(number)+1)return;
            missing=U(number)+1;
            logf("WORLD_UPDATE event=unavailable device=%llu epoch=%u rendererFrame=%u monotonicNs=%llu reason=outside-retained-history",device_,epoch_,number,U(NorthlightStream::nowNs()));
        }
    }
    void reset(const char* reason){
        if(!enabled_.exchange(false))return;
        finish();drain();flushWindow(reason);
        for(auto& f:frames_)f.valid=false;
        missing_.fill(0);fogKnown_=false;usedSerial=0;
    }
    U usedSerial=0;
    void atlasChannel(const Frame& frame,U request,U serial,bool partial,const char* channel,bool available,bool comparable,U written,U fine,U coarse)const{
        logf("GI_ATLAS_CHANNEL device=%llu epoch=%u rendererFrame=%u requestId=%llu serial=%llu partial=%u channel=%s available=%u comparable=%u writtenBytes=%llu fineChangedTexelBytes=%llu coarseChangedTexelBytes=%llu",
             device_,epoch_,frame.number,request,serial,unsigned(partial),channel,unsigned(available),unsigned(comparable),written,fine,coarse);
    }
private:
    struct Timed {Event e{};U ns=0;unsigned frame=0;bool frameKnown=false;};
    static constexpr unsigned History=256;
    std::array<Frame,History> frames_{};
    std::array<U,History> missing_{};
    Frame* current_=nullptr;
    Frame window_{};
    FogKeys fogKeys_{};
    bool fogKnown_=false;
    U device_=0,droppedWindow_=0;
    unsigned epoch_=0,windowFrames_=0,first_=0,last_=0;
    std::atomic<bool> enabled_{false};
    std::mutex eventMutex_;
    std::array<Timed,96> events_{};
    unsigned eventCount_=0,dropped_=0;
    unsigned drain(){
        std::unique_lock<std::mutex> lock(eventMutex_);
        if(!eventCount_&&!dropped_)return 0;
        std::array<Timed,96> batch;
        const auto count=eventCount_,lost=dropped_;
        std::copy_n(events_.begin(),count,batch.begin());
        eventCount_=0;droppedWindow_+=lost;dropped_=0;
        lock.unlock();
        for(unsigned i=0;i<count;++i){
            const auto& row=batch[i];const auto& e=row.e;
            logf("%s_UPDATE event=%s device=%llu epoch=%u rendererFrame=%u rendererFrameKnown=%u monotonicNs=%llu requestId=%llu serial=%llu buildId=%llu generation=%llu bytes=%llu relatedId=%llu reasonBits=%u waitMs=%u partial=%u",
                e.family,e.name,device_,epoch_,row.frame,unsigned(row.frameKnown),row.ns,e.id,e.serial,e.build,e.generation,e.bytes,e.related,e.reason,e.waitMs,e.partial);
        }
        return lost;
    }
    void flushWindow(const char* reason){
        if(!windowFrames_&&!droppedWindow_)return;
        window_.endNs=NorthlightStream::nowNs();
        window_.dropped=droppedWindow_;
        write("window",window_,first_,last_,windowFrames_,reason);
        window_={};windowFrames_=0;droppedWindow_=0;
    }
    void write(const char* event,const Frame& f,unsigned first,unsigned last,unsigned size,const char* reason){
        const auto& n=f.n;
        logf("WORLD_UPDATE event=%s device=%llu epoch=%u rendererFrame=%u firstFrame=%u samples=%u monotonicNs=%llu reason=%s droppedEvents=%llu buildId=%llu meshGeneration=%llu requestId=%llu serial=%llu worldCalls=%llu worldSkipped=%llu stageFrames=%llu pagesTouched=%llu pagesCompleted=%llu pagesReused=%llu pageBytes=%llu materialBytes=%llu meshCpuNs=%llu commits=%llu requests=%llu actorRequests=%llu activations=%llu uploads=%llu atlasBytes=%llu atlasCpuNs=%llu firstUses=%llu pointCold=%llu pointResized=%llu pointMoved=%llu pointMesh=%llu pointDynamic=%llu fogUpdates=%llu fogReuses=%llu fogComparisons=%llu fogCamera=%llu fogLighting=%llu fogMedium=%llu fogShadow=%llu fogField=%llu fogVariant=%llu",
            event,device_,epoch_,last,first,size,f.endNs,reason,f.dropped,f.build,f.generation,f.request,f.serial,
            n[WorldCalls],n[WorldSkipped],n[Stage],n[PagesTouched],n[PagesCompleted],n[PagesReused],n[PageBytes],n[MaterialBytes],n[MeshNs],n[Commits],
            n[Requests],n[ActorRequests],n[Activations],n[Uploads],n[AtlasBytes],n[AtlasNs],n[FirstUses],
            n[ColdFaces],n[ResizedFaces],n[MovedFaces],n[MeshFaces],n[DynamicFaces],n[FogUpdates],n[FogReuses],n[FogComparisons],
            n[FogCamera],n[FogLighting],n[FogMedium],n[FogShadow],n[FogField],n[FogVariant]);
    }
};
