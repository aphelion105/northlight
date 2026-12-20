#pragma once
#include "blp_mip_guard.h"
#include "cpu_simd.h"
#include <cstdlib>
#include <emmintrin.h>

#if defined(__i386__) || defined(_M_IX86)
// CM2SceneRender::DrawBatch in build 12340. The client owns the lock,
// unlock, dirty ranges, bone selection and every draw. Only the gather
// from the current pose into vertex constants c31 onward changes.
namespace NorthlightM2Palette {
using Ptr=unsigned char*;
inline constexpr unsigned Entry=0x8203b0,Size=0x266,Start=0x820464,End=0x820522;
inline constexpr char Signature[]="490ca58b8f6fd5811d957dea517e69477308067e06b77c84e63d8dee23299658";

template<class T> inline T get(Ptr p,unsigned offset){
    T v;std::memcpy(&v,p+offset,sizeof v);return v;
}
inline __m128 quiet(__m128 v){
    // FLD/FSTP quiets signaling NaNs and preserves the payload. Use bits
    // so DAZ and FTZ cannot turn subnormals into zeros.
    const auto bits=_mm_castps_si128(v);
    const auto magnitude=_mm_and_si128(bits,_mm_set1_epi32(0x7fffffff));
    const auto nan=_mm_cmpgt_epi32(magnitude,_mm_set1_epi32(0x7f800000));
    return _mm_castsi128_ps(_mm_or_si128(bits,_mm_and_si128(nan,_mm_set1_epi32(0x00400000))));
}
inline void gatherSse2(Ptr pose,Ptr selection,unsigned count,Ptr out){
    const auto matrix=[&](unsigned i){return pose+64u*get<unsigned short>(selection,i*2);};
    for(unsigned i=0;i<count;++i,out+=48){
        if(i+6<count)__builtin_prefetch(matrix(i+6),0,3);
        auto* p=reinterpret_cast<const float*>(matrix(i));
        auto a=_mm_loadu_ps(p),b=_mm_loadu_ps(p+4),c=_mm_loadu_ps(p+8),d=_mm_loadu_ps(p+12);
        _MM_TRANSPOSE4_PS(a,b,c,d);
        _mm_storeu_ps(reinterpret_cast<float*>(out),quiet(a));
        _mm_storeu_ps(reinterpret_cast<float*>(out+16),quiet(b));
        _mm_storeu_ps(reinterpret_cast<float*>(out+32),quiet(c));
    }
}
#ifdef NORTHLIGHT_X86_VARIANTS
__attribute__((target("avx2"),always_inline))
inline __m256i quietPair(__m256 values){
    const auto bits=_mm256_castps_si256(values);
    const auto abs=_mm256_and_si256(bits,_mm256_set1_epi32(0x7fffffff));
    const auto nan=_mm256_cmpgt_epi32(abs,_mm256_set1_epi32(0x7f800000));
    return _mm256_or_si256(bits,_mm256_and_si256(nan,_mm256_set1_epi32(0x00400000)));
}
__attribute__((target("avx2"),always_inline))
inline __m256 rows(Ptr first,Ptr second,unsigned offset){
    return _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_loadu_ps(reinterpret_cast<float*>(first+offset))),
                                _mm_loadu_ps(reinterpret_cast<float*>(second+offset)),1);
}
// Transpose two independently selected bones in parallel. Each 128-bit
// half is one bone. Only the first three columns reach the shader bank.
__attribute__((target("avx2"),noinline))
inline void gatherPairs(Ptr pose,Ptr selection,unsigned count,Ptr out){
    for(;count>=2;count-=2,selection+=4,out+=96){
        auto* p=pose+64u*get<unsigned short>(selection,0);
        auto* q=pose+64u*get<unsigned short>(selection,2);
        if(count>7){
            __builtin_prefetch(pose+64u*get<unsigned short>(selection,12),0,3);
            __builtin_prefetch(pose+64u*get<unsigned short>(selection,14),0,3);
        }
        const auto a=rows(p,q,0),b=rows(p,q,16),c=rows(p,q,32),d=rows(p,q,48);
        const auto ab=_mm256_unpacklo_ps(a,b),cd=_mm256_unpacklo_ps(c,d);
        const auto x=quietPair(_mm256_shuffle_ps(ab,cd,0x44));
        const auto y=quietPair(_mm256_shuffle_ps(ab,cd,0xee));
        const auto z=quietPair(_mm256_shuffle_ps(_mm256_unpackhi_ps(a,b),_mm256_unpackhi_ps(c,d),0x44));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(out),_mm256_permute2x128_si256(x,y,0x20));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(out+32),_mm256_permute2x128_si256(z,x,0x30));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(out+64),_mm256_permute2x128_si256(y,z,0x31));
    }
    if(count)gatherSse2(pose,selection,1,out);
}
#endif
inline void gather(Ptr pose,Ptr selection,unsigned count,Ptr out){
#ifdef NORTHLIGHT_X86_VARIANTS
    if(count>=8&&NorthlightSimd::use(NorthlightSimd::Level::Avx2))return gatherPairs(pose,selection,count,out);
#endif
    gatherSse2(pose,selection,count,out);
}
__attribute__((force_align_arg_pointer)) inline void __fastcall pack(Ptr renderer,Ptr bank){
    const auto section=get<Ptr>(renderer,0x90);
    const auto count=get<unsigned short>(section,12);
    if(!count)return;
    const auto pose=get<Ptr>(get<Ptr>(renderer,0x60),0x98);
    const auto table=get<Ptr>(get<Ptr>(renderer,0x48),0x7c);
    gather(pose,table+2*get<unsigned short>(section,14),count,bank+31*16);
}

