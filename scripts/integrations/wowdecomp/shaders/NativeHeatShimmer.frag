#version 450
layout(binding=0) uniform sampler2D scene;
layout(binding=1) uniform sampler2D depthMap;
layout(binding=2) uniform sampler2D liquids;
layout(binding=16,std140) uniform Heat {
    vec4 heatScreen, heatMapping, heatControl, heatRanges;
    vec4 heatFires[8], heatFraction[2];
};
layout(location=0) out vec4 colour;
float heatDepth(vec2 p) { return texelFetch(depthMap,ivec2(p),0).r; }
float heatDistance(float z);
float heatMagma(vec2 p) {
    vec2 s=texelFetch(liquids,ivec2(p),0).rg;
    float bank=floor(s.y);
    return (bank==3.0 || bank==5.0) && s.x<=heatDepth(p) ? heatDistance(s.x) : 0.0;
}
bool heatProtected(vec2 p) {
    if(heatControl.y<0.5) return false;
    float bank=floor(texelFetch(liquids,ivec2(p),0).g);
    return bank>0.0 && bank!=3.0 && bank!=5.0;
}
#define HEAT_GLSL
#include "heat_shimmer.hlsli"
void main() {
    colour=textureLod(scene,heatSample(gl_FragCoord.xy),0.0);
}
