#version 450
#extension GL_EXT_nonuniform_qualifier : require
layout(location=0) in vec4 color;
#ifdef EXTRA_COLOUR
layout(location=1) in vec4 secondary;
#endif
layout(location=2) in vec4 uv;
#ifdef TERRAIN_STAGE
layout(location=3) in vec4 detail;
#endif
#ifdef WORLD_STAGE
layout(location=10) in float fog0;
#endif
layout(location=11) flat in uint draw;
layout(location=0) out vec4 result;
layout(set=0,binding=0) uniform sampler2D diffuse;
layout(set=0,binding=1) uniform sampler2D declaredOnly;
layout(set=2,binding=0) uniform sampler2D atlas[];
#extension GL_GOOGLE_include_directive : require
#include "vklayer_actor_records.glsl"

vec4 sampleSurface(uint stage,vec2 at,sampler2D fallback){
    if(draw!=0u){
        uint index=draws[draw].texIndices[stage]&65535u;
        if(index!=0u&&(draws[draw].flags&5u)!=0u)return texture(atlas[nonuniformEXT(index)],at);
    }
    return texture(fallback,at);
}

void main(){
    result=sampleSurface(0u,uv.xy,diffuse)*color;
    if(result.a<0.25)discard;
#ifdef EXTRA_COLOUR
#ifdef GRASS_CAST
    result.a*=secondary.x;
#else
    result.rgb+=secondary.rgb;
#endif
#endif
#ifdef TERRAIN_STAGE
    result.rgb*=detail.rgb;
#endif
#ifdef WORLD_STAGE
    result.rgb*=fog0;
#endif
}
