layout(std140, set = 1, binding = 0) uniform Regs {
    vec4 p[16];
    vec4 misc;
    vec4 v[64];
} regs;
layout(set = 2, binding = 0) uniform sampler2D bindlessTextures[];

struct PerDrawData {
    mat4 xform;
    vec4 params;
    vec4 tex[3];
    uvec4 texIndices;
    uint flags;
    uint boneBaseOffset;
    uint shadowBaseOffset;
    uint pad;
};
layout(std430, set = 3, binding = 0) readonly buffer PerDrawBuffer {
    PerDrawData draws[];
};
layout(std430, set = 3, binding = 1) readonly buffer PixelRows {
    vec4 rows[];
};

vec4 pixelRegister(int index, uint base) {
    if (base != 0u) return rows[base + uint(index)];
    if (index == 16) return regs.misc;
    return regs.p[index];
}

#include "stock_texture_record.h"
uint textureSlot(uint slot) {
    if (vDrawIndex == 0u) return 0u;
    return nlStockTextureIndex(draws[vDrawIndex].texIndices[slot & 3u], draws[vDrawIndex].flags, slot);
}
