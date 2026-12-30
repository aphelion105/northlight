#include "material_highlights.hlsli"

float3 celestialSurfaceSpecular(float distance,float3 position,float3 normal,float3 detail,float2 material) {
    float3 eye=-normalize(position);
    if (nlRegisters[199].w>0) {
        if (distance>=nlRegisters[201].w) return 0;
        float3 light=nlRegisters[199].xyz;
        bool terrain=material.x==1;
        float3 finishInfo=nlRegisters[203].xyz;
        float lobe=surfaceWeatherPositiveLobe(eye,normal,detail,light,distance,nlRegisters[201].w,
                                                terrain,finishInfo.x,finishInfo.y,finishInfo.z);
        return nlRegisters[201].rgb*(lobe*nlRegisters[199].w*material.y);
    }
    if (material.x!=1 || nlRegisters[200].w<=0 || distance>=nlRegisters[202].w) return 0;
    float3 light=nlRegisters[200].xyz;
    float lobe=surfaceMoonLobe(eye,normal,detail,light,distance,nlRegisters[202].w,
                              InverseView[3].xy+position.xy,ScreenSize.y);
    return nlRegisters[202].rgb*(lobe*nlRegisters[200].w*material.y);
}

float lampSurfaceSpecular(float distance,float3 eye,float3 normal,float3 light,bool rim) {
    return surfaceLampLobe(distance,nlRegisters[201].w,eye,normal,light,rim)*nlRegisters[203].w*nlRegisters[204].w;
}
