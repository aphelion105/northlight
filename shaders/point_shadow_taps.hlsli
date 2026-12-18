// Four point samples in raster order. Select the same corner for the
// sample centre and its bilinear weight. Column starts at zero and flips
// before the caller can skip an occluded tap. All coordinates stay FP32.
#ifdef NORTHLIGHT_POINT_ATLAS
#define float2 vec2
#endif
float2 pointShadowTap(float2 low,float2 high,float2 blend,int tap,inout float column,out float2 weight) {
    bool right=column>=0.5;
    bool bottom=tap>=2;
    column=1.0-column;
    weight=float2(right?blend.x:1.0-blend.x,bottom?blend.y:1.0-blend.y);
    return float2(right?high.x:low.x,bottom?high.y:low.y);
}
#ifdef NORTHLIGHT_POINT_ATLAS
#undef float2
#endif
