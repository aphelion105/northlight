#include "../../shaders/wmo_subdivision.hlsli"

// The translated game vertex shader supplies its already animated vertices.
// Preserve the complete linkage used by cutouts, fog and user clip planes.
struct MaterialVertex {
    float4 position:SV_Position;
    float4 color[2]:COLOR0;
    float4 texcoord[8]:TEXCOORD0;
    float4 fog:FOG0;
};
struct MaterialOutput {
    MaterialVertex vertex;
    float4 clip0:SV_ClipDistance0;
    float2 clip1:SV_ClipDistance1;
};
cbuffer NativeClip:register(b1) {float4 nativeAlpha; float4 clipPlanes[6];};
MaterialOutput finish(MaterialVertex vertex) {
    MaterialOutput output;
    output.vertex=vertex;
    [unroll] for (int i=0;i<4;++i) output.clip0[i]=dot(vertex.position,clipPlanes[i]);
    [unroll] for (int j=0;j<2;++j) output.clip1[j]=dot(vertex.position,clipPlanes[4+j]);
    return output;
}
cbuffer MaterialParameters:register(b2) {
    float4 projection,parallax,viewport,light,ambient,direct,layers,geometry,routes,layout;
};
struct TessFactors { float edges[3]:SV_TessFactor; float inside:SV_InsideTessFactor; };
float edgeLevel(float4 a,float4 b) {
    if (geometry.w>0) {
        float nearZ=max(0.0,min(a.w,b.w));
        if (nearZ>=geometry.y || max(a.w,b.w)<=.01) return 1;
        float2 delta=(a.xy/max(a.w,.1)-b.xy/max(b.w,.1))*.5/viewport.xy;
        return nlWallLevel(length(delta),nearZ,geometry.y,geometry.z);
    }
    if (min(a.w,b.w)<=.01) return 1;
    float2 pixels=(a.xy/a.w-b.xy/b.w)*.5/viewport.xy;
    float factor=clamp(length(pixels)/(30-4*geometry.z),1,1+2*geometry.z);
    return lerp(factor,1,smoothstep(.65*geometry.y,geometry.y,min(a.w,b.w)));
}
TessFactors factors(InputPatch<MaterialVertex,3> v) {
    TessFactors result;
    if (geometry.w>0) {
        // Conservative rejection avoids subdividing the other sides of a
        // building in the same draw. Leave room for the maximum offset.
        float4 a=v[0].position,b=v[1].position,c=v[2].position;
        float2 margin=abs(projection.xy)*geometry.x+geometry.x;
        if (any(min(min(a.xy-a.w,b.xy-b.w),c.xy-c.w)>margin) ||
            any(min(min(-a.xy-a.w,-b.xy-b.w),-c.xy-c.w)>margin)) {
            result.edges[0]=result.edges[1]=result.edges[2]=result.inside=0;
            return result;
        }
    }
    [unroll] for (int i=0;i<3;++i) result.edges[i]=edgeLevel(v[(i+1)%3].position,v[(i+2)%3].position);
    result.inside=max(result.edges[0],max(result.edges[1],result.edges[2]));
    return result;
}
[domain("tri")][partitioning("fractional_odd")][outputtopology("triangle_cw")]
[outputcontrolpoints(3)][patchconstantfunc("factors")]
MaterialVertex MaterialHull(InputPatch<MaterialVertex,3> v,uint id:SV_OutputControlPointID) {return v[id];}

Texture2D heights[4]:register(t0);
Texture2D maskMap:register(t4);
SamplerState filters[4]:register(s0);
SamplerState maskFilter:register(s4);
float2 materialUV(MaterialVertex v,uint route) {
    float4 coord=v.texcoord[route>>1];
    return (route&1)?coord.wz:coord.xy;
}
float3 viewPosition(MaterialVertex v) {return float3(v.position.xy/projection.xy,v.position.w);}
[domain("tri")]
MaterialOutput MaterialDomain(TessFactors factors,float3 b:SV_DomainLocation,const OutputPatch<MaterialVertex,3> v) {
    MaterialVertex o;
#define MIX(field) (v[0].field*b.x+v[1].field*b.y+v[2].field*b.z)
    o.position=MIX(position); o.fog=MIX(fog);
    [unroll] for (int i=0;i<2;++i) o.color[i]=MIX(color[i]);
    [unroll] for (int j=0;j<8;++j) o.texcoord[j]=MIX(texcoord[j]);
#undef MIX
    float border=min(b.x,min(b.y,b.z));
    float edge=geometry.w>0?nlWallEdge(border,factors.inside):smoothstep(0,.16,border);
    if (edge<=0 || o.position.w>=geometry.y || (geometry.w==0 && min(v[0].position.w,min(v[1].position.w,v[2].position.w))<=.01)) return finish(o);
    float3 p=viewPosition(o),normal=cross(viewPosition(v[1])-viewPosition(v[0]),viewPosition(v[2])-viewPosition(v[0]));
    float normalSq=dot(normal,normal);
    if (normalSq<1e-18) return finish(o);
    normal*=((dot(normal,-p)<0)?-1:1)*rsqrt(normalSq);
    float4 height=0;
    [unroll] for (int layer=0;layer<4;++layer)
        if (layers[layer]) height[layer]=heights[layer].SampleLevel(filters[layer],materialUV(o,(uint)routes[layer]),0).b-.5;
    float h=height.x;
    if (layout.y==3) h=lerp(height.y,h,saturate(o.color[1].w));
    else if (layout.y>0) {
        float3 weights=saturate(maskMap.SampleLevel(maskFilter,materialUV(o,(uint)layout.z),0).rgb);
        if (layout.x<4) weights.z=0;
        if (layout.x<3) weights.y=0;
        if (layout.y==2) h=h*max(0,1-dot(weights,1))+dot(height.yzw,weights);
        else [unroll] for (int k=0;k<3;++k) h=lerp(h,height[k+1],weights[k]);
    }
    float fade=geometry.w>0?nlWallFade(p.z,geometry.y):1-smoothstep(.65*geometry.y,geometry.y,p.z);
    float3 move=normal*(h*geometry.x*edge*fade);
    o.position+=float4(move.xy*projection.xy,move.z*layout.w,move.z);
    return finish(o);
}
