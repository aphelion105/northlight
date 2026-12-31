#pragma once
#include <algorithm>
#include <cstdint>
#include <new>

// Keep a separate retry clock per region or resource. Reset on a new
// request key or after a successful result. Times are monotonic milliseconds.
struct NorthlightResourceRetry {
    std::uint64_t next=0;
    unsigned delay=0;
    void fail(std::uint64_t now){
        delay=delay?std::min(2*delay,8000u):1000u;
        next=now+delay;
    }
    bool waiting(std::uint64_t now)const{return now<next;}
};

// Keep using the resident capacity outside this guard. After a failed
// expansion a smaller allocation may fit immediately. A larger one waits.
struct NorthlightResourceGrowth {
    NorthlightResourceRetry retry;
    unsigned failedCapacity=0;
    template<class Clock,class Create> bool grow(unsigned capacity,Clock now,Create create){
        if(capacity<failedCapacity)retry={};
        if(retry.waiting(now()))return false;
        try {
            if(create()){*this={};return true;}
        }catch(const std::bad_alloc&){}
        failedCapacity=capacity;
        retry.fail(now()); // Creation can itself take longer than the delay.
        return false;
    }
};
