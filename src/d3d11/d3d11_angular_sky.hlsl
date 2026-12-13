#include "../../shaders/world_effects_transfer.hlsl"
struct NativeSkyVertex {
    float4 position:SV_Position;
    float4 colors[2]:COLOR0;
    float4 texcoords[8]:TEXCOORD0;
    float4 fog:FOG0;
    float4 clip0:SV_ClipDistance0;
    float2 clip1:SV_ClipDistance1;
};
cbuffer AngularCamera:register(b0) {
    row_major float4x4 angularInverse;
    float4 angularProjection;
};
struct AngularVertex {NativeSkyVertex native;uint face:SV_RenderTargetArrayIndex;};
[maxvertexcount(18)]
void SkyAngularProject(triangle NativeSkyVertex vertices[3],inout TriangleStream<AngularVertex> output) {
    float3 world[3];
    [unroll] for(uint i=0;i<3;++i) {
        float3 view=float3(vertices[i].position.xy/angularProjection.xy,vertices[i].position.w*angularProjection.z);
        world[i]=mul(float4(view,0),angularInverse).xyz;
    }
    [unroll] for(uint face=0;face<6;++face) {
        [unroll] for(uint j=0;j<3;++j) {
            float3 d=world[j];
            float3 p=face==0?float3(-d.z,d.y,d.x):face==1?float3(d.z,d.y,-d.x):
                face==2?float3(d.x,-d.z,d.y):face==3?float3(d.x,d.z,-d.y):
                face==4?d:float3(-d.x,d.y,-d.z);
            AngularVertex v;v.native=vertices[j];v.face=face;
            v.native.position=float4(p.xy,.5*p.z,p.z);
            v.native.clip0=1;v.native.clip1=1;output.Append(v);
        }
        output.RestartStrip();
    }
}
struct AngularScreen {float2 uv:TEXCOORD0;float4 position:SV_Position;};
struct AngularScreenFace {AngularScreen screen;uint face:SV_RenderTargetArrayIndex;};
[instance(6)] [maxvertexcount(3)]
void SkyAngularFaces(triangle AngularScreen vertices[3],uint face:SV_GSInstanceID,inout TriangleStream<AngularScreenFace> output) {
    [unroll] for(uint i=0;i<3;++i) {AngularScreenFace v;v.screen=vertices[i];v.face=face;output.Append(v);}
}
Texture2DArray<float4> angularNative:register(t0);
cbuffer AngularEmission:register(b1) {float4 angularTwilight;};
float4 SkyAngularRadiance(AngularScreenFace input):SV_Target {
    float4 native=angularNative.Load(int4(input.screen.position.xy,input.face,0));
    float3 value=max(native.rgb,0);
    float3 decoded=hdrDecode(value);
    float3 emission=dot(saturate(native.rgb),float3(.2126,.7152,.0722))*angularTwilight.rgb;
    return float4(max(value,decoded)*angularTwilight.w+emission,native.a);
}
