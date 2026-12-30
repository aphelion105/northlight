#version 450
#ifdef GRASS_CAST
#extension GL_GOOGLE_include_directive : require
#include "vklayer_actor_records.glsl"
layout(std430,set=3,binding=1) readonly buffer Registers {vec4 rows[];};
#endif
#ifdef QUEST_STAGE
layout(location=0) in vec4 corner;
#endif
layout(location=0) out vec4 color;
#ifdef EXTRA_COLOUR
layout(location=1) out vec4 secondary;
#endif
layout(location=2) out vec4 uv;
#ifdef TERRAIN_STAGE
layout(location=3) out vec4 detail;
#endif
layout(location=10) out float fog0;
layout(location=11) flat out uint draw;

void main(){
    vec2 st=vec2(gl_VertexIndex&1,(gl_VertexIndex>>1)&1)*2.0;
    draw=uint(gl_InstanceIndex);
#ifdef GRASS_CAST
    vec4 depth=rows[draws[draw].shadowBaseOffset+23u];
    gl_Position=vec4((st*vec2(0.20,0.22)+vec2(0.06,-0.36))*4.0,4.0*depth.z+depth.w,4.0);
#else
    gl_Position=vec4((st*2.0-1.0)*4.0,4.0*1.001-0.5005,4.0);
#endif
    color=vec4(0.9,0.8,0.7,0.8);
#ifdef PARTICLE_STAGE
    gl_Position.xy=vec2(0.18,0.0)*4.0+gl_Position.xy*0.055;
    color=vec4(1.0,0.8,0.45,0.75);
#endif
#ifdef EXTRA_COLOUR
#ifdef GRASS_CAST
    secondary=vec4(1.0,0.0,0.0,0.0);
#else
    secondary=vec4(0.02,0.03,0.04,0.0);
#endif
#endif
#ifdef TERRAIN_STAGE
    detail=vec4(0.95,0.94,0.93,0.0);
#endif
    uv=vec4(st,0.0,0.0);
    fog0=0.93;
#ifdef QUEST_STAGE
    gl_Position=vec4(vec2(0.06,-0.8)+corner.xy*vec2(0.88,1.6),0.4,1.0);
    uv.xy=corner.xy;
    fog0=0.18;
#endif
}
