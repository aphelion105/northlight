// Distant haze toward the WORLD horizon: in front of the scene, behind local
// scattering. Terrain weight is 0 at or nearer than the start view Z (the
// scene colour is returned bit for bit) and 1 at the game's fog end; sky/WDL
// pixels have weight 1. One optical depth for both, so a far ridge meets the
// sky without a step. Band by world elevation: camera pitch/roll never moves
// it. Full below the horizon, where only the distance weight protects ground.
// No samples, passes or raymarch steps.
float3 worldHdrDecode(float3 color){return hdrDecode(color);}
float3 worldHdrEncode(float3 color){return hdrEncode(color);}
float3 horizonHaze(float3 color,float2 uv,float viewZ,bool sky,bool hdrMode,float coverageTransmission) {
    float range=horizonRange(viewZ,sky,HorizonShape.yzw);
    [branch]if(range<=0||HorizonHaze.w<=0)return color;
    float3 ray=viewPositionDistance(uv,1);
    float3 world=ray.x*InverseView[0].xyz+ray.y*InverseView[1].xyz+ray.z*InverseView[2].xyz;
    float amount=horizonAmount(range,HorizonHaze.w,HorizonShape.w,HorizonEdge.w,ray,world);
    float lift=horizonSunLift(world.xy,HorizonSun.zw);
    float3 haze=horizonScatter(hdrMode?worldHdrDecode(HorizonHaze.rgb):HorizonHaze.rgb,ShadowRange.yzw,lift);
    return lerp(color,haze*coverageTransmission,amount);
}
#ifdef NORTHLIGHT_ADDITIVE_EFFECT_MASK
#include "hdr_emission.hlsli"
#include "hdr_additive_mask.hlsli"
#endif
// Coverage protects alpha overlays. Additive RGB is a separate native radiance
// contribution, not opacity: leave the remaining receiver open to lighting.
float3 effectWeight(float2 uv,float3 source,bool hdrMode,out float coverageTransmission) {
    float4 effect=tex2Dlod(EffectCoverage,float4(uv,0,0));
#ifdef NORTHLIGHT_ADDITIVE_EFFECT_MASK
    // A separate coverage plane stores alpha without the foreground RGB.
    // Undo the emissive lift before separating the bounded additive term.
    // The usual case has no emission and needs only the alpha sample.
    coverageTransmission=1-saturate(effect.a);
    float peak=max(effect.r,max(effect.g,effect.b));
    [branch]if(!hdrMode||peak<=0||coverageTransmission<=0)return coverageTransmission;
    float3 linearScene=worldHdrDecode(source);
    [branch]if(EffectCoverageInfo.y>.5&&peak>.735)
        source=worldHdrEncode(max(linearScene-hdrAdditiveExcess(effect.rgb),0));
    float3 behind=worldHdrDecode(max(source-effect.rgb,0));
    return coverageTransmission*saturate(mad(behind-linearScene,rcp(max(linearScene,.000001)),1));
#else
    if(EffectCoverageInfo.y<.5){coverageTransmission=1-saturate(effect.r);return coverageTransmission;}
    coverageTransmission=1-saturate(effect.a);
    float3 remaining=max(source-effect.rgb,0);
    if(hdrMode){source=worldHdrDecode(source);remaining=worldHdrDecode(remaining);}
    // The RGB plane already contains native alpha-over colour. Applying the
    // coverage a second time would preserve some of the surface as foreground.
    return mad(remaining-source,rcp(max(source,.000001)),1);
#endif
}
// Imported atmospheres use the final pass in place of conventional horizon
// haze. The client's horizon has a separate perspective and depth viewport.
// c84..87 are free here after the local lamp passes.
float4 RidgeProjection : register(c84); // UV half steps, derivative scale, 1-near/far
float4 RidgeHeight : register(c85); // view-space up * -near/falloff, height offset
float4 RidgeHorizon : register(c87); // dot with (uv,1) for world ray height at unit view depth
float4 RidgeLight : register(c86); // weighted view-space sun + moon, valley gain
float ridgeRelief(float2 uv,float2 rayUV,float rawDepth,float layer) {
    float t=mad(rawDepth,1024,-1022);
    float q=mad(-t,RidgeProjection.w,1); // horizon near / view distance
    float3 ray=viewPositionDistance(rayUV,1);
    float low=saturate(dot(ray,RidgeHeight.xyz)/q+RidgeHeight.w);

    // Symmetric depth gradients span several pixels to soften the low-poly
    // mesh. Suppress the normal across a sky, foreground or ridge silhouette.
    float2 step=RidgeProjection.xy;
    float4 taps;
    taps.x=tex2Dlod(Depth,float4(uv+float2(step.x,0),0,0)).r;
    taps.y=tex2Dlod(Depth,float4(uv-float2(step.x,0),0,0)).r;
    taps.z=tex2Dlod(Depth,float4(uv-float2(0,step.y),0,0)).r;
    taps.w=tex2Dlod(Depth,float4(uv+float2(0,step.y),0,0)).r;
    float4 jump=abs(taps-rawDepth);
    float2 worst=max(jump.xy,jump.zw);
    float trust=saturate(1-max(worst.x,worst.y)*8192);
    // Inverse distance is affine over a projected plane. Recover the
    // eye-facing plane normal without subtracting large world positions.
    float2 n=(taps.xz-taps.yw)*RidgeProjection.z;
    float3 normal=normalize(float3(n,(-q-dot(n,ray.xy))*Projection.z));
    float side=dot(normal,RidgeLight.xyz)*trust;
    return layer*(low*low*RidgeLight.w+side*(1-layer));
}

