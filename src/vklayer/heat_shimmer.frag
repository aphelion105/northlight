#version 450
#extension GL_GOOGLE_include_directive : require
layout(binding=0) uniform sampler2D scene;
layout(binding=1) uniform sampler2D depthMap;
layout(binding=2) uniform sampler2D effects;
layout(binding=3) uniform sampler2D magma;
layout(binding=4) uniform sampler2D names;
layout(binding=5) uniform sampler2D otherLiquids;
layout(binding=16,std140) uniform Heat {
    vec4 heatScreen, heatMapping, heatControl, heatRanges;
    vec4 heatFires[8], heatFraction[2];
};
layout(location=0) out vec4 colour;

float heatDepth(vec2 p) { return texelFetch(depthMap,ivec2(p),0).r; }
float heatDistance(float z);
float heatMagma(vec2 p) {
    vec2 source=texelFetch(magma,ivec2(p),0).rg;
    return source.g==3.0 ? heatDistance(abs(source.r)) : 0.0;
}
bool heatProtected(vec2 xy) {
    ivec2 p=ivec2(xy);
    return (heatControl.y>0.5 && texelFetch(otherLiquids,p,0).r<0.5) ||
           any(greaterThan(texelFetch(effects,p,0),vec4(0))) ||
           (heatControl.z>0.5 && texelFetch(names,p,0).r<1.0);
}

#define HEAT_GLSL
#include "../../shaders/heat_shimmer.hlsli"
void main() {
    colour=textureLod(scene,heatSample(gl_FragCoord.xy),0.0);
}
