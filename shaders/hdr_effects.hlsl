// scRGB linear BT.709: 1.0 represents a neutral white of 80 nits.
float4 HdrColor : register(c0); // RGB scale; w = UI premultiply flag or world peak / 80 nits
float4 HdrGrade : register(c1); // contrast about 18% grey; exposure multiplier (2^EV)
sampler2D HdrScene : register(s0);
sampler2D HdrAux : register(s1);
sampler2D HdrExtra : register(s2);
sampler2D HdrLegacy : register(s3);
sampler2D EffectCoverage : register(s7);
float4 EffectCoverageInfo : register(c79);
float4 HdrParams : register(c2);
float4 HdrAdaptation : register(c3); // dt, light T90, dark T90, authored reference grey
float4 HdrLimits : register(c4); // automatic min/max EV, reset history, reserved
float4 HdrLegacyFog : register(c5);
float4 HdrLegacyFogColor : register(c6);
float4 HdrLegacyTexel : register(c7);
float3 hdrDecode(float3 x) {
    x=max(x,0);
    return lerp(x/12.92,pow((x+.055)/1.055,2.4),step(.04045,x));
}
// The world already retains the native contribution after decoding its
// gamma-space blend. Restore the difference to straight-alpha linear text
// compositing. The stencil restricts this pass to visible name glyphs.
float4 HdrNameContrast(float2 uv:TEXCOORD0):COLOR0 {
    float3 scene=tex2D(HdrScene,uv).rgb;
    float4 ink=tex2D(HdrAux,uv);
    float alpha=saturate(ink.a);
    float3 nativeInk=hdrDecode(scene)-hdrDecode(max(scene-ink.rgb,0));
    float3 linearInk=hdrDecode(saturate(ink.rgb/max(alpha,1.0/255)))*alpha;
    return float4(max(linearInk-nativeInk,0),0);
}
// Keep the gray quest state and its shading while lifting deep shadows.
// In the native encoded target the curve approaches gray, never white.
float4 HdrQuestGray(float4 original:COLOR0):COLOR0 {
    float3 gray=saturate(original.rgb);
    return float4(HdrColor.rgb*(.70*gray/(gray+.018)),original.a);
}
float4 HdrUi(float4 original:COLOR0):COLOR0 {
    float alpha=original.a;
    float3 encoded=HdrColor.w>.5?original.rgb/max(alpha,.000001):original.rgb;
    // These are legacy SDR shader outputs. Reproduce the original UNORM
    // colour range before decoding; owned HDR radiance uses separate passes.
    float3 radiance=hdrDecode(saturate(encoded))*HdrColor.rgb;
    return float4(HdrColor.w>.5?radiance*alpha:radiance,alpha);
}
float4 HdrParticle(float4 original:COLOR0):COLOR0 {
    // Proven additive particles retain authored RGB headroom. The bytecode
    // patch clamps source alpha before this transfer, even on ps_2_0.
    return float4(hdrDecode(original.rgb)*HdrColor.rgb,original.a);
}
// MRT companion of an ordinary native sky/foreground draw. Its complete colour
// remains in COLOR0; only transmission acts on the extra HDR emission target.
// The shared linker defines HdrColor.rgb=1 (80 nits). Referencing it keeps
// compiled DEF constants out of its reserved c0 register on both SM2 and SM3.
float4 HdrSkyResidual(float4 original:COLOR0):COLOR0 {return float4((HdrColor.rgb-1)*original.a,original.a);}
float4 HdrOverlay(float4 color:COLOR0,float2 uv:TEXCOORD0):COLOR0 {
    return HdrUi(color*tex2D(HdrScene,uv));
}
float4 fixedUiSource(float4 color,float2 uv){
    float4 texel=1;
    [branch]if(HdrGrade.x+HdrGrade.z>0)texel=tex2Dlod(HdrScene,float4(uv,0,0));
    float3 rgb=lerp(1,texel.rgb,HdrGrade.x)*lerp(1,color.rgb,HdrGrade.y);
    float alpha=lerp(1,texel.a,HdrGrade.z)*lerp(1,color.a,HdrGrade.w);
    return float4(rgb,alpha);
}
float4 HdrFixedUi(float4 color:COLOR0,float2 uv:TEXCOORD0):COLOR0 {return HdrUi(fixedUiSource(color,uv));}
// PS 2.0 retains native fixed-function vertex UVs, including COUNT2 transforms.
float4 HdrFixedAdditive(float4 color:COLOR0,float2 uv:TEXCOORD0):COLOR0 {return HdrUi(color*tex2D(HdrScene,uv));}
// Native fixed-pixel rain source, retaining the VS 1.x/2.x interface for MRT.
float4 HdrFixedModulate(float4 color:COLOR0,float2 uv:TEXCOORD0):COLOR0 {return saturate(color*tex2D(HdrScene,uv));}
float4 fixedUiSource2(float4 color,float2 uv,float2 uv1) {
    float4 source=fixedUiSource(color,uv);
    float4 other=1;
    if(HdrParams.x+HdrAdaptation.x>0)other=tex2D(HdrAux,lerp(uv,uv1,HdrParams.w));
    float3 rgb=lerp(1,other.rgb,HdrParams.x)*lerp(1,source.rgb,HdrParams.y)*lerp(1,color.rgb,HdrParams.z);
    float alpha=lerp(1,other.a,HdrAdaptation.x)*lerp(1,source.a,HdrAdaptation.y)*lerp(1,color.a,HdrAdaptation.z);
    return float4(rgb,alpha);
}
float4 HdrFixedUi2(float4 color:COLOR0,float2 uv:TEXCOORD0,float2 uv1:TEXCOORD1):COLOR0 {return HdrUi(fixedUiSource2(color,uv,uv1));}
// The shared MRT patch retains this native UNORM source beside its HDR transfer.
float4 HdrFixedSky2(float4 color:COLOR0,float2 uv:TEXCOORD0,float2 uv1:TEXCOORD1):COLOR0 {return saturate(fixedUiSource2(color,uv,uv1));}
float4 HdrWorld(float2 uv:TEXCOORD0):COLOR0 {
    float4 original=tex2D(HdrScene,uv);
    float3 radiance=hdrDecode(original.rgb);
    float luminance=max(dot(radiance,float3(.2126,.7152,.0722)),.000001);
    float contrast=1;
    [branch]if(HdrGrade.x!=1)contrast=pow(luminance/.18,HdrGrade.x-1);
    radiance*=contrast*HdrGrade.y*HdrColor.rgb;
    float peak=max(radiance.r,max(radiance.g,radiance.b));
    radiance*=min(1,HdrColor.w/max(peak,.000001));
    return float4(radiance,original.a);
}

