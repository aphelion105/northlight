#include "../../shaders/world_effects_transfer.hlsl"
Texture2D art : register(t0);
SamplerState filtered : register(s0);
cbuffer Disc : register(b0) { float4 surface; float4 policy; };
float4 PlanetSurface(float4 pixel:SV_Position,float4 native:COLOR0,float4 secondary:COLOR1,float4 texcoord:TEXCOORD0):SV_Target {
    float2 uv=texcoord.xy;
    float4 t=art.Sample(filtered,uv);
    if (policy.x<.5) t.a=smoothstep(0,1,saturate((1-length(uv*2-1))/.56));
    float alpha=t.a*native.a*policy.z;
    clip(alpha-.001);
    float3 tint=native.rgb*surface.rgb;
    float3 rgb=saturate(t.rgb*surface.w)*tint;
    if (policy.y>.5) {
        float3 v=t.rgb*tint;
        float3 radiance=hdrDecode(v);
        radiance*=surface.w*(policy.x<.5?32:8);
        rgb=hdrEncode(radiance);
    }
    return float4(rgb,alpha);
}
