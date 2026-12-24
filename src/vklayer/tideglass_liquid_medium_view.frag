#version 450
layout(set = 0, binding = 0) uniform sampler2D waterSlime;
layout(set = 0, binding = 1) uniform sampler2D magma;
layout(set = 0, binding = 2) uniform sampler2D otherLiquid;
layout(location = 0) out vec4 colour;

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec2 pools = texelFetch(waterSlime, pixel, 0).rg;
    colour = vec4(texelFetch(magma, pixel, 0).r < .5, pools.g < .5, pools.r < .5, 1);
    if (colour.rgb == vec3(0)) {
        if (texelFetch(otherLiquid, pixel, 0).r > .5) discard;
        colour.rgb = vec3(1);
    }
}
