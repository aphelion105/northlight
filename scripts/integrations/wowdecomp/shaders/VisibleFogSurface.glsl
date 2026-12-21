// The layer composites after liquids. Only the exact visible surface has
// usable world depth. Without a Tideglass surface the fallback binding is the world depth itself, which a
// marked liquid wrote.
layout(set = 0, binding = 2) uniform sampler2D confirmedSurface;

// The effect mask stores the coverage of alpha-blended surfaces in a and additive light in rgb.
// Reduce attenuation over effects that already carry spell fog. Only alpha coverage replaces
// the background, so added light still gets the background's full scattered light.
float effectFogWeight = 1.0;
float effectFogScatterWeight = 1.0;
vec3 stockAdditiveLight = vec3(0.0);
float stockAdditivePeak = 0.0;

bool visibleFogWater(bool resolveEffectScatter) {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec4 effect = texelFetch(effectMask, pixel, 0);
    stockAdditiveLight = effect.rgb;
    stockAdditivePeak = max(effect.r, max(effect.g, effect.b));
    effectFogWeight = 1.0 - clamp(effect.a + stockAdditivePeak, 0.0, 1.0);
    effectFogScatterWeight = 1.0 - clamp(effect.a, 0.0, 1.0);
    if (!resolveEffectScatter && effectFogWeight <= 0.0) discard;
    if (texelFetch(waterMask, pixel, 0).r == 0.0) return false;
    float surface = texelFetch(confirmedSurface, pixel, 0).r;
    if (surface >= 1.0 || surface != texelFetch(depth, pixel, 0).r) discard;
    return true;
}

vec4 visibleFogMedium(vec4 fog) {
    return fog * vec4(vec3(effectFogScatterWeight), effectFogWeight);
}

vec3 compositeVisibleFog(vec3 source, vec4 fog) {
    vec4 remaining = visibleFogMedium(fog);
    vec3 colour = source * (1.0 - clamp(remaining.a, 0.0, 1.0)) + remaining.rgb;
    // A dark translucent surface can carry too little scatter from the early spell-fog
    // curve. The receiver's scattered light gives it a floor without adding fog twice.
    vec3 floorColour = fog.rgb;
    // The mask replays the stock draw with its original fog and blend. Let bright
    // additive cores show against the fog when the extra per-draw fog has erased them.
    // Ramp in from a dim mask value so faint glow edges keep their normal falloff.
    if (stockAdditivePeak > 0.25) {
        float core = smoothstep(0.25, 0.6, stockAdditivePeak);
        floorColour += hdrDecode(stockAdditiveLight) * core;
    }
    return max(colour, floorColour);
}
