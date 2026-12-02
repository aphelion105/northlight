#version 450
#ifdef NORTHLIGHT_VKLAYER_ATMOSPHERE
#extension GL_GOOGLE_include_directive : require
layout(set = 0, binding = 3) uniform sampler2D waterMask;
layout(set = 0, binding = 5) uniform sampler2D effectMask;
#endif
layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(set = 0, binding = 4) uniform sampler2D volume;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 colour;

#include "FogReceiverDepth.glsl"

vec3 decodeSrgb(vec3 c) {
    c = max(c, vec3(0.0));
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

vec3 encodeSrgb(vec3 c) {
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}

float viewDepth(vec2 at, bool halfResolution) {
    float raw = fogReceiverDepth(at, halfResolution);
    if (raw < 0.0) return -1.0;
    float d = clamp((raw - regs.c[1].w) * regs.c[2].x, 0.0, 1.0);
    vec2 clip = regs.c[0].zw;
    return clip.x * clip.y / max(clip.y - d * (clip.y - clip.x), 0.00001);
}

float halfDepth(ivec2 cell) {
    return viewDepth((vec2(cell) * 2.0 + 1.5) * regs.c[0].xy, true);
}

#ifdef ATMOSPHERE_DEPTH_BLUR
void main() {
    ivec2 size = textureSize(volume, 0);
    ivec2 center = ivec2(gl_FragCoord.xy);
    ivec2 stride = ivec2(regs.c[2].yz);
    float z = halfDepth(center);
    float tolerance = max(0.5, z * 0.06);
    vec4 scatter = texelFetch(volume, center, 0) * 6.0;
    float total = 6.0;
    for (int i = 1; i <= 2; ++i) {
        for (int side = -1; side <= 1; side += 2) {
            ivec2 tap = clamp(center + stride * (i * side), ivec2(0), size - 1);
            float weight = (i == 1 ? 4.0 : 1.0) * exp(-abs(halfDepth(tap) - z) / tolerance);
            scatter += texelFetch(volume, tap, 0) * weight;
            total += weight;
        }
    }
    colour = scatter / total;
}
#else
void main() {
#ifdef NORTHLIGHT_VKLAYER_ATMOSPHERE
    if (texture(waterMask, uv).r > 0.0 || any(greaterThan(texture(effectMask, uv), vec4(0.0)))) discard;
#endif
    float z = viewDepth(uv, false);
    if (z < 0.0) discard;
    ivec2 size = textureSize(volume, 0);
    vec2 p = uv * vec2(size) - 0.5;
    ivec2 first = ivec2(floor(p));
    vec2 f = fract(p);
    vec4 fog = vec4(0.0);
    float total = 0.0;
    float nearest = 1e20;
    ivec2 nearestCell = ivec2(0);
    float tolerance = max(0.2, z * 0.02);
    for (int i = 0; i < 4; ++i) {
        ivec2 corner = ivec2(i & 1, i >> 1);
        ivec2 sampleAt = clamp(first + corner, ivec2(0), size - 1);
        float sampleDepth = halfDepth(sampleAt);
        if (sampleDepth < 0.0) continue;
        float delta = abs(sampleDepth - z);
        vec2 axes = mix(1.0 - f, f, vec2(corner));
        float weight = axes.x * axes.y * exp(-delta / tolerance);
        fog += texelFetch(volume, sampleAt, 0) * weight;
        total += weight;
        if (delta < nearest) {
            nearest = delta;
            nearestCell = sampleAt;
        }
    }
    if (nearest >= 1e20) discard;
    fog = total > 0.00001 ? fog / total : texelFetch(volume, nearestCell, 0);
    if (fog.a <= 0.0 && all(equal(fog.rgb, vec3(0.0)))) discard;
    if (regs.c[32].x > 0.5) {
        colour = vec4(fog.rgb, clamp(fog.a, 0.0, 1.0));
        return;
    }
    vec4 source = textureLod(scene, uv, 0.0);
    vec3 linear = decodeSrgb(source.rgb) * (1.0 - clamp(fog.a, 0.0, 1.0)) + fog.rgb;
    colour = vec4(encodeSrgb(max(linear, vec3(0.0))), source.a);
}
#endif
