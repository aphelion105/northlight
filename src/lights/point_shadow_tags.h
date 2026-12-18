#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace NorthlightPointShadow {
// Tags only filter candidates. The owner proves identity and lifetime, even
// after an address is recycled or multiple poses have the same source ID.
template<class Tag,class Equal>
inline std::size_t findTagged(const Tag* tags,std::size_t count,Tag wanted,const Equal& equal){
    for(std::size_t i=0;i<count;++i)
        if(tags[i]==wanted&&equal(i))return i;
    return count;
}

// Bounded storage for per-frame matches. Prefer entries unused in this
// frame and the previous one, then fall back to round-robin replacement.
template<std::size_t Capacity> class RecentSlots {
    static_assert(Capacity>0);
    std::array<std::uintptr_t,Capacity> tags_{};
    std::array<unsigned,Capacity> used_{};
    std::size_t count_=0,next_=0;
public:
    void clear(){count_=next_=0;}
    template<class Equal> std::size_t find(std::uintptr_t tag,unsigned frame,const Equal& equal){
        const auto i=findTagged(tags_.data(),count_,tag,equal);
        if(i==count_)return Capacity;
        used_[i]=frame;
        return i;
    }
    std::size_t insert(std::uintptr_t tag,unsigned frame){
        if(count_==Capacity){
            for(std::size_t n=0;n<Capacity&&frame-used_[next_]<=1;++n)
                next_=(next_+1)%Capacity;
        }else ++count_;
        const auto slot=next_;
        next_=(slot+1)%Capacity;
        used_[slot]=frame;
        tags_[slot]=tag;
        return slot;
    }
};
}
