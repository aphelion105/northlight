#define CAUSTIC_BOUNCE 1
#include "tideglass_caustics.hlsl"

[[vk::binding(2, 0)]] sampler2D sLiquidRanges;   // rg: the lowest and highest water in each cell around the camera
[[vk::binding(8, 0)]] sampler2D sEffectCoverage;
[[vk::binding(9, 0)]] sampler2D sLiquidCoverage;

static const float4 cCells = nlRegisters[71];        // first cell x and y, cells per side, world edge
static const float4 cBounce = nlRegisters[72];       // x: cells per yard, y: the source's own fade

float2 CellOf(float2 world)
{
    return (cCells.w - world.yx) * cBounce.x - cCells.xy;
}

float2 CellRange(float2 cell)
{
    cell = floor(cell);
    if (any(cell < 0.0) || any(cell >= cCells.z))
        return float2(1.0e9, -1.0e9);
    return tex2Dlod(sLiquidRanges, float4((cell + 0.5) / float2(cCells.z * 2.0, cCells.z), 0, 0)).rg;
}

// 1 over this water, falling to 0 across the last cell.
float WaterCover(float2 world, float height)
{
    float2 cell = CellOf(world) - 0.5;
    float2 first = floor(cell);
    float2 f = cell - first;
    float cover = 0.0;
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x)
        {
            float2 range = CellRange(first + float2(x, y));
            float2 weight = 1.0 - abs(float2(x, y) - f);
            cover += range.x - 1.0 <= height && height <= range.y + 1.0 ? weight.x * weight.y : 0.0;
        }
    return cover;
}

float2 WaterRange(float2 world) { return CellRange(CellOf(world)); }

float CausticCoverage(float2 pixel)
{
    float4 at = float4((pixel + 0.5) * cTexelGrid.xy, 0, 0);
    float4 effect = tex2Dlod(sEffectCoverage, at);
    return tex2Dlod(sLiquidCoverage, at).r > 0.0 ? 0.0 :
        1.0 - saturate(max(max(effect.r, effect.g), max(effect.b, effect.a)));
}

#include "caustic_bounce.hlsli"

float4 main(float4 raster : SV_Position) : SV_Target0
{
    float4 fade = nlRegisters[66];
    return CausticBounce(raster.xy - 0.5, fade.w > 0.0 ? fade.zw : fade.xy, nlRegisters[31].w, cBounce.y * CloudLight());
}
