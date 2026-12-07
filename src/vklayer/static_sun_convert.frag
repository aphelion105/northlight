#version 450
// Rewrites a layer sun map (reversed depth, Vulkan row order, texel centres at +.5) into the form D3D9's
// compiled receiver reads: 1 - depth (nearest caster is the smallest stored value), rows flipped as
// shadowMapFiltered's `.5 - lp.y*.5` does, and with its +.5 texel sampling offset absorbed. A D3D9 read of
// texel (c, r) wants the layer texel (c-1 or c, N-1-r or N-r); the nearest caster of those four is kept.
// A cleared texel (no caster) becomes 1, the far plane.
layout(set = 0, binding = 0) uniform sampler2D map;
layout(location = 0) out float converted;

void main() {
    ivec2 size = textureSize(map, 0);
    ivec2 texel = ivec2(gl_FragCoord.xy);
    float nearest = 0.0;
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x) {
            ivec2 tap = clamp(ivec2(texel.x - 1 + x, size.y - 1 - texel.y + y), ivec2(0), size - 1);
            nearest = max(nearest, texelFetch(map, tap, 0).r);
        }
    converted = 1.0 - nearest;
}
