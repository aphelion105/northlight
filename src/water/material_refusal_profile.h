#pragma once
#ifdef _WIN32
#include <windows.h>
#endif
inline long long materialProfileQpc(){
#ifdef _WIN32
    LARGE_INTEGER tick{};QueryPerformanceCounter(&tick);return tick.QuadPart;
#else
    return 0;
#endif
}
#if defined(NORTHLIGHT_PROFILE_BUILD) && defined(_WIN32) && !defined(_WIN64)
#include <chrono>
#include <cstdlib>
#include <cstring>

// Trial for the native offscreen fixture. In verify mode the complete
// material path still runs. Observe its exit and all downstream handoffs.
struct ModelAdmissionTrial {
    enum Mode {Off,Verify,Skip,Rotate};
    static Mode requested(){
        const char* value=std::getenv("NORTHLIGHT_M2_ADMISSION");
        if(!value||!std::getenv("NORTHLIGHT_TEST_PRIVATE_DESKTOP"))return Off;
        if(!std::strcmp(value,"verify"))return Verify;
        if(!std::strcmp(value,"skip"))return Skip;
        if(!std::strcmp(value,"rotate"))return Rotate;
        return Off;
    }
    const Mode mode=requested();
    unsigned proposed=0,skipped=0,refused=0,other=0,conflicts=0;
    bool active(unsigned frame)const{return mode==Skip||(mode==Rotate&&((frame/16)&1));}
    struct Check {
        ModelAdmissionTrial* trial=nullptr;
        const NorthlightMaterialProfile::MaterialAttempt& attempt;
        const NorthlightAutoDisplacement::CaptureSource* source;
        ~Check(){
            if(!trial)return;
            using P=NorthlightMaterialProfile;
            const bool published=source&&(source->mesh||source->declaration||source->bank.bank||
                source->pose.bounds.valid||source->pose.outsideRange||source->pose.outsideViewport||
                source->unprovenSingleRange||source->missingCoarseShape);
            if(published)++trial->conflicts;
            else if(attempt.result==P::NormalRefused)++trial->refused;
            else if(attempt.result==P::AdmissionRefused)++trial->other;
            else ++trial->conflicts;
        }
    };
    void finish(unsigned frame){
        if(mode==Off)return;
        logf("M2_ADMISSION frame=%u active=%u proposed=%u skipped=%u refused=%u other=%u conflicts=%u",
             frame,unsigned(active(frame)),proposed,skipped,refused,other,conflicts);
        proposed=skipped=refused=other=conflicts=0;
    }
};

// Sample the replay thread outside the general material profiler's timed frames.
// The empty A/B/C sequence includes the same two clocks as an observed section.
struct MaterialRefusalProfile {
    using Clock=std::chrono::steady_clock;
    struct Stamp {long long ns=0;ULONG64 cycles=0;};
    struct Path {Stamp entry,proof,range;bool sampled=false,early=false,independent=false;};
    unsigned visits=0,refused=0,measured=0,earlier=0,mesh=0,pose=0,bank=0,noHandoffRequest=0;
    unsigned predicted=0,predictedRefused=0;
    unsigned independent=0,handoffConflicts=0;
    long long nanoseconds=0,rangeToRefusal=0,proofNs=0;
    ULONG64 cycles=0;
    static Stamp stamp(){
        Stamp result;
        result.ns=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
        QueryThreadCycleTime(GetCurrentThread(),&result.cycles);
        return result;
    }
    Path begin(unsigned frame){
        Path p;
        if(frame%19==7 && ((visits++ + frame/19)%8)==0){p.sampled=true;p.entry=stamp();}
        return p;
    }
    template<class Source> void reject(unsigned frame,const Path& p,const Source* source){
        if(frame%19!=7)return;
        ++refused;
        if(!p.sampled)return;
        const auto end=stamp();
        if(!p.entry.cycles||p.entry.cycles>end.cycles||!p.range.ns)return;
        ++measured;earlier+=p.early;predictedRefused+=p.early;
        const auto probe=p.range.ns-p.proof.ns;
        nanoseconds+=end.ns-p.entry.ns-probe;rangeToRefusal+=end.ns-p.range.ns;proofNs+=probe;
        cycles+=end.cycles-p.entry.cycles-(p.range.cycles-p.proof.cycles);
        noHandoffRequest+=!source;
        independent+=p.independent;
        handoffConflicts+=p.independent&&source&&(source->mesh||source->bank.bank||source->pose.outsideRange||source->pose.bounds.valid);
        if(source){mesh+=bool(source->mesh);pose+=source->pose.bounds.valid;bank+=source->bank.bank!=nullptr;}
    }
    void finish(unsigned frame){
        if(frame%19!=7)return;
        if(measured){
            long long emptyNs=0,emptyTail=0,emptyProof=0;ULONG64 emptyCycles=0;
            for(unsigned i=0;i<64;++i){
                auto a=stamp(),b=stamp(),c=stamp(),d=stamp();
                emptyNs+=b.ns-a.ns+d.ns-c.ns;emptyTail+=d.ns-c.ns;emptyProof+=c.ns-b.ns;
                emptyCycles+=b.cycles-a.cycles+d.cycles-c.cycles;
            }
            logf("MATERIAL_REFUSAL frame=%u visits=%u refused=%u samples=%u early=%u predicted=%u predictionRefused=%u mesh=%u pose=%u bank=%u noHandoffRequest=%u independent=%u handoffConflicts=%u totalNs=%lld tailNs=%lld proofNs=%lld cycles=%llu emptyNs=%lld emptyTailNs=%lld emptyProofNs=%lld emptyCycles=%llu calibration=64 qpc=%lld",
                frame,visits,refused,measured,earlier,predicted,predictedRefused,mesh,pose,bank,noHandoffRequest,
                independent,handoffConflicts,nanoseconds,rangeToRefusal,proofNs,cycles,emptyNs,emptyTail,emptyProof,emptyCycles,materialProfileQpc());
        }
        *this={};
    }
};
#endif
