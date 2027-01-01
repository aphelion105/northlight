#include "../../shaders/world_effects_transfer.hlsl"
// The stock SM3 translator publishes this fixed set of varyings. Keep them intact
// so the original pixel shader can discard cutout hair, foliage and equipment.
struct ModelVertex {
    float4 position:SV_Position;
    float4 colors[2]:COLOR0;
    float4 texcoords[8]:TEXCOORD0;
    float4 fog:FOG0;
    float4 clip0:SV_ClipDistance0;
    float2 clip1:SV_ClipDistance1;
};
cbuffer ActorCamera:register(b0) {
    row_major float4x4 inverseView;
    row_major float4x4 nearMatrix;
    row_major float4x4 fineMatrix;
    float4 projection;
    float4 pivot;
};
bool actorWorld(ModelVertex vertices[3],out float4 world[3]) {
    float3 relative[3];
    [unroll] for (uint j=0;j<3;++j) {
        float3 view=float3(vertices[j].position.xy/projection.xy,vertices[j].position.w*projection.z);
        world[j]=mul(float4(view,1),inverseView);
        relative[j]=world[j].xyz-pivot.xyz;
    }
    float3 nearest=max(0,max(min(relative[0],min(relative[1],relative[2])),-max(relative[0],max(relative[1],relative[2]))));
    return projection.w==0 || dot(nearest,nearest)<=projection.w*projection.w;
}
bool actorDirectional(ModelVertex vertices[3],bool fine,inout float4 positions[3]) {
    float4 world[3];
    if (!actorWorld(vertices,world)) return false;
    bool inset=true;
    float4 detail[3];
    [unroll] for (uint k=0;k<3;++k) {
        detail[k]=mul(world[k],fineMatrix);
        inset=inset && all(abs(detail[k].xy)<.80) && detail[k].z>0 && detail[k].z<1;
    }
    [unroll] for (uint i=0;i<3;++i) {
        positions[i]=fine?detail[i]:mul(world[i],nearMatrix);
        positions[i].xy+=float2(1,-1)/1024;
    }
    return fine || !inset;
}
void directional(ModelVertex vertices[3],bool fine,inout TriangleStream<ModelVertex> output) {
    float4 positions[3]={(float4)0,(float4)0,(float4)0};
    if (!actorDirectional(vertices,fine,positions)) return;
    [unroll] for (uint i=0;i<3;++i) {
        ModelVertex v=vertices[i];
        v.position=positions[i];
        output.Append(v);
    }
}
[maxvertexcount(3)]
void ActorProject(triangle ModelVertex v[3],inout TriangleStream<ModelVertex> outVertices) { directional(v,false,outVertices); }
[maxvertexcount(3)]
void ActorFineProject(triangle ModelVertex v[3],inout TriangleStream<ModelVertex> outVertices) { directional(v,true,outVertices); }

// The compact path is only for pixel shaders whose complete depth program
// is the vertex alpha test. Native clip distances remain active on every face.
struct AlphaVertex {
    float4 position:SV_Position;
    float alpha:COLOR0;
    float4 clip0:SV_ClipDistance0;
    float2 clip1:SV_ClipDistance1;
};
AlphaVertex alphaVertex(ModelVertex source,float4 position) {
    AlphaVertex v;
    v.position=position; v.alpha=source.colors[0].w;
    v.clip0=source.clip0; v.clip1=source.clip1;
    return v;
}
void alphaDirectional(ModelVertex vertices[3],bool fine,inout TriangleStream<AlphaVertex> output) {
    float4 positions[3]={(float4)0,(float4)0,(float4)0};
    if (!actorDirectional(vertices,fine,positions)) return;
    [unroll] for (uint i=0;i<3;++i) output.Append(alphaVertex(vertices[i],positions[i]));
}
[maxvertexcount(3)]
void ActorAlphaProject(triangle ModelVertex v[3],inout TriangleStream<AlphaVertex> result) { alphaDirectional(v,false,result); }
[maxvertexcount(3)]
void ActorAlphaFine(triangle ModelVertex v[3],inout TriangleStream<AlphaVertex> result) { alphaDirectional(v,true,result); }

