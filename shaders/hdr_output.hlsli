// Final display transfer shared by the D3D9, D3D11 and Vulkan presenters.
#ifndef NORTHLIGHT_HDR_OUTPUT_INCLUDED
#define NORTHLIGHT_HDR_OUTPUT_INCLUDED
#ifdef NORTHLIGHT_GLSL
#define float3 vec3
#define float2 vec2
#define frac fract
#define saturate(x) clamp(x,0.0,1.0)
#define NL_HDR_POW(x,e) pow(x,vec3(e))
#else
#define NL_HDR_POW(x,e) pow(x,e)
#endif

// A stationary interleaved pattern avoids both a visible tap grid and temporal noise.
float hdrPixelNoise(float2 pixel){
    return frac(52.9829189*frac(dot(pixel,float2(.06711056,.00583715))));
}

float3 hdr10Transfer(float3 scRgb,float2 pixel){
    // Express the Rec.709 to Rec.2020 matrix around green. The chroma
    // deltas are exactly zero on a neutral ramp, including at a PQ step.
    float3 wide=scRgb.ggg+(scRgb.r-scRgb.g)*float3(.627404,.069097,.016391)
                          +(scRgb.b-scRgb.g)*float3(.043313,.011362,.895595);
    // scRGB uses 80 nits per unit. ST 2084 uses 10,000 nits per unit.
    float3 luminance=saturate(wide*0.008);
    float3 y=NL_HDR_POW(luminance,0.1593017578125);
    float3 pq=NL_HDR_POW((0.8359375+18.8515625*y)/(1.0+18.6875*y),78.84375);
    // Dither at the destination quantizer. One common sample keeps greys neutral.
    float noise=(hdrPixelNoise(floor(pixel))-.5)/1023.0;
    return saturate(pq+noise*step(.000001,luminance));
}

#undef NL_HDR_POW
#ifdef NORTHLIGHT_GLSL
#undef saturate
#undef frac
#undef float2
#undef float3
#endif
#endif
