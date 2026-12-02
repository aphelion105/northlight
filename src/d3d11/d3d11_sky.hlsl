#include "celestial_disc_effects.hlsl"

float4 SkyDome(float4 pixel:SV_Position,float4 tint:COLOR0):SV_Target {
    float2 uv=(pixel.xy+.5)*DiscImage.xy;
    return float4(skyGradient(normalize(discRay(uv)).z),tint.a);
}

float4 MenuSky(float4 pixel:SV_Position):SV_Target {
    float2 uv=(pixel.xy+.5)*DiscImage.xy;
    return float4(skyGradient(normalize(discRay(uv)).z),0);
}
