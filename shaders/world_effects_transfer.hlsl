// Linear/sRGB transfer for world grading, haze and UI. Inputs above one
// retain their headroom. The legacy 8-bit copy clamps at its call site.
#ifdef NORTHLIGHT_GLSL
#define float3 vec3
#define lerp mix
#define HDR_POWER(x,p) pow(x,vec3(p))
#else
#define HDR_POWER(x,p) pow(x,p)
#endif
// Fuse the affine operations to keep the SM3 world pass within 512 slots.
// Preserve the original arithmetic order in the standalone HDR passes.
#ifdef NORTHLIGHT_FUSED_WORLD
#define HDR_LINEAR_BASE(x) mad(x,1.0/1.055,.055/1.055)
#define HDR_SRGB_CURVE(x) mad(x,1.055,-.055)
#else
#define HDR_LINEAR_BASE(x) ((x+.055)/1.055)
#define HDR_SRGB_CURVE(x) (1.055*x-.055)
#endif
float3 hdrDecode(float3 x) {
    x=max(x,0.0);
    return lerp(x/12.92,HDR_POWER(HDR_LINEAR_BASE(x),2.4),step(.04045,x));
}
float3 hdrEncode(float3 x) {
    x=max(x,0.0);
    return lerp(x*12.92,HDR_SRGB_CURVE(HDR_POWER(x,1.0/2.4)),step(.0031308,x));
}
#undef HDR_LINEAR_BASE
#undef HDR_SRGB_CURVE
#undef HDR_POWER
#ifdef NORTHLIGHT_GLSL
#undef lerp
#undef float3
#endif
