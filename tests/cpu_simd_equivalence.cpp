#include "shader_row_copy.h"
#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#endif
#include "cpu_simd.h"
#include "material_byte_ops.h"
#include "replay_constants.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>

namespace S=NorthlightSimd;
using S::Level;

static void capabilities(){
    constexpr unsigned ssse3=1u<<9,sse41=1u<<19,avx2=1u<<5,all=1|ssse3|sse41|(1u<<20)|S::AvxState;
    static_assert(S::x86(0,0,0)==Level::Sse2);
    static_assert(S::x86(all^ssse3,avx2,6)==Level::Sse2);
    static_assert(S::x86(all^sse41,avx2,6)==Level::Ssse3);
    static_assert(S::x86(all^1,avx2,6)==Level::Sse2);
    for(auto bit:{20,26,27,28})assert(S::x86(all^(1u<<bit),avx2,6)==Level::Sse41);
    for(unsigned state:{0,1,2,4,5})assert(S::x86(all,avx2,state)==Level::Sse41);
    static_assert(S::x86(all,0,6)==Level::Avx);
    static_assert(S::x86(all,avx2,7)==Level::Avx2);
    for(Level l:{Level::Scalar,Level::Neon,Level::Sse2,Level::Ssse3,Level::Sse41,Level::Avx,Level::Avx2}){
        assert(S::limit(l,nullptr)==l&&S::limit(l,"")==l&&S::limit(l,"auto")==l);
        assert(S::limit(l,S::name(l))==l);
        assert(S::limit(l,"baseline")==((l>=Level::Sse2)?Level::Sse2:Level::Scalar));
        assert(S::limit(l,"invalid")==S::limit(l,"baseline"));
        for(Level cap:{Level::Sse2,Level::Ssse3,Level::Sse41,Level::Avx,Level::Avx2}){
            const auto limited=S::limit(l,S::name(cap));
            assert(limited==(l>=Level::Sse2?std::min(l,cap):Level::Scalar));
        }
    }
    const auto& caps=S::support();
    assert(caps.available==S::detect());
    assert(caps.selected==S::limit(caps.available,std::getenv("NORTHLIGHT_CPU_SIMD")));
    assert(S::use(Level::Neon)==(caps.selected==Level::Neon));
}
static void pixels(){
    namespace M=NorthlightMaterialBytes;
    assert(M::minimumAlpha(nullptr,0)==255);
    M::swapRedBlue(nullptr,nullptr,0);
    for(unsigned n=0;n<550;++n)for(unsigned offset=0;offset<32;++offset){
        std::array<std::uint8_t,600> src,dst{};
        for(unsigned i=0;i<src.size();++i)src[i]=std::uint8_t((37*i+n*41)^(i>>2));
        auto expected=dst,inplace=src;
        unsigned low=255,start=31-offset;
        for(unsigned j=0;j+4<=n;j+=4){
            const unsigned k=offset+j;
            low=std::min(low,unsigned(src[k+3]));
            for(unsigned c=0;c<4;++c)expected[start+j+c]=src[k+(c==0?2:c==2?0:c)];
        }
        assert(M::minimumAlpha(src.data()+offset,n)==low);
        M::swapRedBlue(src.data()+offset,dst.data()+start,n);
        assert(dst==expected);
        M::swapRedBlue(inplace.data()+offset,inplace.data()+offset,n);
        std::memcpy(src.data()+offset,expected.data()+start,n&~3u);
        assert(inplace==src);
    }
}
static void spans(){
    namespace D=NorthlightReplayConstants::Detail;
    assert(!D::knownFloatSpan(nullptr,nullptr,0).count);
    float a[4*256+8],b[4*256+8];
    const unsigned words[]={0x80000000u,0x7f802001u,0xffc40500u,0u};
    for(unsigned i=0;i<4*256+8;++i)std::memcpy(a+i,&words[i%4],4);
    for(unsigned n=1;n<=256;++n){
        auto x=a+(n%8),y=b+((n+3)%8);
        std::memcpy(y,x,n*16);
        auto same=D::knownFloatSpan(x,y,n);
        assert(!same.first&&!same.count);
        for(unsigned j=0;j<n;++j){
            auto toggle=[&](unsigned row){
                auto* bytes=reinterpret_cast<unsigned char*>(y+4*row);
                bytes[(row%4)*4+(n%4)]^=static_cast<unsigned char>(1u<<(j%8));
            };
            toggle(j);
            const auto one=D::knownFloatSpan(x,y,n);
            assert(one.first==j&&one.count==1);
            const unsigned k=n-1-j;
            if(k!=j){
                toggle(k);
                const auto two=D::knownFloatSpan(x,y,n);
                assert(two.first==std::min(j,k)&&two.count==std::max(j,k)-two.first+1);
                toggle(k);
            }
            toggle(j);
        }
    }
}
#if defined(_WIN32)
static void guardedTails(){
    namespace M=NorthlightMaterialBytes;
    using Byte=std::uint8_t;
    // End each input and output exactly at an inaccessible page.
    SYSTEM_INFO sys{};
    GetSystemInfo(&sys);
    const auto size=sys.dwPageSize;
    auto* memory=static_cast<Byte*>(VirtualAlloc(nullptr,size*4,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    assert(memory&&size>=4096);
    DWORD previous;
    assert(VirtualProtect(memory+size,size,PAGE_NOACCESS,&previous));
    assert(VirtualProtect(memory+size*3,size,PAGE_NOACCESS,&previous));
    auto* srcEnd=memory+size;
    auto* dstEnd=memory+size*3;
    std::memset(memory,0x55,size);
    for(unsigned n=0;n<512;++n){
        assert(M::minimumAlpha(srcEnd-n,n)==(n>=4?0x55:255));
        M::swapRedBlue(srcEnd-n,dstEnd-n,n);
        M::swapRedBlue(srcEnd-n,srcEnd-n,n);
    }
    for(unsigned n=1;n<=256;++n){
        Byte mirror[4096+9];
        for(unsigned j=0;j<16*n;++j)srcEnd[j-16*std::ptrdiff_t(n)]=Byte(j*73+n);
        std::memset(mirror,0,sizeof mirror);
        NorthlightShaderRows::copy(dstEnd-16*n,srcEnd-16*n,n,mirror+5);
        assert(!std::memcmp(mirror+5,srcEnd-16*n,16*n));
        assert(mirror[4]==0&&mirror[5+16*n]==0);
        assert(!std::memcmp(dstEnd-16*n,srcEnd-16*n,16*n));
        std::memset(dstEnd-16*n,0,16*n);
        NorthlightShaderRows::copy(dstEnd-16*n,srcEnd-16*n,n);
        auto check=[&]{return NorthlightReplayConstants::Detail::knownFloatSpan(
            reinterpret_cast<float*>(srcEnd-16*n),reinterpret_cast<float*>(dstEnd-16*n),n);};
        assert(!check().count);
        dstEnd[-1]^=1;
        const auto last=check();
        assert(last.first==n-1&&last.count==1);
    }
    assert(VirtualFree(memory,0,MEM_RELEASE));
}
#endif
int main(){
#if defined(_WIN32)
    guardedTails();
#endif
    capabilities();
    pixels();
    spans();
    std::printf("CPU_SIMD_PASS available=%s selected=%s exactPixels=1 exactSpans=1\n",
                S::name(S::support().available),S::name(S::support().selected));
}