inline const char* install(HMODULE image=GetModuleHandleW(nullptr),NorthlightBlpMipGuard::MemoryOps ops={}){
    using namespace NorthlightBlpMipGuard;
    if(reinterpret_cast<uintptr_t>(image)!=0x400000)return "unsupported-image-base";
    const auto* mode=std::getenv("NORTHLIGHT_M2_PACK");
    if(mode&&!std::strcmp(mode,"0"))return "disabled";
    // ESI holds the scene renderer and EAX holds the locked constant bank.
    // Resume at the count reload before ShaderConstantsUnlock.
    unsigned char jump[]={0x89,0xf1,0x89,0xc2,0xe8,0,0,0,0,0xe9,0,0,0,0,0x90,0x90,0x90};
    const auto call=reinterpret_cast<unsigned>(&pack)-(Start+9);
    const unsigned skip=End-(Start+14);
    std::memcpy(jump+5,&call,4);std::memcpy(jump+10,&skip,4);
    unsigned char code[Size];
    if(!read(Entry,code,sizeof code))return "unsupported-client";
    static unsigned char original[sizeof jump];
    auto* before=code+(Start-Entry);
    const bool active=!std::memcmp(before,jump,sizeof jump);
    if(active)std::memcpy(before,original,sizeof original);
    if(!digest(code,sizeof code,Signature))return "palette-layout-mismatch";
    if(active)return "already-active";
    HMODULE owner=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&pack),&owner))return "module-pin-failed";
    PausedThreads threads;
    if(const auto* error=threads.pause(Entry,Size))return error;
    if(std::memcmp(reinterpret_cast<Ptr>(Entry),code,Size))return "palette-changed-concurrently";
    auto* target=reinterpret_cast<Ptr>(Start);
    DWORD old=0,ignored=0;
    if(!ops.protect(target,sizeof jump,PAGE_EXECUTE_READWRITE,&old))return "code-protection-failed";
    std::memcpy(original,before,sizeof original);
    std::memcpy(target,jump,sizeof jump);
    if(ops.flush(GetCurrentProcess(),target,sizeof jump)&&ops.protect(target,sizeof jump,old,&ignored))return "active";
    std::memcpy(target,original,sizeof original);
    const bool flushed=ops.flush(GetCurrentProcess(),target,sizeof jump)!=FALSE;
    return !ops.protect(target,sizeof jump,old,&ignored)?"rollback-protection-failed":!flushed?"rollback-cache-failed":"palette-publication-failed";
}
} // namespace NorthlightM2Palette
#endif
