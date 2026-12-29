Texture2D<float4> nativeImage:register(t0);
Texture2DMS<float4> nativeSamples:register(t1);
cbuffer Emission:register(b0) {
    float4 twilight; // linear RGB emission, native intensity
    float4 control; // HDR native gain, additive contributions (0 SDR, 1 lightning)
};
#include "../../shaders/world_effects_transfer.hlsl"
#include "../../shaders/hdr_emission.hlsli"
#include "../../shaders/aurora_light_transfer.hlsli"
struct ScreenInput {float2 uv:TEXCOORD0;float4 position:SV_Position;};
float4 transferEmission(float4 native) {
    // The FP16 capture can exceed the native SDR target range.
    // Stars below the linear 0.5 knee require no extra radiance.
    if (control.z>.5 && all(native.rgb<=.73535698)) return saturate(native);
    float3 decoded=hdrDecode(control.y>.5?native.rgb:saturate(native.rgb));
    if(control.z>.5)return float4(hdrEncode(hdrEmitterRadiance(decoded)),saturate(native.a));
    float3 radiance=control.y>.5?hdrAuroraRadiance(native.rgb,decoded,twilight.w,control.x):decoded*twilight.w;
    radiance+=dot(saturate(native.rgb),float3(.2126,.7152,.0722))*twilight.rgb;
    if(control.y>1.0) {
        float3 base=min(hdrDecode(saturate(native.rgb))*twilight.w,1.0);
        float3 sum=hdrDecode(control.y*hdrEncode(base))+control.y*hdrAuroraExcess(radiance,base);
        return float4(hdrEncode(sum)/control.y,saturate(native.a));
    }
    float3 encoded=hdrEncode(radiance);
    return float4(encoded,native.a);
}
float4 SkyEmission(ScreenInput input):SV_Target {
    return transferEmission(nativeImage.Load(int3(input.position.xy,0)));
}
float4 SkyEmissionMS(ScreenInput input,uint sampleIndex:SV_SampleIndex):SV_Target {
    return transferEmission(nativeSamples.Load(int2(input.position.xy),sampleIndex));
}
