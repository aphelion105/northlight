// The linked renderer replays liquid depth and bank into a private mask.
// The terrain receiver and pre-liquid depth come from the scene attachment.
#define NOISE_TEXTURE 1
#define FOAM_POINT_TEXTURE 1
#define READS_SURFACE_DETAIL 1
#include "water_common.hlsli"
#define NORTHLIGHT_SHORE_OVERLAY 1
#include "tideglass_shore_swash.hlsli"

[[vk::binding(10, 0)]] Texture2D<uint> terrainReceiver;
[[vk::binding(11, 0)]] sampler2D receiverDepth;

bool ShoreTerrain(uint tag)
{
    // Native lighting may wrap a receiver. Its table stores the original in the low byte.
    if (tag >= 16u && (tag & 15u) <= 1u) {
        uint index = (tag >> 4u) * 2u + (tag & 1u);
        uint packed = uint(nlRegisters[80 + index / 4][index % 4]);
        if (packed != 0u) tag = packed & 255u;
    }
    return tag == 0x80u || tag == 0xa0u;
}

bool ShoreExcludesPuddles(float heightAbove, float band, float sheet, float lip, float weight)
{
    return heightAbove >= -0.02 && heightAbove <= kShoreSwashMaxWetHeight &&
           (band * weight > 1e-4 || sheet * weight > 1e-4 || lip * weight > 1e-4);
}

float4 main(float4 position : SV_Position) : SV_Target0
{
    int2 pixel = int2(position.xy);
    if (!ShoreTerrain(terrainReceiver.Load(int3(pixel, 0)))) return 0;
    float4 uv = float4(position.xy * cTexelGrid.xy, 0, 0);
    float raw = tex2Dlod(sOpaqueDepth, uv).r;
    // A later opaque draw or a depth-writing translucent model replaced the marked terrain.
    if (raw != tex2Dlod(receiverDepth, uv).r || IsTrueSky(raw) || BeyondFarClip(raw)) return 0;
    bool restore = nlRegisters[89].y > 0.5;
    float2 surface = restore ? float2(1.0, 0.0) : tex2Dlod(sDepth, uv).rg;
    // Fractional bank tags are indoor water. Only 1 and 2 are outdoor water or ocean.
    if (surface.y != 0.0 && surface.y != 1.0 && surface.y != 2.0) return 0;
    bool wet = surface.y != 0.0 && surface.x < raw;
    if (!wet && nlRegisters[89].x > 0.5) return 0;

    float3 view = ViewPosition(pixel, ViewZ(raw));
    if (length(view) >= kShoreSwashFadeEnd) return 0;
    float3 world = WorldPosition(view);
    float2 cell = RippleUv(world.xy);
    if (!InsideRippleArea(cell)) return 0;
    float2 bed = tex2Dlod(sSeabed, float4(cell, 0, 0)).rg;
    if (bed.y < 0.999 || abs(world.z - bed.x) > 0.10) return 0;
    float2 shore = tex2Dlod(sShore, float4(cell, 0, 0)).ba;
    if (shore.x < 0.0 || abs(world.z - shore.y) > 0.4 * max(1.0, WaveStrength())) return 0;

    ShoreSwashState swash;
    if (!ReadShoreSwash(world.xy, world.z, swash)) return 0;
    if (wet && abs(WorldPosition(ViewPosition(pixel, ViewZ(surface.x))).z - swash.waterHeight) > 0.4) return 0;
    float3 normal;
    float weight = ShoreSurfaceWeight(world, swash.distanceFade, normal);
    float3 scene = tex2Dlod(sSceneBefore, uv).rgb;
    if (restore) {
        return ShoreExcludesPuddles(world.z - swash.waterHeight, swash.wetMemory, swash.coverage,
                                    swash.swashFoamLip, weight) ? float4(scene, 1.0) : 0;
    }
    // A changed colour without a matching water receiver may belong to another
    // liquid or an unclassified draw. Do not treat it as uncovered terrain.
    if (!wet && any(abs(scene - tex2Dlod(sSceneWithWater, uv).rgb) > 0.004)) return 0;
    return ShoreSwashOverlay(scene, swash, world, normal, raw, wet, weight, nlRegisters[WATER_SLOT_cStyleExtras].w);
}
