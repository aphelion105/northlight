// Shared by the HDR backends and the stock Vulkan layer. The caller
// supplies the source, halo sampler, c2 parameters and highlight transfer.
// Optional wide bloom: horizontal reduction keeps every source row and
// extracts each source texel before filtering, so subpixel bright emitters
// cannot fall below the threshold through pre-averaging. Both tents sum to 1.
float4 HdrBloomWideHorizontal(float2 uv:TEXCOORD0):COLOR0 {
    float3 sum=0;float norm=0;
    float center=uv.x/HdrParams.x,origin=floor(center)+.5;
    // Radius equals the actual reduction ratio, including odd dimensions.
    // Neighbouring tents then partition the source instead of modulating a
    // moving one-pixel emitter with the fixed sixteen-pixel grid.
    [loop]for(int i=-16;i<=16;++i){
        float weight=max(HdrParams.z-abs(origin+i-center),0);
        sum+=hdrBright(max(tex2Dlod(HdrScene,float4((origin+i)*HdrParams.x,uv.y,0,0)).rgb,0))*weight;
        norm+=weight;
    }
    return float4(sum/max(norm,.0001),1);
}
float4 wideBloomVertical(sampler2D source,float2 uv) {
    float3 sum=0;float norm=0;
    float center=uv.y/HdrParams.y,origin=floor(center)+.5;
    [loop]for(int i=-16;i<=16;++i){
        float weight=max(HdrParams.w-abs(origin+i-center),0);
        sum+=tex2Dlod(source,float4(uv.x,(origin+i)*HdrParams.y,0,0)).rgb*weight;
        norm+=weight;
    }
    return float4(sum/max(norm,.0001),1);
}
float4 HdrBloomWideVertical(float2 uv:TEXCOORD0):COLOR0 {
    return wideBloomVertical(HdrScene,uv);
}
float4 HdrBloomWideResolve(float2 uv:TEXCOORD0):COLOR0 {
    // Gaussian approximation [1 14 34 14 1]/64. Combine adjacent taps
    // with linear filtering. The cubic reconstruction supplies the rest
    // of the blur, keeping the original halo radius and unit gain.
    float2 stepUV=HdrParams.xy*(16.0/15.0);
    float3 sum=0;
    [unroll]for(int y=-1;y<=1;++y)[unroll]for(int x=-1;x<=1;++x){
        float weight=(x==0?34:15)*(y==0?34:15);
        sum+=tex2D(HdrScene,uv+float2(x,y)*stepUV).rgb*weight;
    }
    return float4(sum/4096.0,1);
}
float3 hdrWideHalo(float2 uv,float2 size){
    // Evaluate a cubic B-spline at each output pixel. Group its four
    // positive weights on each axis into two bilinear samples. Value and
    // slope stay continuous across the reduced texture's texel centres.
    float2 p=uv*size-.5;
    float2 f=frac(p),g=1-f;
    float2 right=(1+f*(3+f*(3-2*f)))/6;
    float2 centre=floor(p)+.5;
    float2 lo=(centre-g*g*g/(6*(1-right)))/size;
    float2 hi=(centre+1+f*f*f/(6*right))/size;
    float3 top=lerp(tex2Dlod(HdrExtra,float4(lo,0,0)).rgb,
                    tex2Dlod(HdrExtra,float4(hi.x,lo.y,0,0)).rgb,right.x);
    float3 bottom=lerp(tex2Dlod(HdrExtra,float4(lo.x,hi.y,0,0)).rgb,
                       tex2Dlod(HdrExtra,float4(hi,0,0)).rgb,right.x);
    return lerp(top,bottom,right.y);
}
