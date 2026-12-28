#define main TideglassNativeLava
#include "water/lava_ps.hlsl"
#undef main
LavaOutput TideglassLava(float4 position:SV_Position,out float visibleMagma:SV_Target1) {
    float2 pixel=position.xy-.5;
    float depth=SampleRawDepth(sDepth,pixel);
    float opaque=SampleRawDepth(sOpaqueDepth,pixel);
    // Early opaque magma also wrote native scene depth. A strictly nearer
    // model wins. Read-only and late batches still require clear separation.
    if (depth>=kNoLava || (nlRegisters[101].y>0 ? depth>opaque : depth>=opaque)) discard;
    visibleMagma=depth;
    return Shade(pixel,depth,nlRegisters[101].x);
}
