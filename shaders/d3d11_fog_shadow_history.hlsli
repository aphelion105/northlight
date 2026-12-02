Texture2D<float> PreviousFogShadow : register(t47);
row_major float4x4 CurrentFogToPrevious : register(c240);
float4 FogHistoryWeight : register(c244);

float fogShadowProjected(float3 current) {
    float visibility=fogCurrentShadowProjected(current);
    [branch] if (FogHistoryWeight.x<=0) return visibility;
    float3 q=affinePoint(current,CurrentFogToPrevious);
    float coverage=fogShadowCoverage(q);
    if (coverage<=0) return visibility;
    float2 fraction;
    float2 first=fogShadowKernel(fogShadowUV(q),fraction);
    uint width,height;
    PreviousFogShadow.GetDimensions(width,height);
    int2 dims=int2(width,height);
    float history=0;
    [unroll] for (int i=0;i<4;++i) {
        int2 bit=int2(i&1,i>>1);
        int2 pixel=clamp(int2(floor(first*dims))+bit,0,dims-1);
        float z=PreviousFogShadow.Load(int3(pixel,0));
        float2 weight=lerp(1-fraction,fraction,bit);
        history+=weight.x*weight.y*step(q.z-PassInfo.x*4,z);
    }
    return lerp(visibility,history,FogHistoryWeight.x*coverage);
}

bool fogPreviousContained(float3 current) {
    if (FogHistoryWeight.x<=0) return true;
    float3 q=affinePoint(current,CurrentFogToPrevious);
    return fogShadowCoverage(q)>=1 && q.z>PassInfo.x*4;
}
