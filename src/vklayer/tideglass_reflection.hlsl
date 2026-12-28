#define main TideglassWaterPixel
#include "water_ps.hlsl"
#undef main
#include "tideglass_reflection_cell.hlsli"
#include "reflection_visibility.hlsli"
#include "water_screen_reflection.hlsli"
#include "tideglass_cloud_reach.hlsli"
#ifdef NORTHLIGHT_STATIC_MIRROR
#include "tideglass_static_mirror.hlsli"
#endif

#ifdef NORTHLIGHT_ACTOR_MIRROR
[[vk::binding(12, 0)]] sampler2D sMirrorActorColour;
[[vk::binding(13, 0)]] sampler2D sMirrorActorDepth;
[[vk::binding(15, 0)]] sampler2D sMirrorReceiver;

// The mirrored view shows each actor below the water plane, where the eye sees it in still water. Waves bend the ray
// away from that line of sight, so follow the mirrored ray across the view to the first actor it meets.
bool actorMirrorHit(float2 pixel, LiquidSurface surface, float3 origin, float3 direction, out float2 hitUv, out float travel)
{
    hitUv = 0;
    travel = 0;
    const float4 plane = nlRegisters[49]; // height, mirrored D32 coefficients, trusted cache reach around the current eye
    if (surface.baseNormal.z < .9999 || abs(surface.world.z - plane.x) > .05) return false;
    if (tex2Dlod(sMirrorReceiver, float4((pixel + .5) * cTexelGrid.xy, 0, 0)).r < .5) return false;

    const float3 from = float3(origin.xy, 2.0 * plane.x - origin.z);
    const float3 way = float3(direction.xy, -direction.z);
    const float3 a = WorldToView(from);
    const float3 d = way.x * cWorldToView0.xyz + way.y * cWorldToView1.xyz + way.z * cWorldToView2.xyz;
    if (a.z <= .01) return false;
    float reach = plane.w;
    if (d.z < 0) reach = min(reach, (.01 - a.z) / d.z);
    if (reach <= .05) return false;
    const float2 start = ViewToPixel(a);
    float2 delta = ViewToPixel(a + d * reach) - start;
    const float2 border = cViewportPx.xy + float2(delta.x >= 0 ? cViewportPx.z - 1 : 0, delta.y >= 0 ? cViewportPx.w - 1 : 0);
    const float2 limit = float2(abs(delta.x) > .001 ? (border.x - start.x) / delta.x : 1,
                                abs(delta.y) > .001 ? (border.y - start.y) / delta.y : 1);
    delta *= saturate(min(limit.x, limit.y));

    const float2 texels = delta * cTexelGrid.xy * cReflectionGrid.xy;
    const float span = max(abs(texels.x), abs(texels.y));
    const int steps = clamp(int(ceil(span)), 1, 64);
    const float2 texelSize = max(1.0, span / steps) / (cReflectionGrid.xy * abs(cViewToNdc.xy));
    [loop] for (int i = 0; i <= steps; ++i)
    {
        const float2 at = (start + delta * (float(i) / steps) + .5) * cTexelGrid.xy;
        const float2 uv = (floor(at * cReflectionGrid.xy) + .5) / cReflectionGrid.xy;
        const float raw = tex2Dlod(sMirrorActorDepth, float4(uv, 0, 0)).r;
        if (!(raw >= 0.0 && raw < 1.0)) continue;
        const float3 view = ViewPosition(uv / cTexelGrid.xy - .5, plane.z / (raw - plane.y));
        if (!(dot(view, view) < plane.w * plane.w)) continue;
        const float3 actor = WorldPosition(view);
        if (!(actor.z < plane.x - .02)) continue;
        const float3 offset = actor - from;
        const float along = dot(offset, way);
        const float3 apart = offset - way * along;
        // The step nearest the crossing and its texel centre can each be half a texel off on both axes.
        const float footprint = max(.025, 3.0 * view.z * max(texelSize.x, texelSize.y));
        if (along > .05 && along < reach && dot(apart, apart) <= footprint * footprint)
        {
            hitUv = uv;
            travel = along;
            return true;
        }
    }
    return false;
}

