#version 450
layout(set = 0, binding = 14) uniform sampler2D coverage;
layout(location = 0) in vec2 maskUv;
layout(location = 1) flat in ivec3 maskLayout;
layout(location = 0) out float depth;

void main() {
    ivec2 size = maskLayout.yz;
    ivec2 at = min(ivec2(fract(maskUv) * vec2(size)), size - 1);
    int texel = maskLayout.x + at.y * size.x + at.x;
    int width = textureSize(coverage, 0).x;
    if (texelFetch(coverage, ivec2(texel % width, texel / width), 0).r < 0.5) discard;
    depth = gl_FragCoord.z;
}
