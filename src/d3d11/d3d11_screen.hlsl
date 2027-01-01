struct ScreenVertex {
    float2 uv : TEXCOORD0;
    float4 position : SV_Position;
};

ScreenVertex ScreenVS(uint id : SV_VertexID) {
    ScreenVertex v;
    v.uv = float2((id << 1) & 2, id & 2);
    v.position = float4(v.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return v;
}

Texture2DMS<float> multisampledDepth : register(t0);
float NearestDepth(ScreenVertex v) : SV_Target {
    uint width, height, samples;
    multisampledDepth.GetDimensions(width, height, samples);
    float depth = 1;
    for (uint i = 0; i < samples; ++i)
        depth = min(depth, multisampledDepth.Load(int2(v.position.xy), i));
    return depth;
}
Texture2DMS<float4> OriginalSamples : register(t1);
Texture2D<float4> Processed : register(t2);
float4 CompositeSamples(ScreenVertex v,uint sampleIndex:SV_SampleIndex):SV_Target {
    uint width,height,count;
    OriginalSamples.GetDimensions(width,height,count);
    int2 pixel=int2(v.position.xy);
    float3 average=0;
    for (uint i=0;i<count;++i) average+=OriginalSamples.Load(pixel,i).rgb;
    float4 original=OriginalSamples.Load(pixel,sampleIndex);
    average/=count;
    float3 delta=Processed.Load(int3(pixel,0)).rgb-average;
    // Scale darkening so an MSAA edge's dark samples cannot go negative.
    // The sample mean still equals the composited single-sample colour.
    float3 retained=saturate(1+min(delta,0)/max(average,1.e-6));
    return float4(original.rgb*retained+max(delta,0),original.a);
}
float WaterDepth(float4 position:SV_Position):SV_Target { return position.z; }
struct LensVertex {
    float2 uv:TEXCOORD0; float2 delta:TEXCOORD1; float4 flow:TEXCOORD2; float4 state:TEXCOORD3;
};
struct LensOutput {
    LensVertex particle; float4 position:SV_Position;
};
// One strip per particle. Keep CPU corner arithmetic identical to D3D9
// and load the material once per instance in the input assembler.
LensOutput LensVS(float4 a:TEXCOORD0,float4 b:TEXCOORD1,float4 c:TEXCOORD2,float4 d:TEXCOORD3,
                  float4 flow:TEXCOORD4,float4 state:TEXCOORD5,uint id:SV_VertexID) {
    float4 corner=id<2?(id==0?a:b):(id==2?c:d);
    LensOutput v;
    v.position=float4(corner.xy*float2(2,-2)+float2(-1,1),0,1);
    v.particle.uv=corner.xy; v.particle.delta=corner.zw;
    v.particle.flow=flow; v.particle.state=state;
    return v;
}
Texture2DMS<float> LiquidCoverage : register(t3);
Texture2DMS<float> OpaqueCoverage : register(t4);
float4 WaterSamples(ScreenVertex v,uint sampleIndex:SV_SampleIndex):SV_Target {
    int2 pixel=int2(v.position.xy);
    if (LiquidCoverage.Load(pixel,sampleIndex)>=OpaqueCoverage.Load(pixel,sampleIndex)) discard;
    return Processed.Load(int3(pixel,0));
}
