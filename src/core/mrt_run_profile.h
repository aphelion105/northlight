#pragma once
#ifdef NORTHLIGHT_PROFILE_BUILD
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>

namespace NorthlightMrtRuns {
// A row describes one logical indexed draw. Gap bits describe commands between it
// and the previous indexed draw, including physical breaks in replay lookahead.
enum Gap : unsigned { Pose=1, Fixed=2, Texture=4, Shader=8, Geometry=16, PixelConstants=32,
    Raster=64, Target=128, Other=256, Publication=512 };
struct Material {
    std::array<const void*, 7> objects{};
    std::array<DWORD, 15> state{};
    D3DVIEWPORT9 viewport{};
    RECT scissor{};
    float bank[36]{};
    bool operator==(const Material& rhs) const {
        return objects==rhs.objects && state==rhs.state &&
            !std::memcmp(&viewport,&rhs.viewport,sizeof viewport) &&
            !std::memcmp(&scissor,&rhs.scissor,sizeof scissor) &&
            !std::memcmp(bank,rhs.bank,sizeof bank);
    }
};
struct Draw {
    std::uint64_t vs=0,ps=0;
    Material material;
    bool fused=false;
};
inline thread_local Draw* active=nullptr;
struct Census {
    std::FILE* out=nullptr;
    bool sampled=false;
    unsigned gap=Other,ordinal=0;
    std::uint64_t frame=0;
    Material previous;
    bool previousFused=false;
    Census(){
        const char* path=std::getenv("NORTHLIGHT_PROFILE_MRT_RUNS");
        if(path&&*path)out=std::fopen(path,"a");
    }
    ~Census(){if(out)std::fclose(out);}
    void begin(std::uint64_t id){
        frame=id;sampled=out && frame%64==0;
        if(sampled){gap=Other;ordinal=0;previousFused=false;}
    }
    template<class Args> void finishDraw(const Args& a,const Draw& draw,std::uint64_t ns){
        const bool same=draw.fused && previousFused && previous==draw.material;
        if(draw.fused)previous=draw.material;
        previousFused=draw.fused;
        std::fprintf(out,"D,%llu,%u,%x,%016llx,%016llx,%u,%d,%u,%u,%u,%u,%u,%u,%llu\n",
            (unsigned long long)frame,++ordinal,gap,(unsigned long long)draw.vs,(unsigned long long)draw.ps,
            unsigned(a.arg0),int(a.BaseVertexIndex),a.MinVertexIndex,a.NumVertices,a.startIndex,a.primCount,
            unsigned(draw.fused),unsigned(same),(unsigned long long)ns);
        gap=0;
    }
    void present(){
        std::fprintf(out,"E,%llu,%u\n",(unsigned long long)frame,ordinal);
        std::fflush(out);sampled=false;
    }
};
}
#endif
