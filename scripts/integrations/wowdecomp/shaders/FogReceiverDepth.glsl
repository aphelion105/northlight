// In the late water pass the receiver is the liquid-mask depth, not the scene behind it.
#ifndef NORTHLIGHT_VKLAYER_ATMOSPHERE
layout(set = 0, binding = 2) uniform sampler2D opaqueWaterOccluders;

float waterReceiverAt(ivec2 pixel) {
    vec2 surface = texelFetch(depth, pixel, 0).rg;
    float bank = floor(surface.y);
    if (bank != 1.0 && bank != 2.0) return -1.0;
    // The liquid mask has its own depth attachment. Opaque geometry can cover a marked surface.
    const float depthTolerance = 2.4e-7;
    float opaque = texelFetch(opaqueWaterOccluders, pixel, 0).r;
    return surface.x <= opaque + depthTolerance ? surface.x : -1.0;
}
#endif

float fogReceiverDepth(vec2 at, bool halfResolution) {
#ifdef NORTHLIGHT_VKLAYER_ATMOSPHERE
    return textureLod(depth, at, 0.0).r;
#else
    if (regs.c[111].y < 0.5) return textureLod(depth, at, 0.0).r;
    ivec2 extent = textureSize(depth, 0);
    ivec2 pixel = clamp(ivec2(at * vec2(extent)), ivec2(0), extent - 1);
    float value = waterReceiverAt(pixel);
    if (!halfResolution || value >= 0.0) return value;
    ivec2 corner = (pixel / 2) * 2;
    for (int i = 0; i < 4; ++i) {
        value = waterReceiverAt(min(corner + ivec2(i & 1, i >> 1), extent - 1));
        if (value >= 0.0) return value;
    }
    return -1.0;
#endif
}
