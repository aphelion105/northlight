#pragma once
#include "geometry_memory.h"
#include <cstdio>
#include <limits>

// The caller owns the GPU resource and supplies a fresh address-space sample.
// A failed or overflowing request must never turn into a zero-cost capture.
namespace NorthlightReadbackBudget {
inline uint64_t imageBytes(uint32_t w,uint32_t h,uint32_t stride){
    const auto pixels=uint64_t(w)*h;
    return stride&&pixels<=std::numeric_limits<uint64_t>::max()/stride?pixels*stride:0;
}
// DXVK can request 64 bytes after the last pixel. Round up to the Windows
// allocation granularity before reserving a contiguous staging range.
inline uint64_t surfaceLockBytes(uint64_t bytes){
    constexpr uint64_t mask=65536-1;
    if(!bytes||bytes>std::numeric_limits<uint64_t>::max()-64-mask)return 0;
    return (bytes+64+mask)&~mask;
}
// World diagnostics stream one strip at a time. Reserve a second strip for
// driver staging. This limit must never apply to a whole-surface lock.
inline constexpr unsigned WorldStripBytes=2u*1024*1024;
inline uint64_t worldStagingBytes(uint32_t w,uint32_t h){
    if(!imageBytes(w,h,8)||imageBytes(w,1,8)>WorldStripBytes)return 0;
    return 2ull*WorldStripBytes;
}
struct Decision {
    NorthlightGeometryMemory::Sample memory{};
    bool exact=false,allowed=false;
};
template<class Sample>
Decision check(uint64_t bytes,Sample sample){
    Decision result;
    const auto surface=surfaceLockBytes(bytes);
    if(!surface||surface>SIZE_MAX)return result;
    const auto budget=NorthlightGeometryMemory::budgetWith(surface,surface);
    if(!budget.valid)return result;
    result.memory=sample(budget,&result.exact);
    result.allowed=NorthlightGeometryMemory::admits(result.memory,budget);
    return result;
}
// Optional scene fields are available only in hosts that own a world replay.
struct Summary {
    uint64_t frame;
    unsigned width,height;
    const float* camera=nullptr;
    const float* view=nullptr;
    unsigned worldFrame=0;
    bool shadows=false,pointReady=false;
    unsigned lights=0,draws=0,checks=0;
    uint64_t triangles=0;
};
inline bool writeSummary(FILE* f,const Decision& result,const Summary& s){
    const bool current=s.camera&&s.view;
    const auto& memory=result.memory;
    std::fprintf(f,"{\"renderer_frame\":%llu,\"width\":%u,\"height\":%u,\"mode\":\"summary\",\"reason\":\"address-space\","
        "\"gpu_readback\":false,\"available_bytes\":%llu,\"largest_free_bytes\":%llu,\"largest_exact\":%s,\"sample_valid\":%s,\"world_current\":%s",
        (unsigned long long)s.frame,s.width,s.height,(unsigned long long)memory.available,(unsigned long long)memory.largest,
        result.exact?"true":"false",memory.valid?"true":"false",current?"true":"false");
    if(current){
        std::fprintf(f,",\"world_frame\":%u,\"shadows\":%s,\"camera\":[%.9g,%.9g,%.9g],\"view\":[",
            s.worldFrame,s.shadows?"true":"false",s.camera[0],s.camera[1],s.camera[2]);
        for(unsigned i=0;i<16;++i)std::fprintf(f,"%s%.9g",i?",":"",s.view[i]);
        std::fputs("]",f);
        if(s.pointReady)std::fprintf(f,",\"point_lights\":%u,\"point_replay_draws\":%u,\"native_shell_checks\":%u,\"caster_triangles\":%llu",
            s.lights,s.draws,s.checks,(unsigned long long)s.triangles);
    }
    return std::fputs("}\n",f)>=0&&!std::ferror(f);
}
}
