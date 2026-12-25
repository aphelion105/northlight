#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

namespace NorthlightTideglass {
// How wet open ground is, from 0 (dry) to 1 (soaked).
class GroundWetness {
    std::string map;
    std::uint64_t previous=0,frame=0;
    float wet=0,falling=0;
    bool started=false,framed=false;
public:
    float value() const {return wet;}
    float rain() const {return falling;}

    // An empty map name means it isn't known this frame.
    void advance(std::string_view currentMap,std::uint64_t nowMs,float rainNow,float fillSeconds,float drySeconds) {
        const bool changed=!currentMap.empty() && map!=currentMap;
        const float elapsed=started && !changed && nowMs>previous ? std::min(float(nowMs-previous)/1000.f,1.f) : 0.f;
        if (changed) {map=currentMap;wet=0;}
        started=true;previous=nowMs;falling=std::max(rainNow,0.f);
        wet=std::clamp(wet+elapsed*(falling>0?falling/fillSeconds:-1.f/drySeconds),0.f,1.f);
    }

    // Several command buffers can ask for the same frame, only the first one counts.
    bool advanceOnce(std::uint64_t currentFrame,std::string_view currentMap,std::uint64_t nowMs,float rainNow,
                     float fillSeconds,float drySeconds) {
        if (framed && frame==currentFrame) return false;
        framed=true;frame=currentFrame;
        advance(currentMap,nowMs,rainNow,fillSeconds,drySeconds);
        return true;
    }
};
}
