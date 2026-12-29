// The ribbon carries emitter intensity in its native RGB channels. Keep
// authored values above white and avoid charging its SDR baseline twice.
// The separate twilight contribution has its own day curve and GI scale.
#ifdef NORTHLIGHT_GLSL
#define float3 vec3
#endif
float3 hdrAuroraRadiance(float3 encoded,float3 decoded,float intensity,float gain){
    return max(max(encoded,0.0),decoded)*intensity*gain;
}
float3 hdrAuroraExcess(float3 radiance,float3 baseline){
    return max(radiance-min(baseline,1.0),0.0);
}
#ifdef NORTHLIGHT_GLSL
#undef float3
#endif