struct CubeLight { float4 lamp, lower, upper, corners[16]; };
// A packed refresh may target non-contiguous cubes in the full DSV.
uint cubeSlice(float slot,uint index,uint face) {
    return (slot>0 ? uint(slot)-1 : index)*6+face;
}
uint actorFaces(float4 world[3],CubeLight source) {
    float4 lamp=source.lamp;
    float3 a=world[0].xyz-lamp.xyz,b=world[1].xyz-lamp.xyz,c=world[2].xyz-lamp.xyz;
    float3 lo=min(a,min(b,c)),hi=max(a,max(b,c));
    float3 nearest=max(0,max(lo,-hi));
    if (dot(nearest,nearest)>lamp.w*lamp.w) return 0;
    // Exclude only a complete triangle inside this emitter's tagged glass.
    // Other lamps and both directional maps still receive its shadow.
    const float tolerance=.04;
    [branch] if (source.lower.w>0 && all(lo+lamp.xyz>=source.lower.xyz-tolerance) && all(hi+lamp.xyz<=source.upper.xyz+tolerance)) {
        bool3 found=false;
        [loop] for (uint k=0;k<uint(source.lower.w);++k) {
            float3 p=source.corners[k].xyz;
            found.x=found.x || all(abs(world[0].xyz-p)<=tolerance);
            found.y=found.y || all(abs(world[1].xyz-p)<=tolerance);
            found.z=found.z || all(abs(world[2].xyz-p)<=tolerance);
        }
        if (all(found)) return 0;
    }
    // Every visible point must reach the near plane and its forward
    // coordinate must dominate both transverse axes. Bound that minimum
    // once per triangle. Ties stay on both faces at cube seams.
    float forward=max(.1,max(nearest.x,max(nearest.y,nearest.z)));
    return (hi.x>=forward?1u:0u) | (-lo.x>=forward?2u:0u) |
              (hi.y>=forward?4u:0u) | (-lo.y>=forward?8u:0u) |
              (hi.z>=forward?16u:0u) | (-lo.z>=forward?32u:0u);
}
// The D3D cube convention is independent of the game's world up axis.
bool actorFace(float4 world[3],float4 lamp,uint face,out float4 clipPosition[3]) {
    float scale=lamp.w/(lamp.w-.1);
    [unroll] for (uint j=0;j<3;++j) {
        float3 d=world[j].xyz-lamp.xyz;
        float3 p=face==0?float3(-d.z,d.y,d.x):face==1?float3(d.z,d.y,-d.x):
                 face==2?float3(d.x,-d.z,d.y):face==3?float3(d.x,d.z,-d.y):
                 face==4?d:float3(-d.x,d.y,-d.z);
        clipPosition[j]=float4(p.xy,(p.z-.1)*scale,p.z);
    }
    float4 left=clipPosition[0],mid=clipPosition[1],right=clipPosition[2];
    return !(any(max(max(left.wwww+float4(left.xy,-left.xy),mid.wwww+float4(mid.xy,-mid.xy)),
                    right.wwww+float4(right.xy,-right.xy))<0) || max(left.z,max(mid.z,right.z))<0);
}
// The original material owns the pixel shader. Clip small moving casters in
// the spare seventh clip distance without changing either native clip vector.
float3 casterClip(float2 nativeClip,float3 offset,float inner) {
    return float3(nativeClip,inner>0?length(offset)-inner:1);
}
cbuffer CubeLamps:register(b1) { CubeLight lamps[8]; }
struct CubeVertex {
    float4 position:SV_Position;
    float4 colors[2]:COLOR0;
    float4 texcoords[8]:TEXCOORD0;
    float4 fog:FOG0;
    float4 clip0:SV_ClipDistance0;
    float3 clip1:SV_ClipDistance1;
    uint slice:SV_RenderTargetArrayIndex;
};
[instance(8)] [maxvertexcount(18)]
void ActorPointProject(triangle ModelVertex vertices[3],uint index:SV_GSInstanceID,inout TriangleStream<CubeVertex> output) {
    float4 lamp=lamps[index].lamp,world[3];
    if (lamp.w<=.1 || !actorWorld(vertices,world)) return;
    uint mask=actorFaces(world,lamps[index]);
    [loop] while (mask) {
        uint face=firstbitlow(mask);
        mask&=mask-1;
        float4 clipPosition[3];
        if (!actorFace(world,lamp,face,clipPosition)) continue;
        [unroll] for (uint i=0;i<3;++i) {
            CubeVertex v;
            v.position=clipPosition[i]; v.slice=cubeSlice(lamps[index].corners[0].w,index,face);
            v.colors=vertices[i].colors; v.texcoords=vertices[i].texcoords;
            v.fog=vertices[i].fog; v.clip0=vertices[i].clip0;
            v.clip1=casterClip(vertices[i].clip1,world[i].xyz-lamp.xyz,lamps[index].upper.w);
            output.Append(v);
        }
        output.RestartStrip();
    }
}

