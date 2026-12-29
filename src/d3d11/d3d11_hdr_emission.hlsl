Texture2D<float4> beforeDraw:register(t0);
Texture2D<float4> afterDraw:register(t1);
Texture2DMS<float4> beforeSamples:register(t2);
Texture2DMS<float4> afterSamples:register(t3);

#include "../../shaders/world_effects_transfer.hlsl"
#include "../../shaders/hdr_emission.hlsli"
float4 transfer(float4 before,float4 after) {
    // The difference includes the original blend factors, cutouts, sample mask
    // and overlapping primitives. Lift only the additive contribution to light.
    float3 source=max(after.rgb-before.rgb,0);
    if (!any(source>0)) discard;
    float3 light=hdrDecode(source);
    float3 radiance=hdrDecode(before.rgb)+hdrEmitterRadiance(light);
    return float4(source>0?hdrEncode(radiance):after.rgb,after.a);
}
// A captured SRC_ALPHA, ONE group contains sum(rgb * alpha). Unassociate
// the group before decoding and keep the aggregate weight above one for
// overlapping particles.
float4 transferWeighted(float4 before,float4 layer) {
    if (layer.a<=0 && !any(layer.rgb>0)) discard;
    float weight=max(layer.a,0);
    float3 source=clamp(layer.rgb/max(weight,1e-5),0,16);
    float3 light=hdrEmitterRadiance(hdrDecode(source))*weight;
    return float4(light>0?hdrEncode(hdrDecode(before.rgb)+light):before.rgb,weight);
}
float4 HdrWeightedEmission(float4 pos:SV_Position):SV_Target {
    int3 pixel=int3(pos.xy,0);
    return transferWeighted(beforeDraw.Load(pixel),afterDraw.Load(pixel));
}
float4 HdrWeightedEmissionMS(float4 pos:SV_Position,uint sample:SV_SampleIndex):SV_Target {
    int2 pixel=int2(pos.xy);
    return transferWeighted(beforeSamples.Load(pixel,sample),afterSamples.Load(pixel,sample));
}
float4 transferAlpha(float4 before,float4 layer) {
    if (!any(layer>0)) discard;
    const float alpha=saturate(layer.a);
    const float3 unassociated=clamp(layer.rgb/max(alpha,1e-5),0,16);
    const float3 light=hdrDecode(unassociated);
    const float3 emission=alpha>0?hdrEmitterRadiance(light)*alpha:hdrEmitterRadiance(hdrDecode(layer.rgb));
    const float3 radiance=hdrDecode(before.rgb)*(1-alpha)+emission;
    return float4(hdrEncode(radiance),alpha+before.a*(1-alpha));
}
float4 HdrWorldEmission(float4 pos:SV_Position):SV_Target {
    int3 pixel=int3(pos.xy,0);
    return transfer(beforeDraw.Load(pixel),afterDraw.Load(pixel));
}
float4 HdrWorldEmissionMS(float4 pos:SV_Position,uint sample:SV_SampleIndex):SV_Target {
    int2 pixel=int2(pos.xy);
    return transfer(beforeSamples.Load(pixel,sample),afterSamples.Load(pixel,sample));
}
float4 HdrWorldAlphaEmission(float4 pos:SV_Position):SV_Target {
    int3 pixel=int3(pos.xy,0);
    return transferAlpha(beforeDraw.Load(pixel),afterDraw.Load(pixel));
}
float4 HdrWorldAlphaEmissionMS(float4 pos:SV_Position,uint sample:SV_SampleIndex):SV_Target {
    int2 pixel=int2(pos.xy);
    return transferAlpha(beforeSamples.Load(pixel,sample),afterSamples.Load(pixel,sample));
}
