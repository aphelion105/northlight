#define DEFERRED_SLIME
#define main UnusedTideglassSlime
#include "water/water_ps.hlsl"
#undef main

Texture2D<float4> regionalLiquidCells;

float4 RegionalSlime(float4 raster:SV_Position):SV_Target {
    float2 pixel=raster.xy-.5;
    float depth=SampleRawDepth(sDepth,pixel);
    float thickness=WaterThickness(pixel,depth);
    if (thickness<=0) discard;
    float viewZ=ViewZ(depth);
    float3 world=WorldPosition(ViewPosition(pixel,viewZ));
    float4 grid=nlRegisters[146];
    int2 cell=int2(floor((grid.x-world.yx)*grid.y))-int2(grid.zw);
    uint width,height;
    regionalLiquidCells.GetDimensions(width,height);
    if (any(cell<0) || any(cell>=int2(width,height))) discard;
    float4 range=regionalLiquidCells.Load(int3(cell,0));
    float ocean=max(range.x-world.z,world.z-range.y);
    float river=max(range.z-world.z,world.z-range.w);
    if (min(ocean,river)>max(.1,viewZ*.001)) discard;
    uint kind=river<ocean?1:0;
    float3 colour=nlRegisters[96+kind].rgb;
    [loop] for (uint i=0;i<16;++i) {
        if (i>=uint(nlRegisters[96].w)) break;
        float4 light=nlRegisters[98+i];
        float4 rgb=nlRegisters[114+16*kind+i];
        colour=lerp(colour,rgb.rgb,saturate((light.w-distance(world,light.xyz))*rgb.w));
    }
    float share=SlimeShare(colour);
    if (nlRegisters[147].x>0) {
        if (share<=.02 || share>=.98) discard;
        return 0;
    }
    if (share<=0) discard;
    return float4(ShadeLiquid(pixel,depth,thickness).rgb,share);
}
