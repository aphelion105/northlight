#version 450
layout(set = 0, binding = 0) uniform sampler2D depth;
layout(location = 0) out float deviceDepth;

void main() {
    deviceDepth = texelFetch(depth, ivec2(gl_FragCoord.xy), 0).r;
}
