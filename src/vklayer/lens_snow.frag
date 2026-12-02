#version 450
#extension GL_GOOGLE_include_directive : require
layout(location=2) in vec4 uv;
layout(location=3) in vec4 delta;
layout(location=4) in vec4 flow;
layout(location=5) in vec4 shape;
layout(location=0) out vec4 colour;
layout(set=0,binding=0) uniform sampler2D scene;
layout(set=0,binding=2) uniform sampler2D snowAtlas;
layout(set=0,binding=5) uniform sampler2D effects;
layout(std140,set=0,binding=16) uniform Regs { vec4 c[256]; } regs;

vec3 rainScene(vec2 p) { return textureLod(scene,p,0.0).rgb; }
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define frac fract
#define lerp mix
#define saturate(x) clamp(x,0.0,1.0)
#include "../../shaders/rain_lens.hlsli"

// Original atlas morph and refraction from WeatherLensParticle in surface_effects.hlsl.
vec2 snowTile(vec2 p,float index) {
    index = fract(index / 16.0) * 16.0;
    float row = floor(index * .25);
    return (vec2(index - row * 4.0,row) + clamp(p,.01,.99)) * .25;
}

float snowMorph(vec2 p,float seed,float phase,float pixel) {
    float angle = seed * 6.2831853;
    p = vec2(dot(p,vec2(cos(angle),-sin(angle))),dot(p,vec2(sin(angle),cos(angle))));
    vec2 scale = mix(vec2(.75,.7),vec2(1.65,1.25),fract(seed * vec2(7.3,3.7)));
    p = p * scale * .25 + .5;
    float index = floor(phase);
    float lod = max(0.0,log2(32.0 * pixel * max(scale.x,scale.y)));
    float a = textureLod(snowAtlas,snowTile(p,index),lod).r;
    float b = textureLod(snowAtlas,snowTile(p,index+1.0),lod).r;
    vec2 edge = min(p,1.0-p);
    float ice = mix(a,b,smoothstep(0.0,1.0,fract(phase))) * smoothstep(0.0,.035,min(edge.x,edge.y));
    return ice * ice * 1.4;
}

void main() {
    float pixel = abs(dFdy(delta.y));
    vec4 glass = rainGlass(uv.xy,delta.xy,flow.x,flow.y,flow.z,shape.y,shape.w,regs.c[10].z,pixel);
    if(flow.w>0.0) {
        float water = glass.a * (1.0 - flow.w);
        float ice = snowMorph(delta.xy/flow.x,shape.y,shape.z,pixel/flow.x) * flow.w;
        float light = .58 + .42 * clamp(dot(rainScene(uv.xy),vec3(.2126,.7152,.0722))*1.4,0.0,1.0);
        glass.rgb = mix(glass.rgb,vec3(.88,.92,.96)*light,clamp(ice/max(water+ice,.0001),0.0,1.0));
        glass.a = water + ice * .72;
    }
    float mask = 1.0 - textureLod(effects,uv.xy,0.0).a;
    colour = vec4(glass.rgb,clamp(glass.a*shape.x*regs.c[10].y,0.0,1.0)*mask);
}
