#version 450
layout(push_constant) uniform Quad { vec4 rect; vec4 color; float depth; } quad;

void main() {
    vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    vec2 plane = mix(quad.rect.xy, quad.rect.zw, corner);
    // The test camera faces world X and uses a vertical projection of 1.96.
    // Keep the receiver horizontal at quad.depth yards below the eye.
    const float nearZ = .2;
    const float farZ = 2500.0;
    float inverseViewZ = plane.y / (quad.depth * 1.96);
    float rasterDepth = farZ / (farZ - nearZ) * (1.0 - nearZ * inverseViewZ);
    gl_Position = vec4(plane, rasterDepth, 1.0);
}
