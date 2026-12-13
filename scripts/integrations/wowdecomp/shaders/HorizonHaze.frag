#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D depth;
#ifdef NORTHLIGHT_VKLAYER_MASKS
layout(set = 0, binding = 3) uniform sampler2D waterMask;
layout(set = 0, binding = 4) uniform sampler2D effectMask;
#endif
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 outputColour;

#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
#include "world_effects_haze.hlsl"

void main() {
    vec4 clip = regs.c[0];
    vec4 projection = regs.c[1];
    vec3 shape = regs.c[57].yzw;
    vec4 haze = regs.c[34];
    float z = clamp((texture(depth, uv).r - projection.w) * regs.c[2].x, 0.0, 1.0);
    float distanceToSurface = clip.z * clip.w / max(clip.w - z * (clip.w - clip.z), 0.00001);
    float range = horizonRange(distanceToSurface, z >= 0.99999, shape);
    if (range <= 0.0) discard;

    // The standalone native pass uses Vulkan pixel centres. The D3D9 world composite uses integer VPOS.
#ifdef NORTHLIGHT_VKLAYER_MASKS
    // The stock world pass has already composited liquids, particles and world text.
    // Their unblended source colours are unavailable, so preserve every covered pixel.
    if (texture(waterMask, uv).r > 0.0 || any(greaterThan(texture(effectMask, uv), vec4(0.0)))) discard;
#endif
    vec3 ray = vec3((uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) / projection.xy, 1.0);
    vec3 world = ray.x * regs.c[3].xyz + ray.y * regs.c[4].xyz + ray.z * regs.c[5].xyz;
    float amount = horizonAmount(range, haze.w, shape.z, regs.c[64].w, ray, world);
    if (amount <= 0.0) discard;
    float lift = horizonSunLift(world.xy, regs.c[67].zw);
    vec4 colour = texture(scene, uv);
    vec3 scattered = horizonScatter(hdrDecode(haze.rgb), regs.c[35].yzw, lift);
    outputColour = vec4(hdrEncode(mix(hdrDecode(colour.rgb), scattered, amount)), colour.a);
}
