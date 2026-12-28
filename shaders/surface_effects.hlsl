// Northlight-owned supplemental precipitation. Native water rendering is untouched.
sampler2D FinalDepth : register(s3);
sampler2D FrostMaterial : register(s1);
sampler2D SnowMaterial : register(s2);
sampler2D WeatherNoise : register(s4);
sampler2D WeatherRoof : register(s5);
float4 RoofMap : register(c12); // world XY origin, inverse span, available
float4 Clip : register(c0);       // inverse image size, near, far
float4 Proj : register(c1);       // scale x/y, forward sign, animation time
float4 DepthRange : register(c2); // viewport min, reciprocal extent
float4 Weather : register(c3);    // amount, snow flag, particle radius scale minus one, reserved
float4 Inv0 : register(c4);
float4 Inv1 : register(c5);
float4 Inv2 : register(c6);
float4 Inv3 : register(c7);
float4 Ambient : register(c8);
float4 Direct : register(c9);

float linearDepth(float d) {
    d=saturate((d-DepthRange.x)*DepthRange.y);
    return Clip.z*Clip.w/max(Clip.w-d*(Clip.w-Clip.z),.00001);
}
float3 position(float2 uv,float z) {
    float2 xy=((uv-.5*Clip.xy)*float2(2,-2)+float2(-1,1))/Proj.xy;
    return float3(xy,Proj.z)*z;
}
float3 toWorld(float3 v) {return v.x*Inv0.xyz+v.y*Inv1.xyz+v.z*Inv2.xyz+Inv3.xyz;}
float3 random3(float3 cell) {return frac(sin(float3(dot(cell,float3(127.1,311.7,74.7)),dot(cell,float3(269.5,183.3,246.1)),dot(cell,float3(113.5,271.9,124.6))))*43758.5453);}
float2 snowCoordinates(float2 p,float seed) {
    float angle=seed*6.2831853;
    p=float2(dot(p,float2(cos(angle),-sin(angle))),dot(p,float2(sin(angle),cos(angle))));
    p*=float2(lerp(.75,1.65,frac(seed*7.3)),lerp(.7,1.25,frac(seed*3.7)));
    return p*.25+.5;
}
float2 snowTile(float2 uv,float index) {
    index=frac(index/16)*16;float row=floor(index*.25);
    float2 tile=float2(index-row*4,row);
    return (tile+clamp(uv,.01,.99))*.25;
}
float snowBorder(float2 uv) {
    float2 edge=min(uv,1-uv);
    return smoothstep(0,.035,min(edge.x,edge.y));
}
float snowFloc(float2 p,float seed) {
    float2 uv=snowCoordinates(p,seed);
    float ice=tex2D(SnowMaterial,snowTile(uv,floor(seed*15.999))).r*snowBorder(uv);
    return ice*ice*1.4;
}
float4 precipitation(float2 uv,int layers,bool snow) {
    float scene=linearDepth(tex2D(FinalDepth,uv).r);float opacity=0;
    [unroll] for(int layer=0;layer<3;++layer) {
        if(layer>=layers)break;
        float distance=layer==0?3.5:layer==1?11:26;
        float weight=layer==0?.45:layer==1?.35:.20;
        float3 p=toWorld(position(uv,distance));
        float exposed=1;
        if(RoofMap.w>.5){
            float2 roofUV=(p.xy-RoofMap.xy)*RoofMap.z;
            float roof=tex2Dlod(WeatherRoof,float4(roofUV,0,0)).r;
            exposed=step(roof+.03,p.z)*step(0,min(roofUV.x,roofUV.y))*step(max(roofUV.x,roofUV.y),.999999);
        }
        float time=Proj.w,scale=snow?.8:1.2;
        // Sampling moves against particle travel: +X/+Y wind, falling along -Z.
        p+=float3(-time*.5,-time*.2,time*(snow?1.3:19));p*=scale;
        float3 cell=floor(p),seed=random3(cell);float3 delta=frac(p)-seed;
        if(snow)delta.xy+=sin(time*.7+cell.z+seed.xy*6.28)*.08;
        float radius=(snow?.036+.026*seed.x:.014)*clamp(1+Weather.z,.25,3);
        float shape=snow?snowFloc(delta.xy/radius,seed.y)*saturate(1-abs(delta.z)/(radius*.9)):saturate(1-length(delta.xy)/radius)*saturate(1-abs(delta.z)/.32);
        shape*=smoothstep(distance-.5,distance+.5,scene)*step(seed.z,Weather.x)*exposed;
        opacity+=shape*weight;
    }
    float alpha=saturate(opacity*.45*Weather.x);
    float3 color=saturate(float3(.45,.53,.62)+Ambient.rgb*.45+Direct.rgb*.15);
    if(snow)color=lerp(color,1,.55);
    return float4(color*alpha,alpha);
}
float4 RainQuality(float2 uv:TEXCOORD0):COLOR0{return precipitation(uv,3,false);}
float4 SnowQuality(float2 uv:TEXCOORD0):COLOR0{return precipitation(uv,3,true);}
float4 RainPerformance(float2 uv:TEXCOORD0):COLOR0{return precipitation(uv,2,false);}
float4 SnowPerformance(float2 uv:TEXCOORD0):COLOR0{return precipitation(uv,2,true);}

