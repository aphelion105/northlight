#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 colour;
layout(set = 0, binding = 0) uniform sampler2D gradedWorld;
layout(set = 0, binding = 1) uniform sampler2D beforeInterface;
layout(set = 0, binding = 2) uniform sampler2D afterInterface;
layout(set = 0, binding = 16, std140) uniform Constants {
    vec4 c[256];
} regs;

#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
#include "hdr_interface_transfer.glsl"

void main()
{
    vec3 world = texture(gradedWorld, uv).rgb;
    vec3 before = texture(beforeInterface, uv).rgb;
    vec4 after = texture(afterInterface, uv);
    colour = vec4(hdrInterfaceTransfer(world, before, after.rgb, clamp(after.a, 0.0, 1.0), regs.c[0].x), 1.0);
}
