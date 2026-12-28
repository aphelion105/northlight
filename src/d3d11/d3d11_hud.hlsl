// Preserve the native encoded blend for straight and premultiplied artwork.
// The FP16 target retains world headroom. Only the legacy UI source needs
// the UNORM clamp, including alpha before the inverse-alpha blend.
Texture2D<float4> image : register(t0);
SamplerState filtered : register(s0);
cbuffer NativeExtra : register(b1) { float4 alphaTest; };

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
float4 HudEncoded(NativeHudInput input):SV_Target { return source(input.color,input.uv.xy); }