// Fixed-size GPU metering. Bounded log luminance limits isolated bright/black
// samples; G also records bright-area coverage for legacy highlight expansion.
float4 HdrMeter(float2 uv:TEXCOORD0):COLOR0 {
    float3 color=max(tex2D(HdrScene,uv).rgb,0);
    [branch]if(HdrParams.z>.5)color=hdrDecode(color);
    float luminance=max(dot(color,float3(.2126,.7152,.0722)),.000001);
    return float4(clamp(log2(luminance),-8,4),step(.65,max(color.r,max(color.g,color.b))),0,1);
}
float4 HdrReduce(float2 uv:TEXCOORD0):COLOR0 {
    float2 base=(floor(uv/(HdrParams.xy*8))*8+.5)*HdrParams.xy;
    float4 sum=0;
    [unroll]for(int y=0;y<8;++y)[unroll]for(int x=0;x<8;++x)
        sum+=tex2Dlod(HdrScene,float4(base+float2(x,y)*HdrParams.xy,0,0));
    return sum/64;
}
float4 HdrReduceLinear(float2 uv:TEXCOORD0):COLOR0 {
    // Each linear sample averages an exact 2x2 block. Meter sizes are powers
    // of two, so these coordinates lie exactly between its four texel centers.
    float2 base=(floor(uv/(HdrParams.xy*8))*8+1)*HdrParams.xy;
    float4 sum=0;
    [unroll]for(int y=0;y<4;++y)[unroll]for(int x=0;x<4;++x)
        sum+=tex2Dlod(HdrScene,float4(base+float2(x,y)*2*HdrParams.xy,0,0));
    return sum/16;
}
float4 HdrDecodeWorld(float2 uv:TEXCOORD0):COLOR0 {
    // A separately captured linear sky already contains the owned HDR sources.
    // The native horizon uses depth .94..1, beyond the main world band.
    // Only an untouched hardware clear value is sky, never that entire band.
    if(HdrParams.z>.5)clip((1.0-1.0/16777216.0)-tex2D(HdrAux,uv).r);
    if(HdrParams.z<-.5)clip(tex2D(HdrAux,uv).r-1.0);
    float4 source=tex2D(HdrScene,uv);float3 color=hdrDecode(source.rgb);
    if(HdrParams.w>0&&max(color.r,max(color.g,color.b))>.65){
        float2 statistics=tex2D(HdrExtra,float2(.5,.5)).rg;
        [branch]if(statistics.g>=.20)return float4(color,source.a);
        // Legacy alpha cutouts can carry bright sky colour at their edges.
        // Preserve that colour without promoting it to an HDR bloom source.
        [branch]if(HdrParams.z>.5){
            float2 dx=float2(HdrLegacyTexel.x,0),dy=float2(0,HdrLegacyTexel.y);
            float edge=max(max(tex2Dlod(HdrAux,float4(uv-dx,0,0)).r,tex2Dlod(HdrAux,float4(uv+dx,0,0)).r),
                           max(tex2Dlod(HdrAux,float4(uv-dy,0,0)).r,tex2Dlod(HdrAux,float4(uv+dy,0,0)).r));
            if(edge>=1.0)return float4(color,source.a);
        }
        float intensity=max(color.r,max(color.g,color.b));
        float relative=log2(max(dot(color,float3(.2126,.7152,.0722)),.000001))-statistics.r;
        float weight=smoothstep(.65,1,intensity)*smoothstep(.5,2,relative)*(1-smoothstep(.05,.20,statistics.g));
        color*=exp2(HdrParams.w*weight);
    }
    return float4(color,source.a);
}
float4 HdrCopy(float2 uv:TEXCOORD0):COLOR0 {return tex2D(HdrScene,uv);}
float4 HdrLegacyComposite(float2 uv:TEXCOORD0):COLOR0 {
    float4 base=tex2D(HdrScene,uv);float3 ao=tex2D(HdrExtra,uv).aaa;
    [branch]if(EffectCoverageInfo.x>.5){
        float4 effect=tex2D(EffectCoverage,uv);float3 weight=saturate(effect.r);
        if(EffectCoverageInfo.y>.5){float3 source=tex2D(HdrLegacy,uv).rgb,remaining=hdrDecode(max(source-effect.rgb,0));source=hdrDecode(source);
            weight=saturate((source-remaining)/max(source,.000001));}
        ao=lerp(ao,1,weight);
    }
    [branch]if(HdrLegacyFog.w<=0)return float4(max(base.rgb,0)*ao,base.a);
    float3 encoded=tex2D(HdrLegacy,uv).rgb;
    [branch]if(all(encoded<=0)&&all(HdrLegacyFogColor.rgb>=0))return float4(max(base.rgb,0)*ao,base.a);
    float depth=saturate((tex2D(HdrAux,uv).r-HdrParams.x)*HdrParams.y);
    float z=HdrParams.z*HdrParams.w/max(HdrParams.w-depth*(HdrParams.w-HdrParams.z),.000001);
    float transmission=lerp(1,saturate(pow(max(z*HdrLegacyFog.x+HdrLegacyFog.y,0),HdrLegacyFog.z)),HdrLegacyFog.w);
    float3 nativeLinear=hdrDecode(encoded),fogEncoded=min((1-transmission)*HdrLegacyFogColor.rgb,encoded);
    float3 fogLinear=(nativeLinear-hdrDecode(max(encoded-fogEncoded,0)))*base.rgb/max(nativeLinear,.000001);
    return float4(max(base.rgb-fogLinear,0)*ao+fogLinear,base.a);
}
float4 HdrAdapt(float2 uv:TEXCOORD0):COLOR0 {
    float measured=tex2D(HdrScene,float2(.5,.5)).r;
    float target=clamp(log2(max(HdrAdaptation.w,.000001))-measured,HdrLimits.x,HdrLimits.y);
    [branch]if(HdrLimits.z>.5)return float4(target,target,measured,1);
    float previous=tex2Dlod(HdrAux,float4(.5,.5,0,0)).r;
    [branch]if(target==previous)return float4(clamp(previous,HdrLimits.x,HdrLimits.y),target,measured,1);
    float t90=target<previous?HdrAdaptation.y:HdrAdaptation.z;
    float blend=HdrLimits.z>.5?1:1-exp2(-3.32192809489*max(HdrAdaptation.x,0)/max(t90,.001));
    float exposure=clamp(lerp(previous,target,blend),HdrLimits.x,HdrLimits.y);
    return float4(exposure,target,measured,1);
}
float3 hdrBright(float3 color){
    float peak=max(color.r,max(color.g,color.b));
    return color*(1-rcp(max(peak,1)));
}
float4 HdrBloom(float2 uv:TEXCOORD0):COLOR0 {
    float3 sum=0;
    [unroll]for(int i=-2;i<=2;++i){
        float3 color=tex2D(HdrScene,uv+HdrParams.xy*i).rgb;
        if(HdrParams.z<.5)color=hdrBright(max(color,0));
        float weight=i==0?6:abs(i)==1?4:1;sum+=color*weight;
    }
    return float4(sum/16,1);
}
float4 HdrBloomHorizontal(float2 uv:TEXCOORD0):COLOR0 {
    float3 sum=0;
    [unroll]for(int i=-2;i<=2;++i){
        float3 color=hdrBright(max(tex2D(HdrScene,uv+HdrParams.xy*i).rgb,0));
        float weight=i==0?6:abs(i)==1?4:1;sum+=color*weight;
    }
    return float4(sum/16,1);
}
float4 HdrBloomVertical(float2 uv:TEXCOORD0):COLOR0 {
    // Half-texel pairs give exactly 1,4,6,4,1 with four samples. Unlike
    // 1.2-texel pairs, their weights survive hardware interpolation precision.
    float2 inner=float2(0,.5*HdrParams.y),outer=inner*3;
    return float4((tex2D(HdrScene,uv-outer).rgb*2+tex2D(HdrScene,uv-inner).rgb*6+
                   tex2D(HdrScene,uv+inner).rgb*6+tex2D(HdrScene,uv+outer).rgb*2)/16,1);
}
// Optional wide bloom: horizontal reduction keeps every source row and
// extracts each source texel before filtering, so subpixel bright emitters
// cannot fall below the threshold through pre-averaging. Both tents sum to 1.
float4 HdrBloomWideHorizontal(float2 uv:TEXCOORD0):COLOR0 {
    float3 sum=0;float norm=0;
    float center=uv.x/HdrParams.x,origin=floor(center)+.5;
    // Radius equals the actual reduction ratio, including odd dimensions.
    // Neighbouring tents then partition the source instead of modulating a
    // moving one-pixel emitter with the fixed sixteen-pixel grid.
    [loop]for(int i=-16;i<=16;++i){
        float weight=max(HdrParams.z-abs(origin+i-center),0);
        sum+=hdrBright(max(tex2Dlod(HdrScene,float4((origin+i)*HdrParams.x,uv.y,0,0)).rgb,0))*weight;
        norm+=weight;
    }
    return float4(sum/max(norm,.0001),1);
}
float4 HdrBloomWideVertical(float2 uv:TEXCOORD0):COLOR0 {
    float3 sum=0;float norm=0;
    float center=uv.y/HdrParams.y,origin=floor(center)+.5;
    [loop]for(int i=-16;i<=16;++i){
        float weight=max(HdrParams.w-abs(origin+i-center),0);
        sum+=tex2Dlod(HdrScene,float4(uv.x,(origin+i)*HdrParams.y,0,0)).rgb*weight;
        norm+=weight;
    }
    return float4(sum/max(norm,.0001),1);
}
float4 HdrBloomWideResolve(float2 uv:TEXCOORD0):COLOR0 {
    // A rotated ring counteracts the reduction grid's fourfold footprint.
    // Normalized linear samples retain energy/hue; scene emitters stay sharp.
    float3 sum=tex2D(HdrScene,uv).rgb*.2;
    [unroll]for(int y=-1;y<=1;y+=2)[unroll]for(int x=-1;x<=1;x+=2){
        sum+=tex2D(HdrScene,uv+float2(x*1.25,y*.5)*HdrParams.xy).rgb*.1;
        sum+=tex2D(HdrScene,uv+float2(x*.5,y*1.25)*HdrParams.xy).rgb*.1;
    }
    return float4(sum,1);
}
struct HdrPresentationOutput {float4 hdr:COLOR0;float4 legacy:COLOR1;};
HdrPresentationOutput HdrWorldLinear(float2 uv:TEXCOORD0) {
    float4 source=tex2D(HdrScene,uv);float3 radiance=max(source.rgb,0);
    if(HdrGrade.w>0)radiance+=tex2D(HdrExtra,uv).rgb*HdrGrade.w;
    float luminance=max(dot(radiance,float3(.2126,.7152,.0722)),.000001);
    float automatic=HdrGrade.z>.5?tex2D(HdrAux,float2(.5,.5)).r:0;
    [branch]if(HdrGrade.x!=1)radiance*=pow(luminance/.18,HdrGrade.x-1);
    radiance*=HdrGrade.y*exp2(automatic)*HdrColor.rgb;
    float peak=max(radiance.r,max(radiance.g,radiance.b));
    [branch]if(peak>HdrColor.x){
    float span=HdrParams.y;
    float mapped=span>.000001?HdrColor.x+span*(1-exp2(HdrParams.x*max(peak-HdrColor.x,0))):min(peak,HdrColor.w);
    radiance*=mapped/max(peak,.000001);
    }
    HdrPresentationOutput result;result.hdr=float4(radiance,source.a);
    // Client scene copies remain before display grading, exposure and bloom.
    float3 compatible=saturate(source.rgb);
    [branch]if(all(compatible<.0031308))compatible*=12.92;
    else compatible=lerp(compatible*12.92,1.055*pow(compatible,1/2.4)-.055,step(.0031308,compatible));
    result.legacy=float4(compatible,source.a);return result;
}
float4 HdrWorldLinearOnly(float2 uv:TEXCOORD0):COLOR0 {return HdrWorldLinear(uv).hdr;}
float4 HdrLegacyEncode(float2 uv:TEXCOORD0):COLOR0 {return HdrWorldLinear(uv).legacy;}
float4 HdrCalibration(float2 uv:TEXCOORD0):COLOR0 {return HdrColor;}

