// Automatic world materials share one signed response across the CPU mesh,
// generated normal and height channels, and the Vulkan surface lookup.
// Ignore quantization noise and strong paint. Compress large deviations so
// mortar gains depth without turning bright blocks into clipped plateaus.
#ifdef __cplusplus
inline float nlWorldDetail(float delta,float chroma,float details) {
    using std::abs;
    using std::clamp;
#else
float nlWorldDetail(float delta,float chroma,float details) {
#endif
    float deviation=abs(delta);
    float weight=clamp(1.0f-4.0f*chroma,0.0f,1.0f)*clamp(40.0f*deviation-0.4f,0.0f,1.0f);
    return delta*(0.7f+2.0f*details*weight/(1.0f+6.0f*deviation));
}

#if !defined(__cplusplus) && !defined(NORTHLIGHT_GLSL)
float inferredHeight(float3 c,float4 profile) {
    float chroma=max(c.r,max(c.g,c.b))-min(c.r,min(c.g,c.b));
    float base=.5+nlWorldDetail(dot(c,float3(.299,.587,.114))-profile.x,chroma,profile.y)*profile.z;
    // The opposite red/green differences cannot both survive saturation.
    float colorEdge=saturate(abs(c.r-c.g)/max(max(c.r,c.g),.05)*4-.1);
    float accent=colorEdge*saturate((c.g-c.b)/max(c.g,.05)*4-.1)*profile.y;
    return clamp(max(base,lerp(base,.5+.35*accent,accent))+profile.w,.02,.98);
}
#endif
