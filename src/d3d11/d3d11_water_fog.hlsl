#include "d3d11_world.hlsl"

Texture2D<float4> ShadedLiquid : register(t36);
Texture2D<float> SolidDepth : register(t37);

float4 WaterFogSurface(float2 uv : TEXCOORD0, float4 position : SV_Position) : SV_Target {
    const int3 pixel=int3(position.xy,0);
    const float2 center=depthUV(uv);
    const float water=tex2Dlod(Depth,float4(center,0,0)).r;
    // At an MSAA edge a nearer pier sample can share the pixel with exposed
    // water. WaterSamples checks the corresponding opaque depth per sample.
    if (water>=1 || (nlRegisters[157].w<.5 && water>=SolidDepth.Load(pixel))) discard;
    const float distance=viewDistance(normalizedDepth(center));
    const float4 surface=ShadedLiquid.Load(pixel);
    const float3 lit=horizonHaze(worldHdrDecode(surface.rgb),center,distance,false,true,1);
    const float4 medium=fogAtReceiver(uv,distance,false);
    return float4(worldHdrEncode(lit*medium.a+medium.rgb),surface.a);
}
