#version 450
layout(set = 0, binding = 0) uniform sampler2D environmentDepth;
layout(set = 0, binding = 1) uniform sampler2D casterDepth;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out float depth;

void main() {
    ivec2 texel = ivec2(gl_FragCoord.xy);
    depth = texelFetch(environmentDepth, texel, 0).r;
    if (textureSize(casterDepth, 0) != textureSize(environmentDepth, 0)) return;

    float caster = texelFetch(casterDepth, texel, 0).r;
    float reversed = regs.c[0].x + (0.5 - caster) * regs.c[0].y;
    depth = max(depth, clamp(reversed, 0.0, 1.0));
}
