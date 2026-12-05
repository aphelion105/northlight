#include "world_effects.hlsl"

struct FogHistoryOutput {
    float4 fog : SV_Target0;
    float distance : SV_Target1;
};

FogHistoryOutput ResolveFogHistory(float2 uv : TEXCOORD0) {
    FogHistoryOutput output;
    output.fog=FogTemporal(uv);
    output.distance=WorldDistance(uv).r;
    return output;
}

float4 filterFogEdges(float2 uv,float2 step) {
    float2 dimensions=ScreenSize.zw;
    float2 base=floor(uv*dimensions);
    float center=viewDistance(normalizedDepth(halfDepthTexelUV(base)));
    float4 sum=0;
    float total=0;
    [unroll] for (int i=-2;i<=2;++i) {
        float2 tap=clamp(base+step*i,0,dimensions-1);
        float distance=viewDistance(normalizedDepth(halfDepthTexelUV(tap)));
        float weight=(i==0?6:abs(i)==1?4:1)*exp(-abs(distance-center)/max(.5,center*.06));
        sum+=tex2Dlod(FogBuffer,float4((tap+.5)/dimensions,0,0))*weight;
        total+=weight;
    }
    return sum/total;
}

float4 FilterFogEdges(float2 uv : TEXCOORD0) : SV_Target { return filterFogEdges(uv,BlurInfo.xy); }
float4 FilterFogHorizontal(float2 uv : TEXCOORD0) : SV_Target { return filterFogEdges(uv,float2(2,0)); }
float4 FilterFogVertical(float2 uv : TEXCOORD0) : SV_Target { return filterFogEdges(uv,float2(0,2)); }

Texture2D<float4> FogBeforeHistory : register(t0);
Texture2D<float4> FogAfterHistory : register(t1);
float4 WitnessFogHistory(float4 position : SV_Position) : SV_Target {
    int3 pixel=int3(position.xy,0);
    if (all(abs(FogAfterHistory.Load(pixel)-FogBeforeHistory.Load(pixel))<=.00025)) discard;
    return 0;
}
