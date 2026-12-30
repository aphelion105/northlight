#version 450
#extension GL_GOOGLE_include_directive : require
#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
#include "hdr_emission.hlsli"

layout(location=0) in vec4 testColour;
layout(location=0) out vec4 result;
void main(){
    result=vec4(questMarkerColour(testColour.rgb,2.0),testColour.a);
}
