#version 450
#ifdef NORTHLIGHT_TEST_INDIRECT_ACTOR
#extension GL_GOOGLE_include_directive : require
#include "vklayer_actor_records.glsl"
layout(location = 11) flat in uint vDrawIndex;
#endif
layout(push_constant) uniform Quad { vec4 rect; vec4 color; float depth; } quad;
layout(location = 0) out vec4 result;

void main() {
#ifdef NORTHLIGHT_TEST_INDIRECT_ACTOR
    if (vDrawIndex != 0u && draws[vDrawIndex].flags != 0u) discard;
#endif
    if (quad.color.a < 0.5 && gl_FragCoord.y >= 103.0 && gl_FragCoord.y < 107.0) discard;
    result = quad.color;
}
