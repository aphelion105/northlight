#version 450
layout(location=0) in vec4 position;
layout(std430,set=3,binding=0) readonly buffer Draws { uint words[]; } draws;
layout(std430,set=3,binding=1) readonly buffer Rows { vec4 values[]; } rows;
void main(){
    uint bone=draws.words[uint(gl_InstanceIndex)*40u+37u];
    if(bone==0u){gl_Position=vec4(0,0,0,1);return;}
    vec3 p=vec3(dot(position,rows.values[bone]),dot(position,rows.values[bone+1u]),dot(position,rows.values[bone+2u]));
    gl_Position=vec4(p.xy*vec2(1.2,2.1),1.001*p.z-.5005,p.z);
}