float4 Hdr10Output(float2 uv:TEXCOORD0):COLOR0 {
    float3 scRgb=tex2D(HdrScene,uv).rgb;
    const float3x3 Rec709ToRec2020=float3x3(
        0.627404,0.329283,0.043313,
        0.069097,0.919540,0.011362,
        0.016391,0.088013,0.895595);
    // scRGB uses 80 nits per unit. ST 2084 uses 10,000 nits per unit.
    float3 luminance=saturate(mul(Rec709ToRec2020,scRgb)*0.008);
    float3 y=pow(luminance,0.1593017578125);
    return float4(pow((0.8359375+18.8515625*y)/(1.0+18.6875*y),78.84375),1.0);
}
float4 HdrLayer(float2 uv:TEXCOORD0):COLOR0 {
    float4 layer=tex2D(HdrScene,uv);float alpha=saturate(layer.a);
    float3 color=0;
    [branch]if(HdrParams.x<=.5||alpha>0){
        float3 encoded=HdrParams.x>.5?layer.rgb/max(alpha,.000001):layer.rgb;
        color=encoded;
        [branch]if(HdrParams.y<=.5)color=hdrDecode(saturate(encoded))*HdrColor.rgb;
        if(HdrParams.x>.5)color*=alpha;
    }else clip(-1); // Premultiplied zero-alpha is exactly the blend identity.
    return float4(color,alpha);
}