// Keep depth fetches on texel centres. The ray helper expects the D3D9 raster offset.
float3 applyRidgeAtmosphere(float3 color,float3 fogPart,float2 centerUV,float2 rayUV,float rawDepth,
                            float liquid,float strength,float3 gradient,bool ridgeAtmosphere) {
    // The last ordinary terrain samples and first WDL samples share the
    // same fog attenuation. The raw WDL interval is [1022,1023]/1024.
    // Both terms use the native fog colour and leave water and surface light intact.
    float farLayer=saturate(mad(rawDepth,1280,-1277.7));
    float tint=max(rawDepth-.99902338,liquid)<=0?strength:0;
    float relief=0;
    [branch]if(ridgeAtmosphere&&farLayer>0&&tint>0)
        relief=ridgeRelief(centerUV,rayUV,rawDepth,farLayer);
    if(ridgeAtmosphere){
        // Keep the near end continuous and roll off to 40% of the rise at
        // the far edge. Otherwise the most distant peaks can outshine the sky.
        float rise=farLayer*farLayer;
        float3 adjust=tint*(mad(rise,gradient,relief)*rsqrt(mad(rise*rise,5.25,1))-.54);
        // Only clear sky near the world horizon gets the narrow fog glow.
        float altitude=dot(float3(centerUV,1),RidgeHorizon.xyz);
        float rim=saturate(min(mad(altitude,-22,.82),mad(altitude,5.25,1.08)));
        float glow=rawDepth>.9999999&&liquid<=0?strength:0;
        color=mad(fogPart,adjust+glow*rim*rim*1.34,color);
    }else{
        color=mad(fogPart*tint,mad(farLayer*farLayer,gradient,-.54),color);
    }
    return color;
}

