#version 450
layout(set = 0, binding = 0) uniform sampler2D surfaceDepth;
layout(set = 0, binding = 1) uniform sampler2D foreground;
layout(location = 0) out vec4 colour;

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    colour = texelFetch(foreground, pixel, 0);
    if (texelFetch(surfaceDepth, pixel, 0).r >= 1. || colour == vec4(0, 0, 0, 1)) discard;
}
