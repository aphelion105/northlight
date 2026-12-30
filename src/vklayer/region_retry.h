#pragma once
#include <algorithm>
#include <cstdint>

namespace nlvk {
// Keep a separate retry clock per region or resource. Reset on a new
// request key or after a successful result.
struct RegionRetry {
    uint64_t next=0;
    unsigned delay=0;
    void fail(uint64_t now){
        delay=delay?std::min(2*delay,8000u):1000u;
        next=now+delay;
    }
    bool waiting(uint64_t now)const{return now<next;}
};
}
