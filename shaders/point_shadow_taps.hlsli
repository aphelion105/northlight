// Bilinear point comparisons in raster order. Prepare all four weights
// before fetching depth. Advance even on rejected atlas taps.
#ifdef NORTHLIGHT_POINT_ATLAS
#define float2 vec2
#define float4 vec4
#endif
// Clamp integer texel indices before converting to cube directions or
// adding an atlas origin. Both endpoints may land on the same border texel.
float4 pointShadowClamp(float4 pixel,float last) {
    return clamp(pixel,0.0,last);
}
float4 pointShadowWeights(float2 blend,float cornerShare) {
    float4 w=float4(1.0-blend,blend);
    return w.xzxz*w.yyww+cornerShare;
}
// Endpoints start as (low.x, low.y, high.x, high.y). Swap only x
// after each tap so the row change never depends on a previous fetch.
float2 pointShadowTap(inout float4 endpoints,int tap,inout float4 weights,out float weight) {
    float2 center=float2(endpoints.x,tap>=2?endpoints.w:endpoints.y);
    endpoints=endpoints.zyxw;
    weight=weights.x;
    weights=weights.yzwx;
    return center;
}
#ifdef NORTHLIGHT_POINT_ATLAS
#undef float2
#undef float4
#endif