// These aliases are used only by the liquid variants (full depth, no distance texture).
sampler2D WaterDiffuse : register(s13);
sampler2D WaterBounce : register(s15);
float4 WaterResponse : register(c155);
#ifdef NORTHLIGHT_DRY_COMBINED_TENT
// The winning cell never leaves this invocation. Its depth was sampled
// on the same half-resolution grid as the lighting and fog.
static float3 normalSelection;
#endif
float4 worldCompositeInputs(float2 uv,float2 pixel,bool surfaceLighting,bool hdrMode,sampler2D fogInput,out float3 effect,out float4 receiver,out float3 sourceColor,bool prelit=false,bool baseLighting=false,bool depthFromScene=true,bool noLighting=false,bool probeLamps=false,bool ridgeAtmosphere=false,bool waterLight=false) {
    // Fetches before any flow control use texld (1 slot; tex2Dlod costs 3-4): Scene and Depth have one level and no mip filter, so texld reads what tex2Dlod(.,0) does.
    float4 original=tex2D(Scene,uv);sourceColor=original.rgb;
    effect=0;
    float3 nativeColor=original.rgb;
    float2 centerUV=depthUV(uv);
    float rawDepth=tex2D(Depth,centerUV).r;
    float d=saturate((rawDepth-Projection.w)*DepthParams.x);
    // Only the dry SDR room variant uses prelit lighting with grid distances.
    const bool dryLitRoom=prelit&&!depthFromScene;
#ifdef NORTHLIGHT_SEPARATE_ROOM_FOG
    // Vulkan runs fog later and may not have a local-light buffer.
    const float2 work=float2(1,CompositeWork.y);
#else
    // The fused room variant requires both fog and local light.
    const float2 work=dryLitRoom?float2(0,0):CompositeWork.xy;
#endif
    const float waterEnabled=dryLitRoom?0:WaterInfo.x;
    float liquid=dryLitRoom?0:waterDistance(centerUV,d);float viewZ=liquid>0?liquid:viewDistance(d);
    // Original Terrain VS uses SIGNED view Z, including right-handed cameras.
    // Unknown fog uploads the safe identity (0,1,1,0), giving T=1 exactly.
    float legacyT=mad(LegacyFog.w,saturate(pow(max(mad(viewZ*Projection.z,LegacyFog.x,LegacyFog.y),0),LegacyFog.z))-1,1);
    receiver=float4(d,viewZ,liquid,legacyT);
    bool bottom=waterLight&&d<.99999&&liquid>0;
    bool relight=surfaceLighting&&d<.99999&&(liquid<=0||bottom);
        float3 baseline=0;
        float3 bounce=0,local=0;float shadow=0,total=0,closest=1e20;
        float2 fallbackUV=0,fogFallbackUV=0;
        float ao=0; // 0.3.174: contact AO on the lighting grid (s10)
        // Fog uses the same four half-resolution texel centres, but DIFFERENT
        // depth weights and fallback. Share only coordinates/raw depth reads;
        // retain receiverDistance (including water) for each fog sample.
        float4 fogSum=0;
        float fogTotal=0,fogClosest=1e20;
        // Bilinear tent over the four surrounding half-resolution texels with
        // depth agreement, like the fog upsample: the half-resolution lattice
        // no longer shows as blocks that crawl while the camera moves.
        float2 dimensions=ScreenSize.zw;
        float2 grid=uv*dimensions-.5,base=floor(grid),fraction=grid-base;
        float center=bottom?viewDistance(d):viewZ;
        float centreLuma=dot(original.rgb,float3(.299,.587,.114)),depthBits=1.4427/max(.15,center*.01);
        float fogDepthScale=1/max(.2,viewZ*.02);
#ifdef NORTHLIGHT_DRY_COMBINED_TENT
        // Preserve the four raster-order taps. A lit receiver never enters the
        // extended sky search. Save the normal's winning cell while its depth
        // is live so the material stage needs no second receiver search.
        normalSelection=float3(0,0,1e20);
        float4 fallbackLight=0,fallbackAOAndBase=0;
        float3 fallbackLocal=0;
        WorldTent tent=worldTent(base,dimensions,fraction);
        // Keep the original tent's subtraction order for the high endpoints.
        float4 axes=float4(1-fraction,1-abs(fraction-1));
        tent.weights=axes.xzxz*axes.yyww;
        [loop]for(int tap=0;tap<4;++tap){
            float tentWeight;
            float2 cell=nextWorldTap(tent,tentWeight);
            float2 q=(cell+.5)/dimensions,tapUV=halfDepthTexelUV(cell);
            float sampleZ=tex2Dlod(CurrentDistance,float4(q,0,0)).r;
            float delta=abs(sampleZ-center);
            [branch]if(relight){
                float tapLuma=dot(tex2Dlod(Scene,float4(tapUV,0,0)).rgb,float3(.299,.587,.114));
                float guide=abs(centreLuma-tapLuma)*rcp(mad(centreLuma+tapLuma,.0625,.00125)),bits=delta*depthBits;
                float weight=tentWeight*exp2(-bits-guide);
                float score=mad(bits,.25,guide);
                float4 light=tex2Dlod(LightingBuffer,float4(q,0,0));
                float3 lit=tex2Dlod(BaselineLighting,float4(q,0,0)).rgb;
                float occlusion=tex2Dlod(AmbientOcclusion,float4(q,0,0)).a;
                bounce=mad(light.rgb,weight,bounce);
                float3 lamp=tex2Dlod(CurrentLocalLighting,float4(q,0,0)).rgb;local=mad(lamp,weight,local);
                shadow=mad(light.a,weight,shadow);baseline=mad(lit,weight,baseline);ao=mad(occlusion,weight,ao);total+=weight;
                if(score<closest){
                    closest=score;fallbackLight=light;
                    fallbackAOAndBase=float4(lit,occlusion);
                    fallbackLocal=lamp;
                }
                float2 offset=(q-uv)*dimensions;
                float normalScore=dot(offset,offset)+(delta>max(.025,viewZ*.0015)?100:0);
                if(normalScore<normalSelection.z)normalSelection=float3(cell,normalScore);
            }
            float4 fogSample=tex2Dlod(fogInput,float4(q,0,0));
            float fogWeight=tentWeight*exp(-delta*fogDepthScale);
            fogSum=mad(fogSample,fogWeight,fogSum);fogTotal+=fogWeight;
            if(delta<fogClosest){fogClosest=delta;fogFallbackUV=q;}
        }
        // The outer sky rings have zero tent weight. Only the fallback
        // distance and coordinates depend on them, even on a narrow sky gap.
        [branch]if(d>=.99999&&fogTotal<=.00001&&work.x<.5){
            [loop]for(int tap=4;tap<12;++tap){
                float row=floor(tap*.5),ring=floor(tap*.25);
                float2 bit=float2(tap-row*2,row-ring*2);
                float2 cell=clamp(base+bit*(1+ring*2)-ring,0,dimensions-1);
                float2 q=(cell+.5)/dimensions;
                float sampleZ=tex2Dlod(CurrentDistance,float4(q,0,0)).r;
                float delta=abs(sampleZ-viewZ);
                if(delta<fogClosest){fogClosest=delta;fogFallbackUV=q;}
            }
        }
#else
        [branch]if(relight||!baseLighting){
        const bool searchSky=!prelit&&!baseLighting&&d>=.99999&&liquid<=0&&work.x<.5;
        WorldTent roomTent=worldTent(base,dimensions,fraction);
        [loop]for(int tap=0;tap<(searchSky&&fogTotal<=.00001?12:4);++tap){
            const bool outer=!prelit&&!baseLighting&&tap>=4;
            float row=floor(tap*.5),ring=(!prelit&&!baseLighting)?floor(tap*.25):0;
            float2 bit=float2(tap-row*2,row-ring*2);
            // Two rings let narrow sky holes find a far-depth fog sample
            // even when branches occupy all four cells of the bilinear tent.
            float2 cell=clamp(base+bit*(1+ring*2)-ring,0,dimensions-1);
            // The dry stencil pass only uses the four inner cells. Its shader
            // discards the ring arithmetic and shares one tent with fog.
            float roomWeight=0;
            if(dryLitRoom)cell=nextWorldTap(roomTent,roomWeight);
            float2 q=(cell+.5)/dimensions,tapUV=halfDepthTexelUV(cell);
            // Same canonical depth expression as WorldNormals/TemporalLight; AO needs no lighting history.
            float sampleZ=depthFromScene?viewDistance(normalizedDepth(tapUV)):tex2Dlod(CurrentDistance,float4(q,0,0)).r;
            float2 blend=1-abs(fraction-bit);
            float tentWeight=outer?0:blend.x*blend.y;
            if(dryLitRoom)tentWeight=roomWeight;
            // The room stencil covers geometry. Gather all taps without a depth
            // branch, then apply AO and lighting only on relight as before.
            // Keep the select so FXC preserves the other variants' bytecode.
            // Reuse the fog tent. Reject dry edges for the bottom and vice versa.
            float waterZ=0;
            if(waterLight){
                float2 water=tex2Dlod(WaterMask,float4(tapUV,0,0)).rg;
                if(water.x>ImageClip.z&&water.x<=sampleZ+max(.012,water.x*.0007)&&water.y>.003)waterZ=water.x;
            }
            if(dryLitRoom?true:(relight&&(!waterLight||(waterZ>0)==bottom))){
            float delta=abs(sampleZ-center);
            float tapLuma=dot(tex2Dlod(Scene,float4(tapUV,0,0)).rgb,float3(.299,.587,.114));
            float guide=abs(centreLuma-tapLuma)*rcp(mad(centreLuma+tapLuma,.0625,.00125)),bits=delta*depthBits;
            float weight=tentWeight*exp2(-bits-guide);
            // The fallback ranks depth at a quarter: at a wall foot a top-row ground pixel is several depth tolerances from the
            // ground texels, and the full depth weight would pick a wall texel again (the light line; measured in test_colour_tent_2d).
            float score=mad(bits,.25,guide);
            float4 light=0;float3 lit=0;float occlusion=1;
            // Each tap samples one irradiance source. The bottom has no
            // outdoor baseline or contact AO to fetch.
            [branch]if(bottom)light=tex2Dlod(WaterBounce,float4(q,0,0));
            else{
                light=noLighting?0:tex2Dlod(LightingBuffer,float4(q,0,0));
                lit=noLighting?0:tex2Dlod(BaselineLighting,float4(q,0,0)).rgb;
                occlusion=tex2Dlod(AmbientOcclusion,float4(q,0,0)).a;
                if(prelit)light=tex2Dlod(PrelitDaylight,float4(q,0,0));
            }
            bounce=mad(light.rgb,weight,bounce);
            [branch]if(!baseLighting&&work.y<.5)local=mad(tex2Dlod(CurrentLocalLighting,float4(q,0,0)).rgb,weight,local);
            shadow=mad(light.a,weight,shadow);baseline=mad(lit,weight,baseline);ao=mad(occlusion,weight,ao);total+=weight;
            if(score<closest){closest=score;fallbackUV=q;}
            }
            if(!baseLighting){
            float receiverZ=sampleZ;
            if(waterLight)receiverZ=waterZ>0?waterZ:sampleZ;
            else if(waterEnabled>=.5){
                float2 water=tex2Dlod(WaterMask,float4(tapUV,0,0)).rg;
                if(water.x>ImageClip.z&&water.x<=sampleZ+max(.012,water.x*.0007)&&water.y>.003)receiverZ=water.x;
            }
            float fogDelta=abs(receiverZ-viewZ);
            float4 fogSample=float4(0,0,0,1);
            [branch]if(!baseLighting&&work.x<.5)fogSample=tex2Dlod(fogInput,float4(q,0,0));
            float fogWeight=tentWeight*exp(-fogDelta*fogDepthScale);
            fogSum=mad(fogSample,fogWeight,fogSum);fogTotal+=fogWeight;
            if(fogDelta<fogClosest){fogClosest=fogDelta;fogFallbackUV=q;}
            }
        }
        }
#endif
    // The sky fallback fetches fog only when the inner tent has no match.
    float4 fogFallback=float4(0,0,0,1);
    [branch]if(fogTotal<=.00001&&!baseLighting&&work.x<.5)fogFallback=tex2Dlod(fogInput,float4(fogFallbackUV,0,0));
    float4 fog=baseLighting?float4(0,0,0,1):fogTotal>.00001?fogSum*(1/fogTotal):fogFallback;
#ifdef NORTHLIGHT_DRY_COMBINED_TENT
    float3 fallbackBase=fallbackAOAndBase.xyz;float fallbackAO=fallbackAOAndBase.w;
#else
    float4 fallbackLight=0;float3 fallbackBase=0;float fallbackAO=1;
    [branch]if(relight&&total<.02&&closest<1e20){
        [branch]if(bottom)fallbackLight=tex2Dlod(WaterBounce,float4(fallbackUV,0,0));
        else{
            fallbackLight=noLighting?0:tex2Dlod(LightingBuffer,float4(fallbackUV,0,0));
            if(prelit)fallbackLight=tex2Dlod(PrelitDaylight,float4(fallbackUV,0,0));
            fallbackBase=noLighting?0:tex2Dlod(BaselineLighting,float4(fallbackUV,0,0)).rgb;
            fallbackAO=tex2Dlod(AmbientOcclusion,float4(fallbackUV,0,0)).a;
        }
    }
#endif
    // Native distance fog is already in Scene. AO belongs to its transported
    // surface term, never to atmospheric radiance in front of that surface.
    // Unknown fog is the identity. The same split also bounds relighting below.
    if(waterLight&&closest>=1e20)relight=false;
    ao=relight&&!bottom?(total<.02?fallbackAO:ao/total):1;
    float3 fogPart=min((1-legacyT)*LegacyFogColor.rgb,original.rgb);
    float3 surfaceForLighting=0;
    if(hdrMode){
        // Lighting buffers are relative irradiance coefficients. Infer the
        // effective albedo from linear transported RGB, preserving the native
        // fog contribution instead of treating fog as a reflective material.
        float3 nativeLinear=worldHdrDecode(original.rgb);
        float3 surfaceLinear=nativeLinear;
        [branch]if(!baseLighting||CompositeWork.w<.5)
            surfaceLinear=worldHdrDecode(max(original.rgb-fogPart,0));
        surfaceForLighting=surfaceLinear*ao;
        float3 baseLinear=nativeLinear;
        // Match HdrDecodeWorld's raw clear-depth test. The horizon occupies
        // .94..1 and must retain native geometry even outside the world band.
        // Base depth threshold: 0 = full texture, 1 = sky only, 2 = use
        // nativeLinear everywhere (encoded FP16 without a separate sky).
        [branch]if(rawDepth>(MaterialOcclusionInfo.z-1.0/16777216.0))
            baseLinear=tex2Dlod(HdrLinearBase,float4(uv,0,0)).rgb;
        fogPart=(nativeLinear-surfaceLinear)*baseLinear/max(nativeLinear,.000001);
        nativeColor=baseLinear;
        original.rgb=mad(max(baseLinear-fogPart,0),ao,fogPart);
    }else{
        // The signed lighting buffer contains relative irradiance in both modes.
        // Recover the linear surface before applying AO, removal and bounce.
        nativeColor=worldHdrDecode(original.rgb);
        float3 surfaceLinear=worldHdrDecode(original.rgb-fogPart);
        fogPart=nativeColor-surfaceLinear;
        surfaceForLighting=surfaceLinear*ao;
        original.rgb=surfaceForLighting+fogPart;
    }
    float3 color=original.rgb;
    if(relight){
        // Thin receivers whose depth matches none of the four texels keep the
        // nearest-depth texel instead of losing their shadow and GI entirely.
#ifdef NORTHLIGHT_DRY_COMBINED_TENT
        if(total<.02){bounce=fallbackLight.rgb;local=fallbackLocal;shadow=fallbackLight.a;baseline=fallbackBase;total=1;}
#else
        if(total<.02){bounce=fallbackLight.rgb;[branch]if(!baseLighting&&work.y<.5)local=tex2Dlod(CurrentLocalLighting,float4(fallbackUV,0,0)).rgb;shadow=fallbackLight.a;baseline=fallbackBase;total=1;}
#endif
        float inverseWeight=1/total; // The fallback above sets total to one when it is below .02.
        bounce*=inverseWeight*(prelit&&!bottom?PrelitDaylightInfo.x:1);shadow*=inverseWeight;

        // The framebuffer already contains atmospheric fog. Relight only the
        // transported surface term: do not infer material albedo from fog RGB.
        float3 oldLight=prelit?bakedLightingReference(AmbientLight.rgb,LegacyDirect.rgb,LegacyDirection.z):
            max(baseline*inverseWeight,.15);
        if(probeLamps){
            // The baseline describes outdoor light. Inside a WMO its RGB is
            // unsuitable for white-balancing the captured surface.
            float referenceLuma=dot(worldHdrDecode(oldLight),float3(.2126,.7152,.0722));
            float3 albedo=boundedAlbedo(worldHdrDecode(sourceColor),referenceLuma.xxx,1);
            return float4(worldHdrEncode(albedo*(bounce+local*inverseWeight)),original.a);
        }
        float3 transported=hdrMode?max(original.rgb-fogPart,0):surfaceForLighting;
        // A room-bank receiver has no regional directional light in its native
        // base. Including that light in the divisor suppresses lamp contrast.
        float3 ambientBase=min(oldLight,max(AmbientLight.rgb,.15));
        float3 materialLight=prelit&&PrelitDaylightInfo.z>.5?ambientBase:oldLight;
        if(bottom){
            // Only the transmitted colour receives diffuse light. The original
            // already contains reflections, foam, lamp glints and surface fog.
            float4 body=tex2Dlod(WaterDiffuse,float4(uv,0,0));
            transported=min(transported,worldHdrDecode(body.rgb))*body.a;
            surfaceForLighting=transported;
            materialLight=max(AmbientLight.rgb,.15);
        }
        float3 albedoT=boundedAlbedo(surfaceForLighting,materialLight,legacyT);
        // Prelit RGB retains authored illumination at zero GI blend. Resident
        // probes attenuate that layer and add bounce independently of daylight.
        // As for local lamps, native transported RGB supplies a bounded material
        // estimate; this is not an extraction of the original diffuse texture.
        if((prelit||bottom)&&!hdrMode){
            // The prelit buffer adds light on top of already lit SDR colours.
            // Leave low contributions linear and compress highlights together
            // before any one channel hits the display limit.
            float3 room=max(1-original.rgb,.00001);
            float3 available=room/max(2*albedoT*bounce,room);
            float shoulder=min(available.r,min(available.g,available.b));
            bounce*=shoulder*(2-shoulder);
        }
        color=mad(albedoT,bounce,original.rgb);
        // A room override can replace the outdoor light bank entirely.
        // Its ambient fraction is already known. Do not dilute it again
        // using the sun above the roof. Local lighting is added below.
        float ambientShare=ambientLightingShare(AmbientLight.rgb,oldLight);
        if(bottom)color=mad(-saturate(shadow)*WaterResponse.x,transported,color);
        else if(prelit){
            // Preserve the directional part of conventional baked lighting.
            ambientShare=lerp(ambientShare,1,PrelitDaylightInfo.w);
            color=mad(-saturate(shadow)*PrelitDaylightInfo.x*(1-PrelitDaylightInfo.y)*ambientShare,transported,color);
        }
        // Bound combined GI/shadow darkening relative to the existing surface;
        // this preserves black and does not introduce an absolute exposure floor.
        // Prelit daylight and bounce are additive and its ambient subtraction
        // is already bounded above. Only signed outdoor correction needs this.
        if(!prelit&&!bottom){
            // GI can replace the entire ambient share. The native directional
            // share keeps its own removal limit, including when GI is enabled.
            float limit=lerp(directRemovalLimit(),shadowRemovalLimit(),ambientShare);
            color=max(color,mad(-limit,transported,original.rgb));
        }
        // Bound shadow/GI removal before adding current local radiance, so a
        // darkening floor cannot swallow a weaker overlapping lamp channel.
        // Compress the final, shadowed lamp sum once in SDR, preserving hue.
        // HDR radiance remains available to the tone mapper and bloom.
        if(!baseLighting){
        float3 localAdd=max(albedoT*(local*inverseWeight),0);
        // A dark native surface is not a cap on incoming lamp radiance. HDR
        // retains it for the tone mapper; SDR uses its remaining display room.
        float3 localRoom=max(1-color,0);
        float3 localRatio=localAdd/max(localRoom,.00001);
        float localScale=1/(1+max(localRatio.r,max(localRatio.g,localRatio.b)));
        color+=hdrMode?localAdd:min(localAdd*localScale,localRoom);
        }
        // NightBrightness: gives back a share of the art layer's darker night ambient (x .82 x cool tint) as light: albedoT times
        // share x ambient x (1/factor-1), the per-frame product computed on the CPU (night_floor.h nightAmbient). Added like
        // light, so shadows, GI and lamps keep their contrast. 0 = off (bit-identical).
        if(!prelit&&!bottom)color=mad(albedoT,GridOrigin.rgb,color);
        if(PassInfo.z==1)color=shadow.xxx;
        if(PassInfo.z==2)color=max(AmbientLight.rgb+bounce,0);
    }
    color=applyRidgeAtmosphere(color,fogPart,centerUV,centerUV,rawDepth,liquid,CompositeWork.z,HorizonHaze.rgb,ridgeAtmosphere);
    // The captured scene already contains legacy distance fog. Local integrated
    // radiance lies IN FRONT of that background, including sky/fogged terrain.
    // Endpoint legacyT must not extinguish scattering produced near the camera.
    // Retain fogPart only for safe surface relighting above; never de-fog/divide.
    // Horizon haze extinguishes the far scene (including the depth-occluded
    // sun/moon disc) BEFORE the local scattering is added in front of it.
    float coverageTransmission=1;float3 receiverTransmission=1;
    [branch]if(min(EffectCoverageInfo.x,1-PassInfo.z)>.5)receiverTransmission=effectWeight(uv,tex2D(Scene,uv).rgb,hdrMode,coverageTransmission);
    effect=1-receiverTransmission;
    color*=receiverTransmission;
    if(PassInfo.z<.5){
        float3 hazed=ridgeAtmosphere?color:horizonHaze(color,centerUV,viewZ,d>=.99999&&liquid<=0,true,coverageTransmission);
        color=mad(hazed,fog.a,fog.rgb*coverageTransmission);
    }
    if(PassInfo.z==3)color=fog.rgb;
    // Native emission is preserved separately; atmospheric in-scattering
    // depends only on alpha coverage, never on the emitted RGB fraction.
    color=mad(nativeColor,effect,color);
    // Dither before the 8-bit target rounds: haze and night air vary only with view elevation and would band into
    // horizontal lines. VPOS is the integer pixel; +.5 texel hits the POINT texel centre.
    if(hdrMode)return float4(max(color,0),original.a);
    if(PassInfo.z<.5){
        color=worldHdrEncode(color);
        float3 bloom=tex2D(AmbientOcclusion,uv).rgb;
        color=mad(bloom,1-saturate(color),color);
    }
    return float4(max(color+tex2D(DitherNoise,mad(pixel,1.0/64,.5/64)).rgb,0),original.a);
}

