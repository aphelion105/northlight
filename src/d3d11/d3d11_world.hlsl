#include "world_effects.hlsl"
#include "d3d11_surface_specular.hlsl"
cbuffer NorthlightLamps : register(b1) {
    float4 LampPosition[128]; float4 LampColour[128]; int4 LampCubes[32]; int4 ActorLampCubes[32];
    float4 FogExtinctionRows[32]; float4 LampShadowOrigin[128];
};
TextureCubeArray<float> LampShadow : register(t17);
TextureCubeArray<float> ActorLampShadow : register(t18);
Texture2D<float> FineActorVisibility : register(t19);
Texture2D<float4> PrelitReceiver : register(t20);
Texture2DMS<float4> PrelitReceiverSamples : register(t21);
Texture2D<float4> RigidReceiver : register(t22);
Texture2DMS<float4> RigidReceiverSamples : register(t23);
Texture2D<float4> ReceiverNormals : register(t26);
Texture2DMS<float4> ReceiverNormalSamples : register(t27);
Texture2DArray<float4> MenuPointDelta : register(t28);
Texture2DMSArray<float4> MenuPointDeltaSamples : register(t29);
Texture2DMS<float> MenuDepthSamples : register(t30);
SamplerState ShadowPoint : register(s11);
Texture2D<float4> FogResult : register(t16);
SamplerState SmoothFog : register(s15);
sampler2D SurfaceCloudField : register(s12);
bool softShadowFilter() { return ShadowTuning.w<.5 || ShadowTuning.w>1.5; }
float casterCubeDepth(float3 ray,int2 slots) {
    float depth=1;
    if (slots.x>0) depth=LampShadow.SampleLevel(ShadowPoint,float4(ray,slots.x-1),0);
    if (slots.y>0) depth=min(depth,ActorLampShadow.SampleLevel(ShadowPoint,float4(ray,slots.y-1),0));
    return depth;
}
#include "point_shadow_filter.hlsli"
float localVisibilityInRange(int2 slots,float farZ,float3 delta,float3 normal,float distance,bool soft) {
    return pointShadowVisibility(slots,float4(.1,farZ,1.0/256,1),.025,delta,normal,distance,soft,true);
}
#include "d3d11_cascade_filter.hlsli"
#include "d3d11_dual_surface.hlsl"

// Full-resolution opaque depth, resolved to the nearest sample for MSAA.
// Only viewPositionDistance needs the D3D9 half-pixel offset.
float2 nlContactPixel(float3 v) {
    return (.5+float2(.5,-.5)*v.xy*Projection.xy/(v.z*Projection.z))*ScreenSize.xy;
}
float nlContactDistance(float2 pixel) {
    float depth=normalizedDepth((pixel+.5)*ImageClip.xy);
    return depth<.99999?viewDistance(depth):0;
}
#include "contact_shadows.hlsli"

float contactShadow(float visibility,float2 uv,float distance,float3 p,float4 normal,float3 light,uint bank) {
    [branch] if (nlRegisters[205].y<.5 || visibility<=0 || normal.w<=.25 || dot(normal.xyz,light)<=0) return visibility;
    float len2=dot(light,light);
    if (!(len2>.001 && len2<4)) return visibility;
    row_major float4x4 nearMap=float4x4(nlRegisters[bank],nlRegisters[bank+1],nlRegisters[bank+2],nlRegisters[bank+3]);
    row_major float4x4 farMap=float4x4(nlRegisters[bank+4],nlRegisters[bank+5],nlRegisters[bank+6],nlRegisters[bank+7]);
    float3 q=affinePoint(p,nearMap),farQ=affinePoint(p,farMap);
    float coverage=lerp(fogShadowCoverage(q),fogShadowCoverage(farQ),shadowNearBlend(q));
    light*=rsqrt(len2);
    float3 dir=float3(dot(light,InverseView[0].xyz),dot(light,InverseView[1].xyz),dot(light,InverseView[2].xyz));
    float3 start=viewPositionDistance(uv+.5*ImageClip.xy,distance);
    float footprint=distance*2*ImageClip.y/abs(Projection.y);
    return min(visibility,nlContactTrace(start,dir,uv*ScreenSize.xy,ScreenSize.xy,Projection.z,
                                        footprint,dot(normal.xyz,InverseView[2].xyz),coverage));
}

