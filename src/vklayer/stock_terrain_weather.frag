#version 450
#extension GL_EXT_nonuniform_qualifier : require
#ifdef NORTHLIGHT_STOCK_TERRAIN_WEATHER
#extension GL_GOOGLE_include_directive : require
#endif

// Paired with the stock Terrain:25 vertex program and Terrain3:18 bindings.
layout(location = 0) in vec4 color0;
layout(location = 1) in vec4 color1;
layout(location = 2) in vec4 texcoord0;
layout(location = 3) in vec4 texcoord1;
#ifdef NORTHLIGHT_STOCK_TERRAIN_WEATHER
layout(location = 5) in vec4 viewPosition;
#endif
layout(location = 6) in vec4 texcoord4;
layout(location = 7) in vec4 texcoord5;
layout(location = 8) in vec4 texcoord6;
layout(location = 10) in float fog0;
layout(location = 11) flat in uint vDrawIndex;
layout(location = 0) out vec4 colour;

layout(set = 0, binding = 0) uniform sampler2D s0;
layout(set = 0, binding = 1) uniform sampler2D s1;
layout(set = 0, binding = 2) uniform sampler2D s2;
layout(set = 0, binding = 5) uniform sampler2D s5;
layout(set = 0, binding = 6) uniform sampler2D s6;
layout(set = 0, binding = 7) uniform sampler2D s7;
layout(set = 0, binding = 8) uniform sampler2D s8;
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
layout(std430, set = 3, binding = 1) readonly buffer DrawRegisters {
    vec4 rows[];
};

vec4 pixelRegister(int index, uint base) {
    if (base != 0u) return rows[base + uint(index)];
    return index == 16 ? regs.misc : regs.p[index];
}

uint textureSlot(uint slot) {
    if (vDrawIndex == 0u || slot >= 8u) return 0u;
    uint packed = draws[vDrawIndex].texIndices[slot & 3u];
    return slot < 4u ? packed & 65535u : packed >> 16u;
}

bool useBindless(uint slot, uint index) {
    return vDrawIndex != 0u && slot < 8u && (index != 0u || (draws[vDrawIndex].flags & 5u) != 0u);
}

vec4 albedoSample(uint slot, sampler2D fallback, vec2 uv) {
    uint index = textureSlot(slot);
    return useBindless(slot, index) ? texture(bindlessTextures[nonuniformEXT(index)], uv) : texture(fallback, uv);
}

float shadowCompare(sampler2D source, vec2 uv, float referenceDepth) {
    return textureLod(source, uv, 0.0).r - referenceDepth >= 0.0 ? 1.0 : 0.0;
}

float shadowTaps(sampler2D source, vec3 projection, mat4 offsets) {
    vec2 uv = projection.xy * 0.5 + 0.5;
    vec4 taps = vec4(shadowCompare(source, uv, projection.z),
                     shadowCompare(source, uv + offsets[0].xy, projection.z),
                     shadowCompare(source, uv + offsets[1].xy, projection.z),
                     shadowCompare(source, uv + offsets[2].xy, projection.z));
    return dot(taps, vec4(1.0)) + shadowCompare(source, uv + offsets[3].xy, projection.z);
}

float shadowCount(uint slot, sampler2D fallback, vec3 projection, mat4 offsets) {
    uint index = textureSlot(slot);
    if (useBindless(slot, index)) return shadowTaps(bindlessTextures[nonuniformEXT(index)], projection, offsets);
    return shadowTaps(fallback, projection, offsets);
}

float projectionExtent(vec2 xy) {
    return max(abs(xy.x), abs(xy.y));
}

float nearShadow(sampler2D source, vec3 projection, uint base) {
    vec2 uv = projection.xy * 0.5 + 0.5;
    float taps = shadowCompare(source, uv, projection.z);
    for (int row = 3; row <= 10; ++row)
        taps += shadowCompare(source, uv + pixelRegister(row, base).xy, projection.z);
    return taps * 0.111111112;
}

float legacyVisibility(uint base) {
    if (clamp(projectionExtent(texcoord4.xy) * -3.4482758 + 3.41379309, 0.0, 1.0) > 0.0) {
        uint index = textureSlot(5u);
        if (useBindless(5u, index)) return nearShadow(bindlessTextures[nonuniformEXT(index)], texcoord4.xyz, base);
        return nearShadow(s5, texcoord4.xyz, base);
    }
    mat4 offsets = mat4(pixelRegister(3, base), pixelRegister(5, base),
                        pixelRegister(7, base), pixelRegister(9, base));
    if (projectionExtent(texcoord5.xy) < 1.0)
        return shadowCount(6u, s6, texcoord5.xyz, offsets) * 0.2;
    if (projectionExtent(texcoord6.xy) < 1.0)
        return shadowCount(7u, s7, texcoord6.xyz, offsets) * 0.2;
    vec3 projection = vec3(texcoord4.w, texcoord5.w, texcoord6.w);
    float weight = clamp(projectionExtent(projection.xy) * -11.1111107 + 11.0, 0.0, 1.0);
    return weight * (shadowCount(8u, s8, projection, offsets) * 0.2 - 1.0) + 1.0;
}