float4 worldComposite(float2 uv,float2 pixel,bool surfaceLighting,bool hdrMode,sampler2D fogInput,out float3 effect,bool prelit=false,bool baseLighting=false,bool depthFromScene=true,bool noLighting=false) {float4 receiver;float3 source;return worldCompositeInputs(uv,pixel,surfaceLighting,hdrMode,fogInput,effect,receiver,source,prelit,baseLighting,depthFromScene,noLighting);}
float4 WorldComposite(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {float3 effect;return worldComposite(uv,pixel,true,false,FogBuffer,effect);}
// The fog filter has already bound the current R32F distance on s15. Keep
// full-resolution receiver and water tests on their original depth inputs.
float4 WorldCompositeDistance(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
    float3 effect;
    return worldComposite(uv,pixel,true,false,FogBuffer,effect,false,false,false);
}
float4 WorldProbeLamps(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
    float3 effect,source;float4 receiver;
    return worldCompositeInputs(uv,pixel,true,false,FogBuffer,effect,receiver,source,false,false,true,false,true);
}
// Self-lit M2 receivers keep their native radiance under the same atmosphere.
// Selected with the existing depth-stencil; no additional image or geometry replay.
float4 WorldUnlitComposite(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {float3 effect;return worldComposite(uv,pixel,false,false,FogBuffer,effect);}
float4 WorldCompositeHdr(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {float3 effect;return worldComposite(uv,pixel,true,true,FogBuffer,effect);}
// With no volume/local buffers, retain AO and the same colour-guided light
// upsample. Native fog, weather haze and coverage still use their normal path.
float4 WorldBaseCompositeHdr(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {float3 effect;return worldComposite(uv,pixel,true,true,FogBuffer,effect,false,true);}
// No lighting producer: its two inputs are proven zero, while AO and night lift remain unchanged.
float4 WorldAOCompositeHdr(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {float3 effect;return worldComposite(uv,pixel,true,true,FogBuffer,effect,false,true,true,true);}
float4 WorldUnlitCompositeHdr(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {float3 effect;return worldComposite(uv,pixel,false,true,FogBuffer,effect);}
float4 WorldPrelitComposite(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {float3 effect;return worldComposite(uv,pixel,true,false,FogBuffer,effect,true);}
float4 WorldPrelitCompositeDistance(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
    float3 effect;
    return worldComposite(uv,pixel,true,false,FogBuffer,effect,true,false,false);
}
float4 WorldPrelitCompositeHdr(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {float3 effect;return worldComposite(uv,pixel,true,true,FogBuffer,effect,true);}

// c116..153 are owned by imported Forever fog.
float4 MaterialResponse : register(c154); // wet stone, ice, snow, signed foliage transmission
float moonTerrainSpecular(float4 capture,float distance,float3 position,float3 normal,float3 detail){
    if(capture.r>=0||capture.g<0||!materialDepthMatches(capture,distance))return 0;
    float3 eye=-normalize(position);
    float3 light=MaterialDirection[1].xyz;
    float2 across=float2(-light.y,light.x);
    float side=dot(eye.xy,across);
    float height=eye.z-light.z-dot(normal.xy,light.xy);
    float lobe=exp2(-180*side*side-5*height*height)*saturate(-4*dot(eye.xy,light.xy));
    // Static wind ripples in world space. Filter them into a weak sheen at
    // grazing distances where successive crests cover only a few pixels.
    float2 ground=Camera.xy+position.xy;
    float warp=frac(dot(ground,float2(-.068,.15)))-.5;
    float phase=dot(ground,float2(.79,.40))+1.1*warp*(.5-abs(warp));
    float crest=saturate(1-3.6*abs(frac(phase)-.5));
    float surfaceAngle=saturate(dot(normal,eye));
    float resolved=saturate(surfaceAngle*ScreenSize.y/(22*distance));
    float crestWeight=resolved*resolved;
    // Lift partially resolved crests while keeping the grazing fade and near peaks.
    crestWeight*=1+.8*(1-crestWeight);
    float ridge=lerp(.26,.17+1.10*crest*crest,crestWeight);
    float grain=saturate(.88+2*dot(detail-normal,light));
    float grazing=1-.8*surfaceAngle;grazing*=grazing;
    float fade=saturate((MaterialColor[1].w-distance)*.0125);
    return lobe*grazing*ridge*grain*saturate(4*(normal.z-.65))*fade*MaterialDirection[1].w;
}
float3 surfaceLightResponse(float4 capture,float distance,float3 position,float3 normal,float3 detail,float3 occlusion){
    if(!materialDepthMatches(capture,distance))return 0;
    bool terrain=capture.r<0;
    bool structure=capture.g<0;
    if(!terrain&&!structure)return 0;
    float3 eye=-normalize(position);
    float fade=saturate((BumpControl.y-distance)/max(.25*BumpControl.y,1));
    if(terrain&&structure){
        bool moon=MaterialResponse.w<0;
        float3 light=(moon?MaterialDirection[1]:MaterialDirection[0]).xyz;
        float3 color=(moon?MaterialColor[1]:MaterialColor[0]).rgb;
        float back=saturate(-dot(eye,light));
        float edge=1-.65*abs(dot(normal,eye));
        return color*(back*back*edge*fade*abs(MaterialResponse.w)*(moon?occlusion.g:occlusion.r));
    }
    float3 light=MaterialDirection[0].xyz;
    float3 halfVector=normalize(light+eye);
    float power=terrain?24-8*MaterialResponse.y-12*MaterialResponse.z:40+60*MaterialResponse.x;
    float lobe=pow(max(saturate(dot(detail,halfVector)),.00001),power);
    // Ice spreads along the light axis. Snow keeps only a soft response from material relief.
    float side=dot(eye.xy,float2(-light.y,light.x));
    float finish=terrain?(.75-.32*MaterialResponse.z)*lerp(1,exp2(-22*side*side),MaterialResponse.y):(.48+.24*MaterialResponse.x);
    float front=saturate(4*min(dot(normal,light),dot(normal,eye)));
    return MaterialColor[0].rgb*(lobe*front*fade*finish*MaterialDirection[0].w*occlusion.r);
}
// Full-resolution material relighting. The base composition has already handled
// shadows, GI, AO and fog; only the normal-dependent directional difference is
// added here. Both the inferred albedo and atmospheric transmission are bounded.
float4 materialComposite(float2 uv,bool hdrMode,float4 color,float3 effect,bool reuseInputs=false,float4 receiver=0,float3 sharedSource=0,bool solar=false,bool waterLight=false) {
    float2 q=depthUV(uv);float d=reuseInputs?receiver.x:normalizedDepth(q);float z=reuseInputs?receiver.y:viewDistance(d);
    // Use explicit level zero below the early exits. All four scene samplers
    // have mip filtering disabled. Implicit gradients would force the SM3
    // compiler to run the four depth taps even on sky and water pixels.
    [branch]if(d>=.99999||(reuseInputs?receiver.z:waterDistance(q,d))>0||max(BumpControl.x,MaterialOcclusionInfo.x)<=0)return color;
    float occlusionRange=MaterialOcclusionInfo.y>0?MaterialOcclusionInfo.y:BumpControl.y;
    const float specularRange=reuseInputs?0:solar?BumpControl.y:MaterialColor[1].w;
    const bool terrainGlint=!reuseInputs&&z<specularRange;
    // Solar glints already extend to the bump range even when relief is off.
    float detailRange=solar?BumpControl.y:(BumpControl.x>0?max(BumpControl.y,specularRange):specularRange);
    float limit=max(detailRange,MaterialOcclusionInfo.x>0?occlusionRange:0);
    [branch]if(z>=limit)return float4(max(color.rgb,0),color.a);
    float3 v=viewPositionDistance(q,z);
    // Camera-relative derivatives avoid losing sub-centimetre detail at large map coordinates.
    float3 relative=v.x*InverseView[0].xyz+v.y*InverseView[1].xyz+v.z*InverseView[2].xyz;
    // A half-resolution normal may belong to the facade behind this pixel.
    // Keep normal, baseline and visibility on a depth-compatible receiver.
    float2 materialUV=uv;
#ifdef NORTHLIGHT_DRY_COMBINED_TENT
    float2 nearestCell=floor(uv*ScreenSize.zw),normalCell=normalSelection.xy;
    float2 normalUV=(normalCell+.5)/ScreenSize.zw;
    float normalScore=normalSelection.z;
#else
    float2 nearestCell=floor(uv*ScreenSize.zw),normalCell=nearestCell;
    float2 normalUV=uv,base=floor(uv*ScreenSize.zw-.5);float normalScore=1e20;
    [loop]for(int tap=0;tap<4;++tap){
        float row=floor(tap*.5);
        float2 cell=clamp(base+float2(frac(tap*.5)*2,row),0,ScreenSize.zw-1);
        float2 candidate=(cell+.5)/ScreenSize.zw;
        // The combined pass already binds this half-grid's canonical distance.
        float candidateZ=reuseInputs&&!waterLight?tex2Dlod(CurrentDistance,float4(candidate,0,0)).r:viewDistance(normalizedDepth(halfDepthTexelUV(cell)));
        float gap=abs(candidateZ-z);
        // Among compatible receivers retain the nearest pixel, not a depth
        // minimum that would pull a grazing plane toward the camera.
        float2 offset=(candidate-uv)*ScreenSize.zw;
        float score=dot(offset,offset)+(gap>max(.025,z*.0015)?100:0);
        if(score<normalScore){normalScore=score;normalUV=candidate;normalCell=cell;}
    }
#endif
    // A grazing plane can cross the half-resolution depth tolerance every
    // other row. The glint has its own full-resolution terrain/depth proof.
    [branch]if(normalScore>=100&&!terrainGlint)return color;
    if(any(normalCell!=nearestCell))materialUV=normalUV;
    float3 normal=tex2Dlod(NormalBuffer,float4(normalUV,0,0)).xyz;
    float4 material=tex2Dlod(BumpMaterial,float4(q,0,0));
    float3 detail=autoBumpNormal(q,relative,normal,z,InverseView[0].xyz,InverseView[1].xyz,InverseView[2].xyz);
    float3 occlusion=1;
    [branch]if(MaterialOcclusionInfo.x>0&&z<occlusionRange){
        float4 occ=tex2Dlod(MaterialOcclusion,float4(q,0,0));
        bool packed=material.a>1;
        float cover=saturate(material.a);
        float capturedZ=abs(material.b)/max(cover,.001);
        float valid=min(cover,packed?1:occ.a)>.02&&abs(capturedZ-z)<max(.025,z*.0015);
        float fade=saturate((occlusionRange-z)/max(occlusionRange*.25,1));
        float3 value=packed?float3(1,1,mad(material.a,256.0/255,-257.0/255)):saturate(occ.rgb/max(occ.a,.001));
        occlusion=lerp(1,value,valid*fade);
    }
    float3 delta=0;
    [unroll]for(int i=0;i<2;++i)
        delta+=MaterialColor[i].rgb*(saturate(dot(detail,MaterialDirection[i].xyz))*occlusion[i]-saturate(dot(normal,MaterialDirection[i].xyz)));
    float visibility=saturate((tex2Dlod(LightingBuffer,float4(materialUV,0,0)).a*WaterInfo.z-(1-GridInfo.z))/max(GridInfo.z,.001));
    float legacyT=reuseInputs?receiver.w:mad(LegacyFog.w,saturate(pow(max(mad(z*Projection.z,LegacyFog.x,LegacyFog.y),0),LegacyFog.z))-1,1);
    float3 source=reuseInputs?sharedSource:tex2Dlod(MaterialSource,float4(uv,0,0)).rgb;
    float3 surface=worldHdrDecode(source-min((1-legacyT)*LegacyFogColor.rgb,source));
    surface*=tex2Dlod(AmbientOcclusion,float4(uv,0,0)).a;
    float3 albedoT=boundedAlbedo(surface,tex2Dlod(BaselineLighting,float4(materialUV,0,0)).rgb,legacyT);
    float3 cavity=max(AmbientLight.rgb*AmbientLight.w+GridOrigin.rgb,0)*(occlusion.b-1);
    if(!reuseInputs){
        float3 remaining=1;float coverage;
        [branch]if(EffectCoverageInfo.x>.5)remaining=effectWeight(uv,source,hdrMode,coverage);
        effect=saturate(1-remaining);
    }
    float3 transmission=1-effect;
    float3 materialLight=normalScore<100?albedoT*(delta*visibility+cavity):0;
    [branch]if(terrainGlint){
        if(solar)materialLight+=surfaceLightResponse(material,z,relative,normal,detail,occlusion)*(visibility*legacyT);
        else materialLight+=MaterialColor[1].rgb*(moonTerrainSpecular(material,z,relative,normal,detail)*visibility*legacyT*occlusion.g);
    }
    float3 linearColor=(hdrMode?color.rgb:worldHdrDecode(color.rgb))+materialLight*tex2Dlod(MaterialFog,float4(uv,0,0)).a*transmission;
    color.rgb=hdrMode?max(linearColor,0):worldHdrEncode(linearColor);
    return color;
}
float4 MaterialComposite(float2 uv:TEXCOORD0):COLOR0 {return materialComposite(uv,false,tex2D(Scene,uv),0);}
float4 MaterialCompositeHdr(float2 uv:TEXCOORD0):COLOR0 {return materialComposite(uv,true,tex2D(Scene,uv),0);}
float4 MaterialSolarComposite(float2 uv:TEXCOORD0):COLOR0 {
    return materialComposite(uv,false,tex2D(Scene,uv),0,false,0,0,true);
}
float4 MaterialSolarCompositeHdr(float2 uv:TEXCOORD0):COLOR0 {
    return materialComposite(uv,true,tex2D(Scene,uv),0,false,0,0,true);
}
// s4 carries fog while s9 carries material height. Keep the intermediate color
// in registers instead of a full-resolution FP16 store/read between passes.
float4 WorldMaterialCompositeHdr(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
    // Material detail already requires the lighting distance target. Retain its
    // read here to keep this combined SM3 entry below its device slot limit.
    float3 effect,source;float4 receiver;float4 color=worldCompositeInputs(uv,pixel,true,true,MaterialFog,effect,receiver,source,false,false,false);
    return materialComposite(uv,true,color,effect,true,receiver,source);
}

#ifdef NORTHLIGHT_DRY_COMBINED_TENT
float4 WorldDryMaterialCompositeHdr(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
    return WorldMaterialCompositeHdr(uv,pixel);
}
#endif

float4 WorldWaterComposite(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
    float3 effect,source;float4 receiver;
    float4 color=worldCompositeInputs(uv,pixel,true,false,FogBuffer,effect,receiver,source,false,false,true,false,false,false,true);
    return color;
}
float4 WorldWaterCompositeHdr(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
    float3 effect,source;float4 receiver;
    float4 color=worldCompositeInputs(uv,pixel,true,true,FogBuffer,effect,receiver,source,false,false,true,false,false,false,true);
    return color;
}
float4 WorldWaterPrelitComposite(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
    float3 effect,source;float4 receiver;
    float4 color=worldCompositeInputs(uv,pixel,true,false,FogBuffer,effect,receiver,source,true,false,true,false,false,false,true);
    return color;
}
float4 WorldWaterPrelitCompositeHdr(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
    float3 effect,source;float4 receiver;
    float4 color=worldCompositeInputs(uv,pixel,true,true,FogBuffer,effect,receiver,source,true,false,true,false,false,false,true);
    return color;
}
float4 WorldWaterMaterialCompositeHdr(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
    float3 effect,source;float4 receiver;
    float4 color=worldCompositeInputs(uv,pixel,true,true,MaterialFog,effect,receiver,source,false,false,true,false,false,false,true);
    return materialComposite(uv,true,color,effect,true,receiver,source,false,true);
}

float4 WorldRidgeComposite(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
    float3 effect,source;float4 receiver;
    return worldCompositeInputs(uv,pixel,true,false,FogBuffer,effect,receiver,source,false,false,true,false,false,true);
}
float4 WorldRidgeCompositeDistance(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
    float3 effect,source;float4 receiver;
    return worldCompositeInputs(uv,pixel,true,false,FogBuffer,effect,receiver,source,false,false,false,false,false,true);
}
float4 WorldRidgeCompositeHdr(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
    float3 effect,source;float4 receiver;
    return worldCompositeInputs(uv,pixel,true,true,FogBuffer,effect,receiver,source,false,false,true,false,false,true);
}
float4 WorldRidgeMaterialCompositeHdr(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
    float3 effect,source;float4 receiver;
    float4 color=worldCompositeInputs(uv,pixel,true,true,MaterialFog,effect,receiver,source,false,false,false,false,false,true);
    return materialComposite(uv,true,color,effect,true,receiver,source);
}

#ifdef NORTHLIGHT_DRY_COMBINED_TENT
float4 WorldDryRidgeMaterialCompositeHdr(float2 uv:TEXCOORD0,float2 pixel:VPOS):COLOR0 {
    return WorldRidgeMaterialCompositeHdr(uv,pixel);
}
#endif

// Sampled diagnostic only: nine small occlusion queries count a regular grid,
// using the same depth validity and near cutoff as MaterialComposite.
// BumpControl.w selects capture/effect counts (0..5) or scene range coverage (6..8).
float4 MaterialAudit(float2 uv:TEXCOORD0):COLOR0 {
    float2 q=depthUV(uv);float d=normalizedDepth(q);float z=viewDistance(d);
    if(BumpControl.w>5.5){
        clip((d<.99999&&waterDistance(q,d)<=0)?1:-1);
        float limit=BumpControl.w>7.5?MaterialOcclusionInfo.y:BumpControl.w>6.5?BumpControl.y-max(BumpControl.y*.25,1):BumpControl.y;
        clip(z<limit?1:-1);return 0;
    }
    float4 material=tex2Dlod(BumpMaterial,float4(q,0,0));
    bool packed=material.a>1;
    float cover=saturate(material.a);
    float valid=cover>.02&&abs(abs(material.b)/max(cover,.001)-z)<max(.025,z*.0015);
    if(BumpControl.w>3.5){
        clip(cover>.02?1:-1);
        if(BumpControl.w>4.5)clip(valid?-1:1);
        return 0;
    }
    clip((valid&&d<.99999&&waterDistance(q,d)<=0)?1:-1);
    if(BumpControl.w>.5&&BumpControl.w<1.5){
        float3 v=viewPositionDistance(q,z);
        float3 relative=v.x*InverseView[0].xyz+v.y*InverseView[1].xyz+v.z*InverseView[2].xyz;
        float3 normal=tex2Dlod(NormalBuffer,float4(uv,0,0)).xyz;
        float3 detail=autoBumpNormal(q,relative,normal,z,InverseView[0].xyz,InverseView[1].xyz,InverseView[2].xyz);
        clip(length(detail-normal)>.001?1:-1);
    }
    if(BumpControl.w>1.5){
        float occlusionRange=MaterialOcclusionInfo.y>0?MaterialOcclusionInfo.y:BumpControl.y;
        float4 occ=tex2Dlod(MaterialOcclusion,float4(q,0,0));
        float3 value=packed?float3(1,1,mad(material.a,256.0/255,-257.0/255)):saturate(occ.rgb/max(occ.a,.001));
        clip((MaterialOcclusionInfo.x>0&&z<occlusionRange&&(packed||occ.a>.02))?1:-1);
        clip((BumpControl.w<2.5?value.b:min(value.r,value.g))<.999?1:-1);
    }
    return 0;
}

