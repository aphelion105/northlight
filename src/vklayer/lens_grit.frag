#version 450
#extension GL_GOOGLE_include_directive : require
layout(location=2) in vec4 uv;
layout(location=3) in vec4 delta;
layout(location=4) in vec4 flow;
layout(location=5) in vec4 shape;
layout(location=0) out vec4 color;
layout(set=0,binding=4) uniform sampler2D effects;
layout(std140,set=0,binding=16) uniform Regs {vec4 c[256];} regs;
vec3 rainScene(vec2 p){return vec3(0);}
#include "lens_material.glsl"
void main(){
    color=sandGrain(delta.xy,flow.x,regs.c[0].y,shape.y);
    color.a*=shape.x*regs.c[10].y*(1.0-textureLod(effects,uv.xy,0.0).a);
}
