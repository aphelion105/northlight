#include "water/rain_rings.hlsli"
// Rain::RealizePacket publishes three PCT vertices per particle, with the
// landing position and start/end times repeated. Expand that triangle around
// the landing position for the full 1.6 s life of the Tideglass ring.
cbuffer Rings:register(b0) {float4 area; float4 clock; float4 bedArea;}
Texture2D<float4> ringBed:register(t0);
Texture2D<float4> ringLevel:register(t1);
SamplerState ringSampler:register(s0);
struct RingOutput {float4 position:SV_Position;float2 away:TEXCOORD0;nointerpolation float phase:TEXCOORD1;};
RingOutput WaterRingVertex(float3 landed:POSITION,float2 times:TEXCOORD0,uint i:SV_VertexID) {
    RingOutput o;
    float2 corner=i%3==0?float2(-1,-1):i%3==1?float2(3,-1):float2(-1,3);
    o.away=corner*(kRingReach+kRingWidth);
    o.phase=(clock.x-times.x)/kRingSeconds;
    float2 uv=(landed.xy+o.away-area.xy)*area.z;
    o.position=float4(2*uv.x-1,1-2*uv.y,0,1);
    float2 bedUv=(landed.xy-bedArea.xy)*bedArea.z;
    float4 bed=ringBed.SampleLevel(ringSampler,saturate(bedUv),0);
    float2 level=ringLevel.Load(int3(0,0,0)).rg;
    if (bedArea.w>.5 && all(bedUv>=0) && all(bedUv<1) && bed.a>.99) level=float2(bed.b,1);
    float2 toEye=landed.xy-(area.xy+float2(.5,.5)/area.z);
    float pick=frac(sin(dot(landed.xy,float2(12.9898,78.233)))*43758.5453);
    if (times.y<times.x || o.phase<0 || o.phase>=1 || pick>=clock.y || dot(toEye,toEye)>area.w*area.w ||
        (level.y>.5 && abs(landed.z-level.x)>.75)) o.position=float4(-3,-3,0,1);
    return o;
}
float2 WaterRingPixel(RingOutput input):SV_Target {return Ring(input.away,input.phase);}
