// Keep the native cutout reference. A fading straight-alpha draw instead
// covers a stable fraction of the shadow samples in blade texture space.
float detailShadowCoverage(float2 uv, float alpha, float fade, bool cutout, float reference) {
    float2 cell = floor(uv * 64.0);
    float2 bit0 = frac(cell * .5) * 2.0;
    float2 bit1 = frac(floor(cell * .5) * .5) * 2.0;
    float rank = frac((bit0.x * 2.0 + bit0.y * 3.0) * .25) * 16.0
               + frac((bit1.x * 2.0 + bit1.y * 3.0) * .25) * 4.0;
    return alpha * fade - (cutout ? reference : (rank + .5) / 16.0);
}
