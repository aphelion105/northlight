#include "world_effects.hlsl"

cbuffer LampVolume : register(b1) {
    float4 FogLampPosition[128],FogLampColour[128];
    int4 UnusedStaticCubes[32],UnusedActorCubes[32];
    float4 FogLampExtinction[32];
};

float4 LocalLampFog(float2 uv : TEXCOORD0) : SV_Target {
    uv=halfDepthUV(uv);
    float3 view=viewPositionDistance(uv,fogReceiverDistance(uv,normalizedDepth(uv)));
    float3 ray=view.x*InverseView[0].xyz+view.y*InverseView[1].xyz+view.z*InverseView[2].xyz;
    float distance=min(length(ray),max(FogInfo.w,0));
    ray*=rsqrt(max(dot(ray,ray),1e-12));
    float3 scatter=0;
    [loop] for (uint i=0;i<uint(LocalLightInfo.x);++i) {
        float sigma=FogLampExtinction[i/4][i%4];
        if (sigma<=0) continue;
        float4 lamp=FogLampPosition[i];
        float3 offset=Camera.xyz-lamp.xyz;
        float b=dot(offset,ray),h2=max(dot(offset,offset)-b*b,0);
        float radius2=lamp.w*lamp.w,disc=radius2-h2;
        if (disc<=0) continue;
        float root=sqrt(disc),a=max(-b-root,FogRange.x),z=min(-b+root,distance);
        if (z<=a) continue;
        // Same softened inverse-square integral and closest-point fade as LocalFog.
        float core=max(.75,lamp.w*.06),invH=rsqrt(h2+core*core);
        float boundary=rcp(max(radius2+core*core,.001));
        float integral=max((atanFast((z+b)*invH)-atanFast((a+b)*invH))*invH-(z-a)*boundary,0);
        float fade=smoothstep(0,1,(clamp(-b,a,z)-FogRange.x)*FogRange.y);
        scatter+=FogLampColour[i].rgb*(integral*sigma*fade);
    }
    scatter*=FogRange.z;
    float peak=max(scatter.r,max(scatter.g,scatter.b));
    return float4(scatter*(FogRange.w/max(FogRange.w+peak,1e-6)),0);
}
