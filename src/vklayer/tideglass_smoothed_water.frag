#version 450
layout(set = 0, binding = 0) uniform sampler2D surfaceDepth;
layout(set = 0, binding = 1) uniform sampler2D smoothedScene;
layout(location = 0) out vec4 colour;

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec2 surface = texelFetch(surfaceDepth, pixel, 0).rg;
    if (surface.r >= 1. || surface.g > .5) discard;
    colour = texelFetch(smoothedScene, pixel, 0);
}