// Four lights per GS instance. At most 4 * 6 * 3 * 13 = 936 output
// components and 8 * 72 = 576 vertices across instances. Keep the same
// D16 cube slices as the full material path, including partial final groups.
cbuffer AlphaLamps:register(b1) { CubeLight cluster[32]; }
struct AlphaCube {
    float4 position:SV_Position;
    float alpha:COLOR0;
    float4 clip0:SV_ClipDistance0;
    float3 clip1:SV_ClipDistance1;
    uint slice:SV_RenderTargetArrayIndex;
};
[instance(8)] [maxvertexcount(72)]
void ActorAlphaPoint(triangle ModelVertex vertices[3],uint group:SV_GSInstanceID,inout TriangleStream<AlphaCube> output) {
    float4 world[3];
    if (!actorWorld(vertices,world)) return;
    [loop] for (uint index=group*4;index<group*4+4;++index) {
        float4 lamp=cluster[index].lamp;
        if (lamp.w<=.1) continue;
        uint mask=actorFaces(world,cluster[index]);
        [loop] while (mask) {
            uint face=firstbitlow(mask);
            mask&=mask-1;
            float4 clipPosition[3];
            if (!actorFace(world,lamp,face,clipPosition)) continue;
            [unroll] for (uint i=0;i<3;++i) {
                AlphaCube v;
                v.position=clipPosition[i]; v.slice=cubeSlice(cluster[index].corners[0].w,index,face);
            v.alpha=vertices[i].colors[0].w; v.clip0=vertices[i].clip0;
            v.clip1=casterClip(vertices[i].clip1,world[i].xyz-lamp.xyz,cluster[index].upper.w);
                output.Append(v);
            }
            output.RestartStrip();
        }
    }
}
Texture2D<float> staticNear:register(t0);
Texture2D<float> actors:register(t1);
float MergeCasters(float4 pixel:SV_Position):SV_Target {
    return min(staticNear.Load(int3(pixel.xy,0)),actors.Load(int3(pixel.xy,0)));
}
float ActorMin4(float4 pixel:SV_Position):SV_Target {
    int2 base=int2(pixel.xy)*4;
    float depth=1;
    [unroll] for (int y=0;y<4;++y) [unroll] for (int x=0;x<4;++x)
        depth=min(depth,staticNear.Load(int3(base+int2(x,y),0)));
    return depth;
}

cbuffer ProbeCapture:register(b2) {
    row_major float4x4 probeView;
    float4 probeProjection; // projection x/y, view z sign, maximum capture distance
    uint4 probeTile; // first triangle, atlas width, diffuse UV route, bound diffuse
};
Texture2D<float4> ProbeDiffuse:register(t0);
SamplerState ProbeFilter:register(s0);
cbuffer NativeAlphaTest:register(b1) { float4 nativeAlpha; }
void ActorAlphaDepth(AlphaVertex v) {
    [branch] if (nativeAlpha.x>.5) clip(v.alpha-nativeAlpha.y);
}
#include "../../shaders/detail_shadow_alpha.hlsli"
void GrassShadowCutout(ModelVertex blade) {
    if (nativeAlpha.x<=.5) discard;
    float2 uv=blade.texcoords[0].xy;
    clip(detailShadowCoverage(uv,ProbeDiffuse.Sample(ProbeFilter,uv).a,blade.colors[1].x,true,nativeAlpha.y));
}
void GrassShadow(ModelVertex blade) {
    float2 uv=blade.texcoords[0].xy;
    clip(detailShadowCoverage(uv,ProbeDiffuse.Sample(ProbeFilter,uv).a,blade.colors[1].x,nativeAlpha.x>.5,nativeAlpha.y));
}
struct ProbeVertex { ModelVertex material; float3 world:ACTORWORLD; uint rgb:ACTORCOLOR; };
[maxvertexcount(4)]
void ActorProbeCapture(triangle ModelVertex v[3],uint primitive:SV_PrimitiveID,inout PointStream<ProbeVertex> output) {
    float3 view[3],world[3];
    [unroll] for (uint j=0;j<3;++j) {
        view[j]=float3(v[j].position.xy/probeProjection.xy,v[j].position.w*probeProjection.z);
        world[j]=mul(float4(view[j],1),probeView).xyz;
    }
    float3 nearest=max(0,max(min(view[0],min(view[1],view[2])),-max(view[0],max(view[1],view[2]))));
    bool inRange=dot(nearest,nearest)<=probeProjection.w*probeProjection.w;
    [unroll] for (uint i=0;i<4;++i) {
        // Centroids of the four equal-area subtriangles. Each material sample
        // goes through the stock pixel shader, including its real cutout test.
        float3 weights=i==3?1./3.:float3(i==0?4:1,i==1?4:1,i==2?4:1)/6.;
        ProbeVertex o=(ProbeVertex)0;
        uint texel=(probeTile.x+primitive)*4+i;
        float2 pixel=float2(texel%probeTile.y,texel/probeTile.y)+.5;
        o.material.position=float4(pixel/float(probeTile.y)*float2(2,-2)+float2(-1,1),inRange?.5:2,1);
        o.material.clip0=1; o.material.clip1=1;
        [unroll] for (uint k=0;k<3;++k) {
            o.material.fog+=weights[k]*v[k].fog;
            [unroll] for (uint c=0;c<2;++c) o.material.colors[c]+=weights[k]*v[k].colors[c];
            [unroll] for (uint t=0;t<8;++t) o.material.texcoords[t]+=weights[k]*v[k].texcoords[t];
        }
        float4 coord=o.material.texcoords[probeTile.z>>1];
        float3 color=probeTile.w?ProbeDiffuse.SampleLevel(ProbeFilter,(probeTile.z&1)?coord.wz:coord.xy,0).rgb:.5;
        if (probeTile.w==2) color=hdrEncode(color);
        uint3 bytes=uint3(round(saturate(color)*255));
        o.world=world[min(i,2)]; o.rgb=bytes.x|(bytes.y<<8)|(bytes.z<<16);
        output.Append(o);
    }
}
