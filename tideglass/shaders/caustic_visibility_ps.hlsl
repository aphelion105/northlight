// Resolve the bed separately: water and swimming already use all 16 SM3 samplers.
#define CAUSTIC_ACTOR_MAP
#include "water_common.hlsli"
sampler2D sBounceNear : register(s3);
sampler2D sBounceFar : register(s4);
#include "caustic_shadow_maps.hlsli"

float4 main(float2 pixel : VPOS) : COLOR0
{
    float raw = SampleRawDepth(sOpaqueDepth, pixel);
    if (BeyondFarClip(raw))
        return 1.0;
    float3 view = ViewPosition(pixel, ViewZ(raw));
    float3 here = view.x * cViewToWorld0.xyz + view.y * cViewToWorld1.xyz + view.z * cViewToWorld2.xyz;
    float lit = min(CausticVisibility(here, 1.0), ActorCausticVisibility(here));
    return lerp(1.0, lit, cCausticMaps.z).xxxx;
}
