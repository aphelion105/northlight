#include "../../shaders/world_effects_transfer.hlsl"
#define main TideglassWaterPixel
#include "water/water_ps.hlsl"
#undef main
#include "../../tideglass/shaders/reflection_visibility.hlsli"

struct Box { float3 lo; uint end; float3 hi; uint first; uint count; };
struct Vertex { float3 p; float3 n; float2 uv; };
struct Material { float3 albedo; float cutoff; uint start,width,height,address; float3 room; };
StructuredBuffer<Box> boxes : register(t20);
StructuredBuffer<uint4> faces : register(t21);
StructuredBuffer<Vertex> vertices : register(t22);
StructuredBuffer<Material> materials : register(t23);
StructuredBuffer<uint> texels : register(t24);
StructuredBuffer<Box> actorBoxes : register(t25);
StructuredBuffer<uint4> actorFaces : register(t26);
StructuredBuffer<Vertex> actorVertices : register(t27);
StructuredBuffer<Material> actorMaterials : register(t28);
StructuredBuffer<uint> actorTexels : register(t29);

float coordinate(float uv,uint mode) {
    if (mode==3) return saturate(uv);
    if (mode==2) return 1-abs(frac(uv*.5)*2-1);
    return frac(uv);
}
int address(int i,int size,uint mode) {
    if (mode!=1) return clamp(i,0,size-1);
    return i<0?i+size:(i>=size?i-size:i);
}
float4 tap(StructuredBuffer<uint> pixels,Material m,int2 p) {
    int x=address(p.x,m.width,m.address&15),y=address(p.y,m.height,m.address>>4);
    uint v=pixels[m.start+y*m.width+x];
    return float4(hdrDecode(float3(v&255,(v>>8)&255,(v>>16)&255)/255.),(v>>24)/255.);
}
float4 diffuse(StructuredBuffer<uint> pixels,Material m,float2 uv) {
    float2 p=float2(coordinate(uv.x,m.address&15)*m.width,coordinate(uv.y,m.address>>4)*m.height)-.5;
    int2 base=int2(floor(p));
    float2 f=frac(p);
    return lerp(lerp(tap(pixels,m,base),tap(pixels,m,base+int2(1,0)),f.x),
                lerp(tap(pixels,m,base+int2(0,1)),tap(pixels,m,base+1),f.x),f.y);
}
struct MirrorResult {float4 colour:SV_Target0; float4 hit:SV_Target1;};
// Search the current opaque image as well as the streamed BVH. This supplies
// the native colour of moving models and scenery missing from the cache.
bool visibleReflection(float3 origin,float3 direction,float3 normal,float reach,out float2 hitPixel,out float hitDistance,bool aboveWater=true) {
    hitPixel=0; hitDistance=0;
    float3 a=WorldToView(origin);
    float3 d=direction.x*cWorldToView0.xyz+direction.y*cWorldToView1.xyz+direction.z*cWorldToView2.xyz;
    if (a.z<=.01) return false;
    if (d.z<0) reach=min(reach,(.01-a.z)/d.z);
    if (reach<=.05) return false;
    float2 start=ViewToPixel(a),delta=ViewToPixel(a+d*reach)-start;
    float2 border=cViewportPx.xy+float2(delta.x>=0?cViewportPx.z-1:0,delta.y>=0?cViewportPx.w-1:0);
    float2 limit=float2(abs(delta.x)>.001?(border.x-start.x)/delta.x:1,
                        abs(delta.y)>.001?(border.y-start.y)/delta.y:1);
    delta*=saturate(min(limit.x,limit.y));
    float span=max(abs(delta.x),abs(delta.y));
    int steps=clamp(int(ceil(span)),1,64);
    [loop] for (int i=1;i<=steps;++i) {
        float2 pixel=floor(start+delta*(float(i)/steps)+.5);
        float raw=SampleRawDepth(sOpaqueDepth,pixel);
        if (IsTrueSky(raw) || BeyondFarClip(raw) || (aboveWater && SampleRawDepth(sDepth,pixel)<raw)) continue;
        float z=ViewZ(raw);
        float3 offset=WorldPosition(ViewPosition(pixel,z))-origin;
        float travel=dot(offset,direction);
        float footprint=max(.025,1.5*z*max(cTexelGrid.x/abs(cViewToNdc.x),cTexelGrid.y/abs(cViewToNdc.y)));
        float3 separation=offset-direction*travel;
        if (travel>.04 && travel<reach && dot(offset,normal)>0 && dot(separation,separation)<=footprint*footprint) {
            hitPixel=pixel; hitDistance=travel; return true;
        }
    }
    return false;
}
bool traceSurface(StructuredBuffer<Box> nodes,StructuredBuffer<uint4> triangles,StructuredBuffer<Vertex> verts,
        StructuredBuffer<Material> mats,StructuredBuffer<uint> pixels,uint count,float3 origin,float3 dir,
        inout float best,out float3 color) {
    float3 inv=(dir<0?-1.:1.)/max(abs(dir),1e-8);
    float limit=best;
    float2 bary=0;
    uint found=0;
    [loop] for (uint i=0;i<count;) {
        Box b=nodes[i];
        float3 a=(b.lo-origin)*inv,z=(b.hi-origin)*inv;
        float3 entry=min(a,z),leave=max(a,z);
        if (max(max(entry.x,entry.y),max(entry.z,.02))>min(min(leave.x,leave.y),min(leave.z,best))) {
            i=b.end; continue;
        }
        ++i;
        [loop] for (uint j=b.first;j<b.first+b.count;++j) {
            uint4 tri=triangles[j];
            Vertex v0=verts[tri.x],v1=verts[tri.y],v2=verts[tri.z];
            float3 e1=v1.p-v0.p,e2=v2.p-v0.p,p=cross(dir,e2),s=origin-v0.p;
            float det=dot(e1,p);
            if (abs(det)<1e-7) continue;
            float3 q=cross(s,e1);
            float2 uv=float2(dot(s,p),dot(dir,q))/det;
            float t=dot(e2,q)/det;
            if (min(uv.x,uv.y)<0 || uv.x+uv.y>1 || t<=.02 || t>=best) continue;
            Material m=mats[tri.w];
            if (m.cutoff>0 && diffuse(pixels,m,v0.uv+uv.x*(v1.uv-v0.uv)+uv.y*(v2.uv-v0.uv)).a<m.cutoff) continue;
            best=t; found=j; bary=uv;
        }
    }
    color=0;if (best>=limit) return false;
    uint4 tri=triangles[found];
    Vertex v0=verts[tri.x],v1=verts[tri.y],v2=verts[tri.z];
    Material mat=mats[tri.w];
    float3 normal=v0.n+bary.x*(v1.n-v0.n)+bary.y*(v2.n-v0.n);
    if (dot(normal,normal)<.001) normal=cross(v1.p-v0.p,v2.p-v0.p);
    normal=normalize(normal);
    float3 light=cAmbientColor.rgb+cDirectColor.rgb*saturate(dot(normal,cToLight.xyz))+mat.room;
    color=hdrEncode(diffuse(pixels,mat,v0.uv+bary.x*(v1.uv-v0.uv)+bary.y*(v2.uv-v0.uv)).rgb*mat.albedo)*light;
    return true;
}
MirrorResult WaterMirror(float4 raster:SV_Position) {
    float2 pixel=min(floor(raster.xy*cViewportPx.zw/cReflectionGrid.xy),cViewportPx.zw-1);
    float depth=SampleRawDepth(sDepth,pixel);
    float thickness=WaterThickness(pixel,depth);
    if (thickness<=0) discard;
    LiquidSurface surface=SurfaceAt(pixel,depth,thickness);
    float3 origin=surface.world+.04*surface.baseNormal;
    float3 dir=reflect(-surface.toCamera,surface.baseNormal);
    if (!FlatReflectionSurface() && cReflectionOptions.z>.5) {
        float2 at=ReflectionLookupPixel(pixel,surface);
        float2 ray=ViewPosition(at,1).xy;
        float3 incident=normalize(ray.x*cViewToWorld0.xyz+ray.y*cViewToWorld1.xyz+cViewToWorld2.xyz);
        dir=reflect(incident,float3(0,0,1));
    }
    float reach=nlRegisters[100].y,best=reach;
    float3 color,actor;
    traceSurface(boxes,faces,vertices,materials,texels,uint(nlRegisters[100].x),origin,dir,best,color);
    if (traceSurface(actorBoxes,actorFaces,actorVertices,actorMaterials,actorTexels,uint(nlRegisters[100].z),origin,dir,best,actor)) color=actor;
    MirrorResult result;
    float2 screenPixel; float nativeDistance;
    if (visibleReflection(origin,dir,surface.baseNormal,best,screenPixel,nativeDistance)) {
        result.colour=float4(tex2Dlod(sSceneBefore,float4((screenPixel+.5)*cTexelGrid.xy,0,0)).rgb,1)
                      * ReflectionVisibility(surface,nativeDistance);
        result.hit=float4(3,nativeDistance,0,surface.world.z);
        return result;
    }
    if (best>=reach) discard;
    color=lerp(color,cFogColor.rgb,saturate((surface.distance+best-cFogRange.x)/max(.01,cFogRange.y-cFogRange.x)));
    // Visible hits can reuse the native material, lighting and fog at the actual hit.
    float3 view=WorldToView(origin+best*dir);
    if (view.z>0) {
        float2 at=ViewToPixel(view);
        if (InsideViewport(at) && !IsTrueSky(SampleRawDepth(sOpaqueDepth,at)) && abs(SceneViewZ(at)-view.z)<max(.12,.002*view.z))
            color=tex2Dlod(sSceneBefore,float4((at+.5)*cTexelGrid.xy,0,0)).rgb;
    }
    result.colour=float4(color,1)*ReflectionVisibility(surface,best);
    result.hit=float4(3,best,0,surface.world.z);
    return result;
}

