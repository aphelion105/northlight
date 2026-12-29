#pragma once
#include "held_light_crop.h"
#include <array>
#include <chrono>
#include <future>
#include <memory>
#include <utility>

namespace nlvk {
// A std::launch::async future can join on destruction. Only release ready
// futures during recording. Workers retain their geometry, never the device.
template<class Build> class PointCasterJobs {
    struct Map {};
    using Result=std::future<Build>;
    static bool ready(const Result& result){
        return result.valid()&&result.wait_for(std::chrono::seconds(0))==std::future_status::ready;
    }
public:
    static constexpr uint64_t ArenaBytes=8ull<<20,HeldArenaBytes=2*ArenaBytes;
    static constexpr uint64_t RetiredArenaBudget=32ull<<20;

    struct Pending {
        PointCasterKey key;
        Result result;
        std::weak_ptr<Map> map;
        bool active()const{return result.valid()&&!map.expired();}
        bool finished()const{return active()&&ready(result);}
        // When the retirement slots are full, leave the cancelled job in
        // its original slot until it exits. Never consume its result.
        void discardCancelled(){
            if(result.valid()&&map.expired()&&ready(result))result={};
        }
        bool available(){
            discardCancelled();
            return !result.valid();
        }
    };

    template<class Work> void start(Pending& job,const PointCasterKey& key,Work work){
        if(!job.available())return;
        if(!current)current=std::make_shared<Map>();
        job.key=key;
        job.map=current;
        job.result=std::async(std::launch::async,std::move(work),job.map);
    }
    void collect(){
        for(auto& result:retired)if(ready(result))result={};
    }
    template<class Slots,class Ahead> void changeMap(Slots& slots,Ahead& ahead){
        current.reset(); // Cancel even if the player immediately returns to this map.
        collect();
        for(auto& slot:slots)retire(slot.casters.pending);
        for(auto& load:ahead)retire(load.pending);
    }
    template<class Slots,class Ahead> void drain(Slots& slots,Ahead& ahead){
        current.reset();
        for(auto& slot:slots)slot.casters.pending.result={};
        for(auto& load:ahead)load.pending.result={};
        for(auto& result:retired)result={};
    }
private:
    // Reserve the largest packed arena for each extra build. No growth
    // beyond this fixed number of jobs, even on repeated teleports.
    std::array<Result,RetiredArenaBudget/HeldArenaBytes> retired;
    std::shared_ptr<Map> current;
    void retire(Pending& job){
        if(job.available())return;
        for(auto& result:retired)if(!result.valid()){
            result=std::move(job.result);
            return;
        }
    }
};
}
