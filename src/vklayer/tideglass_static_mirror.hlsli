// Header offsets are in words. The arena layout is explicitly shared with the CPU packer.
[[vk::binding(0, 1)]] ByteAddressBuffer reflectionBvh;
struct MirrorVertex { float3 position, normal; float2 uv; };
struct MirrorMaterial { float3 albedo; float cutoff; uint start,width,height,address; float3 room; };

MirrorVertex loadVertex(uint at)
{
    const float4 a=asfloat(reflectionBvh.Load4(4*at));
    const float4 b=asfloat(reflectionBvh.Load4(4*(at+4)));
    MirrorVertex result={a.xyz,float3(a.w,b.xy),b.zw};
    return result;
}
MirrorMaterial loadMaterial(uint at)
{
    const float4 style=asfloat(reflectionBvh.Load4(4*at));
    const uint4 placement=reflectionBvh.Load4(4*(at+4));
    MirrorMaterial result={style.xyz,style.w,placement.x,placement.y,placement.z,placement.w,asfloat(reflectionBvh.Load3(4*(at+8)))};
    return result;
}
float mirroredCoordinate(float uv,uint mode)
{
    if(mode==3)return saturate(uv);
    if(mode==2)return 1-abs(frac(uv*.5)*2-1);
    return frac(uv);
}
int mirroredAddress(int at,int size,uint mode)
{
    if(mode!=1)return clamp(at,0,size-1);
    return at<0?at+size:at>=size?at-size:at;
}
float3 mirrorLinear(float3 s) { return s<=.04045?s/12.92:pow((s+.055)/1.055,2.4); }
float3 mirrorEncoded(float3 s) { return s<=.0031308?s*12.92:1.055*pow(max(s,0),1./2.4)-.055; }
float4 mirrorTap(uint texels,MirrorMaterial material,int2 p)
{
    const int x=mirroredAddress(p.x,material.width,material.address&15),y=mirroredAddress(p.y,material.height,material.address>>4);
    const uint rgba=reflectionBvh.Load(4*(texels+material.start+y*material.width+x));
    return float4(mirrorLinear(float3(rgba&255,(rgba>>8)&255,(rgba>>16)&255)/255.),(rgba>>24)/255.);
}
float4 mirrorDiffuse(uint texels,MirrorMaterial material,float2 uv)
{
    float2 p=float2(mirroredCoordinate(uv.x,material.address&15)*material.width,
                    mirroredCoordinate(uv.y,material.address>>4)*material.height)-.5;
    int2 base=int2(floor(p));
    float2 f=frac(p);
    return lerp(lerp(mirrorTap(texels,material,base),mirrorTap(texels,material,base+int2(1,0)),f.x),
                lerp(mirrorTap(texels,material,base+int2(0,1)),mirrorTap(texels,material,base+1),f.x),f.y);
}
bool traceAuthoredMirror(float3 origin,float3 direction,inout float best,out float3 color,out bool complete)
{
    color=0;
    complete=false;
    const float limit=best;
    const uint4 offsets=reflectionBvh.Load4(0);
    const uint4 limits=reflectionBvh.Load4(16);
    if(limits.w!=1||limits.y==0||limits.z==0)return false;
    const uint nodeCount=limits.y;
    const float3 inv=(direction<0?-1.:1.)/max(abs(direction),1.e-8);
    float2 bary=0;
    uint found=0;
    [loop] for(uint node=0,visited=0;node<nodeCount;){
        if(++visited>512){best=limit;return false;}
        const uint base=offsets.x+9*node;
        const uint4 boxLo=reflectionBvh.Load4(4*base),boxHi=reflectionBvh.Load4(4*(base+4));
        const float3 a=(asfloat(boxLo.xyz)-origin)*inv,z=(asfloat(boxHi.xyz)-origin)*inv;
        const float3 entry=min(a,z),leave=max(a,z);
        if(max(max(entry.x,entry.y),max(entry.z,.02))>min(min(leave.x,leave.y),min(leave.z,best))){node=boxLo.w;continue;}
        ++node;
        const uint count=reflectionBvh.Load(4*(base+8));
        [loop] for(uint j=boxHi.w;j<boxHi.w+count;++j){
            const uint4 tri=reflectionBvh.Load4(4*(offsets.y+4*j));
            const MirrorVertex v0=loadVertex(offsets.z+8*tri.x),v1=loadVertex(offsets.z+8*tri.y),v2=loadVertex(offsets.z+8*tri.z);
            const float3 e1=v1.position-v0.position,e2=v2.position-v0.position,p=cross(direction,e2),s=origin-v0.position;
            const float det=dot(e1,p);
            if(abs(det)<1.e-7)continue;
            const float3 q=cross(s,e1);
            const float2 uv=float2(dot(s,p),dot(direction,q))/det;
            const float t=dot(e2,q)/det;
            if(min(uv.x,uv.y)<0||uv.x+uv.y>1||t<=.02||t>=best)continue;
            const MirrorMaterial m=loadMaterial(offsets.w+11*tri.w);
            if(m.cutoff>0&&mirrorDiffuse(limits.x,m,v0.uv+uv.x*(v1.uv-v0.uv)+uv.y*(v2.uv-v0.uv)).a<m.cutoff)continue;
            best=t;found=j;bary=uv;
        }
    }
    complete=true;
    if(best>=limit)return false;
    const uint4 tri=reflectionBvh.Load4(4*(offsets.y+4*found));
    const MirrorVertex a=loadVertex(offsets.z+8*tri.x),b=loadVertex(offsets.z+8*tri.y),c=loadVertex(offsets.z+8*tri.z);
    const MirrorMaterial m=loadMaterial(offsets.w+11*tri.w);
    float3 normal=a.normal+bary.x*(b.normal-a.normal)+bary.y*(c.normal-a.normal);
    if(dot(normal,normal)<.001)normal=cross(b.position-a.position,c.position-a.position);
    const float3 light=cAmbientColor.rgb+cDirectColor.rgb*saturate(dot(normalize(normal),cToLight.xyz))+m.room;
    color=mirrorEncoded(mirrorDiffuse(limits.x,m,a.uv+bary.x*(b.uv-a.uv)+bary.y*(c.uv-a.uv)).rgb*m.albedo)*light;
    return true;
}
