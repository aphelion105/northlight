#include "hdr_effects.hlsl"
// Keep the game UI in its native encoding until the final swap-chain transfer.
// The FP16 target carries encoded values above one for the display-mapped world.
float4 HdrWorldForUI(float2 uv:TEXCOORD0):SV_Target {
    return HdrWorldForNativeUiOnly(uv);
}
float4 HdrDisplay(float2 uv:TEXCOORD0):SV_Target {
    return HdrNativeUiOutput(uv);
}
