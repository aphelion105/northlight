#version 450
#extension GL_GOOGLE_include_directive : require
#define NORTHLIGHT_HDR_MRT 1
#include "HdrForwardEmission.glsl"
layout(push_constant) uniform Quad { vec4 rect; vec4 color; float depth; } quad;
layout(location = 0) out vec4 result;

void main() {
    // Match the native flags without changing the general quad harness ABI.
    uint flags = quad.depth > 0.75 ? 32u : quad.depth > 0.25 ? 8u : 0u;
    result = quad.color;
    if ((flags & 8u) != 0u) result.rgb = nlHdrEmission(result.rgb);
    nlSplitEmission(result, flags);
}
