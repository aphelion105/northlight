// The layer composites after liquids. Only the exact visible surface has
// usable world depth. The fallback binding repeats the binary mask (wet=1).
layout(set = 0, binding = 2) uniform sampler2D confirmedSurface;

bool visibleFogWater() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    if (any(greaterThan(texelFetch(effectMask, pixel, 0), vec4(0.0)))) discard;
    if (texelFetch(waterMask, pixel, 0).r == 0.0) return false;
    float surface = texelFetch(confirmedSurface, pixel, 0).r;
    if (surface >= 1.0 || surface != texelFetch(depth, pixel, 0).r) discard;
    return true;
}
