#version 450

// Shaped like the stock Combiners_Mod pixel shader for nlvk::foldSpellFog: texture times
// vertex colour, alpha test, legacy fog, one Location 0 vec4 output written and read by component.
layout(location = 0) in vec4 color0;
layout(location = 2) in vec4 texcoord0;
layout(location = 10) in float fog0;
layout(location = 0) out vec4 colour;

layout(set = 0, binding = 0) uniform sampler2D s0;
layout(std140, set = 1, binding = 0) uniform Regs {
    vec4 p[16];
    vec4 misc;
} regs;

void main() {
    vec4 shaded = texture(s0, texcoord0.xy) * color0;
    colour.a = shaded.a;
    vec3 legacyFog = regs.p[2].rgb;
    vec3 fogged = fog0 * (shaded.rgb - legacyFog) + legacyFog;
    colour.r = fogged.r;
    colour.g = fogged.g;
    colour.b = fogged.b;
    float alphaRef = regs.misc.x;
    if (alphaRef > 0.0 && colour.a < alphaRef) discard;
}
