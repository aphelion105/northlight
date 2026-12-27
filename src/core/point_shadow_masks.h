#pragma once
#include "parallel_ranges.h"
#include <cstddef>
#include <cstdint>
#include <new>
#include <vector>

namespace NorthlightPointShadow {
// The caller freezes the caster data and owns the ordered draw list. Each
// worker writes one mask per input, never a shared index or a GPU command.
// An empty result on failure tells the caller to use its unculled fallback.
template<class Mask>
bool classifyMasks(NorthlightJobs::System *pool,std::size_t count,std::size_t grain,
                   std::vector<uint8_t>& masks,const Mask& mask) {
    if (count>masks.max_size()) { masks.clear(); return false; }
    try { masks.resize(count); }
    catch (const std::bad_alloc&) { masks.clear(); return false; }
    const auto classify=[&](std::size_t first,std::size_t end) {
        for (auto i=first;i<end;++i) masks[i]=uint8_t(mask(i));
    };
    if (!pool) classify(0,count);
    else {
#if defined(NORTHLIGHT_WINDOWS_WORKERS)
        NorthlightJobs::parallelFloatRanges(*pool,count,grain,classify);
#else
        NorthlightJobs::parallelRanges(*pool,count,grain,classify);
#endif
    }
    return true;
}
}
