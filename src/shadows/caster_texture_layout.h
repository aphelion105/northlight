#pragma once
#include <cstddef>
#include <cstdint>

namespace NorthlightCasterTextures {
// Vertex pulls use one RGBA32F texel per position and one R32F texel
// per index. Charge whole rows, including the last partial row.
struct Layout {
    uint32_t width;
    uint32_t maxVertices;
    uint64_t alphaBudget=0;
    uint64_t alphaBytes=0;

    constexpr uint64_t padded(uint64_t count) const {
        return ((count+width-1)/width)*width;
    }
    constexpr bool fits(size_t vertices,size_t indices) const {
        if(!width||vertices>maxVertices||indices>uint64_t(maxVertices)*4||vertices>(1u<<24))return false;
        const uint64_t positions=padded(vertices)*16,refs=padded(indices)*4;
        const uint64_t limit=uint64_t(maxVertices)*16;
        // A combined bank may reuse unused alpha atlas space. Each image
        // still has its original cap. Count the atlas with its border texels.
        const uint64_t spare=alphaBudget>alphaBytes?alphaBudget-alphaBytes:0;
        return positions<=limit&&refs<=limit&&
            (positions+refs<=limit||positions+refs-limit<=spare);
    }
};
}
