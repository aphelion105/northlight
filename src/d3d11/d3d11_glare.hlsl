#include "../../shaders/world_effects_transfer.hlsl"
#include "../../shaders/celestial_glare_profile.hlsli"
// DNPlanet clips the lower edge and its UVs at the horizon. Recover the
// original billboard in homogeneous coordinates before perspective division.
struct NativePlanet {
    float4 position:SV_Position;
    float4 color:COLOR0;
    float4 secondary:COLOR1;
    float4 uv:TEXCOORD0;
};
struct Anchor {
    float4 center:TEXCOORD0;
    float4 right:TEXCOORD1;
    float4 down:TEXCOORD2;
    float4 tint:COLOR0;
};
[maxvertexcount(1)]
void PlanetAnchor(triangle NativePlanet p[3],uint primitive:SV_PrimitiveID,inout PointStream<Anchor> output) {
    if (primitive) return;
    float2 u=p[1].uv.xy-p[0].uv.xy,v=p[2].uv.xy-p[0].uv.xy;
    float determinant=u.x*v.y-u.y*v.x;
    Anchor a=(Anchor)0;
    if (abs(determinant)>1e-7) {
        float4 e=p[1].position-p[0].position,f=p[2].position-p[0].position;
        a.right=.5*(v.y*e-u.y*f)/determinant;
        a.down=.5*(u.x*f-v.x*e)/determinant;
        a.center=p[0].position+(1-2*p[0].uv.x)*a.right+(1-2*p[0].uv.y)*a.down;
        a.tint=max(p[0].color,max(p[1].color,p[2].color));
    }
    output.Append(a);
}
Buffer<float4> billboard:register(t0);
Texture2D<float> opaque:register(t1);
Texture2D<float> transmission:register(t2);
Texture2D<float4> surfaceArt:register(t3);
Texture2D<float4> scene:register(t4);
SamplerState filtered:register(s0);
cbuffer Glare:register(b0) {
    float4 appearance; // calibrated tint, gain
    float4 options; // lunar, native transmission, encoded HDR, tail weight
    float4 emission; // shared glare profile
    float4 screen;
    float4 solarTaps[SolarSamples];
};
struct GlareVertex {
    float4 position:SV_Position;
    float2 local:TEXCOORD0;
    nointerpolation float4 tint:COLOR0;
};
GlareVertex PlanetGlareVS(uint id:SV_VertexID) {
    float4 c=billboard[0],right=billboard[1],down=billboard[2];
    GlareVertex v;
    v.local=(float2(id&1,(id>>1)&1)*2-1)*emission.y;
    float4 clipPos=c+v.local.x*right+v.local.y*down;
    v.position=float4(clipPos.xy,0,clipPos.w);
    v.tint=billboard[3]*appearance;
    // Native billboard anchors live on the GPU. Evaluate the shared solar
    // footprint at the four vertices instead of issuing a separate draw.
    if(options.x<.5){
        float visible=0;
        [unroll]for(int k=0;k<SolarSamples;++k){
            float4 tap=c+right*solarTaps[k].x-down*solarTaps[k].y;
            float2 uv=tap.w>1e-6?tap.xy/tap.w*float2(.5,-.5)+.5:-1;
            visible+=solarTapVisibility(uv,opaque.Load(int3(saturate(uv)*screen.xy,0)));
        }
        v.tint.a*=solarVisibility(visible);
    }
    return v;
}
float4 PlanetGlarePS(GlareVertex v):SV_Target {
    int3 pixel=int3(v.position.xy,0);
    float r=length(v.local);
    if (v.tint.a<=0 || r>=emission.y || opaque.Load(pixel)<1.-1./16777216.) discard;
    float power=celestialGlare(r,options.x<.5,emission,options.w);
    if (options.x>.5 && all(abs(v.local)<1))
        power*=1-surfaceArt.SampleLevel(filtered,v.local*.5+.5,0).a;
    float attenuation=options.y>.5?transmission.Load(pixel):1;
    float3 glow=1-exp(-power*v.tint.a*saturate(v.tint.rgb));
    if (options.z>.5) {
        float3 before=scene.Load(pixel).rgb;
        float3 light=hdrDecode(before)+hdrDecode(glow)*attenuation;
        float3 encoded=hdrEncode(light);
        glow=max(encoded-before,0);
    } else glow*=attenuation;
    return float4(glow,0);
}
