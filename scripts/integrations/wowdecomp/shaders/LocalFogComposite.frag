#version 450
#extension GL_GOOGLE_include_directive : require
#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
#include "world_effects_reference.hlsl"
#ifdef NORTHLIGHT_VKLAYER_LOCAL_FOG
layout(set = 0, binding = 3) uniform sampler2D waterMask;
layout(set = 0, binding = 5) uniform sampler2D effectMask;
#endif
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(set = 0, binding = 4) uniform sampler2D fog;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 colour;

#include "LocalFogCommon.glsl"
#ifdef NORTHLIGHT_VKLAYER_LOCAL_FOG
#include "VisibleFogSurface.glsl"
#endif

void main() {
    vec2 uv = gl_FragCoord.xy * regs.c[0].xy;
#ifdef NORTHLIGHT_VKLAYER_LOCAL_FOG
    visibleFogWater(false);
#endif
    float z = viewDepth(uv);
    ivec2 size = textureSize(fog, 0);
    vec2 pixel = uv * vec2(size) - 0.5;
    WorldTent tent = worldTent(floor(pixel), vec2(size), fract(pixel));
    vec3 scatter = vec3(0.0), fallback = vec3(0.0);
    float total = 0.0, closest = 1e20;
    for (int i = 0; i < 4; ++i) {
        float tentWeight;
        ivec2 tap = ivec2(nextWorldTap(tent, tentWeight));
        float delta = abs(viewDepth(halfResolutionDepthUV(tap)) - z);
        float weight = tentWeight * exp(-delta / max(0.2, z * 0.02));
        vec3 light = texelFetch(fog, tap, 0).rgb;
        // Apply the shared cap once, after all batches, and before filtering.
        float cap = regs.c[7].y;
        light *= cap / max(cap + max(light.r, max(light.g, light.b)), 1e-6);
        scatter += light * weight;
        total += weight;
        if (delta < closest) {
            closest = delta;
            fallback = light;
        }
    }
    scatter = total > 1e-5 ? scatter / total : fallback;
#ifdef NORTHLIGHT_VKLAYER_LOCAL_FOG
    scatter *= effectFogWeight;
#endif
    if (max(scatter.r, max(scatter.g, scatter.b)) < 1e-6) discard;
    if (regs.c[32].x > 0.5) {
        colour = vec4(scatter, 0.0);
        return;
    }
    vec4 source = textureLod(scene, uv, 0.0);
    colour = vec4(hdrEncode(hdrDecode(source.rgb) + scatter), source.a);
}
