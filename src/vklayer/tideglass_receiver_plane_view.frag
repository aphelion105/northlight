#version 450
layout(set = 0, binding = 0) uniform sampler2D ownership;
layout(location = 0) out vec4 colour;

void main() {
    if (texelFetch(ownership, ivec2(gl_FragCoord.xy), 0).r < .5) discard;
    colour = vec4(1, 0, 1, 0);
}
