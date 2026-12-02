#include "hdr_effects.hlsl"
// Keep the game UI in its native encoding until the final swap-chain transfer.
// The FP16 target carries encoded values above one for the display-mapped world.
float4 HdrWorldForUI(float2 uv:TEXCOORD0):SV_Target {
    float4 value=HdrWorldLinear(uv).hdr;
    float3 x=max(value.rgb/max(nlRegisters[8].x,.001),0);
    return float4(lerp(x*12.92,1.055*pow(x,1/2.4)-.055,step(.0031308,x)),value.a);
}
float4 HdrDisplay(float2 uv:TEXCOORD0):SV_Target {
    float4 scene=tex2D(HdrScene,uv);
    return float4(hdrDecode(scene.rgb)*nlRegisters[8].x,scene.a);
}
