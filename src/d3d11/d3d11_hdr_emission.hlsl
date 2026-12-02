Texture2D<float4> beforeDraw:register(t0);
Texture2D<float4> afterDraw:register(t1);
Texture2DMS<float4> beforeSamples:register(t2);
Texture2DMS<float4> afterSamples:register(t3);

float3 decode(float3 v) {
    v=max(v,0);
    return lerp(v/12.92,pow((v+.055)/1.055,2.4),step(.04045,v));
}
float3 encode(float3 radiance) {
    return lerp(radiance*12.92,1.055*pow(radiance,1/2.4)-.055,step(.0031308,radiance));
}
float4 transfer(float4 before,float4 after) {
    // The difference includes the original blend factors, cutouts, sample mask
    // and overlapping primitives. Lift only the additive contribution to light.
    float3 source=max(after.rgb-before.rgb,0);
    if (!any(source>0)) discard;
    float3 radiance=decode(before.rgb)+max(source,decode(source));
    return float4(source>0?encode(radiance):after.rgb,after.a);
}
float4 transferAlpha(float4 before,float4 layer) {
    if (!any(layer>0)) discard;
    const float alpha=saturate(layer.a);
    const float3 emission=max(layer.rgb,decode(layer.rgb));
    const float3 radiance=decode(before.rgb)*(1-alpha)+emission;
    return float4(encode(radiance),alpha+before.a*(1-alpha));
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
