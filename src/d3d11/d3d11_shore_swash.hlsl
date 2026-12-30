// The depth-only terrain replay and the world use identical sample locations
// and depth formats. Even a shallow boot or a low dock must fail this test.
#include "water/water_common.hlsli"
#include "water/slime_fade.hlsli"
#include "d3d11_regional_share.hlsli"
#define NORTHLIGHT_SHORE_OVERLAY 1
#include "../water/tideglass_shore_swash.hlsli"

Texture2D<float> ShoreTerrain : register(t30);
Texture2D<float> ShoreLiquid : register(t31);
Texture2D<float> ShoreOpaque : register(t32);
Texture2DMS<float> ShoreTerrainMS : register(t33);
Texture2DMS<float> ShoreLiquidMS : register(t34);
Texture2DMS<float> ShoreOpaqueMS : register(t35);

float4 ShadeShore(float2 pixel, float terrain, float liquid, float raw)
{
    [branch] if (terrain != raw || IsTrueSky(raw) || BeyondFarClip(raw)) discard;
    bool wet = liquid < raw;
    // 1 is the coverage clear value. Never treat an occluded water draw as dry terrain.
    // The dry half is drawn once, even if a different liquid splits a water batch.
    [branch] if (!wet && (liquid < 1.0 || nlRegisters[255].w > 0.0)) discard;
    float3 view = ViewPosition(pixel, ViewZ(raw));
    [branch] if (length(view) >= kShoreSwashFadeEnd) discard;
    float3 world = WorldPosition(view);
    ShoreSwashState swash;
    [branch] if (!ReadShoreSwash(world.xy, world.z, swash)) discard;
    [branch] if (wet && abs(WorldPosition(ViewPosition(pixel, ViewZ(liquid))).z - swash.waterHeight) > 0.4) discard;
    float3 normal;
    float weight = ShoreSurfaceWeight(world, swash.distanceFade, normal);
    float2 center = floor(pixel + 0.5);
    // The regional pass shades once at the resolved pixel centre. Keep the
    // terrain/foreground tests above at sample frequency for MSAA edges.
    [branch] if (nlRegisters[146].y > 0.0 && weight > 0.0)
    {
        float viewZ = wet ? ViewZ(SampleRawDepth(sDepth, center)) : view.z;
        float3 water = wet ? WorldPosition(ViewPosition(center, viewZ)) : float3(world.xy, swash.waterHeight);
        float reach = wet ? 0.0 : swash.distance + GroundCellSize();
        weight *= 1.0 - RegionalSlimeShare(water, viewZ, reach);
    }
    float3 scene = tex2Dlod(sSceneBefore, float4((center + 0.5) * cTexelGrid.xy, 0, 0)).rgb;
    float4 color = ShoreSwashOverlay(scene, swash, world, normal, raw, wet, weight, nlRegisters[23].w);
    clip(color.a - .0001);
    return color;
}

float4 TideglassShore(float4 position : SV_Position) : SV_Target
{
    int3 p = int3(position.xy, 0);
    return ShadeShore(p.xy, ShoreTerrain.Load(p), ShoreLiquid.Load(p), ShoreOpaque.Load(p));
}

float4 TideglassShoreMS(float4 position : SV_Position, uint i : SV_SampleIndex) : SV_Target
{
    int2 p = int2(position.xy);
    return ShadeShore(p + ShoreOpaqueMS.GetSamplePosition(i), ShoreTerrainMS.Load(p, i),
                      ShoreLiquidMS.Load(p, i), ShoreOpaqueMS.Load(p, i));
}
