struct MarkerVertex {
    float4 position:SV_Position;
    float4 colors[2]:COLOR0;
    float4 texcoords[8]:TEXCOORD0;
    float4 fog:FOG0;
    float4 clip0:SV_ClipDistance0;
    float2 clip1:SV_ClipDistance1;
};

[maxvertexcount(3)]
void QuestMarkerFog(triangle MarkerVertex vertices[3],inout TriangleStream<MarkerVertex> output) {
    [unroll] for (uint i=0;i<3;++i) {
        MarkerVertex vertex=vertices[i];
        vertex.fog=1;
        output.Append(vertex);
    }
}

Texture2D<float4> markerOriginal:register(t24);
Texture2D<float4> markerMask:register(t25);
Texture2DMS<float4> markerOriginalMS:register(t24);
Texture2DMS<float4> markerMaskMS:register(t25);

float4 QuestMarkerRestore(float4 position:SV_Position):SV_Target {
    const int3 pixel=int3(int2(position.xy),0);
    if (markerMask.Load(pixel).a>=0) discard;
    return markerOriginal.Load(pixel);
}

float4 QuestMarkerRestoreMS(float4 position:SV_Position,uint sample:SV_SampleIndex):SV_Target {
    const int2 pixel=int2(position.xy);
    if (markerMaskMS.Load(pixel,sample).a>=0) discard;
    return markerOriginalMS.Load(pixel,sample);
}