bool protectedReceiver(float2 uv,out float removable) {
    const uint mode=uint(nlRegisters[195].x);
    removable=1;
    if (!mode) return false;
    int2 pixel=int2(floor(uv/ImageClip.xy));
    [loop] for (uint sample=0;sample<mode;++sample) {
        const float4 value=mode==1?PrelitReceiver.Load(int3(pixel,0)):PrelitReceiverSamples.Load(pixel,sample);
        if (value.a<0 || !any(value!=0)) return false;
        float share=GIResponse.z;
        if (nlRegisters[195].z>.5) {
            // The same native replay writes both masks. Its RGB and alpha
            // divide out, leaving only the retained share of a mixed bank.
            const float4 kept=mode==1?RigidReceiver.Load(int3(pixel,0)):RigidReceiverSamples.Load(pixel,sample);
            if (dot(value,kept)<0) share=-1;
            else if (any(kept!=0))
                share=saturate(1-dot(abs(kept),1)/max(1e-7,dot(abs(value),1)));
        }
        removable=min(removable,share);
    }
    return true;
}

float3 menuPointDelta(float2 uv,uint light) {
    int2 pixel=int2(floor(uv/ImageClip.xy));
    uint samples=uint(nlRegisters[197].x);
    if (samples==1) return max(MenuPointDelta.Load(int4(pixel,light,0)).rgb,0);
    float3 first=MenuPointDeltaSamples.Load(int3(pixel,light),0).rgb,sum=first;
    // At mixed-coverage edges a single reconstructed receiver cannot own all samples.
    [loop] for (uint sample=1;sample<samples;++sample) {
        float3 next=MenuPointDeltaSamples.Load(int3(pixel,light),sample).rgb;
        if (any(abs(next-first)>.015)) return 0;
        sum+=next;
    }
    return max(sum/samples,0);
}

float4 capturedNormal(float2 uv,float distance,out float2 material) {
    uint samples=uint(nlRegisters[196].x);
    int2 pixel=int2(floor(uv/ImageClip.xy));
    float4 sum=0;
    material=0;
    const bool deviceDepth=nlRegisters[196].z>.5;
    const float complement=deviceDepth?1-tex2Dlod(Depth,float4(uv,0,0)).r:distance;
    float type=0,shadow=0;
    [loop] for (uint sample=0;sample<samples;++sample) {
        float4 value=samples==1?ReceiverNormals.Load(int3(pixel,0)):ReceiverNormalSamples.Load(pixel,sample);
        float length2=dot(value.xyz,value.xyz);
        const float tolerance=deviceDepth?max(3e-7,complement*.0015):max(.006,distance*.0015);
        if (abs(abs(value.w)-complement)>=tolerance || length2<=.5 || length2>1.5 || value.w*sum.w<0) return 0;
        if (deviceDepth && value.w<0) {
            float scale=sqrt(length2);
            float next=scale<.9?1:scale>1.05?2:0;
            if (sample && type!=next) return 0;
            type=next;
            shadow+=saturate((scale-(type==1?.77:1.10))*20);
        }
        sum+=value;
    }
    if (dot(sum.xyz,sum.xyz)<.5) return 0;
    float3 n=normalize(sum.xyz);
    if (type) material=float2(type,shadow/samples);
    return float4(n.x*InverseView[0].xyz+n.y*InverseView[1].xyz+n.z*InverseView[2].xyz,sign(sum.w));
}

