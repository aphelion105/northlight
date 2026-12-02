#version 450
layout(location=2) in vec4 uv;
layout(location=3) in vec4 delta;
layout(location=4) in vec4 flow;
layout(location=5) in vec4 shape;
layout(location=0) out vec4 colour;
layout(set=0,binding=4) uniform sampler2D sandMaterial;
layout(set=0,binding=5) uniform sampler2D effects;
layout(std140,set=0,binding=16) uniform Regs { vec4 c[256]; } regs;

// The sand branch of WeatherLensParticle from surface_effects.hlsl.
void main() {
    vec2 local = delta.xy/max(flow.x,.0001);
    vec2 sampleUV = local*.03+vec2(shape.y,shape.y*.73);
    float grain = textureLod(sandMaterial,sampleUV,log2(max(1.0,3.84*abs(dFdy(delta.y))/flow.x))).r;
    float silhouette = 1.0-smoothstep(.20,1.0,length(local*vec2(.8+.4*shape.y,1)));
    float alpha = silhouette*(.25+.55*grain)*shape.x*regs.c[10].y;
    colour = vec4(mix(vec3(.19,.14,.08),vec3(.58,.46,.29),grain),alpha*(1.0-texture(effects,uv.xy).a));
}
