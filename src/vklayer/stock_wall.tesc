#version 450
#extension GL_GOOGLE_include_directive : require
#include "wmo_subdivision.hlsli"

layout(vertices=3) out;
layout(location=0) in vec4 inColour[];
layout(location=2) in vec4 inUV[];
layout(location=10) in float inFog[];
layout(location=11) flat in uint inDraw[];
layout(location=0) out vec4 outColour[];
layout(location=2) out vec4 outUV[];
layout(location=10) out float outFog[];
layout(location=11) flat out uint outDraw[];
layout(constant_id=0) const float reach=16.0;
layout(constant_id=1) const float detail=4.0;

float edgeLevel(vec4 a,vec4 b) {
    float z=max(0.0,min(a.w,b.w));
    if(z>=reach || max(a.w,b.w)<=0.01)return 1.0;
    // Use a fixed reference extent to bound work independently of swapchain size.
    vec2 delta=(a.xy/max(a.w,0.1)-b.xy/max(b.w,0.1))*vec2(960,540);
    return nlWallLevel(length(delta),z,reach,detail);
}
void main() {
    gl_out[gl_InvocationID].gl_Position=gl_in[gl_InvocationID].gl_Position;
    outColour[gl_InvocationID]=inColour[gl_InvocationID];
    outUV[gl_InvocationID]=inUV[gl_InvocationID];
    outFog[gl_InvocationID]=inFog[gl_InvocationID];
    outDraw[gl_InvocationID]=inDraw[gl_InvocationID];
    if(gl_InvocationID==0) {
        vec4 a=gl_in[0].gl_Position,b=gl_in[1].gl_Position,c=gl_in[2].gl_Position;
        vec3 levels=vec3(1);
        if(inDraw[0]!=0u && inDraw[0]==inDraw[1] && inDraw[0]==inDraw[2] &&
           !any(greaterThan(min(a.xy-a.w,min(b.xy-b.w,c.xy-c.w)),vec2(2))) &&
           !any(greaterThan(min(-a.xy-a.w,min(-b.xy-b.w,-c.xy-c.w)),vec2(2))))
            levels=vec3(edgeLevel(b,c),edgeLevel(c,a),edgeLevel(a,b));
        gl_TessLevelOuter[0]=levels.x;
        gl_TessLevelOuter[1]=levels.y;
        gl_TessLevelOuter[2]=levels.z;
        gl_TessLevelInner[0]=max(levels.x,max(levels.y,levels.z));
    }
}
