#version 450

layout(push_constant) uniform Quad { vec4 rect; vec4 color; float depth; } quad;
layout(location = 0) out vec4 result;

// NORTHLIGHT_NATIVE_SPELL_FOG

void main() {
    result = vec4(nlFogSpell(quad.color.rgb, 3.0), quad.color.a);
}