// Camera optics share the embedded snow and frost materials with the standalone lab.
sampler2D LensScene : register(s0);
float4 Lens : register(c10); // integrated animation seconds, visibility, aspect, weather intensity
float4 Coating : register(c11); // frost coverage, sand amount, integrated screen wind XY
float3 lensRandom3(float2 cell,float cycle) {
    float3 p=frac(float3(cell,cycle)*float3(.1031,.11369,.13787));
    p+=dot(p.zxy,p.yzx+19.19);
    return frac((p.xxy+p.yzz)*p.zyx);
}
float4 lensPattern(float2 cell,bool snow) {
    float3 seed=lensRandom3(cell,0);
    float age=Lens.x*(snow?.035:.22)*(.65+.7*seed.y)+seed.z;
    float phase=frac(age),cycle=floor(age);
    // Every invisible birth changes the position and occupancy of this cell.
    // Independent rates and empty cells prevent rows of equally spaced marks.
    float3 random=lensRandom3(cell,cycle+1);
    float chance=(snow?.16:.28)+(snow?.50:.55)*saturate(Lens.w);
    float life=smoothstep(0,snow?.12:.08,phase)*(1-smoothstep(snow?.62:.82,1,phase));
    life*=1-smoothstep(chance-.08,chance+.08,random.z);
    float2 center;
    center.x=(random.x-.5)*(snow?.56:.64);
    center.y=snow?(random.y-.5)*.32+.15*phase*phase-.075:
                     -.28+(random.y-.5)*.12+(.52+.10*random.z)*phase*phase;
    float radius=snow?.07+.075*random.z:.045+.04*random.y;
    return float4(center,radius,life);
}
float3 rainScene(float2 uv) {return tex2Dlod(LensScene,float4(uv,0,0)).rgb;}
#include "rain_lens.hlsli"
#define LENS_BRANCH [branch]
float snowSample(float2 uv) {return tex2Dlod(SnowMaterial,float4(uv,0,0)).r;}
#include "snow_lens.hlsli"

