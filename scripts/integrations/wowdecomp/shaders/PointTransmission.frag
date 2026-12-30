#version 450
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 2) in vec3 fromEmitter;
#ifdef POINT_TRANSMISSION
layout(set = 0, binding = 14) uniform sampler2D coverage;
layout(location = 0) in vec2 maskUv;
layout(location = 1) flat in ivec3 maskLayout;
#endif
layout(location = 0) out float depth;

void main() {
    if (dot(fromEmitter, fromEmitter) < regs.c[1].z) discard;
#ifdef POINT_TRANSMISSION
    ivec2 size = maskLayout.yz;
    ivec2 at = min(ivec2(fract(maskUv) * vec2(size)), size - 1);
    int texel = maskLayout.x + at.y * size.x + at.x;
    int width = textureSize(coverage, 0).x;
    if (texelFetch(coverage, ivec2(texel % width, texel / width), 0).r < 0.5) discard;
#endif
    depth = gl_FragCoord.z;
}