// Reconstruct reduced reflections at full-resolution wet pixels. A dry bank
// outside the receiver carries no weight. Missing scenery over water does.
float4 WaterMirrorShore(float4 raster:SV_Position):SV_Target {
    float2 pixel=raster.xy-.5;
    if (WaterThickness(pixel,SampleRawDepth(sDepth,pixel))<=0) return 0;
    float2 at=TexturePixelFromScreen(pixel,cReflectionGrid.xy);
    float2 base=floor(at),f=frac(at);
    float4 colour=0;
    float weight=0;
    [unroll] for (int k=0;k<4;++k) {
        float2 offset=float2(k&1,k>>1);
        float2 tapPixel=clamp(base+offset,0,cReflectionGrid.xy-1);
        float2 uv=(tapPixel+.5)/cReflectionGrid.xy;
        float4 value=tex2Dlod(sReflection,float4(uv,0,0));
        float2 guidePixel=floor(uv*cViewportPx.zw);
        float raw=SampleRawDepth(sOpaqueDepth,guidePixel);
        bool dry=value.a==0 && raw>0 && !IsTrueSky(raw) && !BeyondFarClip(raw) && SampleRawDepth(sDepth,guidePixel)>=raw;
        float2 share=lerp(1-f,f,offset);
        float tapWeight=dry?0:share.x*share.y;
        colour+=value*tapWeight;weight+=tapWeight;
    }
    return colour/max(weight,1e-5);
}

