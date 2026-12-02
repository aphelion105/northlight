#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 colour;
layout(set=0,binding=4) uniform sampler2D sandMaterial;
layout(set=0,binding=5) uniform sampler2D effects;
layout(std140,set=0,binding=16) uniform Regs { vec4 c[256]; } regs;

// SandLens from surface_effects.hlsl. The coating stays fixed to the glass.
void main() {
    float aspect = regs.c[10].z;
    vec2 p = uv*vec2(aspect,1);
    float broad = texture(sandMaterial,p*.035+vec2(.23,.61)).r;
    if(broad<=.58) discard;
    float fine = textureLod(sandMaterial,p*.16+vec2(.71,.17),0.0).r;
    float deposit = smoothstep(.58,.88,broad)*smoothstep(.45,.75,fine);
    vec2 nearest = min(uv,1.0-uv);
    float edge = 1.0-smoothstep(0.0,.18,min(nearest.x*aspect,nearest.y));
    float alpha = regs.c[11].y*deposit*(.055+.08*edge);
    colour = vec4(.45,.35,.22,alpha*(1.0-texture(effects,uv).a));
}
