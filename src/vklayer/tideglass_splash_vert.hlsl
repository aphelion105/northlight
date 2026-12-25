#include "rain_rings.hlsli"
// One triangle per native impact. The first row locates the 50 yard field.
[[vk::binding(16, 0)]] cbuffer Splashes { float4 area; float4 drop[255]; }
struct Output { float4 position:SV_Position; float3 ring:TEXCOORD0; };
Output main(uint index:SV_VertexID) {
    Output o;
    float4 d=drop[index/3];
    float2 corner=index%3==0?float2(-1,-1):index%3==1?float2(3,-1):float2(-1,3);
    o.ring=float3(corner*(kRingReach+kRingWidth),d.w/kRingSeconds);
    float2 uv=(d.xy+o.ring.xy-area.xy)*area.z;
    o.position=float4(2*uv-1,0,1);
    return o;
}
