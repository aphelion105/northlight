#version 450

layout(push_constant) uniform Quad { vec4 rect; vec4 color; float depth; float distance; } quad;
layout(location = 0) out vec4 color0;
layout(location = 2) out vec4 texcoord0;
layout(location = 10) out float fog0;
layout(location = 11) flat out uint vDrawIndex;

void main() {
    vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    float distance = quad.distance;
    gl_Position = vec4(mix(quad.rect.xy, quad.rect.zw, corner) * distance, quad.depth * distance, distance);
    color0 = quad.color;
    texcoord0 = vec4(corner, 0.0, 0.0);
    fog0 = 0.78;
    vDrawIndex = uint(gl_InstanceIndex);
}
