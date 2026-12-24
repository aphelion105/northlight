#define main TideglassWaterPixel
#include "water_ps.hlsl"
#undef main
#include "tideglass_reflection_cell.hlsli"
#include "reflection_visibility.hlsli"
#include "water_screen_reflection.hlsli"
#ifdef NORTHLIGHT_STATIC_MIRROR
#include "tideglass_static_mirror.hlsli"
#endif

#ifdef NORTHLIGHT_ACTOR_MIRROR
[[vk::binding(12, 0)]] sampler2D sMirrorActorColour;
[[vk::binding(13, 0)]] sampler2D sMirrorActorDepth;
[[vk::binding(15, 0)]] sampler2D sMirrorReceiver;

bool actorMirrorHit(float2 pixel, LiquidSurface surface, float3 origin, float3 direction, out float travel)
{
    travel = 0;
    float4 plane = nlRegisters[49]; // height, mirrored D32 coefficients, trusted cache reach around the current eye
    if (!FlatReflectionSurface() || surface.baseNormal.z < .9999 || abs(surface.world.z - plane.x) > .05) return false;
    float4 texel = float4((pixel + .5) * cTexelGrid.xy, 0, 0);
    if (tex2Dlod(sMirrorReceiver, texel).r < .5) return false;
    float raw = tex2Dlod(sMirrorActorDepth, texel).r;
    if (!(raw >= 0.0 && raw < 1.0)) return false;
    float3 virtualView = ViewPosition(pixel, plane.z / (raw - plane.y));
    if (!(dot(virtualView, virtualView) < plane.w * plane.w)) return false;
    float3 actor = WorldPosition(virtualView);
    if (!(actor.z < plane.x - .02)) return false;
    actor.z = 2.0 * plane.x - actor.z;
    float3 offset = actor - origin;
    travel = dot(offset, direction);
    float3 error = offset - direction * travel;
    return travel > .05 && dot(error, error) < .01;
}
#endif

float4 packedReflection(float3 color, float producer, float distance, float visibility)
{
    const uint3 rgb = uint3(saturate(color) * 255.0 + .5);
    // A numeric R32 float exactly holds every 24-bit native SDR color.
    return float4(float(rgb.r | (rgb.g << 8) | (rgb.b << 16)), producer, distance, visibility);
}

float4 main(float4 raster : SV_Position) : SV_Target0
{
    const bool reduced = any(cResolvePixel.xy > 0);
    float2 pixel = reduced ? ReflectionSourcePixel(raster.xy - .5) : floor(raster.xy);
    float2 water = tex2Dlod(sDepth, float4((pixel + .5) * cTexelGrid.xy, 0, 0)).rg;
    // Covered water is not drawn, but a reduced ray may serve the open water beside it.
    if (!reduced && water.y > .5) return 0;
    float thickness = WaterThickness(pixel, water.x);
    if (thickness <= 0.0) return 0;

    LiquidSurface surface = SurfaceAt(pixel, water.x, thickness);
    float3 origin, direction;
    reflectionRay(pixel, surface, origin, direction);
    float2 hit;
    float distance;
    const bool screenHit = visibleReflection(origin, direction, surface.baseNormal, cReflectionTuning.w, hit, distance, true);
#ifdef NORTHLIGHT_ACTOR_MIRROR
    float actorDistance;
    const bool actorHit = actorMirrorHit(pixel, surface, origin, direction, actorDistance) &&
                          (!screenHit || actorDistance + .12 < distance);
    if (screenHit && !actorHit)
#else
    if (screenHit)
#endif
        return float4((hit + .5) * cTexelGrid.xy, distance, ReflectionVisibility(surface, distance));
#ifdef NORTHLIGHT_STATIC_MIRROR
    float3 cached;
    const float sceneReach = min(cReflectionTuning.w, 160.0);
    float cachedDistance = sceneReach;
    bool complete;
    const bool staticHit = traceAuthoredMirror(origin, direction, cachedDistance, cached, complete);
#ifdef NORTHLIGHT_ACTOR_MIRROR
    if (actorHit && complete && actorDistance + .12 < (staticHit ? cachedDistance : sceneReach))
    {
        float3 actor = tex2Dlod(sMirrorActorColour, float4((pixel + .5) * cTexelGrid.xy, 0, 0)).rgb;
        return packedReflection(actor, -3.0, actorDistance, ReflectionVisibility(surface, actorDistance));
    }
    if (screenHit) return float4((hit + .5) * cTexelGrid.xy, distance, ReflectionVisibility(surface, distance));
#endif
    if (staticHit)
    {
        float2 pixelHit;
        bool onScreen;
        if (reflectionScenePixel(origin + cachedDistance * direction, pixelHit, onScreen))
            return float4((pixelHit + .5) * cTexelGrid.xy, cachedDistance, ReflectionVisibility(surface, cachedDistance));
        float producer = onScreen ? -1.0 : -2.0;
        cached = foggedReflection(cached, surface, cachedDistance);
        return packedReflection(cached, producer, cachedDistance, ReflectionVisibility(surface, cachedDistance));
    }
#endif
    return 0;
}
