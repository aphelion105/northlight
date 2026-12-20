#pragma once
#include "cpu_simd.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

// Portable register differencing for sequential replay draws. No D3D calls,
// heap allocation or floating-point comparison; NaN payloads and signed zero
// are preserved exactly as supplied by the application.
namespace NorthlightReplayConstants {
struct DirtySpan { uint32_t first=0,count=0; };
namespace Detail {
template<std::size_t Bytes> inline bool equalRegister(const void* a,const void* b)noexcept{
#if defined(__SSE2__)
    if constexpr(Bytes==16){
        __m128i x,y;std::memcpy(&x,a,16);std::memcpy(&y,b,16);
        return _mm_movemask_epi8(_mm_cmpeq_epi8(x,y))==0xffff;
    }
#endif
    return std::memcmp(a,b,Bytes)==0;
}
// The search consumes complete 16-register chunks and only needs equality,
// not memcmp's first differing byte or ordering result.
inline bool equalFloatChunk(const float* a,const float* b)noexcept{
#if defined(__SSE2__)
    for(unsigned i=0;i<16;i+=4){
        const auto e0=_mm_cmpeq_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(a+i*4)),_mm_loadu_si128(reinterpret_cast<const __m128i*>(b+i*4)));
        const auto e1=_mm_cmpeq_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(a+(i+1)*4)),_mm_loadu_si128(reinterpret_cast<const __m128i*>(b+(i+1)*4)));
        const auto e2=_mm_cmpeq_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(a+(i+2)*4)),_mm_loadu_si128(reinterpret_cast<const __m128i*>(b+(i+2)*4)));
        const auto e3=_mm_cmpeq_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(a+(i+3)*4)),_mm_loadu_si128(reinterpret_cast<const __m128i*>(b+(i+3)*4)));
        if(_mm_movemask_epi8(_mm_and_si128(_mm_and_si128(e0,e1),_mm_and_si128(e2,e3)))!=0xffff)return false;
    }
    return true;
#else
    return std::memcmp(a,b,16*16)==0;
#endif
}
#ifdef NORTHLIGHT_X86_VARIANTS
// VPTEST checks every bit, including NaN payloads and the sign of zero.
// VTESTPS would only check the sign bits. Each block contains eight float4s.
NORTHLIGHT_SIMD_INLINE("avx")
bool equalEight(const float* a,const float* b)noexcept{
    const auto x0=_mm256_xor_ps(_mm256_loadu_ps(a),_mm256_loadu_ps(b));
    const auto x1=_mm256_xor_ps(_mm256_loadu_ps(a+8),_mm256_loadu_ps(b+8));
    const auto x2=_mm256_xor_ps(_mm256_loadu_ps(a+16),_mm256_loadu_ps(b+16));
    const auto x3=_mm256_xor_ps(_mm256_loadu_ps(a+24),_mm256_loadu_ps(b+24));
    const auto bits=_mm256_castps_si256(_mm256_or_ps(_mm256_or_ps(x0,x1),_mm256_or_ps(x2,x3)));
    return _mm256_testz_si256(bits,bits)!=0;
}
#elif defined(NORTHLIGHT_ARM_NEON)
inline bool equalEight(const float* a,const float* b)noexcept{
    auto diff=vdupq_n_u32(0);
    for(unsigned i=0;i<32;i+=4)
        diff=vorrq_u32(diff,veorq_u32(vreinterpretq_u32_f32(vld1q_f32(a+i)),vreinterpretq_u32_f32(vld1q_f32(b+i))));
    return vmaxvq_u32(diff)==0;
}
#endif
#if defined(NORTHLIGHT_X86_VARIANTS) || defined(NORTHLIGHT_ARM_NEON)
#ifdef NORTHLIGHT_X86_VARIANTS
NORTHLIGHT_SIMD_KERNEL("avx")
#endif
inline DirtySpan wideFloatSpan(const float* a,const float* b,unsigned count)noexcept{
    unsigned first=0,last=count;
    while(last-first>=8&&equalEight(a+4*first,b+4*first))first+=8;
    while(first<last&&equalRegister<16>(a+4*first,b+4*first))++first;
    if(first==last)return {};
    while(last-first>=8&&equalEight(a+4*(last-8),b+4*(last-8)))last-=8;
    while(last>first&&equalRegister<16>(a+4*(last-1),b+4*(last-1)))--last;
    return {first,last-first};
}
#endif
// Both float4 spans are already captured and valid. Chunk the long equal
// palette tails, while differing end registers avoid an unnecessary bulk scan.
#ifdef _MSC_VER
__forceinline
#else
__attribute__((always_inline)) inline
#endif
DirtySpan knownFloatSpan(const float* a,const float* b,unsigned count)noexcept{
    if(!count)return {};
    const bool head=equalRegister<16>(a,b),tail=equalRegister<16>(a+(count-1)*4,b+(count-1)*4);
    if(!head&&!tail)return {0,count};
#ifdef NORTHLIGHT_X86_VARIANTS
    if(count>=32&&NorthlightSimd::use(NorthlightSimd::Level::Avx))return wideFloatSpan(a,b,count);
#elif defined(NORTHLIGHT_ARM_NEON)
    if(count>=32&&NorthlightSimd::use(NorthlightSimd::Level::Neon))return wideFloatSpan(a,b,count);
#endif
    if(head&&tail&&!std::memcmp(a,b,size_t(count)*16))return {};
    unsigned first=0,last=count;constexpr unsigned Chunk=16;
    if(head){
        ++first;
        while(last-first>=Chunk&&equalFloatChunk(a+first*4,b+first*4))first+=Chunk;
        while(first<last&&equalRegister<16>(a+first*4,b+first*4))++first;
    }
    if(tail){
        --last;
        while(last-first>=Chunk&&equalFloatChunk(a+(last-Chunk)*4,b+(last-Chunk)*4))last-=Chunk;
        while(last>first&&equalRegister<16>(a+(last-1)*4,b+(last-1)*4))--last;
    }
    return {first,last-first};
}
// Look for a single unchanged interval between two dirty ends. A missed
// interval only costs an upload. Always keep both end rows in the writes.
inline DirtySpan interiorFloatRun(const float* a,const float* b,unsigned count)noexcept{
    if(count<96)return {};
    unsigned first=count/2,last=first+1;
    if(!equalRegister<16>(a+4*first,b+4*first))return {};
    while(first>16&&equalFloatChunk(a+4*(first-16),b+4*(first-16)))first-=16;
    while(count-last>16&&equalFloatChunk(a+4*last,b+4*last))last+=16;
    while(first>1&&equalRegister<16>(a+4*(first-1),b+4*(first-1)))--first;
    while(last<count-1&&equalRegister<16>(a+4*last,b+4*last))++last;
    return last-first>=48?DirtySpan{first,last-first}:DirtySpan{};
}
}

