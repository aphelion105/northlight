// Ground-field hosts keep the nearest liquid level in B and its validity in A.
// Caster rows transform camera-relative positions to clip coordinates.
#include "water_common.hlsli"

float4 cCausticField : register(c57);  // origin, reciprocal width, cell size
float4 cNearX : register(c58);
float4 cNearY : register(c59);
float4 cNearZ : register(c60);
float4 cFarX : register(c61);
float4 cFarY : register(c62);
float4 cFarZ : register(c63);
float4 cCausticMaps : register(c64);   // depth sign, far available, light fade, overcast
float4 cCausticMasks : register(c65);  // liquid, foreground (1 red, 2 emission), rain, shore field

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
    // An extrapolated level on land must never become a light source.
    bool known = bed.a > 0.0 && all(uv >= 0.0) && all(uv < 1.0);
    if (cCausticMasks.w > 0 && tex2Dlod(sShore, sampleAt).g > 0.5 * cCausticField.w)
        known = false;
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

float SourceVisibility(float3 here)
{
    float4 v = float4(here, 1.0);
    float3 q = float3(dot(v, cNearX), dot(v, cNearY), dot(v, cNearZ));
    bool outer = any(abs(q.xy) > 0.99) || q.z <= 0.0 || q.z >= 1.0;
    if (outer)
        q = float3(dot(v, cFarX), dot(v, cFarY), dot(v, cFarZ));
    if ((outer && cCausticMaps.y == 0.0) || any(abs(q.xy) > 0.99) || q.z <= 0.0 || q.z >= 1.0)
        return 0.0;
    float4 uv = float4(q.xy * 0.5 + 0.5, 0, 0);
    float depth = outer ? tex2Dlod(sBounceFar, uv).r : tex2Dlod(sBounceNear, uv).r;
    float bias = (0.15 + 3.0 / (1024.0 * length(outer ? cFarX.xyz : cNearX.xyz))) *
                 length(outer ? cFarZ.xyz : cNearZ.xyz);
    return (depth - q.z) * cCausticMaps.x > bias ? 0.0 : 1.0;
}

#include "caustic_bounce.hlsli"

float4 main(float2 pixel : VPOS) : COLOR0
{
    return CausticBounce(pixel, float2(60, 110), cCausticMaps.w, cCausticMaps.z);
}
