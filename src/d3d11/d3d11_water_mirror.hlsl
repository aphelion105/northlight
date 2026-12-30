#include "../../shaders/world_effects_transfer.hlsl"
#define main TideglassWaterPixel
#include "water/water_ps.hlsl"
#undef main
#include "../../tideglass/shaders/reflection_visibility.hlsli"
#include "../water/water_screen_reflection.hlsli"

ByteAddressBuffer reflectionBvh : register(t20);
ByteAddressBuffer actorBvh : register(t21);
ByteAddressBuffer shipModels : register(t22);
static const int MirrorShipRow=102;
#define MIRROR_ACTORS
#include "../water/water_mirror_trace.hlsli"

struct MirrorResult {float4 colour:SV_Target0; float4 hit:SV_Target1;};
float3 mirrorScene(float3 origin,float3 dir,inout float best) {
    float3 color=0,hit;
    bool complete;
    [branch] if (nlRegisters[100].x>0)
        if (traceAuthoredMirror(origin,dir,best,hit,complete)) color=hit;
    [branch] if (nlRegisters[100].z>0)
        if (traceSceneMirror(2,origin,dir,best,hit,complete)) color=hit;
    if (traceShips(origin,dir,best,hit,complete)) color=hit;
    return color;
}
MirrorResult WaterMirror(float4 raster:SV_Position) {
    float2 pixel=min(floor(raster.xy*cViewportPx.zw/cReflectionGrid.xy),cViewportPx.zw-1);
    float depth=SampleRawDepth(sDepth,pixel);
    float thickness=WaterThickness(pixel,depth);
    if (thickness<=0) discard;
    LiquidSurface surface=SurfaceAt(pixel,depth,thickness);
    float3 origin,dir;
    reflectionRay(pixel,surface,origin,dir);
    float reach=nlRegisters[100].y,best=reach;
    float3 color=mirrorScene(origin,dir,best);
    MirrorResult result;
    float2 screenPixel; float nativeDistance;
    if (visibleReflection(origin,dir,surface.baseNormal,best,screenPixel,nativeDistance,true)) {
        result.colour=float4(tex2Dlod(sSceneBefore,float4((screenPixel+.5)*cTexelGrid.xy,0,0)).rgb,1)
                      * ReflectionVisibility(surface,nativeDistance);
        result.hit=float4(3,nativeDistance,0,surface.world.z);
        return result;
    }
    if (best>=reach) discard;
    bool onScreen;
    if (reflectionScenePixel(origin+best*dir,screenPixel,onScreen))
        color=tex2Dlod(sSceneBefore,float4((screenPixel+.5)*cTexelGrid.xy,0,0)).rgb;
    else
        color=foggedReflection(color,surface,best);
    result.colour=float4(color,1)*ReflectionVisibility(surface,best);
    result.hit=float4(3,best,0,surface.world.z);
    return result;
}

// Reconstruct reduced reflections at full-resolution wet pixels. A dry bank
// outside the receiver carries no weight. Missing scenery over water does.
float4 WaterMirrorShore(float4 raster:SV_Position):SV_Target {
    float2 pixel=raster.xy-.5;
    if (WaterThickness(pixel,SampleRawDepth(sDepth,pixel))<=0) return 0;
    float2 at=TexturePixelFromScreen(pixel,cReflectionGrid.xy);
    float2 base=floor(at),f=frac(at);
    float4 colour=0;
    float weight=0;
    [unroll] for (int k=0;k<4;++k) {
        float2 offset=float2(k&1,k>>1);
        float2 tapPixel=clamp(base+offset,0,cReflectionGrid.xy-1);
        float2 uv=(tapPixel+.5)/cReflectionGrid.xy;
        float4 value=tex2Dlod(sReflection,float4(uv,0,0));
        float2 guidePixel=floor(uv*cViewportPx.zw);
        float raw=SampleRawDepth(sOpaqueDepth,guidePixel);
        bool dry=value.a==0 && raw>0 && !IsTrueSky(raw) && !BeyondFarClip(raw) && SampleRawDepth(sDepth,guidePixel)>=raw;
        float2 share=lerp(1-f,f,offset);
        float tapWeight=dry?0:share.x*share.y;
        colour+=value*tapWeight;weight+=tapWeight;
    }
    return colour/max(weight,1e-5);
}

// The underside samples an image from the camera reflected in the water plane.
// Its depth is the full [0,1] D3D projection of the reflected object.
MirrorResult UnderwaterMirror(float4 raster:SV_Position) {
    float2 pixel=raster.xy*cViewportPx.zw/nlRegisters[65].zw-.5;
    float3 view=ViewPosition(pixel,1);
    float3 dir=normalize(view.x*cViewToWorld0.xyz+view.y*cViewToWorld1.xyz+view.z*cViewToWorld2.xyz);
    float plane=nlRegisters[65].y;
    float3 eye=cViewToWorld3.xyz;
    float t=(plane-eye.z)/max(dir.z,.00001);
    if (dir.z<=.00001 || t<0 || t>=nlRegisters[100].y) discard;
    float3 origin=eye+t*dir;
    dir.z=-dir.z;
    origin+=.025*dir;
    float reach=nlRegisters[100].y-t,best=reach;
    float3 color=mirrorScene(origin,dir,best);
    float2 samplePixel;float nativeDistance;
    float3 object=origin+best*dir;
    if (visibleReflection(origin,dir,float3(0,0,-1),best,samplePixel,nativeDistance,false)) {
        float raw=SampleRawDepth(sOpaqueDepth,samplePixel);
        object=WorldPosition(ViewPosition(samplePixel,ViewZ(raw)));
        color=tex2Dlod(sSceneBefore,float4((samplePixel+.5)*cTexelGrid.xy,0,0)).rgb;
    } else if (best>=reach) discard;
    object.z=2*plane-object.z;
    float virtualZ=WorldToView(object).z;
    if (virtualZ<=0) discard;
    float depth=nlRegisters[66].x+nlRegisters[66].y/virtualZ;
    if (depth<=0 || depth>=1) discard;
    MirrorResult output;
    output.colour=float4(color,1);output.hit=depth.xxxx;
    return output;
}
