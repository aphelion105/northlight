#define main TideglassWaterPixel
#include "water_ps.hlsl"
#undef main
#include "tideglass_reflection_cell.hlsli"
#include "water_screen_reflection.hlsli"

static const float2 cRayGrid = nlRegisters[49].xy;   // the size of the scenery rays, which can be finer than this pass
static const float kCloudReach = 128.0;              // fog clouds end this far from the eye

// xyz: the reflected direction times the distance to what it meets. w: the distance from the eye to the water, 0 off it.
float4 main(float4 raster : SV_Position) : SV_Target0
{
    const float2 pixel = any(cResolvePixel.xy > 0) ? ReflectionSourcePixel(raster.xy - .5) : floor(raster.xy);
    const float2 water = tex2Dlod(sDepth, float4((pixel + .5) * cTexelGrid.xy, 0, 0)).rg;
    const float thickness = WaterThickness(pixel, water.x);
    if (thickness <= 0.0) return 0;
    const LiquidSurface surface = SurfaceAt(pixel, water.x, thickness);
    float3 origin, direction;
    reflectionRay(pixel, surface, origin, direction);
    const float2 texel = clamp(floor((pixel + .5) * cTexelGrid.xy * cRayGrid), 0, cRayGrid - 1);
    const float hit = tex2Dlod(sReflection, float4((texel + .5) * cTexelGrid.xy, 0, 0)).z;
    return float4(direction * (hit > 0 ? min(hit, kCloudReach) : kCloudReach), surface.distance);
}
