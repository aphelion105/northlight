cbuffer Heat : register(b0) {
    float4 heatScreen, heatMapping, heatControl, heatRanges;
    float4 heatFires[8], heatFraction[2];
};
Texture2D<float4> scene : register(t0);
Texture2D<float> depthMap : register(t1);
Texture2D<float> magma : register(t2);
Texture2D<float4> names : register(t3);
Texture2DMS<float4> namesMS : register(t4);
Texture2D<float> otherLiquid : register(t5);
SamplerState linearClamp : register(s0);

float heatDepth(float2 p) {return depthMap.Load(int3(p,0));}
float heatDistance(float z);
float heatMagma(float2 p) {
    float z=magma.Load(int3(p,0));
    return z<1 && z<=heatDepth(p) && (heatRanges.y==0 || z<otherLiquid.Load(int3(p,0))) ? heatDistance(z) : 0;
}
bool heatProtected(float2 p) {
    if(heatRanges.y>0 && otherLiquid.Load(int3(p,0))<1) return true;
    if(heatControl.z==1) return names.Load(int3(p,0)).a>0;
    for(int sampleIndex=0;sampleIndex<int(heatControl.z) && heatControl.z>1;++sampleIndex)
        if(namesMS.Load(int2(p),sampleIndex).a>0) return true;
    return false;
}
#include "../../shaders/heat_shimmer.hlsli"
float4 HeatShimmer(float4 p:SV_Position):SV_Target {
    return float4(scene.SampleLevel(linearClamp,heatSample(p.xy),0).rgb,scene.Load(int3(p.xy,0)).a);
}