// Adjacent tents share source texels. Extract each highlight once while
// retaining both original sums and their order, without interpolating colors.
struct HdrBloomPairOutput {float4 first:COLOR0;float4 second:COLOR1;};
HdrBloomPairOutput HdrBloomWidePairHorizontal(float2 uv:TEXCOORD0,float2 pixel:VPOS) {
    float2 center=(floor(pixel.x)*2+float2(.5,1.5))*HdrParams.z;
    float origin=floor(center.x)+.5;
    int shift=(int)(floor(center.y)-floor(center.x));
    float3 first=0,second=0;float firstNorm=0,secondNorm=0;
    [loop]for(int i=-16;i<=shift+16;++i){
        float position=origin+i;
        float2 weight=max(HdrParams.z-abs(position-center),0);
        float3 bright=hdrBright(max(tex2Dlod(HdrScene,float4(position*HdrParams.x,uv.y,0,0)).rgb,0));
        first+=bright*weight.x;second+=bright*weight.y;
        firstNorm+=weight.x;secondNorm+=weight.y;
    }
    HdrBloomPairOutput result;
    result.first=float4(first/max(firstNorm,.0001),1);
    result.second=float4(second/max(secondNorm,.0001),1);
    return result;
}
float4 hdrBloomPairVertical(sampler2D source,float2 uv) {
    float3 sum=0;float norm=0;
    float center=uv.y/HdrParams.y,origin=floor(center)+.5;
    [loop]for(int i=-16;i<=16;++i){
        float weight=max(HdrParams.w-abs(origin+i-center),0);
        sum+=tex2Dlod(source,float4(uv.x,(origin+i)*HdrParams.y,0,0)).rgb*weight;
        norm+=weight;
    }
    return float4(sum/max(norm,.0001),1);
}
float4 HdrBloomWidePairVertical(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
    float x=floor(pixel.x),column=floor(x*.5);
    float2 sampleUV=float2((column+.5)/HdrParams.z,uv.y);
    [branch]if(x-2*column>.5)return hdrBloomPairVertical(HdrAux,sampleUV);
    return hdrBloomPairVertical(HdrScene,sampleUV);
}

