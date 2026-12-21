// Shared by the HLSL and GLSL directional filters. Each axis is independent,
// so the row's texel center and tent weight can be reused for every column.
#ifdef NORTHLIGHT_DIRECTIONAL_GLSL
#define float2 vec2
#define lerp mix
#endif
float2 shadowTentAxis(float tap, float pixel, float radius, float texel) {
    return float2((tap + .5) * texel, max(radius - abs(tap - pixel), 0.0));
}

// Search the same four positions per axis across the widest penumbra.
float shadowBlockerOffset(float index) {
    return (index - 1.5) * (4.25 / 1.5);
}

// Character maps use a denser search than the world cascades. The central
// 5x5 covers every contact tap. The outer 4x4 reaches the widest penumbra.
float2 actorBlockerTap(float2 pixel, float2 cell, bool central, float stride) {
    return central ? floor(pixel + .5) + cell - 2.0 : floor(pixel + (cell - 1.5) * stride + .5);
}

// Distances and map footprint are in world units. The final reach is in
// texels. A hard shadow still reconstructs a smooth, narrow contact edge.
float actorShadowReach(float softness, float meanGap, float depthPerYard, float texelWorld,
                       float minWidth, float maxWidth, out float contact) {
    float penumbra = .04 * softness * meanGap / depthPerYard;
    contact = clamp((minWidth - penumbra) / texelWorld, 0.0, 1.0);
    return clamp(penumbra, minWidth, maxWidth) / texelWorld;
}

void actorShadowSample(float2 delta, float reach, float lit,
                       inout float visibility, inout float total, inout float2 moment, inout float core) {
    float2 weight = max(reach - abs(delta), 0.0);
    float2 inner = clamp(1.0 - abs(delta), 0.0, 1.0);
    float w = weight.x * weight.y;
    visibility += lit * w;
    total += w;
    moment += delta * (lit * w);
    core += lit * (inner.x * inner.y);
}

// At two texels the full tent has zero first moment. Lit and shadow
// moments therefore have equal length. The minority side's centroid
// stays within half a texel on thin tips and gaps. Keep their bilinear
// core. For a coherent boundary, contract the ramp symmetrically around
// the smoother half-coverage contour. Fade confidence for tiny coverage.
float actorShadowResult(float visibility, float total, float2 moment, float core, float contact) {
    float invTotal = 1.0 / max(total, .0001);
    moment *= invTotal;
    float broad = visibility * invTotal;
    float minority = min(broad, 1.0 - broad);
    float area2 = minority * minority;
    float edge = clamp((dot(moment, moment) - .25 * area2) / (.125 * area2 + .01), 0.0, 1.0);
    float detailed = lerp(core, clamp(1.875 * (broad - .5) + .5, 0.0, 1.0), edge);
    return lerp(broad, detailed, contact);
}
#ifdef NORTHLIGHT_DIRECTIONAL_GLSL
#undef lerp
#undef float2
#endif