// The screen trace can step over a surface between two of its samples. Here a surface counts when the ray goes from in
// front of it to just behind it. A ray far behind a foreground object stays visible.
bool actorCovered(float3 origin, float3 direction, float reach)
{
    const float3 a = WorldToView(origin);
    const float3 d = direction.x * cWorldToView0.xyz + direction.y * cWorldToView1.xyz + direction.z * cWorldToView2.xyz;
    if (a.z <= .01) return false;
    if (d.z < 0) reach = min(reach, (.01 - a.z) / d.z);
    if (reach <= .05) return false;
    const float3 b = a + d * reach;
    const float2 start = ViewToPixel(a), delta = ViewToPixel(b) - start;
    const int steps = clamp(int(ceil(max(abs(delta.x), abs(delta.y)))), 1, 64);
    bool ahead = true;
    float last = a.z;
    [loop] for (int i = 1; i <= steps; ++i)
    {
        const float part = float(i) / steps;
        const float2 pixel = floor(start + delta * part + .5);
        if (!InsideViewport(pixel)) return false;
        const float z = 1.0 / lerp(1.0 / a.z, 1.0 / b.z, part);
        const float raw = SampleRawDepth(sOpaqueDepth, pixel);
        const float behind = IsTrueSky(raw) || BeyondFarClip(raw) || SampleRawDepth(sDepth, pixel) < raw ? -1.0 : z - ViewZ(raw);
        if (ahead && behind > 0 && behind <= 2.0 * abs(z - last) + .05) return true;
        ahead = behind <= 0;
        last = z;
    }
    return false;
}
#endif

#ifdef NORTHLIGHT_STATIC_MIRROR
// Where ReflectionVisibility reaches zero, with a yard to spare. Fog clouds still need every hit within their own reach.
float visibleReach(LiquidSurface surface)
{
    if (!(cFogRange.y > cFogRange.x && cFogRange.y > 0.0)) return cReflectionTuning.w;
    const float along = abs(dot(surface.toCamera, cViewToWorld2.xyz));
    return max(kCloudReach, cFogRange.y / max(along, 1.0e-4) - surface.distance + 1.0);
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
    bool screenNearest = screenHit;
#ifdef NORTHLIGHT_STATIC_MIRROR
    const float sceneReach = cReflectionTuning.w;
    float3 cached;
    float cachedDistance = min(sceneReach, visibleReach(surface));
    if (screenHit) cachedDistance = min(cachedDistance, distance);
    bool shipsComplete;
    const bool shipHit = traceShips(origin, direction, cachedDistance, cached, shipsComplete);
    if (shipHit && cachedDistance + .12 < distance) screenNearest = false;
#endif
#ifdef NORTHLIGHT_ACTOR_MIRROR
    float2 actorUv;
    float actorDistance;
    const bool actorHit = actorMirrorHit(pixel, surface, origin, direction, actorUv, actorDistance) &&
                          (!screenNearest || actorDistance + .12 < distance) &&
                          !actorCovered(origin, direction, actorDistance - .12);
    if (screenNearest && !actorHit)
#else
    if (screenNearest)
#endif
        return float4((hit + .5) * cTexelGrid.xy, distance, ReflectionVisibility(surface, distance));
#ifdef NORTHLIGHT_STATIC_MIRROR
    bool complete;
    float3 scenery;
    const bool staticHit = traceAuthoredMirror(origin, direction, cachedDistance, scenery, complete);
    if (staticHit) cached = scenery;
    // A scenery search that gave up may have missed something in front of the ship.
    const bool worldHit = staticHit || (shipHit && complete);
#ifdef NORTHLIGHT_ACTOR_MIRROR
    if (actorHit && complete && shipsComplete && actorDistance + .12 < (worldHit ? cachedDistance : sceneReach))
    {
        float3 actor = tex2Dlod(sMirrorActorColour, float4(actorUv, 0, 0)).rgb;
        return packedReflection(actor, -3.0, actorDistance, ReflectionVisibility(surface, actorDistance));
    }
#endif
    if (screenNearest || (screenHit && !worldHit))
        return float4((hit + .5) * cTexelGrid.xy, distance, ReflectionVisibility(surface, distance));
    if (worldHit)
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
