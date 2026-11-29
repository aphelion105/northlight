#pragma once

#include <algorithm>
#include <cstdint>

namespace NorthlightTideglassX64 {
class RippleClock {
    std::uint32_t previous=0;
    unsigned fraction=0;
    bool started=false;
public:
    unsigned advance(std::uint32_t now) {
        const unsigned elapsed=started?std::min(now-previous,250u):0u;
        started=true;
        previous=now;
        const unsigned ticks=elapsed*60+fraction;
        fraction=ticks%1000;
        return std::min(ticks/1000,4u);
    }
};
}