float menuGIConfidence(float2 uv,float distance) {
    if (nlRegisters[198].x<=0) return 1;
    if (nlRegisters[198].y>0) {
        uint width,height,samples;
        MenuDepthSamples.GetDimensions(width,height,samples);
        int2 pixel=int2(floor(uv/ImageClip.xy));
        [loop] for (uint sample=0;sample<samples;++sample) {
            float depth=saturate((MenuDepthSamples.Load(pixel,sample)-Projection.w)*DepthParams.x);
            if (depth>=.99999 || abs(viewDistance(depth)-distance)>max(.025,distance*.0015)) return 0;
        }
    }
    // Thin cutouts can fully cover one pixel while bordering an unrelated depth.
    float2 step=ImageClip.xy;
    float nearJump=max(abs(viewDistance(normalizedDepth(uv-float2(step.x,0)))-distance),
                       abs(viewDistance(normalizedDepth(uv+float2(step.x,0)))-distance));
    nearJump=max(nearJump,max(abs(viewDistance(normalizedDepth(uv-float2(0,step.y)))-distance),
                             abs(viewDistance(normalizedDepth(uv+float2(0,step.y)))-distance)));
    float limit=max(.05,distance*.015);
    return 1-smoothstep(limit,3*limit,nearJump);
}

float4 fogAtReceiver(float2 uv,float distance,bool sky) {
    float2 grid=uv*ScreenSize.zw-.5;
    float2 origin=floor(grid);
    WorldTent tent=worldTent(origin,ScreenSize.zw,frac(grid));
    float invTolerance=rcp(max(.2,distance*.02));
    float4 sum=0;
    float total=0,closest=1e20;
    int2 fallback=0;
    // A sky hole between branches may have no matching depth in the bilinear footprint.
    // The D3D9 world composite then chooses the closest depth in two wider rings.
    [loop] for (int i=0;i<4 || (sky && total<=.00001 && i<12);++i) {
        int ring=i/4;
        float tentWeight=0;
        int2 cell;
        if (!ring) {
            cell=int2(nextWorldTap(tent,tentWeight));
        } else {
            int2 bit=int2(i&1,(i>>1)&1);
            cell=clamp(int2(origin)+bit*(1+2*ring)-ring,0,int2(ScreenSize.zw)-1);
        }
        float sampleZ=viewDistance(normalizedDepth(halfDepthTexelUV(cell)));
        float delta=abs(sampleZ-distance);
        if (delta<closest) {closest=delta;fallback=cell;}
        if (!ring) {
            float weight=tentWeight*exp(-delta*invTolerance);
            sum+=FogResult.Load(int3(cell,0))*weight;
            total+=weight;
        }
    }
    return total>.00001?sum/total:FogResult.Load(int3(fallback,0));
}

