#ifdef CAUSTIC_BOUNCE
#include "water_common.hlsli"
#else
#include "common.hlsli"
#endif
#if !defined(CAUSTIC_VISIBILITY) && !defined(CAUSTIC_BOUNCE)
[[vk::binding(2, 0)]] sampler2D sCausticLight;   // rgb: the light the waves gather, a: how far from the camera it lands
[[vk::binding(8, 0)]] sampler2D sEffectCoverage;
#endif
[[vk::binding(3, 0)]] sampler2D sNearMap;
[[vk::binding(4, 0)]] sampler2D sFarMap;
[[vk::binding(5, 0)]] sampler2D sNearActors;
[[vk::binding(6, 0)]] sampler2D sFarActors;
[[vk::binding(7, 0)]] sampler2D sActorDetail;
[[vk::binding(10, 0)]] sampler2D sCloudLight;    // one texel: the share of sunlight that passes the clouds

// The caller's rows, see tideglassCausticShadowRows.
static const int kNearRows = 58;
static const int kFarRows = 62;
static const int kDetailRows = 68;
static const int kCloudRow = 73;   // x: the share that passes the flat clouds, y: 1 when sCloudLight holds it instead
static const float kUnderCloud = 0.15;   // what a thick cloud leaves
static const float kMapSize = 1024.0;
// Nothing in the map this close (yards) shades a point: the refracted bed is only roughly where the view meets it.
static const float kBias = 0.15;
// The shadow filter's reach in texels. The bounce takes several samples per pixel, which soften its edges already.
#ifdef CAUSTIC_BOUNCE
static const int kSpread = 1;
#else
static const int kSpread = 2;
#endif

float3 InMap(int row, float3 position)
{
    return float3(dot(nlRegisters[row], float4(position, 1.0)), dot(nlRegisters[row + 1], float4(position, 1.0)),
                  dot(nlRegisters[row + 2], float4(position, 1.0)));
}

float MapBias(int row)
{
    float texel = 2.0 / (kMapSize * length(nlRegisters[row].xyz));
    return (kBias + 1.5 * texel) * length(nlRegisters[row + 2].xyz);
}

// World maps keep the nearest caster as the largest depth, actor maps as the smallest.
float Lit(sampler2D map, float3 p, float bias, bool reversed)
{
    if (any(abs(p.xy) > 0.99) || p.z <= 0.0 || p.z >= 1.0)
        return 1.0;
    float2 texel = (p.xy * 0.5 + 0.5) * kMapSize - 0.5;
    float2 first = floor(texel);
    float2 f = texel - first;
    float lit = 0.0;
    for (int y = 1 - kSpread; y <= kSpread; ++y)
        for (int x = 1 - kSpread; x <= kSpread; ++x)
        {
            float2 weight = kSpread - abs(float2(x, y) - f);
            float caster = tex2Dlod(map, float4((first + float2(x, y) + 0.5) / kMapSize, 0, 0)).r;
            bool shaded = reversed ? caster > p.z + bias : caster < p.z - bias;
            lit += shaded ? 0.0 : weight.x * weight.y;
        }
    return lit / (kSpread * kSpread * kSpread * kSpread);
}

// How much of the sun or moon reaches a point, given from the camera.
float SourceVisibility(float3 fromCamera)
{
    float4 fade = nlRegisters[66];
    float4 drawn = nlRegisters[67];   // x: the shadows' strength, y, z, w: near, far and detailed actor maps
    if (drawn.x <= 0.0)
        return 1.0;
    float distance = length(fromCamera);
    float toFar = smoothstep(fade.x, fade.y, distance);
    float nearLit = 1.0, farLit = 1.0;
    [branch] if (toFar < 1.0)
    {
        float3 p = InMap(kNearRows, fromCamera + nlRegisters[kNearRows + 3].xyz);
        float bias = MapBias(kNearRows);
        nearLit = Lit(sNearMap, p, bias, true);
        [branch] if (drawn.y > 0.5)
            nearLit = min(nearLit, Lit(sNearActors, float3(p.xy, 1.0 - p.z), bias, false));
    }
    [branch] if (toFar > 0.0 && fade.w > 0.0)
    {
        float3 p = InMap(kFarRows, fromCamera + nlRegisters[kFarRows + 3].xyz);
        float bias = MapBias(kFarRows);
        farLit = Lit(sFarMap, p, bias, true);
        [branch] if (drawn.z > 0.5)
            farLit = min(farLit, Lit(sFarActors, float3(p.xy, 1.0 - p.z), bias, false));
        farLit = lerp(farLit, 1.0, smoothstep(fade.z, fade.w, distance));
    }
    float lit = lerp(nearLit, farLit, toFar);
    [branch] if (drawn.w > 0.5)
        lit = min(lit, Lit(sActorDetail, InMap(kDetailRows, fromCamera + cViewToWorld3.xyz), MapBias(kDetailRows), false));
    return lerp(1.0, lit, drawn.x);
}

float CloudLight()
{
    float4 clouds = nlRegisters[kCloudRow];
    return lerp(kUnderCloud, 1.0, clouds.y > 0.5 ? tex2Dlod(sCloudLight, float4(0.5, 0.5, 0, 0)).r : clouds.x);
}

float3 FromCamera(float3 view)
{
    return view.x * cViewToWorld0.xyz + view.y * cViewToWorld1.xyz + view.z * cViewToWorld2.xyz;
}

#ifndef CAUSTIC_BOUNCE
float4 main(float4 raster : SV_Position) : SV_Target0
{
    float2 pixel = raster.xy - 0.5;
#ifdef CAUSTIC_VISIBILITY
    float raw = SampleRawDepth(sOpaqueDepth, pixel);
    if (BeyondFarClip(raw))
        return 1.0;
    return CloudLight() * SourceVisibility(FromCamera(ViewPosition(pixel, ViewZ(raw))));
#else
    float4 at = float4(raster.xy * cTexelGrid.xy, 0, 0);
    float4 light = tex2Dlod(sCausticLight, at);
    float4 effect = tex2Dlod(sEffectCoverage, at);
    float uncovered = 1.0 - saturate(max(max(effect.r, effect.g), max(effect.b, effect.a)));
    if (max(light.r, max(light.g, light.b)) * uncovered < 0.0005)
        discard;
    float3 ray = normalize(ViewPosition(pixel, 1.0));
    return float4(light.rgb * (uncovered * CloudLight() * SourceVisibility(FromCamera(ray * light.a))), 0.0);
#endif
}
#endif
