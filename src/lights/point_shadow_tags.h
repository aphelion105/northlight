#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#ifdef _MSC_VER
#include <intrin.h>
#endif
#endif

namespace NorthlightPointShadow {
// Tags only filter candidates. The owner proves identity and lifetime, even
// after an address is recycled or multiple poses have the same source ID.
template<class Tag,class Equal>
inline std::size_t findTagged(const Tag* tags,std::size_t count,Tag wanted,const Equal& equal){
    std::size_t i=0;
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
    if constexpr(std::is_unsigned_v<Tag> && (sizeof(Tag)==4 || sizeof(Tag)==8)){
        constexpr unsigned lanes=16/sizeof(Tag);
        const auto key=sizeof(Tag)==4?_mm_set1_epi32(int(wanted)):_mm_set1_epi64x(static_cast<long long>(wanted));
        for(;count-i>=2*lanes;i+=2*lanes){
            const auto part=[&](std::size_t at){
                const auto block=_mm_loadu_si128(reinterpret_cast<const __m128i*>(tags+at));
                return _mm_cmpeq_epi32(block,key);
            };
            // Each equal dword packs to two set bits. For a 64-bit tag
            // require both halves, then keep one bit per matching entry.
            const auto a=part(i),b=part(i+lanes);
            unsigned mask=_mm_movemask_epi8(_mm_packs_epi32(a,b));
            if constexpr(sizeof(Tag)==8)mask&=mask>>2;
            mask&=sizeof(Tag)==4?0x5555u:0x1111u;
            while(mask){
#ifdef _MSC_VER
                unsigned long bit;
                _BitScanForward(&bit,mask);
#else
                const unsigned bit=unsigned(__builtin_ctz(mask));
#endif
                const unsigned k=bit/(sizeof(Tag)/2);
                if(equal(i+k))return i+k;
                mask&=mask-1;
            }
        }
    }
#endif
    for(;i<count;++i)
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
