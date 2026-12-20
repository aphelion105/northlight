#pragma once
#include <atomic>
#include <cstdio>
#include <cstdint>

namespace NorthlightParticleHeads {
enum class Mode { Scalar, Paired, Rotate };
inline Mode mode=Mode::Scalar;
inline std::atomic<bool> paired{false};
// RenderParticles and Present share the graphics producer. Count only
// completed pairs on that thread during the opt-in frame comparison.
struct Block {
    unsigned particles=0,eligible=0,frames=0;
    std::uint64_t elapsed=0,waiting=0;
};
inline thread_local Block block;
template<class Log> inline void present(unsigned long long frame,const Log& log,
                                        std::uint64_t elapsed,std::uint64_t waiting){
    // Use the same thirteen intervals per arm as the Present comparison.
    // Elapsed excludes Present itself. Account for other queue waits here.
    if(frame%16<3)block={};
    else{
        ++block.frames;
        block.elapsed+=elapsed;
        block.waiting+=waiting;
    }
    if(frame%16!=15)return;
    const auto sample=block;
    block={};
    paired.store(((frame+1)&16)!=0,std::memory_order_relaxed);
    if(log){
        char msg[240];
        std::snprintf(msg,sizeof msg,"PARTICLE_HEADS frame=%llu paired=%u particles=%u eligible=%u frames=%u elapsedNs=%llu waitNs=%llu",
            frame,unsigned((frame&16)!=0),sample.particles,sample.eligible,sample.frames,
            (unsigned long long)sample.elapsed,(unsigned long long)sample.waiting);
        log(msg);
    }
}
} // namespace NorthlightParticleHeads
