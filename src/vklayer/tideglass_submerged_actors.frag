#version 450
layout(set = 0, binding = 0) uniform sampler2D sceneColour;
layout(set = 0, binding = 1) uniform sampler2D sceneDepth;
layout(set = 0, binding = 2) uniform sampler2D actorColour;
layout(set = 0, binding = 3) uniform sampler2D actorDepth;
layout(location = 0) out vec4 colour;
layout(location = 1) out float depth;

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float actor = texelFetch(actorDepth, pixel, 0).r;
    colour = texelFetch(sceneColour, pixel, 0);
    depth = texelFetch(sceneDepth, pixel, 0).r;
    if (actor < depth) {
        colour.rgb = texelFetch(actorColour, pixel, 0).rgb;
        depth = actor;
    }
}
