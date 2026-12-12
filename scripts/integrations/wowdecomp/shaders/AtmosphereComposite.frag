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

float viewDepth(float raw) {
    if (raw < 0.0) return -1.0;
    float d = clamp((raw - regs.c[1].w) * regs.c[2].x, 0.0, 1.0);
    vec2 clip = regs.c[0].zw;
    return clip.x * clip.y / max(clip.y - d * (clip.y - clip.x), 0.00001);
}

float halfDepth(ivec2 cell) {
    return viewDepth(fogReceiverDepth((vec2(cell) * 2.0 + 1.5) * regs.c[0].xy, true));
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
// Same WDL interval and response as applyRidgeAtmosphere in world_effects_composite.hlsl.
// c13..15 are engine shadow rows. The native fog colour and ramp live in c29..30.
vec3 ridgeAtmosphere(vec3 source, float raw, float z) {
    vec4 ramp = regs.c[30];
    float transmission = pow(clamp(z * ramp.x + ramp.y, 0.0, 1.0), ramp.z);
    vec3 fogPart = min((1.0 - transmission) * regs.c[29].rgb, source);
    vec4 gradient = regs.c[12];
    if (raw > 0.9999999) {
        float altitude = dot(vec3(uv, 1.0), regs.c[11].xyz);
        float rim = clamp(min(0.82 - 22.0 * altitude, 1.08 + 5.25 * altitude), 0.0, 1.0);
        return source + fogPart * (gradient.w * rim * rim * 1.34);
    }
    if (raw > 0.99902338) return source;
    float layer = clamp(raw * 1280.0 - 1277.7, 0.0, 1.0);
    float relief = 0.0;
    if (layer > 0.0) {
        vec4 plane = regs.c[8];
        float q = 1.0 - (raw * 1024.0 - 1022.0) * plane.w;
        vec3 ray = vec3((uv * vec2(2, -2) + vec2(-1, 1)) / regs.c[1].xy, regs.c[1].z);
        float low = clamp(dot(ray, regs.c[9].xyz) / q + regs.c[9].w, 0.0, 1.0);
        vec2 dx = vec2(plane.x, 0.0), dy = vec2(0.0, plane.y);
        vec4 taps = vec4(textureLod(depth, uv + dx, 0.0).r, textureLod(depth, uv - dx, 0.0).r,
                         textureLod(depth, uv - dy, 0.0).r, textureLod(depth, uv + dy, 0.0).r);
        vec4 jump = abs(taps - raw);
        vec2 worst = max(jump.xy, jump.zw);
        float trust = clamp(1.0 - max(worst.x, worst.y) * 8192.0, 0.0, 1.0);
        vec2 n = (taps.xz - taps.yw) * plane.z;
        vec3 normal = normalize(vec3(n, (-q - dot(n, ray.xy)) * regs.c[1].z));
        float side = dot(normal, regs.c[10].xyz) * trust;
        relief = layer * (low * low * regs.c[10].w + side * (1.0 - layer));
    }
    float rise = layer * layer;
    vec3 adjust = (rise * gradient.rgb + relief) * inversesqrt(1.0 + rise * rise * 5.25) - 0.54;
    return source + fogPart * (gradient.w * adjust);
}

void main() {
#ifdef NORTHLIGHT_VKLAYER_ATMOSPHERE
    if (texture(waterMask, uv).r > 0.0 || any(greaterThan(texture(effectMask, uv), vec4(0.0)))) discard;
#endif
    float raw = fogReceiverDepth(uv, false);
    float z = viewDepth(raw);
    bool ridge = regs.c[12].w > 0.0 && regs.c[32].x <= 0.5;
#ifndef NORTHLIGHT_VKLAYER_ATMOSPHERE
    ridge = ridge && regs.c[111].y < 0.5;
#endif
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
    if (!ridge && fog.a <= 0.0 && all(equal(fog.rgb, vec3(0.0)))) discard;
    if (regs.c[32].x > 0.5) {
        colour = vec4(fog.rgb, clamp(fog.a, 0.0, 1.0));
        return;
    }
    vec4 source = textureLod(scene, uv, 0.0);
    vec3 linear = decodeSrgb(source.rgb);
    if (ridge) linear = ridgeAtmosphere(linear, raw, z);
    linear = linear * (1.0 - clamp(fog.a, 0.0, 1.0)) + fog.rgb;
    colour = vec4(encodeSrgb(max(linear, vec3(0.0))), source.a);
}
#endif
