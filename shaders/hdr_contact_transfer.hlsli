// Apply contact visibility to direct transport in linear light.
// Native airlight and coverage must not be multiplied by AO.
#define NORTHLIGHT_ENCODED_CONTACT 1
#ifdef NORTHLIGHT_GLSL
#define float3 vec3
#endif
float3 hdrContactEncoded(float3 encoded,float3 airlight,float visibility){
    if(visibility>=1.0)return encoded;
    float3 light=hdrDecode(encoded);
    float3 direct=light;
    if(max(airlight.r,max(airlight.g,airlight.b))>0.0)direct=hdrDecode(encoded-airlight);
    return hdrEncode(light+direct*(visibility-1.0));
}
#ifdef NORTHLIGHT_GLSL
#undef float3
#endif
