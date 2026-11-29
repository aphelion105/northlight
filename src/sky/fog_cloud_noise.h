#pragma once
#include "fog_clouds.h"
#include <windows.h>
#include <atomic>
#include <chrono>
#include <thread>

namespace NorthlightFogClouds {
// The detached worker needs process lifetime. Read the result after acquiring ready.
struct NoiseWorker {
    std::vector<uint8_t> data;
    Quantiles quantiles{};
    std::atomic<bool> ready{false},started{false},retryPending{false};
    std::atomic<DWORD> retryAt{0};

    explicit NoiseWorker(void (*report)(double)):report_(report){}

    void request(){
        if(ready.load(std::memory_order_acquire)||(retryPending.load()&&DWORD(GetTickCount()-retryAt.load())<1000))return;
        if(started.exchange(true))return;
        try{
            std::thread([this]{
                const auto t0=std::chrono::steady_clock::now();
                try{
                    data=generate();
                    quantiles=NorthlightFogClouds::quantiles(data.data());
                }catch(...){
                    retry();
                    return;
                }
                const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();
                ready.store(true,std::memory_order_release);
                report_(ms);
            }).detach();
        }catch(...){
            retry();
        }
    }

private:
    void (*const report_)(double);

    void retry(){
        retryAt.store(GetTickCount());
        retryPending.store(true);
        started.store(false);
    }
};
}
