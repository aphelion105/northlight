#version 450
#extension GL_GOOGLE_include_directive : require
#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler3D daylight;
layout(set = 0, binding = 2) uniform sampler3D dusk;
layout(set = 0, binding = 3) uniform sampler3D night;
#ifdef PROTECT_NAME_MASK
layout(set = 0, binding = 4) uniform usampler2D names;
#endif
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 colour;

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec4 source = texelFetch(scene, pixel, 0);
#ifdef PROTECT_NAME_MASK
    uint nameTag = uint(regs.c[1].x);
    if (nameTag != 0u && texelFetch(names, pixel, 0).r == nameTag) {
        colour = source;
        return;
    }
#endif
    vec4 grade = regs.c[0];
    vec3 scene = grade.w > 1.5 ? hdrDecode(source.rgb) : source.rgb;
    float headroom = grade.w > 0.5 ? max(1.0, max(scene.r, max(scene.g, scene.b))) : 1.0;
    vec3 rgb = clamp(scene / headroom, 0.0, 1.0);
    if (grade.w > 0.5) rgb = hdrEncode(rgb);
    vec3 address = rgb * (31.0 / 32.0) + 0.5 / 32.0;
    vec3 result = rgb * (1.0 - grade.x - grade.y - grade.z);
    if (grade.x > 0.0) result += textureLod(daylight, address, 0.0).rgb * grade.x;
    if (grade.y > 0.0) result += textureLod(dusk, address, 0.0).rgb * grade.y;
    if (grade.z > 0.0) result += textureLod(night, address, 0.0).rgb * grade.z;
    if (grade.w > 0.5) result = hdrDecode(result) * headroom;
    if (grade.w > 1.5) result = hdrEncode(result);
    colour = vec4(result, source.a);
}
