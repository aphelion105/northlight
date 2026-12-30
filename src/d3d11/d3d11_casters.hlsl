#define StaticCasterPS SharedStaticCasterPS
#define StaticCasterOpaquePS SharedStaticCasterOpaquePS
#include "static_shadow_effects.hlsl"
#undef StaticCasterPS
#undef StaticCasterOpaquePS

static const float4 PointOrigin=nlRegisters[7]; // light position, squared inner caster radius
struct CubeVertex { float4 position:SV_Position; float2 uv:TEXCOORD0; float4 emitter:TEXCOORD1; };
CubeVertex PointProject(float3 p:POSITION0,float2 uv:TEXCOORD0) {
    float4 v=float4(p,1);
    CubeVertex o;
    float3 world=float3(dot(v,WorldX),dot(v,WorldY),dot(v,WorldZ));
    o.position=mul(float4(world,1),LightMatrix);
    o.emitter=float4(world-PointOrigin.xyz,PointOrigin.w);
    o.uv=uv;
    return o;
}
void PointSolid(CubeVertex input) { clip(dot(input.emitter.xyz,input.emitter.xyz)-input.emitter.w); }
void PointCutout(CubeVertex input) { PointSolid(input); clip(tex2D(Alpha,input.uv).a-Material.w); }

CasterDepth StaticCasterPS(float4 position:SV_Position,float2 uv:TEXCOORD0,float depth:TEXCOORD1) {
    return SharedStaticCasterPS(uv,depth);
}
CasterDepth StaticCasterOpaquePS(float4 position:SV_Position,float2 uv:TEXCOORD0,float depth:TEXCOORD1) {
    return SharedStaticCasterOpaquePS(depth);
}

CasterOutput ProjectCaster(float3 p:POSITION0,float2 uv:TEXCOORD0) {
    CasterOutput o=StaticCasterVS(p,uv);
    // The shared PCF kernel addresses a shadow map rasterized at D3D9 integer centres.
    o.position.xy+=float2(1,-1)/1024;
    return o;
}
