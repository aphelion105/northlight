#version 450
// tests/vklayer_gpu.cpp: a screen rectangle (NDC x0, y0, x1, y1) at one depth, drawn as a 4-vertex strip.
layout(push_constant) uniform Quad { vec4 rect; vec4 color; float depth; } quad;

void main()
{
    vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    gl_Position = vec4(mix(quad.rect.xy, quad.rect.zw, corner), quad.depth, 1.0);
}
