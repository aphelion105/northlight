#version 450
layout(location = 0) in vec2 uv;
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(set = 0, binding = 2) uniform sampler2D shadowNear;
layout(set = 0, binding = 3) uniform sampler2D shadowMiddle;
layout(set = 0, binding = 4) uniform sampler2D shadowFar;
layout(set = 0, binding = 14) uniform sampler2D normals;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 colour;

#define NORTHLIGHT_DIRECTIONAL_GLSL
#include "world_effects_shadow_kernel.hlsl"
#undef NORTHLIGHT_DIRECTIONAL_GLSL

float shadowDepth(int band, vec2 coord) {
    if (band == 0) return textureLod(shadowNear, coord, 0.0).r;
    if (band == 1) return textureLod(shadowMiddle, coord, 0.0).r;
    return textureLod(shadowFar, coord, 0.0).r;
}

float visibility(int band, vec3 projected, vec2 depthGradient) {
    float texel = regs.c[78].x;
    vec2 coord = projected.xy * 0.5 + 0.5;
    float bias = 0.05 * length(regs.c[7 + band * 3 + 2].xyz);
    float receiver = projected.z - bias;
    float radius = 1.0;
    if (band == 0 && regs.c[78].y > 0.0) {
        float gap = 0.0;
        float blockers = 0.0;
        for (int y = 0; y < 4; ++y) {
            float dy = shadowBlockerOffset(float(y)) * texel;
            for (int x = 0; x < 4; ++x) {
                vec2 offset = vec2(shadowBlockerOffset(float(x)) * texel, dy);
                float distanceToBlocker = receiver + dot(depthGradient, offset) - shadowDepth(0, coord + offset);
                gap += max(distanceToBlocker, 0.0);
                blockers += float(distanceToBlocker > 0.0);
            }
        }
        float depthPerTexel = 2.0 * texel * regs.c[78].z;
        radius = clamp(0.04 * regs.c[78].y * gap / max(blockers * depthPerTexel, 1e-8), 1.0, 4.25);
    }

    float sum = 0.0;
    float total = 0.0;
    // Compact triangular PCF, widened by blocker separation in the near band.
    vec2 pixel = coord / texel - 0.5;
    vec2 first = floor(pixel - radius) + 1.0;
    int span = int(ceil(2.0 * radius));
    for (int y = 0; y < span; ++y) {
        vec2 row = shadowTentAxis(first.y + float(y), pixel.y, radius, texel);
        for (int x = 0; x < span; ++x) {
            vec2 col = shadowTentAxis(first.x + float(x), pixel.x, radius, texel);
            vec2 tapUv = vec2(col.x, row.x);
            float expected = receiver + dot(depthGradient, tapUv - coord);
            sum += float(expected <= shadowDepth(band, tapUv)) * col.y * row.y;
            total += col.y * row.y;
        }
    }
    return sum / max(total, 1e-6);
}

void main() {
    vec4 clip = regs.c[0];
    vec4 projection = regs.c[1];
    float d = clamp((textureLod(depth, uv, 0.0).r - projection.w) * regs.c[2].x, 0.0, 1.0);
    if (d >= 0.99999) { colour = vec4(1.0); return; }
    float z = clip.z * clip.w / max(clip.w - d * (clip.w - clip.z), 0.00001);
    vec3 view = vec3((uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) / projection.xy, 1.0) * z;
    vec3 worldNormal = textureLod(normals, uv, 0.0).xyz;
    vec3 viewNormal = vec3(dot(worldNormal, regs.c[3].xyz), dot(worldNormal, regs.c[4].xyz), dot(worldNormal, regs.c[5].xyz));

    float lit = 1.0;
    for (int band = 2; band >= 0; --band) {
        int row = 7 + band * 3;
        vec4 receiver = vec4(view + viewNormal * min(0.22, 0.05 + 0.004 * z), 1.0);
        vec3 q = vec3(dot(receiver, regs.c[row]), dot(receiver, regs.c[row + 1]), dot(receiver, regs.c[row + 2]));
        float edge = max(abs(q.x), abs(q.y));
        if (edge >= 0.98) continue;
        // Native matrices map view space to the shadow map. Along the light
        // plane, compensate receiver slope so filtering does not move the edge.
        vec3 ax = regs.c[row].xyz;
        vec3 ay = regs.c[row + 1].xyz;
        vec3 az = regs.c[row + 2].xyz;
        float vz = dot(viewNormal, normalize(az));
        vec2 slope = vec2(0.0);
        if (abs(vz) > 0.15) {
            slope = -2.0 * length(az) * vec2(dot(viewNormal, ax) / max(dot(ax, ax), 1e-8),
                                              dot(viewNormal, ay) / max(dot(ay, ay), 1e-8)) / vz;
        }
        lit = mix(lit, visibility(band, q, slope), 1.0 - smoothstep(0.82, 0.98, edge));
    }
    colour = vec4(vec3(lit), 1.0);
}