sampler3D AppearanceDay : register(s1);
sampler3D AppearanceDusk : register(s2);
sampler3D AppearanceNight : register(s3);
// HdrGrade.rgb carries the clock weights of the resident LUTs, HdrGrade.w selects scRGB.
float4 RegionalAppearance(float2 uv:TEXCOORD0):COLOR0 {
    float4 pixel=tex2D(HdrScene,uv);
    float3 colour=saturate(pixel.rgb);
    float headroom=1;
    [branch]if(HdrGrade.w>.5){
        headroom=max(1,max(pixel.r,max(pixel.g,pixel.b)));
        float3 radiance=saturate(pixel.rgb/headroom);
        colour=lerp(radiance*12.92,1.055*pow(radiance,1.0/2.4)-.055,step(.0031308,radiance));
    }
    float4 address=float4(mad(colour,31.0/32,.5/32),0);
    float3 graded=colour*(1-HdrGrade.x-HdrGrade.y-HdrGrade.z);
    [branch]if(HdrGrade.x>0)graded+=tex3Dlod(AppearanceDay,address).rgb*HdrGrade.x;
    [branch]if(HdrGrade.y>0)graded+=tex3Dlod(AppearanceDusk,address).rgb*HdrGrade.y;
    [branch]if(HdrGrade.z>0)graded+=tex3Dlod(AppearanceNight,address).rgb*HdrGrade.z;
    [branch]if(HdrGrade.w>.5)graded=hdrDecode(graded)*headroom;
    return float4(graded,pixel.a);
}
