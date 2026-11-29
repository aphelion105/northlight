#version 450
layout(set = 0, binding = 0) uniform usampler2D stencil;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 colour;

void main() {
    uint tag = texelFetch(stencil, ivec2(gl_FragCoord.xy), 0).r;
    if (tag != uint(regs.c[0].x)) discard;
    colour = vec4(1.0, 0.0, 1.0, 0.5);
}
