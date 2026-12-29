// Keep the stock translator's material inputs while placing the sampled
// fragment in the readback atlas. World position travels through stream output.
struct NativeVertex {
    float4 position:SV_Position;
    float4 colors[2]:COLOR0;
    float4 uv[8]:TEXCOORD0;
    float4 fog:FOG0;
    float4 clip0:SV_ClipDistance0;
    float2 clip1:SV_ClipDistance1;
};
struct SamplePoint {
    NativeVertex material;
    float3 world:EMITTERWORLD;
    uint address:EMITTERADDRESS;
};
cbuffer ParticleCapture:register(b2) {
    row_major float4x4 inverseView;
    float4 projection; // x/y scale, view z sign, maximum distance
    uint4 atlas; // first point, width, height, primitive stride
};
[maxvertexcount(4)]
void ParticleLightCapture(triangle NativeVertex vertices[3],uint primitive:SV_PrimitiveID,
                          inout PointStream<SamplePoint> output) {
    if (primitive%atlas.w!=0) return;
    const uint first=atlas.x+primitive/atlas.w*4;
    [unroll] for (uint i=0;i<4;++i) {
        const float3 weights=i==0?float3(1./3,1./3,1./3):float3(i==1?.6:.2,i==2?.6:.2,i==3?.6:.2);
        SamplePoint sample=(SamplePoint)0;
        float4 clip=0;
        [unroll] for (uint k=0;k<3;++k) {
            clip+=weights[k]*vertices[k].position;
            [unroll] for (uint c=0;c<2;++c) sample.material.colors[c]+=weights[k]*vertices[k].colors[c];
            [unroll] for (uint t=0;t<8;++t) sample.material.uv[t]+=weights[k]*vertices[k].uv[t];
            sample.material.clip0+=weights[k]*vertices[k].clip0;
            sample.material.clip1+=weights[k]*vertices[k].clip1;
        }
        const float3 view=float3(clip.xy/projection.xy,clip.w*projection.z);
        // A held torch can intersect the near plane. Keep its lighting even
    // when part of the flame is clipped from the visible camera image.
    const bool valid=clip.w>0 && clip.z<=clip.w && dot(view,view)<=projection.w*projection.w;
        sample.world=mul(float4(view,1),inverseView).xyz;
        const uint address=first+i;
        sample.address=address+1;
        const float2 pixel=float2(address%atlas.y,address/atlas.y)+.5;
        sample.material.position=float4(pixel/float2(atlas.yz)*float2(2,-2)+float2(-1,1),valid?saturate(clip.z/clip.w):2,1);
        sample.material.fog=1;
        output.Append(sample);
    }
}
