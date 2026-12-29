#version 450
#extension GL_GOOGLE_include_directive : require
layout(set = 0, binding = 0) uniform sampler2D legacyScene;
layout(set = 0, binding = 1) uniform sampler2D linearEmission;
layout(location = 0) out vec4 outputColour;

#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
#include "hdr_emission.hlsli"

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec4 colour = texelFetch(legacyScene, pixel, 0);
    vec3 light = texelFetch(linearEmission, pixel, 0).rgb;
    // The RGB-only write restores ordinary legacy blends exactly. In
    // particular, a black modulator cannot leak light through a later spark.
    if (any(greaterThan(light, vec3(0))))
        colour.rgb = hdrCompositeEmission(colour.rgb, max(light, vec3(0)), 1.0);
    outputColour = colour;
}