float4 HorizonComposite(float2 uv : TEXCOORD0) : SV_Target {
    float4 color = tex2Dlod(Scene, float4(uv, 0, 0));
    const float rawDepth=tex2Dlod(Depth,float4(uv,0,0)).r;
    float d=saturate((rawDepth-Projection.w)*DepthParams.x);
    // world_view.hlsl reconstructs D3D9 integer raster positions from texture coordinates.
    float2 center=uv+.5*ImageClip.xy;
    float3 lit=worldHdrDecode(color.rgb);
    float visibility=1,lampExposure=1;
    float roomRemoval;
    const bool prelit=protectedReceiver(uv,roomRemoval);
    const bool emissive=prelit && roomRemoval<0;
    if (nlRegisters[195].y>.5) {
        if (!prelit) discard;
        return 0;
    }
    float4 normal=tex2Dlod(NormalBuffer,float4(uv,0,0));
    float2 materialResponse=0;
    const float distance=viewDistance(d);
    float4 captured=d<.99999?capturedNormal(uv,distance,materialResponse):0;
    if (nlRegisters[196].y>0) {
        if (nlRegisters[196].y==1?captured.w<=0:captured.w>=0) discard;
        return 0;
    }
    if (captured.w>0) normal=float4(captured.xyz,1);
    float3 detail=captured.w<0?captured.xyz:normal.xyz;
    if (captured.w<0 && nlRegisters[196].z>.5) {
        // Older material shaders can differentiate ray / z instead of ray * z.
        // The inverse transpose of that mapping (up to scale) is an involution.
        // Only accept the alternative when the independent depth normal agrees.
        float3 ray=viewPositionDistance(center,1);
        float3 direction=ray.x*InverseView[0].xyz+ray.y*InverseView[1].xyz+ray.z*InverseView[2].xyz;
        float3 corrected=normalize(2*dot(detail,direction)*Projection.z*InverseView[2].xyz-detail);
        float alignment=dot(corrected,normal.xyz);
        if (alignment>.75 && alignment>dot(detail,normal.xyz)+.15) detail=corrected;
    }
    const bool dual=nlRegisters[205].x>.5 && d<.99999;
    float2 bodyVisibility=1;
    float3 dualIrradiance=0;
    if (dual) {
        float2 known,cloud;
        float3 position=worldPosition(center,d);
        float2 geometry=dualSurfaceVisibility(position,normal.xyz,uv,known,cloud);
        // Local lights retain the original sun exposure, independent of tiny contact gaps.
        lampExposure=geometry.x*cloud.x;
        geometry.x=contactShadow(geometry.x,uv,distance,position,normal,nlRegisters[206].xyz,208);
        geometry.y=contactShadow(geometry.y,uv,distance,position,normal,nlRegisters[207].xyz,216);
        bodyVisibility=geometry*cloud;
        float2 shadow=1-saturate((1-geometry)*shadowParameters().x);
        dualIrradiance=dualSurfaceIrradiance(detail,cloud*(prelit?shadow*known:lerp(1,shadow,GridInfo.z*(1-saturate(WeatherInfo.z)))));
    }
    if (prelit && !emissive && d<.99999 && (GridInfo.w>.5 || DirectLight.w>.5)) {
        float3 position=worldPosition(center,d);
        float4 response=0;
        if (GridInfo.w>.5 && GIResponse.x>0) worldGIValue(position,normal,false,response,GIResponse.w>.5);
        if (dual) response.rgb+=dualIrradiance;
        else if (DirectLight.w>.5) {
            // Same eligibility as worldLightingValue's separate prelit daylight.
            float3 cover=affinePoint(position,FarMatrix);
            if (max(abs(cover.x),abs(cover.y))<=1 && cover.z>=0 && cover.z<=1) {
                float shadow=mainDirectionalVisibility(position,normal.xyz);
                if (nlRegisters[72].x>.5) shadow=min(shadow,FineActorVisibility.SampleLevel(SmoothFog,uv,0));
                float cloud=moonCloudVisibility(position,SurfaceCloudField);
                lampExposure=shadow*cloud;
                shadow=contactShadow(shadow,uv,distance,position,normal,SunDirection.xyz,7);
                visibility=shadow*cloud;
                shadow=1-saturate((1-shadow)*shadowParameters().x);
                response.rgb+=DirectLight.rgb*saturate(dot(detail,SunDirection.xyz))*shadow*cloud;
            }
        }
        float3 ambient=max(AmbientLight.rgb,0);
        float fog=LegacyFog.w>0?pow(saturate(viewDistance(d)*LegacyFog.x+LegacyFog.y),max(.01,LegacyFog.z)):1;
        float3 transported=worldHdrDecode(max(color.rgb-(1-fog)*LegacyFogColor.rgb,0));
        float3 material=boundedAlbedo(transported,max(.15,ambient),fog);
        lit=mad(material,response.rgb,lit);
        lit-=roomRemoval*saturate(response.a)*transported;
    }
    if (!prelit && GridInfo.w>.5 && d<.99999) {
        float3 position=worldPosition(center,d);
        float4 probe=probeIrradiance(position+normal.xyz*.25,normal.xyz,false,GIResponse.w>.5);
        float3 ambient=max(AmbientLight.rgb,0);
        float3 delta=max((probe.rgb*(max(1+GIResponse.y,0)/3.14159265)-ambient)*GridInfo.y,-ambient);
        delta=min(delta,0)+max(delta,0)*saturate(normal.w);
        delta+=max(ambient+delta,0)*AmbientLight.w;
        float3 baseline=max(.15,ambient+DirectLight.rgb*saturate(dot(normal.xyz,SunDirection.xyz)));
        float fog=LegacyFog.w>0?pow(saturate(viewDistance(d)*LegacyFog.x+LegacyFog.y),max(.01,LegacyFog.z)):1;
        const float confidence=menuGIConfidence(uv,viewDistance(d));
        lit*=1+clamp(delta/baseline,-1,4)*probe.a*fog*confidence;
    }
    if (!prelit && dual) {
        // The native framebuffer owns the original direct light. Replace it
        // once with both independently shadowed sources in linear RGB.
        float3 native=max(DirectLight.rgb,0)*saturate(dot(detail,SunDirection.xyz));
        float3 baseline=max(.15,AmbientLight.rgb+native);
        float fog=LegacyFog.w>0?pow(saturate(distance*LegacyFog.x+LegacyFog.y),max(.01,LegacyFog.z)):1;
        float3 transported=worldHdrDecode(max(color.rgb-(1-fog)*LegacyFogColor.rgb,0));
        float3 correction=boundedAlbedo(transported,baseline,fog)*(dualIrradiance-native);
        lit+=max(correction,-transported*directRemovalLimit());
    } else if (!prelit && (DirectLight.w>.5 || MoonCloudLayer.x>0) && d<.99999) {
        float3 position=worldPosition(center,d);
        float geometry=DirectLight.w>.5?mainDirectionalVisibility(position,normal.xyz):1;
        if (nlRegisters[72].x>.5) geometry=min(geometry,FineActorVisibility.SampleLevel(SmoothFog,uv,0));
        float cloud=moonCloudVisibility(position,SurfaceCloudField);
        lampExposure=geometry*cloud;
        if (DirectLight.w>.5) geometry=contactShadow(geometry,uv,distance,position,normal,SunDirection.xyz,7);
        visibility=geometry*cloud;
        float3 direct=max(DirectLight.rgb,0)*saturate(dot(detail,SunDirection.xyz));
        float3 share=direct/max(direct+AmbientLight.rgb,.15);
        float fog=LegacyFog.w>0?pow(saturate(viewDistance(d)*LegacyFog.x+LegacyFog.y),max(.01,LegacyFog.z)):1;
        float occlusion=1-(1-GridInfo.z*(1-saturate(WeatherInfo.z))*saturate((1-geometry)*shadowParameters().x))*cloud;
        lit*=1-min(directRemovalLimit(),share*occlusion)*fog;
    }
    float3 glint=0,glintEye=0;
    if (materialResponse.x && !emissive) {
        float3 offset=viewPosition(center,d);
        float3 relative=offset.x*InverseView[0].xyz+offset.y*InverseView[1].xyz+offset.z*InverseView[2].xyz;
        glintEye=-normalize(relative);
        float reflectedVisibility=dual?(nlRegisters[199].w>0?bodyVisibility.x:bodyVisibility.y):visibility;
        glint=celestialSurfaceSpecular(distance,relative,normal.xyz,detail,materialResponse)*reflectedVisibility;
    }
    if (!emissive && LocalLightInfo.x>0 && d<.99999) {
        float3 position=worldPosition(center,d),n=detail;
        float3 incident=0;
        [loop] for (int i=0;i<int(LocalLightInfo.x);++i) {
            float3 delta=LampPosition[i].xyz-position;
            float inv=rsqrt(max(dot(delta,delta),.0025));
            float reach=saturate((LampPosition[i].w-1/inv)*LampColour[i].w);
            float energy=reach*reach;
            if (LampColour[i].w<0) {
                float d2=dot(delta,delta),core2=-LampColour[i].w;
                float edge=saturate(1-d2/max(LampPosition[i].w*LampPosition[i].w,.001));
                energy=edge*edge*core2/(d2+core2);
            }
            float attenuation=energy*saturate(dot(n,delta)*inv);
            const bool reflects=materialResponse.x && i+1==int(nlRegisters[204].x);
            int cube=LampCubes[uint(i)>>2][uint(i)&3];
            int actorCube=ActorLampCubes[uint(i)>>2][uint(i)&3];
            float pointVisibility=1;
            if ((cube>0 || actorCube>0) && (attenuation>0 || reflects)) {
                float4 origin=LampShadowOrigin[i];
                float3 ray=origin.w>0 ? position-origin.xyz : -delta;
                float distance=origin.w>0 ? length(ray) : 1/inv;
                if (distance>.1 && distance<LampPosition[i].w)
                    pointVisibility=localVisibilityInRange(int2(cube,actorCube),LampPosition[i].w,ray,normal.xyz,distance,softShadowFilter());
            }
            float lampScale=LampColour[i].w<0?1:1-LocalLightInfo.z*lampExposure;
            incident+=LampColour[i].rgb*(attenuation*pointVisibility*lampScale);
            if (reflects) {
                const bool rim=nlRegisters[204].y>.5 && materialResponse.x==2 && !cube;
                float lobe=lampSurfaceSpecular(distance,glintEye,n,delta*inv,rim);
                glint+=LampColour[i].rgb*(energy*lobe*pointVisibility*lampScale*LocalLightInfo.y);
            }
        }
        float3 baseline=max(.15,AmbientLight.rgb+(prelit?0:DirectLight.rgb*saturate(dot(normal.xyz,SunDirection.xyz))));
        float fog=LegacyFog.w>0?pow(saturate(viewDistance(d)*LegacyFog.x+LegacyFog.y),max(.01,LegacyFog.z)):1;
        if (nlRegisters[205].z>.5) {
            // Fog was blended in encoded colour. Remove its contribution before
            // estimating reflectance, leaving the full lamp sum for HDR grading.
            float3 transported=worldHdrDecode(max(color.rgb-(1-fog)*LegacyFogColor.rgb,0));
            lit+=boundedAlbedo(transported,baseline,fog)*incident*LocalLightInfo.y;
        } else lit+=worldHdrDecode(color.rgb)*incident*(LocalLightInfo.y*fog)/baseline;
    }
    if (nlRegisters[204].z>.5) {
        if (max(glint.r,max(glint.g,glint.b))<=.001) discard;
        return 0;
    }
    if (materialResponse.x) {
        float legacy=LegacyFog.w>0?pow(saturate(distance*LegacyFog.x+LegacyFog.y),max(.01,LegacyFog.z)):1;
        lit+=glint*legacy;
    }
    if (!prelit && d<.99999 && any(GridOrigin.rgb>0)) {
        float3 baseline=max(.15,AmbientLight.rgb+DirectLight.rgb*saturate(dot(normal.xyz,SunDirection.xyz)));
        float fog=LegacyFog.w>0?pow(saturate(viewDistance(d)*LegacyFog.x+LegacyFog.y),max(.01,LegacyFog.z)):1;
        lit=mad(boundedAlbedo(worldHdrDecode(color.rgb),baseline,fog),GridOrigin.rgb,lit);
    }
    const bool menuPointWitness=nlRegisters[197].w>0;
    if (nlRegisters[197].x>0 && d<.99999) {
        float3 receiver=worldPosition(center,d),pointDelta=0;
        [loop] for (uint i=0;i<uint(nlRegisters[197].z);++i) {
            float4 lamp=LampPosition[i];
            float3 ray=receiver-lamp.xyz;
            float distance=length(ray),major=max(abs(ray.x),max(abs(ray.y),abs(ray.z)));
            if (major>.1 && distance<lamp.w) {
                float visibility=localVisibilityInRange(int2(0,i+1),lamp.w,ray,normal.xyz,distance,softShadowFilter());
                pointDelta+=menuPointDelta(uv,i)*(1-visibility);
            }
        }
        const float3 correction=worldHdrDecode(max(color.rgb-pointDelta*nlRegisters[197].y,0))-worldHdrDecode(color.rgb);
        if (menuPointWitness) {
            if (max(abs(correction.r),max(abs(correction.g),abs(correction.b)))<=.001) discard;
            return 0;
        }
        lit+=correction;
    }
    if (menuPointWitness) discard;
    // The local medium lies between the camera and the hazed horizon.
    if (nlRegisters[88].w>0) {
        const float transmission=pow(saturate(distance*LegacyFog.x+LegacyFog.y),max(.01,LegacyFog.z));
        const float3 fogPart=min((1-transmission)*nlRegisters[89].rgb,worldHdrDecode(color.rgb));
        lit=applyRidgeAtmosphere(lit,fogPart,uv,center,rawDepth,0,nlRegisters[88].w,nlRegisters[88].rgb,true);
    } else lit=horizonHaze(lit,center,distance,d>=.99999,true,1);
    if (FogInfo.x>.5) {
        float4 medium=fogAtReceiver(uv,distance,d>=.99999);
        lit=lit*medium.a+medium.rgb;
    }
    return float4(worldHdrEncode(lit), color.a);
}
