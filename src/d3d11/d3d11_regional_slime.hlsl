#define DEFERRED_SLIME
#define main UnusedTideglassSlime
#include "water/water_ps.hlsl"
#undef main

#include "d3d11_regional_share.hlsli"

float4 RegionalSlime(float4 raster:SV_Position):SV_Target {
    float2 pixel=raster.xy-.5;
    float depth=SampleRawDepth(sDepth,pixel);
    float thickness=WaterThickness(pixel,depth);
    if (thickness<=0) discard;
    float viewZ=ViewZ(depth);
    float3 world=WorldPosition(ViewPosition(pixel,viewZ));
    float share=RegionalSlimeShare(world,viewZ,0);
    if (nlRegisters[147].x>0) {
        if (share<=.02 || share>=.98) discard;
        return 0;
    }
    if (share<=0) discard;
    return float4(ShadeLiquid(pixel,depth,thickness).rgb,share);
}
