#include "../src/d3d11/d3d11_world.hlsl"

float4 ShadowQualityFixture(float4 pixel:SV_Position):SV_Target {
    float x=(pixel.x-32)*.12;
    float3 lightClip=float3(x/512,0,.5);
    float3 lampRay=float3(x/128,0,-1)*10;
    float sun=surfaceFilter(SolarNear,lightClip,true,48,0,softShadowFilter());
    float lamp=localVisibilityInRange(int2(0,1),30,lampRay,float3(0,0,1),length(lampRay),softShadowFilter());
    return float4(sun,lamp,1-saturate((1-sun)*shadowParameters().x),1);
}
