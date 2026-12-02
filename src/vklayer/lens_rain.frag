#version 450
#extension GL_GOOGLE_include_directive : require
layout(location=2) in vec4 uv;
layout(location=3) in vec4 delta;
layout(location=4) in vec4 flow;
layout(location=5) in vec4 shape;
layout(location=0) out vec4 color;
layout(set=0,binding=0) uniform sampler2D scene;
layout(set=0,binding=4) uniform sampler2D effects;
layout(std140,set=0,binding=16) uniform Regs { vec4 c[256]; } regs;
vec3 rainScene(vec2 p) { return textureLod(scene,p,0.0).rgb; }
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define frac fract
#define rsqrt inversesqrt
#define lerp mix
#define saturate(x) clamp(x,0.0,1.0)
#include "rain_lens.hlsli"
#define LENS_BRANCH
#include "snow_lens.hlsli"
void main() {
    color=snowGlass(uv.xy,delta.xy,flow.x,flow.y,flow.z,flow.w,shape.y,shape.z,shape.w,regs.c[10].z,abs(dFdy(delta.y)));
    if (color.a > 0.0) color.a *= shape.x * regs.c[10].y * (1.0 - textureLod(effects,uv.xy,0.0).a);
}
