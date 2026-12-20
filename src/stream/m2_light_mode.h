#pragma once
#include <cstdio>
#include <cstdint>

namespace NorthlightM2LightMode {
enum class Mode { Serial, Parallel, Audit, Rotate };
inline Mode mode=Mode::Serial;
struct Sample {
    unsigned frames=0,roots=0,prepared=0,offloaded=0;
    std::uint64_t elapsed=0,waiting=0,lightTicks=0;
};
// World lighting and Present are both owned by the graphics producer.
inline thread_local Sample block;
inline thread_local bool enabled=false;
template<class Log> inline void present(unsigned long long frame,const Log& log,
    std::uint64_t elapsed,std::uint64_t waiting,std::uint64_t frequency){
    if(frame%16<3)block={};
    else{
        ++block.frames;
        block.elapsed+=elapsed;
        block.waiting+=waiting;
    }
    if(frame%16!=15)return;
    const auto s=block;
    block={};
    enabled=((frame+1)&16)!=0;
    if(log){
        char msg[280];
        std::snprintf(msg,sizeof msg,"M2_LIGHT_WORK frame=%llu parallel=%u roots=%u prepared=%u offloaded=%u frames=%u elapsedNs=%llu waitNs=%llu lightNs=%llu",
            frame,unsigned((frame&16)!=0),s.roots,s.prepared,s.offloaded,s.frames,
            (unsigned long long)s.elapsed,(unsigned long long)s.waiting,
            (unsigned long long)(s.lightTicks*1000000000ull/frequency));
        log(msg);
    }
}
} // namespace NorthlightM2LightMode
