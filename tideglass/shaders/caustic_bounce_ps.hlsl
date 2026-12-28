// Ground-field hosts keep the nearest liquid level in B and its validity in A.
// Caster rows transform camera-relative positions to clip coordinates.
#define CAUSTIC_ACTOR_MAP
#include "water_common.hlsli"

float4 cCausticField : register(c57);  // origin, reciprocal width, unused
float4 cCausticMasks : register(c65);  // liquid, foreground (1 red, 2 emission), rain, unused

sampler2D sBounceNear : register(s3);
sampler2D sBounceFar : register(s4);
sampler2D sBounceLiquid : register(s12);
sampler2D sBounceEffect : register(s13);
sampler2D sBounceRain : register(s15);

float3 FromCamera(float3 view)
{
    return view.x * cViewToWorld0.xyz + view.y * cViewToWorld1.xyz + view.z * cViewToWorld2.xyz;
}

float2 WaterRange(float2 world)
{
    float2 uv = (world - cCausticField.xy) * cCausticField.z;
    float4 sampleAt = float4(uv, 0, 0);
    float4 bed = tex2Dlod(sSeabed, sampleAt);
    // Only measured cells have positive trust. Shore.g measures distance to hot liquid.
    bool known = bed.a > 0.0 && (bed.g < 0.5 || bed.r < bed.b) && all(uv >= 0.0) && all(uv < 1.0);
    return known ? bed.zz : float2(1.0e9, -1.0e9);
}

float WaterCover(float2 world, float height)
{
    return saturate(1.0 - abs(WaterRange(world).y - height));
}

float CausticCoverage(float2 pixel)
{
    float4 at = float4((pixel + 0.5) * cTexelGrid.xy, 0, 0);
    float4 effect = tex2Dlod(sBounceEffect, at);
    float coverage = cCausticMasks.y > 1.5 ? max(max(effect.r, effect.g), max(effect.b, effect.a)) : effect.r;
    if ((cCausticMasks.x && tex2Dlod(sBounceLiquid, at).r > 0) ||
        (cCausticMasks.z && tex2Dlod(sBounceRain, at).r > 0))
        return 0.0;
    return cCausticMasks.y ? 1.0 - saturate(coverage) : 1.0;
}

#include "caustic_shadow_maps.hlsli"

float SourceVisibility(float3 here)
{
    return min(CausticVisibility(here, 0.0), ActorCausticVisibility(here));
}

#include "caustic_bounce.hlsli"

float4 main(float2 pixel : VPOS) : COLOR0
{
    return CausticBounce(pixel, float2(60, 110), cCausticMaps.w, cCausticMaps.z);
}
