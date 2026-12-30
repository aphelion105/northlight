#version 450
#extension GL_GOOGLE_include_directive : require
layout(std430, set = 1, binding = 0) readonly buffer CasterArena { uint words[]; } arena;
layout(location = 0) in vec2 cutoutUV;
layout(location = 1) flat in uint material;
layout(location = 0) out float depth;
#define NORTHLIGHT_GLSL
#define NL_CASTER_WORD(index) arena.words[index]
#include "caster_coverage.hlsli"

void main() {
    if (!casterCovered(material, cutoutUV.x, cutoutUV.y)) discard;
    // The Native Vulkan resolve expects a reversed-depth colour map.
    depth = gl_FragCoord.z;
}
