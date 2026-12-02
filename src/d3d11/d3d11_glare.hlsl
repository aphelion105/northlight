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
    float4 options; // lunar, native transmission, encoded HDR, angular support in disc radii
    float4 screen; // width, height, inverse width and height
};
struct GlareVertex {
    float4 position:SV_Position;
    float2 local:TEXCOORD0;
    nointerpolation float4 tint:COLOR0;
    nointerpolation float visible:TEXCOORD1;
};
GlareVertex PlanetGlareVS(uint id:SV_VertexID) {
    float4 c=billboard[0],right=billboard[1],down=billboard[2];
    GlareVertex v;
    v.local=(float2(id&1,(id>>1)&1)*2-1)*options.w;
    float4 clipPos=c+v.local.x*right+v.local.y*down;
    v.position=float4(clipPos.xy,0,clipPos.w);
    float visibility=0;
    // Sixteen equal-area disc taps. Offscreen taps contribute zero so the
    // source fades at screen edges. Geometry and clouds both occlude it.
    [unroll] for (int k=0;k<16;++k) {
        float2 xy=sqrt((k+.5)/16.)*float2(cos(k*2.3999632),sin(k*2.3999632));
        float4 tap=c+right*xy.x+down*xy.y;
        float2 uv=(tap.xy/max(tap.w,1e-5))*float2(.5,-.5)+.5;
        if (tap.w>0 && all(uv>=0) && all(uv<1)) {
            int3 q=int3(uv*screen.xy,0);
            if (opaque.Load(q)>=1.-1./16777216.)
                visibility+=options.y>.5?transmission.Load(q):1;
        }
    }
    v.tint=billboard[3]*appearance;
    v.visible=visibility/16.;
    return v;
}
float3 linearize(float3 rgb) {
    rgb=max(rgb,0);
    return lerp(rgb/12.92,pow((rgb+.055)/1.055,2.4),step(.04045,rgb));
}
float4 PlanetGlarePS(GlareVertex v):SV_Target {
    int3 pixel=int3(v.position.xy,0);
    float r=length(v.local);
    if (v.tint.a<=0 || v.visible<=0 || r>=options.w || opaque.Load(pixel)<1.-1./16777216.) discard;
    float edge=1-smoothstep(.35*options.w,options.w,r);
    float power;
    if (options.x>.5) {
        power=.35*exp2(-1.11*max(r-1,0));
        if (all(abs(v.local)<1)) power*=1-surfaceArt.SampleLevel(filtered,v.local*.5+.5,0).a;
    } else {
        float r2=r*r;
        power=.9*dot(exp2(-r2*float3(.12,.025,.008)),float3(.25,.35,.4))+2.4*exp2(-1.1*r2);
    }
    float attenuation=options.y>.5?min(v.visible,transmission.Load(pixel)):v.visible;
    float3 glow=(1-exp(-power*edge*v.tint.a*saturate(v.tint.rgb)))*attenuation;
    if (options.z>.5) {
        float3 before=scene.Load(pixel).rgb;
        float3 light=linearize(before)+linearize(glow);
        float3 encoded=lerp(12.92*light,1.055*pow(light,1/2.4)-.055,step(.0031308,light));
        glow=max(encoded-before,0);
    }
    return float4(glow,0);
}
