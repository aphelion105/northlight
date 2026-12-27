#pragma once
#include "actor_shadow_selection.h"
#include "job_system.h"
#if defined(__SSE2__)
#include <xmmintrin.h>
#endif

namespace NorthlightCrowdShadow {
namespace Policy=NorthlightActorShadowSelection;

// Speculate only on when capture ends. The worker has a private copy of
// this frame's prepared draws and the pre-selection history. It cannot
// publish changes to the radius, attachment or ranking histories.
class Choice {
    NorthlightJobs::Counter done_;
    std::vector<Policy::Draw> draws_;
    Policy::Scratch scratch_;
    Policy::History history_;
    Policy::Result result_;
    unsigned frame_=0,control_=0;
    std::size_t captured_=0,budget_=0;
    float camera_[3]{},origin_[3]{},yards_=0;
    bool pending_=false,computed_=false;
    static unsigned control(){
#if defined(__SSE2__)
        return _mm_getcsr()&0xffc0u;
#else
        return 0;
#endif
    }
    void run(){
        if(control_!=control())return;
        const Policy::Radius radius{yards_,camera_,true,true};
        result_=Policy::choose(draws_,scratch_,budget_,history_,false,origin_,Policy::active(),&radius);
        computed_=true;
    }
public:
    template<class Output>
    bool start(NorthlightJobs::System& jobs,unsigned frame,std::size_t captured,const Output* output,unsigned count,
               const Policy::History& history,std::size_t budget,float yards,const float* camera,const float* origin){
        if(pending_||!output||!count||!origin||!camera||!(yards>0)||!jobs.started())return false;
        try{
            history_=history;
            draws_.clear();draws_.reserve(count);
            for(unsigned k=0;k<count;++k)draws_.push_back(output[k].item);
        }catch(...){return false;}
        frame_=frame;captured_=captured;budget_=budget;yards_=yards;
        std::memcpy(camera_,camera,sizeof camera_);
        std::memcpy(origin_,origin,sizeof origin_);
        control_=control();computed_=false;pending_=true;
        done_.clearFailure();
        jobs.kick(done_,[](void* p){static_cast<Choice*>(p)->run();},this);
        return true;
    }
    bool pendingFor(unsigned frame,std::size_t captured)const{
        return pending_&&frame_==frame&&captured_==captured;
    }
    bool readyFor(unsigned frame,std::size_t captured)const{
        return pendingFor(frame,captured)&&done_.done()&&!done_.failed();
    }
    void cancel(NorthlightJobs::System& jobs){
        if(pending_){jobs.wait(done_);pending_=false;}
    }
    // prepareStable must first verify that the same joined outputs still
    // cover the selected skinned draws in the same capture order.
    bool adopt(NorthlightJobs::System& jobs,unsigned frame,std::size_t captured,std::size_t budget,
               const Policy::Radius& radius,const float* origin,Policy::History& history,
               std::vector<Policy::Draw>& draws,Policy::Scratch& scratch,Policy::Result& result,
               std::size_t joinedCount=SIZE_MAX){
        if(!pending_)return false;
        pending_=false;
        if(!jobs.wait(done_)||!computed_||control_!=control()||frame_!=frame||captured_!=captured||
           budget_!=budget||draws_.size()!=(joinedCount==SIZE_MAX?draws.size():joinedCount)||radius.yards!=yards_||!radius.ranked||!radius.decide||
           !radius.eye||!origin||std::memcmp(camera_,radius.eye,sizeof camera_)||std::memcmp(origin_,origin,sizeof origin_))return false;
        std::swap(history,history_);std::swap(scratch,scratch_);draws.swap(draws_);result=result_;
        return true;
    }
};
}
