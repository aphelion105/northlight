#pragma once
#include <array>
#include <cstddef>
#include <cstring>

// The previous frame only predicts when a full capture might be available.
// Every worker consumes this frame's meshes, matrices and shader constants.
namespace NorthlightCrowdShadow {
class Prediction {
    std::array<unsigned char,4096> self_{};
    std::size_t count_=0;
    unsigned expectedFrame_=0;
    unsigned cooldown_=0;
    float inverse_[16]{};
    bool pending_=false;
public:
    bool ready(std::size_t count)const{return count&&count==count_&&!pending_&&!cooldown_;}
    const unsigned char* priorities(std::size_t count)const{return ready(count)?self_.data():nullptr;}
    void issued(const float* inverse){
        std::memcpy(inverse_,inverse,sizeof inverse_);
        pending_=true;
    }
    bool matches(unsigned frame,std::size_t count,const float* inverse)const{
        return pending_&&expectedFrame_==frame&&count_==count&&!std::memcmp(inverse_,inverse,sizeof inverse_);
    }
    bool pending()const{return pending_;}
    void cancel(){
        if(pending_)cooldown_=8;
        pending_=false;
    }
    void reset(){count_=0;cooldown_=0;pending_=false;}
    // Selection only removes packets to the held list, then appends restored
    // rigid props. Detect replacement even when the final count is identical.
    template<class Packets>
    bool finish(unsigned frame,const Packets& packets,std::size_t captured,bool removed){
        const bool stable=!removed&&captured==packets.size()&&captured>=1024&&captured<=self_.size();
        bool same=stable&&pending_&&captured==count_&&frame==expectedFrame_;
        if(stable){
            for(std::size_t i=0;i<captured;++i){
                const bool self=packets[i]->selfShadow;
                same&=self_[i]==self;
                self_[i]=self;
            }
        }
        if(cooldown_)--cooldown_;
        if(pending_&&!same)cooldown_=8;
        pending_=false;
        count_=stable?captured:0;
        expectedFrame_=frame+1;
        return same;
    }
};
}
