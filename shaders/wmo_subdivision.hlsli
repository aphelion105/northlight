// Shared by the D3D9 mesh allocator and the D3D11 and Vulkan patch stages.
// The input is squared distance in yards. Reduce the ceiling by one octave
// every three yards. The native mesh allocator rounds down to a power of two.
#ifdef __cplusplus
inline
#endif
float nlWallLimit(float distance2) {
    return distance2 <= 16.0 ? 64.0 : distance2 <= 49.0 ? 32.0 :
           distance2 <= 100.0 ? 16.0 : distance2 <= 169.0 ? 8.0 :
           distance2 <= 256.0 ? 4.0 : 2.0;
}

#ifndef __cplusplus
// Use only edge endpoints: the third corner can differ across a shared edge.
// Far or subpixel patches should not pay the near-wall tessellation cost.
float nlWallLevel(float pixels, float depth, float reach, float detail) {
    float limit = min(63.0, nlWallLimit(depth * depth));
    float density = max(12.0, 40.0 - 6.0 * detail);
    float requested = clamp(pixels / density, 1.0, min(limit, detail * detail * 4.0));
    return 1.0 + (requested - 1.0) * (1.0 - smoothstep(0.65 * reach, reach, depth));
}

float nlWallEdge(float bary, float segments) {
    return smoothstep(0.0, min(0.16, 1.5 / max(segments, 1.0)), bary);
}

float nlWallFade(float depth, float reach) {
    float q = depth / max(1.0, reach);
    return clamp((1.0 - q*q) * (16.0 / 7.0), 0.0, 1.0);
}
#endif