// The underside samples an image from the camera reflected in the water plane.
// Its depth is the full [0,1] D3D projection of the reflected object.
MirrorResult UnderwaterMirror(float4 raster:SV_Position) {
    float2 pixel=raster.xy*cViewportPx.zw/nlRegisters[65].zw-.5;
    float3 view=ViewPosition(pixel,1);
    float3 dir=normalize(view.x*cViewToWorld0.xyz+view.y*cViewToWorld1.xyz+view.z*cViewToWorld2.xyz);
    float plane=nlRegisters[65].y;
    float3 eye=cViewToWorld3.xyz;
    float t=(plane-eye.z)/max(dir.z,.00001);
    if (dir.z<=.00001 || t<0 || t>=nlRegisters[100].y) discard;
    float3 origin=eye+t*dir;
    dir.z=-dir.z;
    origin+=.025*dir;
    float reach=nlRegisters[100].y-t,best=reach;
    float3 color,actor;
    traceSurface(boxes,faces,vertices,materials,texels,uint(nlRegisters[100].x),origin,dir,best,color);
    if (traceSurface(actorBoxes,actorFaces,actorVertices,actorMaterials,actorTexels,uint(nlRegisters[100].z),origin,dir,best,actor)) color=actor;
    float2 samplePixel;float nativeDistance;
    float3 object=origin+best*dir;
    if (visibleReflection(origin,dir,float3(0,0,-1),best,samplePixel,nativeDistance,false)) {
        float raw=SampleRawDepth(sOpaqueDepth,samplePixel);
        object=WorldPosition(ViewPosition(samplePixel,ViewZ(raw)));
        color=tex2Dlod(sSceneBefore,float4((samplePixel+.5)*cTexelGrid.xy,0,0)).rgb;
    } else if (best>=reach) discard;
    object.z=2*plane-object.z;
    float virtualZ=WorldToView(object).z;
    if (virtualZ<=0) discard;
    float depth=nlRegisters[66].x+nlRegisters[66].y/virtualZ;
    if (depth<=0 || depth>=1) discard;
    MirrorResult output;
    output.colour=float4(color,1);output.hit=depth.xxxx;
    return output;
}
