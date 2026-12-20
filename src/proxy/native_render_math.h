#pragma once
#include "blp_mip_guard.h"
#if defined(__i386__) && !defined(NORTHLIGHT_REPLAY_STAND)
#include <emmintrin.h>
namespace NorthlightRenderMath {
constexpr uintptr_t Constants=0x6833e0;
constexpr uintptr_t Pixel=0xc5dfe0, Vertex=0xc5efe8;
constexpr size_t BankBytes=256*16+8;
using Set=void (__stdcall*)(unsigned,unsigned,const float*,unsigned);

// This leaf function has no relative branches into the first six bytes.
// Reproduce the verified prologue and resume the client's own implementation.
__attribute__((naked,noinline)) inline void __stdcall originalSet(unsigned,unsigned,const float*,unsigned){
    __asm__ volatile("push %ebp; mov %esp,%ebp; mov 12(%ebp),%eax; mov $0x6833e6,%edx; jmp *%edx");
}
inline bool overlaps(const void* a,unsigned an,const void* b,unsigned bn){
    const auto x=reinterpret_cast<uintptr_t>(a),y=reinterpret_cast<uintptr_t>(b);
    return x-y<bn||y-x<an;
}
inline unsigned short control(){
    unsigned short cw;
    __asm__ volatile("fnstcw %0":"=m"(cw));
    return cw;
}

// CGxDevice::ShaderConstantsSet. Integer comparisons keep denormals intact
// even under DAZ. Equal signed zeroes retain the previous sign. The x87 load/store
// quiets a signaling NaN and an unordered comparison always dirties the row.
__attribute__((force_align_arg_pointer)) inline void __stdcall set(unsigned target,unsigned first,const float* src,unsigned count){
    if(!count)return;
    auto* bank=reinterpret_cast<unsigned char*>(target?Pixel:Vertex);
    if(first>=256||count>256-first||overlaps(src,count*16,bank,BankBytes)||(control()&63)!=63)
        return originalSet(target,first,src,count);
    const auto mask=_mm_set1_epi32(0x7fffffff),inf=_mm_set1_epi32(0x7f800000);
    unsigned low=256,high=0;
    for(unsigned i=first;i<first+count;++i,src+=4){
        auto* dst=reinterpret_cast<__m128i*>(bank+16*i);
        const auto a=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src)),b=_mm_loadu_si128(dst);
        const auto nan=_mm_cmpgt_epi32(_mm_and_si128(a,mask),inf);
        const auto zero=_mm_cmpeq_epi32(_mm_and_si128(_mm_or_si128(a,b),mask),_mm_setzero_si128());
        const auto equal=_mm_andnot_si128(nan,_mm_or_si128(_mm_cmpeq_epi32(a,b),zero));
        if(_mm_movemask_epi8(equal)==0xffff)continue;
        const auto value=_mm_or_si128(a,_mm_and_si128(nan,_mm_set1_epi32(0x00400000)));
        _mm_storeu_si128(dst,_mm_or_si128(_mm_and_si128(zero,b),_mm_andnot_si128(zero,value)));
        if(low==256)low=i;
        high=i;
    }
    if(low==256)return;
    auto* bounds=reinterpret_cast<unsigned*>(bank+4096);
    if(bounds[1]>low)bounds[1]=low;
    if(bounds[0]<high)bounds[0]=high;
}

// Verify the entire method and roll back if either publication step fails.
inline const char* constants(HMODULE image=GetModuleHandleW(nullptr),NorthlightBlpMipGuard::MemoryOps ops={}){
    constexpr size_t Size=0x174;
    constexpr char signature[]="605348c387dc9e53187a3618c48f7b03b21542f0a77731a7b55fdccea3b20ffc";
    using namespace NorthlightBlpMipGuard;
    if(reinterpret_cast<uintptr_t>(image)!=0x400000)return "unsupported-image-base";
    unsigned char jump[]={0xe9,0,0,0,0,0x90};
    const auto offset=reinterpret_cast<unsigned>(&set)-(Constants+5);
    std::memcpy(jump+1,&offset,4);
    unsigned char bytes[Size];
    if(!read(Constants,bytes,Size))return "unsupported-client";
    static unsigned char head[sizeof jump];
    const bool active=!std::memcmp(bytes,jump,sizeof jump);
    if(active)std::memcpy(bytes,head,sizeof head);
    if(!digest(bytes,Size,signature))return "math-layout-mismatch";
    if(active)return "already-active";
    HMODULE owner=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&set),&owner))return "module-pin-failed";
    PausedThreads threads;
    if(const auto* error=threads.pause(Constants,Size))return error;
    auto* entry=reinterpret_cast<unsigned char*>(Constants);
    if(std::memcmp(entry,bytes,Size))return "math-changed-concurrently";
    DWORD old=0,ignored=0;
    if(!ops.protect(entry,sizeof jump,PAGE_EXECUTE_READWRITE,&old))return "code-protection-failed";
    std::memcpy(head,bytes,sizeof head);
    std::memcpy(entry,jump,sizeof jump);
    if(ops.flush(GetCurrentProcess(),entry,sizeof jump)&&ops.protect(entry,sizeof jump,old,&ignored))return "active";
    std::memcpy(entry,head,sizeof head);
    const bool flushed=ops.flush(GetCurrentProcess(),entry,sizeof jump)!=FALSE;
    return !ops.protect(entry,sizeof jump,old,&ignored)?"rollback-protection-failed":!flushed?"rollback-cache-failed":"math-publication-failed";
}
} // namespace NorthlightRenderMath
#endif