float4 RainLens(float2 uv:TEXCOORD0):COLOR0 {
    float2 scale=float2(13*Lens.z,13),grid=uv*scale,cell=floor(grid),local=frac(grid)-.5;
    float4 pattern=lensPattern(cell,false);float life=pattern.w;
    float4 base=tex2D(LensScene,uv);
    float4 glass=rainGlass(uv,(local-pattern.xy)/13.0,pattern.z/13.0,.16/13.0,0,0,0,Lens.z,abs(ddy(uv.y)),1.0,1.0);
    base.rgb=lerp(base.rgb,glass.rgb,saturate(glass.a*life*Lens.y));
    return base;
}
float4 SnowLens(float2 uv:TEXCOORD0):COLOR0 {
    float2 grid=uv*float2(6*Lens.z,6),cell=floor(grid),local=frac(grid)-.5;
    float4 pattern=lensPattern(cell,true);float life=pattern.w;
    float2 d=local-pattern.xy;float size=pattern.z;float r=length(d*float2(1,.82));
    float soft=1-smoothstep(size*.25,size*1.4,r);
    float chip1=1-smoothstep(size*.25,size*.75,length(d-float2(size*.48,size*.22)));
    float chip2=1-smoothstep(size*.18,size*.65,length(d+float2(size*.28,size*.44)));
    float alpha=saturate((soft*.30+chip1*.24+chip2*.20)*life*Lens.y);
    float4 color=tex2D(LensScene,uv);color.rgb=lerp(color.rgb,float3(.68,.72,.76),alpha);return color;
}


// Sparse, persistent beads and snow clumps. The CPU conserves their masses;
// TEXCOORD2 describes the merged head and its curved, gravity-driven rivulet.
float coatingSample(float2 p) {return tex2Dlod(WeatherNoise,float4(frac(p/128.0),0,0)).r;}
#include "lens_coatings.hlsli"

float4 WeatherLensParticle(float2 uv:TEXCOORD0,float2 d:TEXCOORD1,float4 flow:TEXCOORD2,float4 state:TEXCOORD3):COLOR0 {
    float radius=flow.x,tail=flow.y,bend=flow.z,snow=flow.w;
    float pixel=abs(ddy(d.y));
    [branch] if(Lens.x>1.5){
        float4 grain=sandGrain(d,radius,pixel,state.y);
        return float4(grain.rgb,grain.a*state.x*Lens.y);
    } else {
        float4 glass=snowGlass(uv,d,radius,tail,bend,snow,state.y,state.z,state.w,Lens.z,pixel);
        return float4(glass.rgb,saturate(glass.a*state.x*Lens.y));
    }
}

float4 FrostVignette(float2 uv:TEXCOORD0):COLOR0 {
    float pixel=abs(ddy(uv.y));
    clip(.30-lensEdge(uv,Lens.z));
    float ice=tex2D(FrostMaterial,uv).r;
    float2 grad=ice-float2(tex2D(FrostMaterial,uv+float2(.000977,0)).r,
                           tex2D(FrostMaterial,uv+float2(0,.001736)).r);
    return frostCoating(uv,Lens.z,Coating.x,pixel,ice,grad);
}

float4 SandLens(float2 uv:TEXCOORD0):COLOR0 {
    return dustCoating(uv,Lens.z,Coating.y,saturate(Lens.w),Coating.zw);
}

float4 heatScreen : register(c13);
float4 heatMapping : register(c14);
float4 heatControl : register(c15);
float4 heatRanges : register(c16);
float4 heatFires[8] : register(c17);
float4 heatFraction[2] : register(c25);
sampler2D HeatCoverage : register(s6);
sampler2D HeatLiquid : register(s7);

float heatDepth(float2 p) {return tex2Dlod(FinalDepth,float4(p*heatScreen.zw,0,0)).r;}
float heatMagma(float2 p) {
    float2 m=tex2Dlod(HeatLiquid,float4(p*heatScreen.zw,0,0)).rg;
    return m.g>1.5 ? m.r : 0;
}
bool heatProtected(float2 p) {
    float4 uv=float4(p*heatScreen.zw,0,0);
    float4 mask=tex2Dlod(HeatCoverage,uv);
    float liquid=tex2Dlod(HeatLiquid,uv).g;
    return (heatControl.z>0 && (any(mask.rg>0) || (heatControl.z>1 && any(mask.ba>0)))) ||
           (heatControl.y>0.5 && liquid>0 && liquid<=1);
}
#include "heat_shimmer.hlsli"
float4 HeatShimmer(float2 pixel:VPOS):COLOR0 {
    return tex2Dlod(LensScene,float4(heatSample(pixel+0.5),0,0));
}
