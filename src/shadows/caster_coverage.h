#pragma once
#include "world_gi.h"
#include <cmath>
#include <cstdint>
#include <vector>

namespace NorthlightCasterCoverage {
// A depth pass that uses one nearest sample only needs the result of the
// original alpha test at each texel. Filtered materials and ray queries
// still use their original images.
struct Plane {
    uint32_t offset=0,width=0,height=0;
};

struct Atlas {
    std::vector<Plane> planes;
    std::vector<uint32_t> words;
    uint64_t maxWords;
    bool overBudget=false;

    explicit Atlas(uint64_t bytes):maxWords(bytes/4){}

    bool append(uint32_t index,const NorthlightGI::WorldMaterial& material,std::string& error){
        if(index!=planes.size()){error="Caster material index mismatch";return false;}
        const auto w=material.width,h=material.height;
        const auto pixels=material.texels();
        const float cutoff=material.alphaCutoff;
        if(!std::isfinite(cutoff)||cutoff<0.f||cutoff>1.f){error="Invalid caster threshold";return false;}
        // Untextured FGS materials have unit alpha even with a nonzero cutoff.
        if(!cutoff||(!w&&!h&&pixels.empty())){planes.emplace_back();return true;}
        if(!w||!h||w>4096||h>4096||pixels.size()!=uint64_t(w)*h*4||!pixels.data()){
            error="Incomplete caster coverage";return false;
        }
        const auto count=static_cast<size_t>(w)*h;
        const auto total=uint64_t(words.size())+(count+31)/32;
        if(total>maxWords||total>UINT32_MAX){
            overBudget=true;error="Caster coverage exceeds the upload limit";return false;
        }
        const auto base=uint32_t(words.size());
        words.resize(size_t(total));
        for(size_t i=0;i<count;++i)
            if(float(pixels[i*4+3])/255.f>=cutoff)words[base+i/32]|=uint32_t(1)<<(i%32);
        planes.push_back({base,w,h});
        return true;
    }

    NorthlightGI::MaterialProjection projection(){
        return [this](uint32_t index,const NorthlightGI::WorldMaterial& material,std::string& error){
            return append(index,material,error);
        };
    }
};
}
