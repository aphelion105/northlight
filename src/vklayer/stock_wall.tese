#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require
#define NORTHLIGHT_GLSL
#include "wmo_subdivision.hlsli"
#include "stock_texture_record.h"
#include "auto_material_height.hlsl"

layout(triangles,fractional_odd_spacing,cw) in;
layout(location=0) in vec4 inColour[];
layout(location=2) in vec4 inUV[];
layout(location=10) in float inFog[];
layout(location=11) flat in uint inDraw[];
layout(location=0) out vec4 outColour;
layout(location=2) out vec4 outUV;
layout(location=10) out float outFog;
layout(location=11) flat out uint outDraw;

layout(constant_id=0) const float reach=16.0;
layout(constant_id=2) const float strength=0.12;
layout(constant_id=3) const float polarity=0.0;
layout(constant_id=4) const float details=1.0;
layout(constant_id=5) const float balance=0.0;

layout(set=2,binding=0) uniform sampler2D textures[];
struct Draw {
    mat4 xform;
    vec4 params;
    vec4 tex[3];
    uvec4 indices;
    uint flags, boneBase, rowBase, pad;
};
layout(std430,set=3,binding=0) readonly buffer Draws { Draw draws[]; };
layout(std430,set=3,binding=1) readonly buffer Rows { vec4 rows[]; };

float signedHeight(sampler2D source,vec2 uv) {
    const vec3 luma=vec3(0.299,0.587,0.114);
    int last=textureQueryLevels(source)-1;
    ivec2 size=textureSize(source,0);
    float mip=clamp(log2(float(max(size.x,size.y))/512.0),0.0,float(last));
    vec3 rgb=textureLod(source,uv,mip).rgb;
    float mean=last>0?dot(textureLod(source,vec2(0.5),float(last)).rgb,luma):0.5;
    float delta=dot(rgb,luma)-mean;
    float chroma=max(rgb.r,max(rgb.g,rgb.b))-min(rgb.r,min(rgb.g,rgb.b));
    float h=nlWorldDetail(delta,chroma,polarity==0.0?details:0.0);
    if(polarity==0.0 && details>0.0) {
        float edge=clamp(abs(rgb.r-rgb.g)/max(max(rgb.r,rgb.g),0.05)*4.0-0.1,0.0,1.0);
        float accent=edge*clamp((rgb.g-rgb.b)/max(rgb.g,0.05)*4.0-0.1,0.0,1.0)*details;
        h=max(h,mix(h,0.35*accent,accent));
    }
    return clamp((polarity==2.0?-h:h)+balance,-0.48,0.48);
}

void main() {
    vec3 w=gl_TessCoord;
    vec4 a=gl_in[0].gl_Position,b=gl_in[1].gl_Position,c=gl_in[2].gl_Position;
    gl_Position=a*w.x+b*w.y+c*w.z;
    outColour=inColour[0]*w.x+inColour[1]*w.y+inColour[2]*w.z;
    outUV=inUV[0]*w.x+inUV[1]*w.y+inUV[2]*w.z;
    outFog=inFog[0]*w.x+inFog[1]*w.y+inFog[2]*w.z;
    outDraw=inDraw[0];
    float edge=nlWallEdge(min(w.x,min(w.y,w.z)),gl_TessLevelInner[0]);
    if(edge<=0.0 || gl_Position.w<=0.01 || gl_Position.w>=reach || outDraw==0u || outDraw>=uint(draws.length()))return;
    uint base=draws[outDraw].rowBase;
    uint slot=nlStockTextureIndex(draws[outDraw].indices.x,draws[outDraw].flags,0u);
    if(slot==0u || base==0u || uint(rows.length())<=22u || base>=uint(rows.length())-22u)return;
    // The translated world VS stores projection c2..c5 at per-draw rows 19..22.
    vec2 scale=vec2(rows[base+19u].x,-rows[base+20u].y);
    if(abs(rows[base+22u].z)<0.0001)return;
    float depthSlope=rows[base+21u].z/rows[base+22u].z;
    if(!(all(greaterThan(abs(scale),vec2(0.01))) && all(lessThan(abs(scale),vec2(64.0))) && abs(depthSlope)<2.0))return;
    vec3 p=vec3(gl_Position.xy/scale,gl_Position.w);
    vec3 n=cross(vec3((b.xy-a.xy)/scale,b.w-a.w),vec3((c.xy-a.xy)/scale,c.w-a.w));
    if(dot(n,n)<1e-18)return;
    n=normalize(n)*sign(dot(n,-p));
    float height=signedHeight(textures[nonuniformEXT(slot)],outUV.xy);
    vec3 move=n*(height*strength*edge*nlWallFade(p.z,reach));
    gl_Position+=vec4(move.xy*scale,move.z*depthSlope,move.z);
}
