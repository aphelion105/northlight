#pragma once
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <cstring>

// Never raise the ISA of the enclosing translation unit. Kernels with a
// wider ISA take ordinary pointers and counts across the call boundary.
#if defined(__SSE2__) && (defined(__i386__) || defined(__x86_64__)) && (defined(__clang__) || defined(__GNUC__))
#define NORTHLIGHT_X86_VARIANTS 1
#define NORTHLIGHT_SIMD_INLINE(isa) __attribute__((target(isa),always_inline)) inline
#define NORTHLIGHT_SIMD_KERNEL(isa) __attribute__((target(isa),noinline))
#elif defined(_MSC_VER) && defined(_M_X64) && !defined(_M_ARM64EC)
// MSVC accepts explicit AVX intrinsics with the default x64 target. Keep
// these kernels out of line and leave the rest of the binary at SSE2.
#define NORTHLIGHT_X86_VARIANTS 1
#define NORTHLIGHT_SIMD_INLINE(isa) __forceinline
#define NORTHLIGHT_SIMD_KERNEL(isa) __declspec(noinline)
#endif

#ifdef NORTHLIGHT_X86_VARIANTS
#include <immintrin.h>
#if defined(_WIN32)
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#elif defined(__aarch64__) && defined(__ARM_NEON)
#define NORTHLIGHT_ARM_NEON 1
#include <arm_neon.h>
#endif

namespace NorthlightSimd {
enum class Level : unsigned char { Scalar, Neon, Sse2, Ssse3, Sse41, Avx, Avx2 };
inline const char* name(Level level) noexcept {
    switch(level){
        case Level::Neon:return "neon";
        case Level::Sse2:return "sse2";
        case Level::Ssse3:return "ssse3";
        case Level::Sse41:return "sse4.1";
        case Level::Avx:return "avx";
        case Level::Avx2:return "avx2";
        default:return "scalar";
    }
}
constexpr unsigned AvxState=(1u<<26)|(1u<<27)|(1u<<28); // XSAVE, OSXSAVE, AVX
constexpr Level x86(unsigned ecx1,unsigned ebx7,unsigned xcr0) noexcept {
    // All supported x86 releases already require SSE2. Require the complete
    // lower tier as well, including on guests exposing filtered CPUID bits.
    if(!(ecx1&1)||!(ecx1&(1u<<9)))return Level::Sse2;
    if(!(ecx1&(1u<<19)))return Level::Ssse3;
    if(!(ecx1&(1u<<20))||(ecx1&AvxState)!=AvxState||(xcr0&6)!=6)return Level::Sse41;
    return (ebx7&(1u<<5))?Level::Avx2:Level::Avx;
}
#if defined(NORTHLIGHT_X86_VARIANTS)
NORTHLIGHT_SIMD_KERNEL("xsave")
inline unsigned readXcr0() noexcept {return unsigned(_xgetbv(0));}
#endif
inline Level detect() noexcept {
#if defined(NORTHLIGHT_X86_VARIANTS)
    unsigned features=0,extended=0;
#if defined(_WIN32)
    int regs[4];__cpuidex(regs,0,0);
    const auto top=unsigned(regs[0]);
    if(top>=1){__cpuidex(regs,1,0);features=unsigned(regs[2]);}
    if(top>=7){__cpuidex(regs,7,0);extended=unsigned(regs[1]);}
#else
    unsigned a,b,c,d;
    if(__get_cpuid(1,&a,&b,&c,&d))features=c;
    if(__get_cpuid_count(7,0,&a,&b,&c,&d))extended=b;
#endif
    return x86(features,extended,(features&AvxState)==AvxState?readXcr0():0);
#elif defined(NORTHLIGHT_ARM_NEON)
    return Level::Neon;
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP>=2)
    return Level::Sse2;
#else
    return Level::Scalar;
#endif
}
inline Level limit(Level available,const char* cap) noexcept {
    if(!cap||!*cap||!std::strcmp(cap,"auto"))return available;
    if(available==Level::Neon)return !std::strcmp(cap,"neon")?available:Level::Scalar;
    if(available==Level::Scalar)return available;
    for(auto level:{Level::Sse2,Level::Ssse3,Level::Sse41,Level::Avx,Level::Avx2})
        if(!std::strcmp(cap,name(level)))return available<level?available:level;
    return Level::Sse2; // baseline, unknown spelling or incompatible architecture
}
struct Support {
    Level available,selected;
};
inline const Support& support() noexcept {
    static const Support caps=[]{
        const auto level=detect();
#if defined(_MSC_VER)
        char cap[16]={};
        std::size_t needed=0;
        if(getenv_s(&needed,cap,sizeof cap,"NORTHLIGHT_CPU_SIMD"))return Support{level,limit(level,"baseline")};
        return Support{level,limit(level,cap)};
#else
        return Support{level,limit(level,std::getenv("NORTHLIGHT_CPU_SIMD"))};
#endif
    }();
    return caps;
}
inline bool use(Level level) noexcept {
    const auto selected=support().selected;
    return level==Level::Neon?selected==level:selected>=level;
}
} // namespace NorthlightSimd
