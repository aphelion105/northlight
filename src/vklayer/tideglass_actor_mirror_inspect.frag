#version 450
layout(set = 0, binding = 0) uniform sampler2D reflectedColour;
layout(set = 0, binding = 1) uniform sampler2D reflectedDepth;
layout(location = 0) out vec4 colour;

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float depth = texelFetch(reflectedDepth, pixel, 0).r;
    colour = vec4(texelFetch(reflectedColour, pixel, 0).rgb, depth < 1.0 ? 1.0 : 0.0);
}
