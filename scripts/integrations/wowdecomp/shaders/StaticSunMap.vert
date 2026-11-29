#version 450
layout(set = 0, binding = 12) uniform sampler2D materials;
layout(set = 0, binding = 14) uniform sampler2D indices;
layout(set = 0, binding = 15) uniform sampler2D casters;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec2 cutoutUV;
layout(location = 1) flat out vec4 cutoutRect;
layout(location = 2) flat out float cutoutThreshold;

void main() {
    int index = gl_VertexIndex;
    int material = 0;
    if (regs.c[3].x > 0.5) {
        int indexWidth = textureSize(indices, 0).x;
        vec2 entry = texelFetch(indices, ivec2(index % indexWidth, index / indexWidth), 0).rg;
        index = int(entry.r);
        material = int(entry.g);
    }
    int width = textureSize(casters, 0).x;
    cutoutUV = vec2(0.0);
    cutoutRect = vec4(0.0);
    cutoutThreshold = 0.0;
    if (regs.c[3].y > 0.0) {
        index *= 2;
        int attributes = index + 1;
        cutoutUV = texelFetch(casters, ivec2(attributes % width, attributes / width), 0).xy;
        cutoutRect = texelFetch(materials, ivec2(0, material), 0);
        cutoutThreshold = texelFetch(materials, ivec2(1, material), 0).x;
    }
    vec4 p = texelFetch(casters, ivec2(index % width, index / width), 0);
    gl_Position = vec4(dot(p, regs.c[0]), dot(p, regs.c[1]), dot(p, regs.c[2]), 1.0);
}
