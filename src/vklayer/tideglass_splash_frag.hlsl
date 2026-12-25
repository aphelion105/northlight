#include "rain_rings.hlsli"
float4 main(float3 ring:TEXCOORD0):SV_Target0 {
    return float4(Ring(ring.xy,ring.z),0,0);
}
