#pragma once
#include "captured_constant_epoch.h"
#include "northlight_mem.h"
#include <cstring>

namespace NorthlightNativeDirect {
// A negative result for the full model bank can outlive a draw. Reuse
// requires the same device, view, binding set and slot count. The caller
// resets this proof when rebuilding bindings (including view changes).
// Writes to the blocks containing c17..27 revoke the proof. Only expanded
// receivers also consume c236..246. Changing the receiver type is a miss.
class PassiveModel {
    using Clock=NorthlightConstantEpoch::Clock;
    static_assert(NorthlightConstantEpoch::BlockRegisters==16);
    const Clock* owner_=nullptr;
    std::uint64_t reset_=0,base_=0,extra0_=0,extra1_=0;
    unsigned points_=0;
    bool expanded_=false;
    float camera_[3]{};
public:
    void reset(){owner_=nullptr;}
    bool matches(const Clock& clock,unsigned points,const float* camera,bool expanded=true)const{
        const auto& t=clock.live();
        return owner_==&clock&&points_==points&&expanded_==expanded&&!clock.overflow()&&reset_==t.reset&&
            base_==t.floatBlock[1]&&(!expanded||(extra0_==t.floatBlock[14]&&extra1_==t.floatBlock[15]))&&
            !NorthlightMem::compare(camera_,camera,sizeof camera_);
    }
    void record(const Clock& clock,unsigned points,const float* camera,bool expanded=true){
        const auto& t=clock.live();
        owner_=&clock;points_=points;expanded_=expanded;reset_=t.reset;
        base_=t.floatBlock[1];extra0_=t.floatBlock[14];extra1_=t.floatBlock[15];
        std::memcpy(camera_,camera,sizeof camera_);
    }
};
} // namespace NorthlightNativeDirect
