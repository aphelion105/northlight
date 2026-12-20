#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#if (defined(_WIN32) && defined(__i386__) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_PROFILE_BUILD)) || defined(NORTHLIGHT_TEST_REPLAY_UPLOAD)
#define NORTHLIGHT_GEOMETRY_HANDOFF 1

namespace NorthlightGeometry {
enum class Mode { Off, Audit, Rotate, On };
inline Mode parse(const char* setting){
    if(setting){
        if(!std::strcmp(setting,"audit"))return Mode::Audit;
        if(!std::strcmp(setting,"rotate"))return Mode::Rotate;
        if(!std::strcmp(setting,"1"))return Mode::On;
    }
    return Mode::Off;
}
inline bool active(Mode m,std::uint64_t frame){
    return m!=Mode::Off&&(m!=Mode::Rotate||(frame&16u));
}

// One link per stream slice. Before retirement the ordinary pending-range
// fence owns each byte. After retirement a replay mirror can still borrow it.
// A rewrite of the same range or freeing the slice first revokes the link.
// Only the producer updates high. Everything else except the callback is
// guarded by the replay copy store mutex, including any consuming memcpy.
struct Loan {
    std::atomic<void(*)(Loan&)> revoke{nullptr};
    unsigned high=0;
    void* owner=nullptr;
    void beforeWrite(unsigned off){
        if(off<high)release();
    }
    void release(){
        if(auto fn=revoke.load(std::memory_order_acquire))fn(*this);
    }
};

struct Totals {
    unsigned refs=0,small=0,loans=0,reads=0,flushes=0;
    std::uint64_t bytes=0,inlineSaved=0,shared=0,demand=0,restored=0,checked=0;
    std::uint64_t elapsed=0,wait=0;
};
inline thread_local Totals current,block;
inline std::atomic<unsigned> errors{0};

// Log only outside normal operation. Match producer/replay by Present
// ordinal, even when the game is two frames ahead.
template<class Log> inline void present(Mode mode,std::uint64_t frame,bool producer,const Log& log,
                                        std::uint64_t elapsed=0,std::uint64_t wait=0){
    if(mode!=Mode::Rotate&&mode!=Mode::Audit)return;
    const auto v=current;current={};
    if(frame%16<3)block={};
    else{
        block.refs+=v.refs;block.small+=v.small;block.loans+=v.loans;block.reads+=v.reads;block.flushes+=v.flushes;
        block.bytes+=v.bytes;block.inlineSaved+=v.inlineSaved;block.shared+=v.shared;
        block.demand+=v.demand;block.restored+=v.restored;block.checked+=v.checked;
        block.elapsed+=elapsed;block.wait+=wait;
    }
    if(!log||frame%16!=15)return;
    const auto& b=block;
    char msg[512];
    std::snprintf(msg,sizeof msg,"GEOMETRY_SHARE frame=%llu producer=%u active=%u audit=%u refs=%u bytes=%llu small=%u inlineSaved=%llu loans=%u shared=%llu reads=%u demand=%llu flushes=%u restored=%llu checked=%llu errors=%u elapsedNs=%llu waitNs=%llu",
        (unsigned long long)frame,unsigned(producer),unsigned(active(mode,frame)),unsigned(mode==Mode::Audit),
        b.refs,(unsigned long long)b.bytes,b.small,(unsigned long long)b.inlineSaved,b.loans,(unsigned long long)b.shared,
        b.reads,(unsigned long long)b.demand,b.flushes,(unsigned long long)b.restored,(unsigned long long)b.checked,
        errors.load(std::memory_order_relaxed),(unsigned long long)b.elapsed,(unsigned long long)b.wait);
    log(msg);
}
} // namespace NorthlightGeometry
#endif
