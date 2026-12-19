// Shared by the HLSL and GLSL directional filters. Each axis is independent,
// so the row's texel center and tent weight can be reused for every column.
#ifdef NORTHLIGHT_DIRECTIONAL_GLSL
#define float2 vec2
#endif
float2 shadowTentAxis(float tap, float pixel, float radius, float texel) {
    return float2((tap + .5) * texel, max(radius - abs(tap - pixel), 0.0));
}

// Search the same four positions per axis across the widest penumbra.
float shadowBlockerOffset(float index) {
    return (index - 1.5) * (4.25 / 1.5);
}
#ifdef NORTHLIGHT_DIRECTIONAL_GLSL
#undef float2
#endif
