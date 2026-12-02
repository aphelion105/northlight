Texture2D<float4> nativeImage:register(t0);
Texture2DMS<float4> nativeSamples:register(t1);
cbuffer Emission:register(b0) {
    float4 twilight; // linear RGB emission, native intensity
    float4 control; // HDR native gain, HDR enabled
};
float3 decodeEmission(float3 v) {
    v=max(v,0);
    return lerp(v/12.92,pow((v+.055)/1.055,2.4),step(.04045,v));
}
struct ScreenInput {float2 uv:TEXCOORD0;float4 position:SV_Position;};
float4 transferEmission(float4 native) {
    float3 decoded=decodeEmission(native.rgb);
    float3 radiance=(control.y>.5?max(max(native.rgb,0),decoded):decoded)*twilight.w*control.x;
    radiance+=dot(saturate(native.rgb),float3(.2126,.7152,.0722))*twilight.rgb;
    float3 encoded=lerp(radiance*12.92,1.055*pow(max(radiance,0),1/2.4)-.055,step(.0031308,radiance));
    return float4(encoded,native.a);
}
float4 SkyEmission(ScreenInput input):SV_Target {
    return transferEmission(nativeImage.Load(int3(input.position.xy,0)));
}
float4 SkyEmissionMS(ScreenInput input,uint sampleIndex:SV_SampleIndex):SV_Target {
    return transferEmission(nativeSamples.Load(int2(input.position.xy),sampleIndex));
}
