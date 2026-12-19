#version 450
#extension GL_EXT_nonuniform_qualifier : require

// A stock-shaped Combiners_Mod pixel shader for the SpellFog layer cases: the decoded combiner and alpha test with the
// legacy fog and bindless texture lookup the client's shader has. The layer folds the spell fog into a copy of it.
layout(location = 0) in vec4 color0;
layout(location = 2) in vec4 texcoord0;
layout(location = 10) in float fog0;
layout(location = 11) flat in uint vDrawIndex;
layout(location = 0) out vec4 colour;

layout(set = 0, binding = 0) uniform sampler2D s0;
layout(std140, set = 1, binding = 0) uniform Regs {
    vec4 p[16];
    vec4 misc;
} regs;
layout(set = 2, binding = 0) uniform sampler2D bindlessTextures[];

struct PerDrawData {
    mat4 xform;
    vec4 params;
    vec4 tex[3];
    uvec4 texIndices;
    uint flags;
    uint boneBase;
    uint shadowBase;
    uint highBase;
};
layout(std430, set = 3, binding = 0) readonly buffer DrawRecords { PerDrawData draws[]; };
layout(std430, set = 3, binding = 1) readonly buffer RegisterRows { vec4 rows[]; };

vec4 pixelRow(uint row) {
    uint base = vDrawIndex != 0u ? draws[vDrawIndex].shadowBase : 0u;
    if (base != 0u) return rows[base + row];
    return row == 16u ? regs.misc : regs.p[row];
}

vec4 material() {
    if (vDrawIndex != 0u) {
        uint index = draws[vDrawIndex].texIndices[0] & 65535u;
        if (index != 0u && (draws[vDrawIndex].flags & 5u) != 0u)
            return texture(bindlessTextures[nonuniformEXT(index)], texcoord0.xy);
    }
    return texture(s0, texcoord0.xy);
}

void main() {
    vec4 shaded = material() * color0;
    float alphaRef = pixelRow(16u).x;
    if (alphaRef > 0.0 && shaded.a < alphaRef) discard;
    vec3 legacyFog = pixelRow(2u).rgb;
    vec3 stockRgb = fog0 * (shaded.rgb - legacyFog) + legacyFog;
    colour = vec4(stockRgb, shaded.a);
}
