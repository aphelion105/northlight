#version 450
#extension GL_GOOGLE_include_directive : require
#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
#ifdef NORTHLIGHT_VKLAYER_ATMOSPHERE
layout(set = 0, binding = 3) uniform sampler2D waterMask;
layout(set = 0, binding = 5) uniform sampler2D effectMask;
#endif
layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(set = 0, binding = 4) uniform sampler2D fog;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 colour;

#include "FogReceiverDepth.glsl"
#ifdef NORTHLIGHT_VKLAYER_ATMOSPHERE
#include "VisibleFogSurface.glsl"
#endif

void main() {
#ifdef NORTHLIGHT_VKLAYER_ATMOSPHERE
    visibleFogWater(true);
#endif
    vec2 clip = regs.c[0].zw;
    float raw = fogReceiverDepth(uv, false);
    if (raw < 0.0) discard;
    float d = clamp((raw - regs.c[1].w) * regs.c[2].x, 0.0, 1.0);
    float z = clip.x * clip.y / max(clip.y - d * (clip.y - clip.x), 0.00001);
    ivec2 size = textureSize(fog, 0);
    vec2 pixel = uv * vec2(size) - 0.5;
    ivec2 base = ivec2(floor(pixel));
    vec2 f = fract(pixel);
    vec3 amount = vec3(0.0);
    float sum = 0.0;
    for (int i = 0; i < 4; ++i) {
        ivec2 corner = ivec2(i & 1, i >> 1);
        vec2 axes = mix(1.0 - f, f, vec2(corner));
        vec4 tap = texelFetch(fog, clamp(base + corner, ivec2(0), size - 1), 0);
        float weight = axes.x * axes.y * (1.0 - smoothstep(0.2, max(z * 0.03, 0.5), abs(tap.a - z)));
        amount += tap.rgb * weight;
        sum += weight;
    }
    if (amount.r < 1e-5 || sum < 1e-3) discard;
    vec3 scattered = hdrDecode(regs.c[18].rgb) * 0.35;
    vec3 direct = (regs.c[17].rgb * amount.g + regs.c[107].rgb * amount.b) * hdrDecode(regs.c[29].rgb) * (1.2 / sum);
    float cap = regs.c[19].z > 0.0 ? regs.c[19].z : 0.38;
    direct *= cap / (cap + max(direct.r, max(direct.g, direct.b)));
    float opacity = clamp(amount.r / sum, 0.0, 1.0);
    vec4 medium = vec4(scattered * opacity + direct, opacity);
    if (regs.c[32].x > 0.5) {
#ifdef NORTHLIGHT_VKLAYER_ATMOSPHERE
        medium = visibleFogMedium(medium);
#endif
        colour = medium;
        return;
    }
    vec4 source = textureLod(scene, uv, 0.0);
#ifdef NORTHLIGHT_VKLAYER_ATMOSPHERE
    vec3 linear = compositeVisibleFog(hdrDecode(source.rgb), medium);
#else
    vec3 linear = mix(hdrDecode(source.rgb), scattered, opacity) + direct;
#endif
    colour = vec4(hdrEncode(linear), source.a);
}
