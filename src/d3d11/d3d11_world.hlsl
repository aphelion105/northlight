#include "world_effects.hlsl"
cbuffer NorthlightLamps : register(b1) {
    float4 LampPosition[128]; float4 LampColour[128]; int4 LampCubes[32]; int4 ActorLampCubes[32];
};
TextureCubeArray<float> LampShadow : register(t17);
TextureCubeArray<float> ActorLampShadow : register(t18);
Texture2D<float> FineActorVisibility : register(t19);
Texture2D<float> PrelitReceiver : register(t20);
Texture2DMS<float> PrelitReceiverSamples : register(t21);
SamplerComparisonState LampCompare : register(s11);
Texture2D<float4> FogResult : register(t16);
SamplerState SmoothFog : register(s15);
sampler2D SurfaceCloudField : register(s12);

bool protectedReceiver(float2 uv) {
    // D3D11 receiver mask and diagnostic mode share c255. The actor map owns c72.
    const uint mode=uint(nlRegisters[255].x);
    int2 pixel=int2(floor(uv/ImageClip.xy));
    if (mode==1) return PrelitReceiver.Load(int3(pixel,0))>.5;
    if (mode>1) {
        [loop] for (uint sample=0;sample<mode;++sample)
            if (PrelitReceiverSamples.Load(pixel,sample)<=.5) return false;
        return true;
    }
    return false;
}

float4 HorizonComposite(float2 uv : TEXCOORD0) : SV_Target {
    float4 color = tex2Dlod(Scene, float4(uv, 0, 0));
    float d = normalizedDepth(uv);
    // world_view.hlsl reconstructs D3D9 integer raster positions from texture coordinates.
    float2 center=uv+.5*ImageClip.xy;
    float3 lit=worldHdrDecode(color.rgb);
    float visibility=1;
    const bool prelit=protectedReceiver(uv);
    if (nlRegisters[255].y>.5) {
        if (!prelit) discard;
        return 0;
    }
    if (!prelit && GridInfo.w>.5 && d<.99999) {
        float4 n=tex2Dlod(NormalBuffer,float4(uv,0,0));
        float3 position=worldPosition(center,d);
        float4 probe=probeIrradiance(position+n.xyz*.25,n.xyz,false);
        float3 ambient=max(AmbientLight.rgb,0);
        float3 delta=probe.rgb*(max(1+GIResponse.y,0)/3.14159265)-ambient;
        delta=min(delta,0)+max(delta,0)*saturate(n.w);
        float3 baseline=max(.15,ambient+DirectLight.rgb*saturate(dot(n.xyz,SunDirection.xyz)));
        float fog=LegacyFog.w>0?pow(saturate(viewDistance(d)*LegacyFog.x+LegacyFog.y),max(.01,LegacyFog.z)):1;
        lit*=1+clamp(delta*GridInfo.y/baseline,-1,4)*probe.a*fog;
    }
    if (!prelit && (DirectLight.w>.5 || MoonCloudLayer.x>0) && d<.99999) {
        float4 normal=tex2Dlod(NormalBuffer,float4(uv,0,0));
        float3 position=worldPosition(center,d);
        float facing=saturate(dot(normal.xyz,SunDirection.xyz));
        float geometry=DirectLight.w>.5?directionalShadowFiltered(position+.08*normal.xyz,normal.xyz,1,true):1;
        if (nlRegisters[72].x>.5) geometry=min(geometry,FineActorVisibility.SampleLevel(SmoothFog,uv,0));
        float cloud=moonCloudVisibility(position,SurfaceCloudField);
        visibility=geometry*cloud;
        float3 direct=max(DirectLight.rgb,0)*facing;
        float3 share=direct/max(direct+AmbientLight.rgb,.15);
        float fog=LegacyFog.w>0?pow(saturate(viewDistance(d)*LegacyFog.x+LegacyFog.y),max(.01,LegacyFog.z)):1;
        float occlusion=1-(1-GridInfo.z*(1-geometry))*cloud;
        lit*=1-min(directRemovalLimit(),share*occlusion)*fog;
    }
    if (LocalLightInfo.x>0 && d<.99999) {
        float3 position=worldPosition(center,d),n=tex2Dlod(NormalBuffer,float4(uv,0,0)).xyz;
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
            int cube=LampCubes[uint(i)>>2][uint(i)&3];
            int actorCube=ActorLampCubes[uint(i)>>2][uint(i)&3];
            if ((cube>0 || actorCube>0) && attenuation>0) {
                float3 ray=-delta+n*.05;
                float major=max(abs(ray.x),max(abs(ray.y),abs(ray.z)));
                if (major>.1) {
                    float farZ=LampPosition[i].w;
                    float reference=farZ/(farZ-.1)*(1-.1/major);
                    float visible=cube>0?LampShadow.SampleCmpLevelZero(LampCompare,float4(ray,cube-1),reference):1;
                    if (actorCube>0) visible=min(visible,ActorLampShadow.SampleCmpLevelZero(LampCompare,float4(ray,actorCube-1),reference));
                    attenuation*=visible;
                }
            }
            incident+=LampColour[i].rgb*attenuation*(LampColour[i].w<0?1:1-LocalLightInfo.z*visibility);
        }
        float3 baseline=max(.15,AmbientLight.rgb+DirectLight.rgb*saturate(dot(n,SunDirection.xyz)));
        float fog=LegacyFog.w>0?pow(saturate(viewDistance(d)*LegacyFog.x+LegacyFog.y),max(.01,LegacyFog.z)):1;
        lit+=worldHdrDecode(color.rgb)*incident*(LocalLightInfo.y*fog)/baseline;
    }
    if (!prelit && d<.99999 && any(GridOrigin.rgb>0)) {
        float3 n=tex2Dlod(NormalBuffer,float4(uv,0,0)).xyz;
        float3 baseline=max(.15,AmbientLight.rgb+DirectLight.rgb*saturate(dot(n,SunDirection.xyz)));
        float fog=LegacyFog.w>0?pow(saturate(viewDistance(d)*LegacyFog.x+LegacyFog.y),max(.01,LegacyFog.z)):1;
        lit=mad(boundedAlbedo(worldHdrDecode(color.rgb),baseline,fog),GridOrigin.rgb,lit);
    }
    if (FogInfo.x>.5) {
        float4 medium=FogResult.SampleLevel(SmoothFog,uv,0);
        lit=lit*medium.a+medium.rgb;
    }
    lit=horizonHaze(lit,center,viewDistance(d),d>=.99999,true,1);
    return float4(worldHdrEncode(lit), color.a);
}
