#include "water_common.hlsli"
#include "tideglass_static_mirror.hlsli"

struct Mirrored
{
    float4 colour : SV_Target0;
    float depth : SV_Target1;
};

// The scenery below a level surface, seen where its mirror image stands above that surface.
Mirrored main(float4 raster : SV_Position)
{
    const float4 plane = nlRegisters[65];      // valid, height, size of this image
    const float2 projection = nlRegisters[66].xy;
    Mirrored result = {float4(0, 0, 0, 0), 1.0};

    const float2 pixel = raster.xy / plane.zw * cViewportPx.zw + cViewportPx.xy - .5;
    const float3 view = ViewPosition(pixel, 1.0);
    const float3 ray = view.x * cViewToWorld0.xyz + view.y * cViewToWorld1.xyz + view.z * cViewToWorld2.xyz;
    if (ray.z <= 1.0e-4) return result;
    // The ray advances one yard of view depth per unit, so distances along it are view depths.
    const float crossing = (plane.y - cViewToWorld3.z) / ray.z;
    float nearest = nlRegisters[56].w / length(ray) - crossing;
    if (crossing <= 0.0 || nearest <= 0.0) return result;

    const float3 origin = cViewToWorld3.xyz + ray * crossing;
    const float3 down = float3(ray.xy, -ray.z);
    float3 colour, ship;
    bool complete, shipsComplete;
    bool hit = traceAuthoredMirror(origin, down, nearest, colour, complete);
    if (complete && traceShips(origin, down, nearest, ship, shipsComplete))
    {
        colour = ship;
        hit = true;
    }
    if (!hit) return result;
    result.colour = float4(colour, 1);
    result.depth = projection.x + projection.y / (crossing + nearest);
    return result;
}
