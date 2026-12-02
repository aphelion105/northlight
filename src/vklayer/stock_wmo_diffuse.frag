#version 450
#extension GL_EXT_nonuniform_qualifier : require
#ifdef NORTHLIGHT_STOCK_WMO_CAVITY
#extension GL_GOOGLE_include_directive : require
#endif

// The stock November 30 MapObjDiffuse:0 and MapObjDiffuse:3 descriptor ABI.
layout(location = 0) in vec4 vertexColour;
layout(location = 2) in vec4 texcoord0;
layout(location = 10) in float fog0;
layout(location = 11) flat in uint vDrawIndex;
layout(location = 0) out vec4 colour;

layout(set = 0, binding = 0) uniform sampler2D s0;
#ifdef NORTHLIGHT_STOCK_WMO_SHADOWED
layout(location = 3) in vec4 texcoord1;
layout(location = 4) in vec4 texcoord2;
layout(location = 5) in vec4 texcoord3;
layout(location = 6) in vec4 texcoord4;
layout(location = 7) in vec4 texcoord5;
layout(set = 0, binding = 4) uniform sampler2D s4;
layout(set = 0, binding = 5) uniform sampler2D s5;
layout(set = 0, binding = 6) uniform sampler2D s6;
layout(set = 0, binding = 7) uniform sampler2D s7;
#endif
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

#ifdef NORTHLIGHT_STOCK_WMO_CAVITY
#include "StockMaterialRelief.glsl"

vec4 diffuse(sampler2D source, vec2 uv) {
    // The disabled directional/parallax modes do not need a world basis.
    // Use real perspective clip distance for the near-surface fade.
    const vec3 side = vec3(1.0, 0.0, 0.0);
    const vec3 up = vec3(0.0, 1.0, 0.0);
    ReliefFragment surface = ReliefFragment(vec3(0.0, 0.0, 1.0 / gl_FragCoord.w), side, up, cross(side, up));
    return nlSurface(source, uv, 0, surface);
}
#else
vec4 diffuse(sampler2D source, vec2 uv) {
    return texture(source, uv);
}
#endif

vec4 pixelRegister(int index, uint base) {
    if (base != 0u) return rows[base + uint(index)];
    if (index == 16) return regs.misc;
    return regs.p[index];
}

uint textureSlot(uint slot) {
    if (vDrawIndex == 0u) return 0u;
    uint packed = draws[vDrawIndex].texIndices[slot & 3u];
    return slot < 4u ? packed & 65535u : packed >> 16u;
}

bool useBindless(uint index) {
    return vDrawIndex != 0u && (index != 0u || (draws[vDrawIndex].flags & 5u) != 0u);
}

#ifdef NORTHLIGHT_STOCK_WMO_SHADOWED
float compareShadow(sampler2D source, vec2 uv, float referenceDepth) {
    return textureLod(source, uv, 0.0).r - referenceDepth >= 0.0 ? 1.0 : 0.0;
}

float shadowTaps(sampler2D source, vec3 projection, mat4 offsets) {
    vec2 uv = projection.xy * 0.5 + 0.5;
    vec4 taps = vec4(compareShadow(source, uv, projection.z),
                     compareShadow(source, uv + offsets[0].xy, projection.z),
                     compareShadow(source, uv + offsets[1].xy, projection.z),
                     compareShadow(source, uv + offsets[2].xy, projection.z));
    return dot(taps, vec4(1.0)) + compareShadow(source, uv + offsets[3].xy, projection.z);
}

float shadowCount(uint slot, sampler2D fallback, vec3 projection, mat4 offsets) {
    uint index = textureSlot(slot);
    if (useBindless(index)) return shadowTaps(bindlessTextures[nonuniformEXT(index)], projection, offsets);
    return shadowTaps(fallback, projection, offsets);
}

float projectionExtent(vec2 xy) {
    return max(abs(xy.x), abs(xy.y));
}

float stockShadowLight(uint base) {
    mat4 offsets = mat4(pixelRegister(5, base), pixelRegister(7, base),
                        pixelRegister(9, base), pixelRegister(11, base));
    // Both stock near branches use the same five taps, center included.
    float nearby = 1.0;
    if (clamp(projectionExtent(texcoord3.xy) * -3.4482758 + 3.41379309, 0.0, 1.0) > 0.0)
        nearby = shadowCount(4u, s4, texcoord3.xyz, offsets) * 0.2;
    vec4 nearFade = pixelRegister(3, base);
    nearby = mix(nearby, 1.0, clamp(dot(texcoord1.xyz, nearFade.xyz) + nearFade.w, 0.0, 1.0));

    float distant;
    if (projectionExtent(texcoord4.xy) < 1.0)
        distant = shadowCount(5u, s5, texcoord4.xyz, offsets) * 0.2;
    else if (projectionExtent(texcoord5.xy) < 1.0)
        distant = shadowCount(6u, s6, texcoord5.xyz, offsets) * 0.2;
    else {
        vec3 projection = vec3(texcoord3.w, texcoord4.w, texcoord5.w);
        float weight = clamp(projectionExtent(projection.xy) * -11.1111107 + 11.0, 0.0, 1.0);
        distant = weight * (shadowCount(7u, s7, projection, offsets) * 0.2 - 1.0) + 1.0;
    }
    float viewFade = -abs(dot(pixelRegister(4, base).xyz, texcoord2.xyz)) + 1.2;
    viewFade *= viewFade;
    viewFade = clamp(viewFade * viewFade, 0.0, 1.0);
    return mix(min(distant, nearby), 1.0, viewFade) * 0.3 + 0.7;
}
#endif

void main() {
    uint base = vDrawIndex != 0u ? draws[vDrawIndex].shadowBaseOffset : 0u;
    uint index = textureSlot(0u);
    vec4 sampleColour = useBindless(index)
        ? diffuse(bindlessTextures[nonuniformEXT(index)], texcoord0.xy)
        : diffuse(s0, texcoord0.xy);
    vec3 fog = pixelRegister(2, base).rgb;
    float alpha = sampleColour.a * vertexColour.a;
    float alphaRef = pixelRegister(16, base).x;
    if (alphaRef > 0.0 && alpha < alphaRef) discard;
    vec3 light = vertexColour.rgb;
#ifdef NORTHLIGHT_STOCK_WMO_SHADOWED
    light = stockShadowLight(base) * light;
#endif
    vec3 surface = (sampleColour.rgb * light) * 2.0 + -fog;
    colour = vec4(fog0 * surface + fog, alpha);
}
