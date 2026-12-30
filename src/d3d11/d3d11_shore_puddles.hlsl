// The puddle grid follows terrain only. The liquid grid can be centred
// elsewhere, so the shore test needs its own seabed in the unused ripple slot.
#define main PuddleBase
#include "water/puddle_ps.hlsl"
#undef main
#define sSeabed sRipples
#include "../water/tideglass_shore_swash.hlsli"
#undef sSeabed

float4 TideglassShorePuddles(float4 position : SV_Position) : SV_Target
{
    float2 pixel = floor(position.xy);
    float raw = SampleRawDepth(sDepth, pixel);
    if (!IsTrueSky(raw) && !BeyondFarClip(raw))
    {
        float3 view = ViewPosition(pixel, ViewZ(raw));
        float3 world = WorldPosition(view);
        ShoreSwashState swash;
        [branch] if (length(view) < kShoreSwashFadeEnd && ReadShoreSwash(world.xy, world.z, swash))
        {
            float3 normal;
            float above = world.z - swash.waterHeight;
            float wet = max(swash.wetMemory, max(swash.coverage, swash.swashFoamLip));
            if (above >= -0.02 && above <= kShoreSwashMaxWetHeight &&
                wet * ShoreSurfaceWeight(world, swash.distanceFade, normal) > .0001)
                return float4(tex2Dlod(sSceneBefore, float4(position.xy * cTexelGrid.xy, 0, 0)).rgb, 1);
        }
    }
    return PuddleBase(pixel);
}
