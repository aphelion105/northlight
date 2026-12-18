#pragma once
#include <cstddef>
#include <cstring>

namespace NorthlightPointShadow {
// A stationary camera is only an admission hint. The face owner still
// verifies the complete projection, caster set and destination identity.
class ReplayAdmission {
    float previous_[16]{};
    bool seen_=false,stationary_=false,baking_=false;
    unsigned splits_=0;
public:
    static constexpr std::size_t FaceLimit=64,PacketLimit=256;
    void begin(const float* inverseView){
        splits_=0;
        baking_=false;
        stationary_=seen_&&!std::memcmp(previous_,inverseView,sizeof previous_);
        std::memcpy(previous_,inverseView,sizeof previous_);
        seen_=true;
    }
    bool allowed(bool lightChanged,std::size_t packets)const{
        return stationary_&&!lightChanged&&packets<PacketLimit;
    }
    bool canSplit()const{return splits_<FaceLimit;}
    void recordSplit(){++splits_;}
    // Count attempts, including failed allocations or empty submissions.
    bool tryBake(){
        if(baking_)return false;
        baking_=true;
        return true;
    }
};
}
