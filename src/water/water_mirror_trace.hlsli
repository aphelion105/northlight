// The host supplies the immutable scenery and transport buffers and the first pose row.
// Stream 0 is world geometry, 1 is transport models and 2 is optional posed geometry.
struct MirrorVertex { float3 position, normal; float2 uv; };
struct MirrorMaterial { float3 albedo; float cutoff; uint start,width,height,address; float3 room; };

uint4 mirrorWords(uint stream,uint at)
{
#ifdef MIRROR_ACTORS
    if(stream==2)return actorBvh.Load4(4*at);
#endif
    return stream==1?shipModels.Load4(4*at):reflectionBvh.Load4(4*at);
}
MirrorVertex loadVertex(uint stream,uint at)
{
    const float4 a=asfloat(mirrorWords(stream,at));
    const float4 b=asfloat(mirrorWords(stream,at+4));
    MirrorVertex result={a.xyz,float3(a.w,b.xy),b.zw};
    return result;
}
MirrorMaterial loadMaterial(uint stream,uint at)
{
    const float4 style=asfloat(mirrorWords(stream,at));
    const uint4 placement=mirrorWords(stream,at+4);
    const float3 room=asfloat(mirrorWords(stream,at+8).xyz);
    MirrorMaterial result={style.xyz,style.w,placement.x,placement.y,placement.z,placement.w,room};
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
float4 mirrorTap(uint stream,uint texels,MirrorMaterial material,int2 p)
{
    const int x=mirroredAddress(p.x,material.width,material.address&15),y=mirroredAddress(p.y,material.height,material.address>>4);
    const uint at=4*(texels+material.start+y*material.width+x);
    uint rgba=stream==1?shipModels.Load(at):reflectionBvh.Load(at);
#ifdef MIRROR_ACTORS
    if(stream==2)rgba=actorBvh.Load(at);
#endif
    return float4(hdrDecode(float3(rgba&255,(rgba>>8)&255,(rgba>>16)&255)/255.),(rgba>>24)/255.);
}
float4 mirrorDiffuse(uint stream,uint texels,MirrorMaterial material,float2 uv)
{
    float2 p=float2(mirroredCoordinate(uv.x,material.address&15)*material.width,
                    mirroredCoordinate(uv.y,material.address>>4)*material.height)-.5;
    int2 base=int2(floor(p));
    float2 f=frac(p);
    return lerp(lerp(mirrorTap(stream,texels,material,base),mirrorTap(stream,texels,material,base+int2(1,0)),f.x),
                lerp(mirrorTap(stream,texels,material,base+int2(0,1)),mirrorTap(stream,texels,material,base+1),f.x),f.y);
}
static const uint MirrorStack=32;
// Offsets count from the model's first word. The direction may have any length, `best` counts in multiples of it.
// Visits the nearest box first, so scenery behind a hit is never searched.
bool traceMirror(uint stream,uint first,float3 origin,float3 direction,inout float best,out uint found,out float2 bary,out bool complete)
{
    found=0;
    bary=0;
    complete=false;
    const float limit=best;
    const uint4 offsets=mirrorWords(stream,first)+first;
    const uint4 limits=mirrorWords(stream,first+4);
    if(limits.w!=2||limits.y==0||limits.z==0)return false;
    const float3 inv=(direction<0?-1.:1.)/max(abs(direction),1.e-8);
    // A node or leaf is (link, count): a count of zero is a node index, otherwise triangles from link.
    uint2 waiting[MirrorStack];
    float entries[MirrorStack];
    uint size=0,visited=0;
    uint2 at=0;
    bool hit=false;
    [loop] for(;;){
        if(!at.y){
            if(++visited>1024){best=limit;return false;}
            const uint base=offsets.x+16*at.x;
            uint2 child[2];
            float entry[2];
            bool struck[2];
            [unroll] for(uint i=0;i<2;++i){
                const uint4 boxLo=mirrorWords(stream,base+8*i),boxHi=mirrorWords(stream,base+8*i+4);
                const float3 a=(asfloat(boxLo.xyz)-origin)*inv,z=(asfloat(boxHi.xyz)-origin)*inv;
                const float3 nearest=min(a,z),leave=max(a,z);
                child[i]=uint2(boxLo.w,boxHi.w);
                entry[i]=max(max(nearest.x,nearest.y),max(nearest.z,.02));
                // An absent child has no triangles and a link of ~0.
                struck[i]=(boxHi.w||boxLo.w!=~0u)&&entry[i]<=min(min(leave.x,leave.y),min(leave.z,best));
            }
            if(struck[0]||struck[1]){
                const uint nearer=struck[1]&&(!struck[0]||entry[1]<=entry[0]);
                if(struck[0]&&struck[1]){
                    if(size==MirrorStack){best=limit;return false;}
                    waiting[size]=child[1-nearer];
                    entries[size++]=entry[1-nearer];
                }
                at=child[nearer];
                continue;
            }
        }
        [loop] for(uint j=at.x;j<at.x+at.y;++j){
            const uint4 tri=mirrorWords(stream,offsets.y+4*j);
            const MirrorVertex v0=loadVertex(stream,offsets.z+8*tri.x),v1=loadVertex(stream,offsets.z+8*tri.y),v2=loadVertex(stream,offsets.z+8*tri.z);
            const float3 e1=v1.position-v0.position,e2=v2.position-v0.position,p=cross(direction,e2),s=origin-v0.position;
            const float det=dot(e1,p);
            if(abs(det)<1.e-7)continue;
            const float3 q=cross(s,e1);
            const float2 uv=float2(dot(s,p),dot(direction,q))/det;
            const float t=dot(e2,q)/det;
            // Of two faces in the same place the first in the list wins, whatever order the boxes came in.
            if(min(uv.x,uv.y)<0||uv.x+uv.y>1||t<=.02||t>best||(t==best&&(!hit||j>found)))continue;
            const MirrorMaterial m=loadMaterial(stream,offsets.w+11*tri.w);
            if(m.cutoff>0&&mirrorDiffuse(stream,first+limits.x,m,v0.uv+uv.x*(v1.uv-v0.uv)+uv.y*(v2.uv-v0.uv)).a<m.cutoff)continue;
            best=t;found=j;bary=uv;hit=true;
        }
        [loop] while(size){
            if(entries[size-1]<=best)break;
            --size;
        }
        if(!size)break;
        at=waiting[--size];
    }
    complete=true;
    return hit;
}
// Rows of toModel turn a world direction into the model's space.
float3 shadeMirror(uint stream,uint first,uint found,float2 bary,float3x3 toModel)
{
    const uint4 offsets=mirrorWords(stream,first)+first;
    const uint texels=first+mirrorWords(stream,first+4).x;
    const uint4 tri=mirrorWords(stream,offsets.y+4*found);
    const MirrorVertex a=loadVertex(stream,offsets.z+8*tri.x),b=loadVertex(stream,offsets.z+8*tri.y),c=loadVertex(stream,offsets.z+8*tri.z);
    const MirrorMaterial m=loadMaterial(stream,offsets.w+11*tri.w);
    float3 normal=a.normal+bary.x*(b.normal-a.normal)+bary.y*(c.normal-a.normal);
    if(dot(normal,normal)<.001)normal=cross(b.position-a.position,c.position-a.position);
    normal=normal.x*toModel[0]+normal.y*toModel[1]+normal.z*toModel[2];
    // A negative cutoff marks an unlit material.
    const float3 light=m.cutoff<0?1.:cAmbientColor.rgb+cDirectColor.rgb*saturate(dot(normalize(normal),cToLight.xyz))+m.room;
    return hdrEncode(mirrorDiffuse(stream,texels,m,a.uv+bary.x*(b.uv-a.uv)+bary.y*(c.uv-a.uv)).rgb*m.albedo)*light;
}
bool traceSceneMirror(uint stream,float3 origin,float3 direction,inout float best,out float3 color,out bool complete)
{
    uint found;
    float2 bary;
    color=0;
    if(!traceMirror(stream,0,origin,direction,best,found,bary,complete))return false;
    color=shadeMirror(stream,0,found,bary,float3x3(1,0,0,0,1,0,0,0,1));
    return true;
}
bool traceAuthoredMirror(float3 origin,float3 direction,inout float best,out float3 color,out bool complete)
{
    return traceSceneMirror(0,origin,direction,best,color,complete);
}
// The first row counts the ships. Each has three world to model rows, with its position in w, and one with its model's first word.
bool traceShips(float3 origin,float3 direction,inout float best,out float3 color,out bool complete)
{
    color=0;
    complete=true;
    const float limit=best;
    const int count=int(nlRegisters[MirrorShipRow+0].x);
    int nearest=-1;
    uint face=0;
    float2 hit=0;
    [loop] for(int i=0;i<count;++i){
        const float4 x=nlRegisters[MirrorShipRow+1+4*i],y=nlRegisters[MirrorShipRow+2+4*i],z=nlRegisters[MirrorShipRow+3+4*i];
        const float3 offset=origin-float3(x.w,y.w,z.w);
        uint found;
        float2 bary;
        bool whole;
        const bool struck=traceMirror(1,uint(nlRegisters[MirrorShipRow+4+4*i].x),float3(dot(x.xyz,offset),dot(y.xyz,offset),dot(z.xyz,offset)),
                                      float3(dot(x.xyz,direction),dot(y.xyz,direction),dot(z.xyz,direction)),best,found,bary,whole);
        if(!whole){best=limit;complete=false;return false;}
        if(struck){nearest=i;face=found;hit=bary;}
    }
    if(nearest<0)return false;
    const float3x3 toModel=float3x3(nlRegisters[MirrorShipRow+1+4*nearest].xyz,nlRegisters[MirrorShipRow+2+4*nearest].xyz,nlRegisters[MirrorShipRow+3+4*nearest].xyz);
    color=shadeMirror(1,uint(nlRegisters[MirrorShipRow+4+4*nearest].x),face,hit,toModel);
    return true;
}
