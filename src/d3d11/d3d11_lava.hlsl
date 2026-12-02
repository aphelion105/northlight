#define main TideglassNativeLava
#include "water/lava_ps.hlsl"
#undef main
LavaOutput TideglassLava(float4 position:SV_Position) {
    float2 pixel=position.xy-.5;
    float depth=SampleRawDepth(sDepth,pixel);
    if (depth>=min(kNoLava,SampleRawDepth(sOpaqueDepth,pixel))) discard;
    return Shade(pixel,depth,nlRegisters[101].x);
}
