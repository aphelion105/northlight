// Native UI artwork and vertex colours are authored in sRGB. Keep the blend
// destination linear for a run of HUD draws, including each covered MSAA sample.
Texture2D<float4> image : register(t0);
Texture2DMS<float4> samples : register(t1);
SamplerState filtered : register(s0);
cbuffer NativeExtra : register(b1) { float4 alphaTest; };

float3 decode(float3 x) {
    x=max(x,0);
    return lerp(x/12.92,pow((x+.055)/1.055,2.4),step(.04045,x));
}
float4 encode(float4 v) {
    float3 x=max(v.rgb,0);
    return float4(lerp(x*12.92,1.055*pow(x,1/2.4)-.055,step(.0031308,x)),v.a);
}
float4 linearColor(float4 v) { return float4(decode(v.rgb),v.a); }
float4 HudBegin(float4 p:SV_Position):SV_Target { return linearColor(image.Load(int3(p.xy,0))); }
float4 HudEnd(float4 p:SV_Position):SV_Target { return encode(image.Load(int3(p.xy,0))); }
float4 HudBeginMS(float4 p:SV_Position,uint i:SV_SampleIndex):SV_Target { return linearColor(samples.Load(int2(p.xy),i)); }
float4 HudEndMS(float4 p:SV_Position,uint i:SV_SampleIndex):SV_Target { return encode(samples.Load(int2(p.xy),i)); }

float4 source(float4 color,float2 uv) {
    float4 v=image.Sample(filtered,uv)*color;
    if (alphaTest.x>.5) clip(v.a-alphaTest.y);
    if (alphaTest.z>.5) v=float4(1,0,1,1);
    if (alphaTest.w>2.5 && alphaTest.w<3.5) v=float4(color.rgb,1);
    if (alphaTest.w>.5 && alphaTest.w<1.5) v=float4(frac(uv),0,1);
    return saturate(v);
}
struct NativeHudInput {
    float4 position:SV_Position;
    float4 color:COLOR0;
    float4 secondary:COLOR1;
    float4 uv:TEXCOORD0;
};
float4 HudStraight(NativeHudInput input):SV_Target { return linearColor(source(input.color,input.uv.xy)); }
float4 HudPremultiplied(NativeHudInput input):SV_Target {
    float4 v=source(input.color,input.uv.xy);
    return float4(decode(saturate(v.rgb/max(v.a,.000001)))*v.a,v.a);
}
