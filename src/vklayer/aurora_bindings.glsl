layout(std140, set = 1, binding = 0) uniform Regs {
    vec4 p[16];
    vec4 misc;
} regs;
layout(location = 11) flat in uint vDrawIndex;
layout(set = 2, binding = 0) uniform sampler2D bindlessTextures[];
#ifdef AURORA_REPAIRED_MASK
layout(set = 4, binding = 0) uniform sampler2D authoredMask;
#if !defined(AURORA_ANGULAR_LINEAR) && !defined(AURORA_HDR_EXCESS)
layout(depth_less) out float gl_FragDepth;
#endif
#endif
struct PerDrawData {
    mat4 xform;
    vec4 params;
    vec4 tex[3];
    uvec4 texIndices;
    uint flags;
    uint pad0;
    uint shadowBaseOffset;
    uint pad2;
};
layout(std430, set = 3, binding = 0) readonly buffer PerDrawBuffer {
    PerDrawData perDrawData[];
};
layout(std430, set = 3, binding = 1) readonly buffer ShadowRegisters {
    vec4 shadowRows[];
};
layout(push_constant) uniform AuroraTransfer {
    vec4 style;
    uvec4 slots[7];
} transfer;

#include "stock_texture_record.h"
uint stockSlot(uint slot)
{
    if (vDrawIndex == 0u) return 0u;
    return nlStockTextureIndex(perDrawData[vDrawIndex].texIndices[slot & 3u], perDrawData[vDrawIndex].flags, slot);
}

vec4 sampleRibbon(uint slot, vec2 uv, sampler2D fallbackSampler)
{
    uint index = stockSlot(slot);
    if (index != 0u) return texture(bindlessTextures[nonuniformEXT(index)], uv);
    return texture(fallbackSampler, uv);
}

vec4 nativePixelRow(uint row)
{
    if (vDrawIndex != 0u) {
        uint base = perDrawData[vDrawIndex].shadowBaseOffset;
        if (base != 0u) return shadowRows[base + row];
    }
    return row == 16u ? regs.misc : regs.p[row];
}

uint auroraMaterial()
{
    uint a = stockSlot(0u), b = stockSlot(1u);
#ifdef AURORA_HDR_EXCESS
    // Set-zero bindings are tagged independently from the bindless array.
    uint info = transfer.slots[6].w;
    uint light = a == 0u ? info & 255u : 0u;
    uint modulation = b == 0u ? (info >> 8u) & 255u : 0u;
#else
    if (a == 0u || b == 0u) return 0u;
    uint light = 0u, modulation = 0u;
#endif
    for (uint row = 0u; row < 7u; ++row) {
        for (uint lane = 0u; lane < 4u; ++lane) {
#ifdef AURORA_HDR_EXCESS
            if (row == 6u && lane == 3u) break;
#endif
            uint entry = transfer.slots[row][lane];
            uint slot = entry & 65535u;
            if (slot == 0u) continue;
            if (slot == a) light = entry >> 16;
            if (slot == b) modulation = entry >> 16;
        }
        if (light != 0u && modulation != 0u) break;
    }
#ifdef AURORA_REPAIRED_MASK
    if (light == 4u && modulation == 7u && perDrawData[vDrawIndex].flags == 0x305u) return 7u;
#endif
    if (light >= 8u && light <= 10u) return modulation == 11u || (light == 8u && modulation == 6u) ? modulation : 0u;
    return light >= 1u && light <= 4u && (modulation == 5u || (light == 4u && modulation == 6u)) ? modulation : 0u;
}

vec4 sampleAuroraMask(vec2 uv, sampler2D fallbackSampler, uint material)
{
#ifdef AURORA_REPAIRED_MASK
    if (material == 7u) return texture(authoredMask, uv);
#endif
    return sampleRibbon(1u, uv, fallbackSampler);
}
