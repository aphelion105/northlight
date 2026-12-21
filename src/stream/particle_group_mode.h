#pragma once
#include "accelerated_crowd.h"
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace NorthlightParticleGroups {
enum class Mode { Off, On, Audit, Rotate };
inline Mode mode=Mode::Off;
inline bool pipeline=false;
// Both hooks must agree on eligibility before either one installs.
inline Mode requested(const char* setting,bool accelerated,bool& overlap){
    overlap=false;
    if(accelerated)setting=NorthlightCrowd::setting(setting,"pipeline");
    if(!setting)return Mode::Off;
    if(accelerated&&(!std::strcmp(setting,"pipeline")||!std::strcmp(setting,"pipeline-audit")||
                     !std::strcmp(setting,"pipeline-rotate"))){
        overlap=true;
        setting=setting[8]?setting+9:"1";
    }
    return !std::strcmp(setting,"audit")?Mode::Audit:!std::strcmp(setting,"rotate")?Mode::Rotate:
           !std::strcmp(setting,"1")?Mode::On:Mode::Off;
}
struct Stats {
    unsigned motion=0,motionWorkers=0,motionVerified=0,late=0,frozen=0;
    std::uint64_t animation=0;
    unsigned calls=0,scenes=0,precise=0,passes=0,attempts=0,callbacks=0,found=0,small=0;
    unsigned frames=0,waves=0,eligible=0,prepared=0,offloaded=0,emitters=0,verified=0,misses=0;
    std::uint64_t elapsed=0,waiting=0,geometry=0;
};
inline thread_local Stats block;
inline thread_local bool active=false;
inline thread_local unsigned errors=0;
inline bool enabled(){return mode==Mode::Rotate?active:mode!=Mode::Off;}
inline bool measuring(){return mode==Mode::Rotate||mode==Mode::Audit;}

template<class Log> inline void present(std::uint64_t frame,const Log& log,std::uint64_t elapsed,
                                        std::uint64_t waiting,std::uint64_t frequency){
    active=((frame+1)&16)!=0;
    if(frame%16<3){block={};return;}
    ++block.frames;
    block.elapsed+=elapsed;
    block.waiting+=waiting;
    if(frame%16!=15)return;
    const auto b=block;block={};
    if(!log||!frequency)return;
    char msg[700];
    std::snprintf(msg,sizeof msg,"PARTICLE_GROUPS frame=%llu parallel=%u audit=%u frames=%u waves=%u emitters=%u eligible=%u prepared=%u offloaded=%u verified=%u misses=%u errors=%u geometryNs=%llu elapsedNs=%llu waitNs=%llu calls=%u scenes=%u precise=%u passes=%u attempts=%u callbacks=%u found=%u small=%u motion=%u motionWorkers=%u motionVerified=%u animationNs=%llu pipeline=%u late=%u frozen=%u",
        (unsigned long long)frame,unsigned(mode==Mode::Audit||bool(frame&16)),unsigned(mode==Mode::Audit),
        b.frames,b.waves,b.emitters,b.eligible,b.prepared,b.offloaded,b.verified,b.misses,errors,
        (unsigned long long)(double(b.geometry)*1.e9/frequency),(unsigned long long)b.elapsed,(unsigned long long)b.waiting,
        b.calls,b.scenes,b.precise,b.passes,b.attempts,b.callbacks,b.found,b.small,b.motion,b.motionWorkers,b.motionVerified,
        (unsigned long long)(double(b.animation)*1.e9/frequency),unsigned(pipeline),b.late,b.frozen);
    log(msg);
}
} // namespace NorthlightParticleGroups
