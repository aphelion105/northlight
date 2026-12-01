#pragma once
#include "gx_indexed_12340.h"
#include <cstring>

namespace NorthlightM2Draw {
using NorthlightGx12340::Range;

constexpr unsigned PaletteFirst=31,MaxBones=75;
inline std::uint64_t paletteHash(const float* rows,unsigned bones){
    // MurmurHash64B (Austin Appleby, public domain), seed zero. A bone is
    // three float4 rows, so every input is a whole number of eight-byte pairs.
    // Both ends of the in-process audit preserve each float's exact bits.
    static_assert(sizeof(float)==sizeof(std::uint32_t));
    constexpr std::uint32_t m=0x5bd1e995u;
    const unsigned words=bones*12;
    std::uint32_t lo=words*sizeof(float),hi=0;
    const auto mix=[&](std::uint32_t state,const float* input){
        std::uint32_t bits;
        std::memcpy(&bits,input,sizeof bits);
        bits*=m;
        return state*m^((bits^(bits>>24))*m);
    };
    for(unsigned i=0;i<words;i+=2){
        lo=mix(lo,rows+i);
        hi=mix(hi,rows+i+1);
    }
    lo=(lo^(hi>>18))*m;
    hi=(hi^(lo>>22))*m;
    lo=(lo^(hi>>17))*m;
    hi=(hi^(lo>>19))*m;
    return (std::uint64_t(lo)<<32)|hi;
}

// Identity words from the submitting instance. Replay never follows these
// addresses. The palette itself travels in the ordered D3D constant commands.
struct Section {
    std::uint32_t model,section,material;
    std::uint16_t bones,combo;
    Range range;
    bool paletteAudited=false;
    std::uint64_t auditedPalette=0,producerFrame=0;
};

struct ConsumerStats {
    std::uint64_t producerFrame=0;
    unsigned seen=0,eligible=0,rangeMismatch=0,coverageMismatch=0,queued=0,immutable=0;
    unsigned paletteChecks=0,paletteMismatch=0,paletteUnavailable=0;

    bool admit(const Section& section,const Range* range,bool opaque){
        producerFrame=section.producerFrame;++seen;
        if(!range||!(*range==section.range)){++rangeMismatch;return false;}
        if(!opaque){++coverageMismatch;return false;}
        ++eligible;return true;
    }
    void packet(const Section& section,bool retained,unsigned first,unsigned count,const float* bank){
        ++queued;immutable+=retained;
        if(!section.paletteAudited)return;
        const unsigned end=PaletteFirst+3u*section.bones;
        if(!bank||!section.bones||section.bones>MaxBones||first>PaletteFirst||count<end-first){++paletteUnavailable;return;}
        ++paletteChecks;
        paletteMismatch+=paletteHash(bank+PaletteFirst*4,section.bones)!=section.auditedPalette;
    }
};

inline thread_local const Section* current=nullptr;
struct Scope {
    const Section* before=current;
    explicit Scope(const Section* section){current=section;}
    ~Scope(){current=before;}
};
}
