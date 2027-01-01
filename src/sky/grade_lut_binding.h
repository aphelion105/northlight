#pragma once
#include "grade_lut_worker.h"

namespace NorthlightGradeLut {

// One render owner and one worker. A completed result is immutable until
// the requested keys change. Warm frames never need the worker's mutex.
class Requests {
    using Clock=std::chrono::steady_clock;
    static constexpr std::chrono::milliseconds FirstRetry{250},MaxRetry{4000};
    NorthlightTone::BakeKeys requested{};
    std::shared_ptr<const Result> completed;
    Clock::time_point retryAt{};
    std::chrono::milliseconds delay=FirstRetry;
    bool submitted=false;

    void failed(Clock::time_point now){
        submitted=false;
        retryAt=now+delay;
        delay=std::min(delay*2,MaxRetry);
    }
public:
    bool ready(const NorthlightTone::BakeKeys& keys)const{
        return completed&&keys==requested;
    }
    // Supersede queued work immediately. Only failures for this exact
    // key delay resubmission. Invalid packs already fall back to a CPU bake.
    template<class Source>
    const std::shared_ptr<const Result>& resolve(Source& worker,const NorthlightTone::BakeKeys& keys,
                                                  Clock::time_point now){
        if(keys!=requested){
            completed.reset();
            requested=keys;submitted=false;
            retryAt=now;delay=FirstRetry;
        }
        if(completed)return completed;
        if(!submitted){
            if(now<retryAt)return completed;
            if(!worker.request(keys)){failed(now);return completed;}
            submitted=true;
        }
        completed=worker.ready(keys);
        if(!completed){
            std::array<char,80> reason{};
            if(worker.failed(keys,reason))failed(now);
        }
        return completed;
    }
    template<class Source>
    const std::shared_ptr<const Result>& resolve(Source& worker,const NorthlightTone::BakeKeys& keys){
        return ready(keys)?completed:resolve(worker,keys,Clock::now());
    }
};

struct Binding {
    unsigned source;
    bool upload;
};

// Called for nonempty stops in clock order. For Vulkan, a staged match
// still needs the owning command buffer's separate completion check.
inline Binding binding(const Result& grade,unsigned i,const NorthlightTone::BakeKeys& staged,
                       bool valid,const float* weights=nullptr){
    const auto& volume=grade.volumes[i];
    if(valid&&staged[i]==volume->key)return {i,false};
    for(unsigned j=0;j<i;++j){
        if(weights&&weights[j]<=0.f)continue;
        const auto& other=grade.volumes[j];
        if(other&&(volume==other||volume->key==other->key))return {j,false};
    }
    return {i,true};
}
}
