// Bilinear point comparisons in raster order. Prepare all four weights
// before fetching depth. Advance even on rejected atlas taps.
#ifdef NORTHLIGHT_POINT_ATLAS
#define float2 vec2
#define float4 vec4
#endif
float4 pointShadowWeights(float2 blend,float cornerShare) {
    float4 w=float4(1.0-blend,blend);
    return w.xzxz*w.yyww+cornerShare;
}
float2 pointShadowTap(float2 low,float2 high,int tap,inout float column,inout float4 weights,out float weight) {
    bool right=column>=0.5;
    bool bottom=tap>=2;
    column=1.0-column;
    weight=weights.x;
    weights=weights.yzwx;
    return float2(right?high.x:low.x,bottom?high.y:low.y);
}
#ifdef NORTHLIGHT_POINT_ATLAS
#undef float2
#undef float4
#endif
