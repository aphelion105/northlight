// The layer composites after liquids. Only the exact visible surface has
// usable world depth. Without a Tideglass surface the fallback binding is the world depth itself, which a
// marked liquid wrote.
layout(set = 0, binding = 2) uniform sampler2D confirmedSurface;

// The share of the world fog an effect leaves on its pixel. The effect mask holds alpha coverage in a and
// additive light in rgb; the effect's own colour carries its fog (spell fog), so only the share it does not
// cover is fogged here. A discard at any coverage left the soft edge of a glow sprite unfogged.
float effectFogWeight = 1.0;

bool visibleFogWater() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec4 effect = texelFetch(effectMask, pixel, 0);
    effectFogWeight = 1.0 - clamp(effect.a + max(effect.r, max(effect.g, effect.b)), 0.0, 1.0);
    if (effectFogWeight <= 0.0) discard;
    if (texelFetch(waterMask, pixel, 0).r == 0.0) return false;
    float surface = texelFetch(confirmedSurface, pixel, 0).r;
    if (surface >= 1.0 || surface != texelFetch(depth, pixel, 0).r) discard;
    return true;
}
