Texture2D<float4> Diffuse : register(t0);
RWTexture2D<float4> MaterialStatistics : register(u0);
groupshared float2 totals[64];

[numthreads(64,1,1)]
void AutoNormalProfile(uint lane : SV_GroupIndex) {
    uint width,height,levels;
    Diffuse.GetDimensions(0,width,height,levels);
    uint mip=0;
    while (max(width,height)>128 && mip+1<levels)
        Diffuse.GetDimensions(++mip,width,height,levels);
    const uint count=width && height && max(width,height)<=128?width*height:0;
    float2 sum=0;
    for (uint index=lane;index<count;index+=64) {
        const float3 rgb=Diffuse.Load(int3(index%width,index/width,mip)).rgb;
        const float edge=saturate(abs(rgb.r-rgb.g)/max(max(rgb.r,rgb.g),.05)*4-.1);
        const float accent=edge*saturate((rgb.g-rgb.b)/max(rgb.g,.05)*4-.1);
        sum+=float2(dot(rgb,float3(.299,.587,.114)),accent);
    }
    totals[lane]=sum;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for (uint stride=32;stride>0;stride>>=1) {
        if (lane<stride) totals[lane]+=totals[lane+stride];
        GroupMemoryBarrierWithGroupSync();
    }
    if (lane==0) MaterialStatistics[int2(0,0)]=float4(count?totals[0]/count:float2(.5,0),0,0);
}