template<class T,std::size_t Count,std::size_t Width>
class DirtyRegisters {
    static_assert(std::is_trivially_copyable<T>::value,"Register elements must be trivially copyable");
    static_assert(Count>0&&Width>0,"Register bank dimensions must be nonzero");
    static_assert(Count<=UINT32_MAX,"Register count must fit the D3D9 UINT interface");
    static_assert(Width<=std::numeric_limits<std::size_t>::max()/sizeof(T)/Count,"Register bank size overflow");
    static constexpr std::size_t RegisterBytes=sizeof(T)*Width;
    static constexpr std::size_t BankBytes=RegisterBytes*Count;
    // Intentionally not value-initialized. No cached element is read before
    // the initial full copy, and reset needs no redundant large memset.
    std::array<T,Count*Width> values_;
    bool valid_=false;
public:
    // desired points to Count*Width elements. The returned first/count are
    // REGISTERS, not scalar elements. Upload desired+first*Width, count regs.
    // Cache updates immediately: caller must abort/reset this cache if its
    // subsequent backend upload fails. Call reset after any external register
    // write, state-block restore, reset or other operation invalidating the bank.
    DirtySpan update(const T* desired) noexcept {
        if(!valid_){
            std::memcpy(values_.data(),desired,BankBytes);valid_=true;
            return {0,static_cast<uint32_t>(Count)};
        }
        if constexpr(std::is_same_v<T,float>&&Width==4){
            const auto dirty=Detail::knownFloatSpan(values_.data(),desired,unsigned(Count));
            if(dirty.count)std::memcpy(values_.data()+dirty.first*Width,desired+dirty.first*Width,dirty.count*RegisterBytes);
            return dirty;
        }
#if defined(__SSE2__)
        if constexpr(RegisterBytes!=16)
#endif
            if(std::memcmp(values_.data(),desired,BankBytes)==0)return {};
        std::size_t first=0,last=Count;
        while(first<Count&&Detail::equalRegister<RegisterBytes>(values_.data()+first*Width,desired+first*Width))++first;
        if(first==Count)return {};
        while(last>first&&Detail::equalRegister<RegisterBytes>(values_.data()+(last-1)*Width,desired+(last-1)*Width))--last;
        std::memcpy(values_.data()+first*Width,desired+first*Width,(last-first)*RegisterBytes);
        return {static_cast<uint32_t>(first),static_cast<uint32_t>(last-first)};
    }
    void reset() noexcept {valid_=false;}
};
} // namespace NorthlightReplayConstants
