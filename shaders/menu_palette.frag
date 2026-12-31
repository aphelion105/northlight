#version 450
#extension GL_GOOGLE_include_directive : require
layout(location=0) in vec2 uv;
layout(location=0) out vec4 colour;
layout(set=0,binding=0) uniform sampler2D finalDepth;
layout(std140,set=0,binding=16) uniform Regs { vec4 c[256]; } regs;
#define NORTHLIGHT_GLSL
#include "sky_dome_gradient.hlsli"

void main(){
    // Match the D3D11 depth-equal test at the clear value. Keep character and backdrop geometry.
    if(texelFetch(finalDepth,ivec2(gl_FragCoord.xy),0).r<1.0)discard;
    vec2 ray=(uv*vec2(2,-2)+vec2(-1,1))/regs.c[0].xy;
    float height=normalize(ray.x*regs.c[1].xyz+ray.y*regs.c[2].xyz+regs.c[3].xyz).z;
    if(height<-0.05)discard;
    colour=vec4(skyDomePalette(height,regs.c[4].rgb,regs.c[5].rgb,regs.c[6].rgb,
                              regs.c[7].rgb,regs.c[8].rgb,regs.c[9].rgb),0.0);
}
