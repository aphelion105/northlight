// Inserted before the translated entry point. Each proven diffuse lookup keeps
// its coordinate swizzle, sampler and native combiner (including coverage).
Texture2D nlHeight0 : register(t120);
Texture2D nlHeight1 : register(t121);
Texture2D nlHeight2 : register(t122);
Texture2D nlHeight3 : register(t123);
cbuffer NorthlightMaterial : register(b2) {
    float4 nlProjection, nlParallax, nlSize, nlLight, nlAmbient, nlDirect, nlLayers;
    float4 nlDisplacementLayout[3], nlCanopyLight, nlCanopyColor, nlReceiverInfo;
};
#define tex2Dgrad(map,uv,tx,ty) map.SampleGrad(heightSampler,uv,tx,ty)
#include "d3d11_parallax.hlsl"
#undef tex2Dgrad
float4 nlDiffuse(Texture2D diffuse,SamplerState samplerState,Texture2D height,float2 uv,float4 pixel,uint slot,out float4 receiver) {
    receiver=0;
    float2 tx=ddx(uv),ty=ddy(uv);
    float4 stock=diffuse.SampleGrad(samplerState,uv,tx,ty);
    // Use the world viewport's depth transform for both the UV frame and
    // distance falloff. Menu draws without a world camera keep their clip W.
    float distance=nlReceiverInfo.z>0 ? rcp(max(1e-8, nlReceiverInfo.z+nlReceiverInfo.w*pixel.z)) : rcp(pixel.w);
    float2 ndc=pixel.xy*nlSize.xy*float2(2,-2)+float2(-1,1);
    MaterialFrame frame=materialFrame(uv,float4(ndc*distance,0,distance),nlProjection);
    if (nlLayers[slot]==0 || abs(tx.x*ty.y-tx.y*ty.x)<1e-15) return stock;
    if (distance>=nlSize.z) {
        if (distance<nlReceiverInfo.y) receiver=float4(frame.normal,2);
        return stock;
    }
    float2 shifted=uv;
    if (nlParallax.x>0) {
        shifted=parallaxUVFrame(height,samplerState,uv,distance,nlParallax,frame);
        float4 moved=diffuse.SampleGrad(samplerState,shifted,tx,ty);
        if (gx_alpha.x<=.5 || moved.a>=min(stock.a,gx_alpha.y)) stock.rgb=moved.rgb;
    }
    float4 map=height.SampleGrad(samplerState,shifted,tx,ty);
    float2 xy=(map.rg*255-128)/127;
    float3 n=normalize(frame.tangent*xy.x+frame.bitangent*xy.y+frame.normal*sqrt(saturate(1-dot(xy,xy))));
    float occlusion=saturate((nlParallax.w-distance)/max(1,nlParallax.w*.25));
    float shadow=1;
    if (occlusion>0 && nlLight.w>0 && nlParallax.x>0)
        shadow=lerp(1,parallaxShadow(height,samplerState,shifted,map.b,distance,frame,nlParallax,nlLight,nlDirect.w),nlLight.w*occlusion);
    float3 base=max(.15,nlAmbient.rgb+nlDirect.rgb*saturate(dot(frame.normal,nlLight.xyz)));
    float3 shaded=max(.15,nlAmbient.rgb*lerp(1,map.a,nlAmbient.w*occlusion)+nlDirect.rgb*saturate(dot(n,nlLight.xyz))*shadow);
    float fade=saturate((nlSize.z-distance)/max(1,nlSize.z*.4))*nlSize.w;
    stock.rgb*=lerp(1,sqrt(clamp(shaded/base,.25,4)),fade);
    receiver=float4(lerp(frame.normal,n,fade),1+shadow);
    return stock;
}

float4 nlReceiverWeights(float3 source,uint count,uint blend) {
    float3 w=saturate(source);
    if (count<4) w.z=0;
    if (count<3) w.y=0;
    if (blend==2) return float4(max(0,1-dot(w,1)),w);
    return float4((1-w.x)*(1-w.y)*(1-w.z),w.x*(1-w.y)*(1-w.z),w.y*(1-w.z),w.z);
}

float4 nlMaterialReceiver(float4 pixel,float4 weights,float4 a,float4 b,float4 c,float4 d) {
    weights*=float4(a.w>0,b.w>0,c.w>0,d.w>0);
    float4 normal=weights.x*a+weights.y*b+weights.z*c+weights.w*d;
    float visibility=saturate(normal.w/max(dot(weights,1),.0001)-1);
    // The direction and depth validation remain independent of receiver type.
    // Normal lengths [.77,.82] and [1.10,1.15] encode terrain and WMO respectively.
    float scale=nlReceiverInfo.x==1?.77+.05*visibility:nlReceiverInfo.x==2?1.10+.05*visibility:1;
    return normal.w>0 && dot(normal.xyz,normal.xyz)>1e-6?float4(normalize(normal.xyz)*scale,-(1-pixel.z)):0;
}

float4 nlCanopy(float4 stock,float4 pixel) {
    if (nlCanopyLight.w==0 && nlCanopyColor.w==0 && nlProjection.w==0) return stock;
    float distance=nlReceiverInfo.z>0 ? rcp(max(1e-8, nlReceiverInfo.z+nlReceiverInfo.w*pixel.z)) : rcp(pixel.w);
    float2 ndc=pixel.xy*nlSize.xy*float2(2,-2)+float2(-1,1);
    float3 p=float3(ndc/nlProjection.xy*distance,distance*nlProjection.z);
    float3 plane=cross(ddx(p),ddy(p));
    float planeLength=dot(plane,plane);
    float3 n=plane*rsqrt(max(planeLength,1e-12)),v=-normalize(p);
    float facing=dot(n,v);
    n=facing<0?-n:n;
    float incident=dot(n,nlCanopyLight.xyz);
    float grazing=1-saturate(abs(facing));
    float back=saturate(-dot(v,nlCanopyLight.xyz))*saturate(-incident);
    float transmission=back*(.20+.80*grazing*grazing)*nlCanopyLight.w;
    float3 halfway=v+nlCanopyLight.xyz;
    halfway*=rsqrt(max(dot(halfway,halfway),1e-6));
    float lobe=saturate(dot(n,halfway));
    float lobe2=lobe*lobe,lobe4=lobe2*lobe2;
    float reflection=lobe4*lobe4*saturate(incident*3)*nlCanopyColor.w;
    float fade=saturate((75-distance)/45);
    // The two estimates overlap. Keep half of the weaker signal so that
    // broad backlighting preserves directional variation between leaves.
    float leafLight = max(transmission, nlProjection.w) + 0.5 * min(transmission, nlProjection.w);
    float coverage=saturate(stock.a*1.5);
    float textureWeight=saturate(.25+2*max(stock.r,max(stock.g,stock.b)));
    stock.rgb+=nlCanopyColor.rgb*(leafLight+reflection)*fade*coverage*textureWeight*(planeLength>1e-12);
    return stock;
}
