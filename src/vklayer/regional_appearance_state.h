#pragma once

#include "../sky/grade_lut_worker.h"
#include <algorithm>
#include <chrono>

// A new region supersedes queued work immediately. Only failures for the
// current key are delayed. Invalid packs already fall back to a CPU bake.
class StockGradeRequests {
    using Clock=std::chrono::steady_clock;
    static constexpr std::chrono::milliseconds FirstRetry{250},MaxRetry{4000};
    NorthlightTone::BakeKeys requested{};
    Clock::time_point retryAt{};
    std::chrono::milliseconds delay=FirstRetry;
    bool submitted=false;

    void failed(Clock::time_point now){
        submitted=false;
        retryAt=now+delay;
        delay=std::min(delay*2,MaxRetry);
    }
public:
    template<class Worker>
    std::shared_ptr<const NorthlightGradeLut::Result> resolve(Worker& worker,const NorthlightTone::BakeKeys& keys,Clock::time_point now){
        if(keys!=requested){
            requested=keys;submitted=false;
            retryAt=now;delay=FirstRetry;
        }
        if(!submitted){
            if(now<retryAt)return {};
            if(!worker.request(keys)){failed(now);return {};}
            submitted=true;
        }
        auto grade=worker.ready(keys);
        if(!grade){
            std::array<char,80> reason{};
            if(worker.failed(keys,reason))failed(now);
        }
        return grade;
    }
};

struct StockAppearance {
    std::mutex lock;
    bool supported=false,logged=false;
    unsigned uploads=0;
    StockGradeRequests requests;
    NorthlightGradeLut::Worker worker;
};
