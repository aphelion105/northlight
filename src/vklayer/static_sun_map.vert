#version 450
#ifdef NORTHLIGHT_VKLAYER_POINT_ATLAS
#extension GL_GOOGLE_include_directive : require
#include "PointShadowFaces.glsl"
#endif
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(std430, set = 1, binding = 0) readonly buffer CasterArena { uint words[]; } arena;
layout(location = 0) out vec2 cutoutUV;
layout(location = 1) flat out uint material;

void main() {
    uint face = arena.words[1] + uint(gl_VertexIndex / 3) * 4u;
#ifndef NORTHLIGHT_VKLAYER_POINT_ATLAS
    // SunPageDraw leaves the arena untouched. Each pair encodes how many
    // complete pages to skip before those two pages in the compact draw.
    uint shift = uint(regs.c[3].w);
    if (shift != 0u) {
        uint page = uint(gl_VertexIndex / 3) >> shift;
        uint pair = uint(regs.c[4u + page / 8u][(page / 2u) & 3u]);
        uint skip = (pair >> ((page & 1u) * 12u)) & 4095u;
        face += (skip << shift) * 4u;
    }
#endif
    // A mirror also contains a vertex normal. Depth-only arenas omit it.
    uint stride = arena.words[7] == 4u ? 5u : 8u;
    uint vertex = arena.words[2] + arena.words[face + uint(gl_VertexIndex % 3)] * stride;
    vec3 position = uintBitsToFloat(uvec3(arena.words[vertex], arena.words[vertex + 1u], arena.words[vertex + 2u]));
#ifdef NORTHLIGHT_VKLAYER_POINT_ATLAS
    vec3 p = pointFace(position - regs.c[0].xyz, gl_InstanceIndex);
    gl_Position = vec4(p.xy, pointClipDepth(p.z, regs.c[0].w), p.z);
#else
    vec4 local = vec4(position - regs.c[3].xyz, 1.0);
    gl_Position = vec4(dot(local, regs.c[0]), dot(local, regs.c[1]), dot(local, regs.c[2]), 1.0);
#endif
    cutoutUV = uintBitsToFloat(uvec2(arena.words[vertex + stride - 2u], arena.words[vertex + stride - 1u]));
    material = arena.words[face + 3u];
}
