#version 450
// Small, original arithmetic fixture for the stock SM3 translator. Preserve
// its Store/Call and temporary register sequence, including both saturations.
layout(push_constant) uniform Quad { vec4 rect; vec4 color; float depth; } quad;
layout(location = 0) out vec4 diffuse;

vec4 readRow(int row) {
    if (row == 20) return vec4(2.0, 0.4, 0.15, 0);
    if (row == 28) {
#ifdef SELF_LIT
        return vec4(0.7, 0.4, 0.15, quad.color.a);
#else
        return vec4(0.8, 0.8, 0.8, quad.color.a);
#endif
    }
#ifdef SELF_LIT
    return vec4(1, 0, 0, 0);
#else
    return vec4(0.1, 0.05, 0, 0);
#endif
}

void main() {
    vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    vec3 position = vec3(mix(quad.rect.xy, quad.rect.zw, corner), quad.depth);
    gl_Position = vec4(position, 1.0);
#ifdef COVER
    diffuse = quad.color;
#else
#ifndef SELF_LIT
    vec4 light = vec4(0, 0, 0, 1);
    light.xyz = clamp(readRow(20).xyz * light.www + light.xyz, 0.0, 1.0);
#endif
    vec4 tint = readRow(28);
#ifdef SELF_LIT
    vec4 result = clamp(tint + readRow(29), 0.0, 1.0);
#else
    vec4 result = clamp(tint * light + readRow(29), 0.0, 1.0);
#endif
    diffuse = result;
#endif
}
