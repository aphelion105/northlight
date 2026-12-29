// The mask contains the total surviving contribution in encoded RGB.
// Extend the sum linearly after white so two sparks do not become five units.
#ifdef NORTHLIGHT_GLSL
#define float3 vec3
#endif
float3 hdrAdditiveExcess(float3 emitter) {
    float3 source=hdrDecode(clamp(emitter,0.0,1.0))+clamp(emitter-1.0,0.0,15.0);
    return max(source-1.0,0.0)+hdrEmitterExcess(source);
}
#ifdef NORTHLIGHT_GLSL
#undef float3
#endif
