#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 colour;
layout(set=0,binding=0) uniform sampler2D scene;
layout(set=0,binding=1) uniform sampler2D frostMaterial;
layout(set=0,binding=5) uniform sampler2D effects;
layout(std140,set=0,binding=16) uniform Regs { vec4 c[256]; } regs;

// FrostVignette from surface_effects.hlsl, at Vulkan pixel centres.
void main() {
    float coverage = clamp(regs.c[11].x,0.0,1.0), aspect = regs.c[10].z;
    vec2 edge = min(uv,1.0-uv);
    if(min(edge.x*aspect,edge.y)>.31) discard;
    float ice = texture(frostMaterial,uv).r;
    float threshold = mix(.82,.02,coverage);
    float reveal = smoothstep(threshold,threshold+.18,ice);
    if(reveal<=0.0) discard;
    vec2 gradient = ice - vec2(texture(frostMaterial,uv+vec2(.00195,0)).r,
                              texture(frostMaterial,uv+vec2(0,.00347)).r);
    float facets = min(.22,length(gradient)*2.5)*clamp((ice-.1)*1.6,0.0,1.0);
    float alpha = clamp(.08*ice+.65*facets+.20*ice*ice,0.0,1.0)*coverage*reveal;
    vec3 glass = texture(scene,uv+gradient*vec2(.006/aspect,.006)*coverage).rgb;
    colour = vec4(mix(glass,vec3(.88,.91,.94),.50+.35*facets),alpha*(1.0-texture(effects,uv).a));
}
