#version 450
#extension GL_GOOGLE_include_directive : require
layout(location=0) in vec2 uv;
layout(location=0) out vec4 color;
layout(set=0,binding=0) uniform sampler2D scene;
layout(set=0,binding=4) uniform sampler2D effects;
layout(std140,set=0,binding=16) uniform Regs { vec4 c[256]; } regs;
vec3 rainScene(vec2 p){return textureLod(scene,p,0.0).rgb;}
#include "lens_material.glsl"
void main(){
    float aspect=regs.c[10].z;
    if(regs.c[10].x>1.5){
        color=dustCoating(uv,aspect,regs.c[11].y,regs.c[10].w,regs.c[11].zw);
    }else{
        if(lensEdge(uv,aspect)>.30)discard;
        vec2 p=uv*vec2(1024,576)-.5;
        float ice=weatherBilinear(p,false);
        vec2 grad=ice-vec2(weatherBilinear(p+vec2(1,0),false),weatherBilinear(p+vec2(0,1),false));
        color=frostCoating(uv,aspect,regs.c[11].x,regs.c[0].y,ice,grad);
    }
    color.a*=1.0-textureLod(effects,uv,0.0).a;
}
