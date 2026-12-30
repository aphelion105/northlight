#define main tideglassFxaa
#define sScene sSceneBefore
#include "water/fxaa_ps.hlsl"
#undef sScene
#undef main

float4 WaterSmooth(float4 raster:SV_Position):SV_Target {
    const float2 pixel=raster.xy-.5;
    const float water=SampleRawDepth(sDepth,pixel);
    if (water>=1) discard;
    if (water>=SampleRawDepth(sOpaqueDepth,pixel)) {
        // A foreground MSAA sample may share its pixel with visible water.
        // Leave that pixel unchanged for the per-sample coverage pass.
        if (nlRegisters[101].z<.5) discard;
        return float4(SceneAt(raster.xy*cTexelGrid.xy),1);
    }
    return tideglassFxaa(pixel);
}
