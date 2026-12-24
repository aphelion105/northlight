#pragma once
#include "tideglass_static_mirror_state.h"
#include "../water/tideglass_x64_inputs.h"
#include <vector>

// The ships a reflection shows. Their models load once per display, their poses change every frame.
namespace nlvk::ship_reflections {

inline constexpr unsigned Displays=4,Instances=8;
inline constexpr uint32_t NoModel=~0u;
// A shader row holds a model's first word as a float, which is exact up to 2^24.
inline constexpr VkDeviceSize ModelBudget=64ull*1024*1024;
using DisplaySlots=std::array<uint32_t,Displays>;

struct Build {
    static_mirror::Arena arena;   // the models one after another, each with its own header
    std::array<bool,Displays> unavailable{};   // asset failures only, never competition for space
    DisplaySlots displays{},first{NoModel,NoModel,NoModel,NoModel};
};

// Shader rows of one ship: world to object, with the origin in w, then the model's first word.
inline bool instanceRows(const ReflectionObject& ship,uint32_t first,float (*rows)[4]){
    if(!ValidReflectionObject(ship)||first>ModelBudget/4)return false;
    const float* m=ship.transform;
    const auto minor=[&](unsigned a,unsigned b,unsigned c,unsigned d){return double(m[a])*m[b]-double(m[c])*m[d];};
    const double cofactor[3][3]={{minor(5,10,6,9),minor(6,8,4,10),minor(4,9,5,8)},
                                 {minor(2,9,1,10),minor(0,10,2,8),minor(1,8,0,9)},
                                 {minor(1,6,2,5),minor(2,4,0,6),minor(0,5,1,4)}};
    const double determinant=m[0]*cofactor[0][0]+m[1]*cofactor[0][1]+m[2]*cofactor[0][2];
    for(unsigned axis=0;axis<3;++axis){
        for(unsigned i=0;i<3;++i)rows[axis][i]=float(cofactor[axis][i]/determinant);
        rows[axis][3]=m[12+axis];
    }
    rows[3][0]=float(first);
    return true;
}

struct Models {
    DisplaySlots slots{},requested{},built{},first{NoModel,NoModel,NoModel,NoModel};
    struct Failure {uint32_t display;uint64_t retryAt;};
    std::vector<Failure> missing;
    std::future<Build> pending;
    std::shared_ptr<std::atomic<bool>> cancelled;
    std::shared_ptr<const static_mirror::DeviceArena> active;
    std::weak_ptr<const static_mirror::DeviceArena> retiring;
    uint64_t retryAt=0;

    uint32_t find(uint32_t display)const{
        if(active)for(unsigned i=0;i<Displays;++i)if(display&&built[i]==display)return first[i];
        return NoModel;
    }
    void cancel(){if(cancelled)cancelled->store(true,std::memory_order_relaxed);}
    void release(){
        cancel();
        if(pending.valid()&&pending.wait_for(std::chrono::seconds(0))==std::future_status::ready)pending={};
        if(!active||!retiring.expired())return;
        retiring=active;active.reset();built=slots={};
    }

    // `start(displays,cancelled)` returns the future of a build, `upload(arena)` its device copy. Models already
    // resident keep serving their displays while the next set loads.
    template<class Start,class Upload>
    void update(const ReflectionObject* ships,unsigned count,const float* camera,uint64_t now,Start&& start,Upload&& upload){
        // Scene decoding and tree construction can report memory pressure as an asset failure.
        // Back off per display so a broken file does not block the other ships or retry every frame.
        constexpr uint64_t RetryMs=3000,AssetRetryMs=60000;
        missing.erase(std::remove_if(missing.begin(),missing.end(),[&](const Failure& f){return now>=f.retryAt;}),missing.end());
        if(pending.valid()&&retiring.expired()&&pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            const bool dropped=cancelled->load(std::memory_order_relaxed);
            bool good=false;
            try {
                const auto next=pending.get();
                if(!dropped){
                    std::shared_ptr<const static_mirror::DeviceArena> uploaded;
                    // A failed retry can displace a working ship from the requested slots.
                    // Keep the current allocation if every packed model is already resident.
                    bool addsModel=false;
                    for(unsigned i=0;i<Displays;++i)
                        if(next.first[i]!=NoModel&&find(next.displays[i])==NoModel)addsModel=true;
                    const bool failedAsset=std::any_of(next.unavailable.begin(),next.unavailable.end(),[](bool failed){return failed;});
                    good=next.arena.words.empty()||(failedAsset&&!addsModel)||(uploaded=upload(next.arena));
                    if(good)for(unsigned i=0;i<Displays;++i)
                        if(next.displays[i]&&next.unavailable[i])missing.push_back({next.displays[i],now+AssetRetryMs});
                    if(uploaded){
                        retiring=active;active=std::move(uploaded);built=next.displays;first=next.first;
                        // A failed asset can retry even with the same neighbors after the cooldown.
                        for(unsigned i=0;i<Displays;++i)if(next.unavailable[i])built[i]=0;
                    }
                }
            }catch(const std::exception&){good=false;}
            if(!good&&!dropped)retryAt=now+RetryMs;
        }
        ReflectionObject usable[kMaxReflectionObjects];
        unsigned kept=0;
        for(unsigned i=0;i<count&&kept<kMaxReflectionObjects;++i)
            if(std::none_of(missing.begin(),missing.end(),[&](const Failure& f){return f.display==ships[i].display;}))
                usable[kept++]=ships[i];
        // Keep the current allocation while it serves all live ships. When a new one needs
        // loading, pack only live displays, nearest first, so old ports cannot crowd them out.
        slots={};
        SelectLiveDisplays(slots,usable,kept,camera);
        if(active&&slots==built)return;   // a partial fit needs a different selection to try again
        const bool resident=std::all_of(slots.begin(),slots.end(),[&](uint32_t display){return !display||find(display)!=NoModel;});
        if(resident||pending.valid()||!retiring.expired()||now<retryAt)return;
        requested=slots;
        try {
            cancelled=std::make_shared<std::atomic<bool>>(false);
            pending=start(requested,cancelled);
        }catch(const std::exception&){retryAt=now+RetryMs;}
    }
};

} // namespace nlvk::ship_reflections
