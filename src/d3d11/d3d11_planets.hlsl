#include "../../shaders/world_effects_transfer.hlsl"
#include "../../shaders/celestial_glare_profile.hlsli"
Texture2D art : register(t0);
SamplerState filtered : register(s0);
cbuffer Disc : register(b0) { float4 surface; float4 policy; };
float4 PlanetSurface(float4 pixel:SV_Position,float4 native:COLOR0,float4 secondary:COLOR1,float4 texcoord:TEXCOORD0):SV_Target {
    float2 uv=texcoord.xy;
    float4 t=art.Sample(filtered,uv);
    if (policy.x<.5) t.a=smoothstep(0,1,saturate((1-length(uv*2-1))/.56));
    float alpha=saturate(t.a*native.a*policy.z);
    clip(alpha-.001);
    float3 tint=native.rgb*surface.rgb;
    float3 rgb=saturate(t.rgb*surface.w)*tint;
    if (policy.y>.5) {
        float3 radiance=celestialSurfaceRadiance(hdrDecode(t.rgb),surface.w,hdrDecode(tint),policy.x>=.5);
        rgb=hdrEncode(radiance);
    }
    return float4(rgb,alpha);
}
