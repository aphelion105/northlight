Texture2D<float> FogActorDepth : register(t0);

float FogActorMin4(float4 pixel : SV_Position) : SV_Target {
    const int2 first=int2(pixel.xy)*4;
    float depth=1;
    [unroll] for (int y=0;y<4;++y) [unroll] for (int x=0;x<4;++x)
        depth=min(depth,FogActorDepth.Load(int3(first+int2(x,y),0)));
    return depth;
}

float FogActorMinGuard(float4 pixel : SV_Position) : SV_Target {
    // Two cells at the intermediate resolution cover eight fine texels.
    const int2 first=int2(pixel.xy)*4-2;
    float depth=1;
    [unroll] for (int y=0;y<8;++y) [unroll] for (int x=0;x<8;++x)
        depth=min(depth,FogActorDepth.Load(int3(clamp(first+int2(x,y),0,255),0)));
    return depth;
}