#ifdef NORTHLIGHT_STOCK_TERRAIN_WEATHER
#define NORTHLIGHT_SURFACE_WEATHER_LOBE_ONLY 1
#include "SurfaceWeather.glsl"

#if NORTHLIGHT_STOCK_TERRAIN_WEATHER == 3
layout(std140, set = 4, binding = 0) uniform TerrainWeatherFrame {
    vec4 weather;
} observed;
#endif

vec3 terrainSun(uint shadowBase) {
    // The exact Terrain:25 vertex program reads its light in view space from c24.
    return shadowBase != 0u ? rows[shadowBase + 17u + 24u].xyz : regs.v[24].xyz;
}

vec3 linearSRGB(vec3 rgb) {
    rgb = clamp(rgb, 0.0, 1.0);
    return mix(rgb / 12.92, pow((rgb + 0.055) / 1.055, vec3(2.4)), greaterThan(rgb, vec3(0.04045)));
}

vec3 encodeSRGB(vec3 linear) {
    return mix(linear * 12.92, 1.055 * pow(linear, vec3(1.0 / 2.4)) - 0.055,
               greaterThan(linear, vec3(0.0031308)));
}

vec3 terrainWeather(vec3 stock, uint shadowBase, float visible) {
#if NORTHLIGHT_STOCK_TERRAIN_WEATHER == 3
    float amount = observed.weather.y;
    if (amount <= 0.0) return stock;
    float snow = observed.weather.x == 2.0 ? 1.0 : 0.0;
    vec3 gain = mix(vec3(0.15, 0.17, 0.19), vec3(0.17, 0.20, 0.25), snow) * amount;
#elif NORTHLIGHT_STOCK_TERRAIN_WEATHER == 2
    const float snow = 1.0;
    const vec3 gain = vec3(0.17, 0.20, 0.25);
#else
    const float snow = 0.0;
    const vec3 gain = vec3(0.15, 0.17, 0.19);
#endif
    // For unfrozen terrain the positive lobe is rotation invariant. The stock
    // vertex supplies the view-relative position, so no frame uniforms are needed.
    vec3 p = viewPosition.xyz;
    vec3 n = cross(dFdxFine(p), dFdyFine(p));
    float n2 = dot(n, n);
    const float farZ = 112.0;
    if (!(p.z > 0.0 && p.z < farZ && n2 > 1e-16 && n2 < 1e10 && fog0 > 0.0)) return stock;
    vec3 light = terrainSun(shadowBase);
    float l2 = dot(light, light);
    if (!(l2 > 0.5 && l2 < 1.5)) return stock;
    vec3 eye = -normalize(p);
    n *= (dot(n, eye) < 0.0 ? -1.0 : 1.0) * inversesqrt(n2);
    light *= inversesqrt(l2);
    float lobe = surfaceWeatherPositiveLobe(eye, n, n, light, p.z, farZ, true, 1.0, 0.0, snow);
    vec3 response = gain * (lobe * clamp(fog0, 0.0, 1.0) * visible);
    return any(greaterThan(response, vec3(0.0))) ? encodeSRGB(linearSRGB(stock) + response) : stock;
}
#endif

void main() {
    uint base = vDrawIndex != 0u ? draws[vDrawIndex].shadowBaseOffset : 0u;
    vec4 first = albedoSample(0u, s0, texcoord0.xy);
    vec4 second = albedoSample(1u, s1, texcoord1.xy);
    vec4 mixed = mix(first, second, albedoSample(2u, s2, texcoord1.wz).rrrr);
#ifdef NORTHLIGHT_NO_TERRAIN_SHADOW
    float visible = 1.0;   // DisableOriginalTerrainShadows: the stock shadow term is neutral
#else
    float visible = legacyVisibility(base);
#endif
    float shadowLight = visible * 0.3 + 0.7;
    vec3 diffuse = (mixed.rgb * shadowLight) * color0.rgb;
    vec3 unFogged = (mixed.a * color1.rgb) * visible + (diffuse + diffuse);
    vec3 fog = pixelRegister(2, base).rgb;
    vec3 stock = fog0 * (unFogged + -fog) + fog;
#ifdef NORTHLIGHT_STOCK_TERRAIN_WEATHER
    stock = terrainWeather(stock, base, visible);
#endif
    const float alpha = 1.0;
    float alphaRef = pixelRegister(16, base).x;
    if (alphaRef > 0.0 && alpha < alphaRef) discard;
    colour = vec4(stock, alpha);
}
