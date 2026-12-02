#include "common.hlsli"

float4 main(float4 raster : SV_Position) : SV_Target0
{
    // Archive height, exact archive sample location and local receiver reach.
    float4 plane = nlRegisters[49];
    float2 local = raster.xy - cViewportPx.xy;
    if (any(local < 0.0) || any(local >= cViewportPx.zw)) return 0;
    float2 pixel = raster.xy - 0.5;
    float2 captured = tex2Dlod(sDepth, float4(raster.xy * cTexelGrid.xy, 0, 0)).rg;
    if (captured.y > .5 || !(captured.x >= 0.0 && captured.x < cDepthMapping.z)) return 0;
    if (!(WaterThickness(pixel, captured.x) > 0.0)) return 0;

    float3 world = WorldPosition(ViewPosition(pixel, ViewZ(captured.x)));
    float2 offset = world.xy - plane.yz;
    bool match = abs(world.z - plane.x) <= .05 && dot(offset, offset) <= plane.w * plane.w;
    return match ? 1 : 0;
}
