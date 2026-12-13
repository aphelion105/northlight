#version 450
#extension GL_GOOGLE_include_directive : require
layout(set = 0, binding = 0) uniform sampler2D background;
#ifndef PREPARE_LEGACY_LAYER
layout(set = 0, binding = 1) uniform sampler2D legacyLayer;

#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
#endif
layout(location = 0) out vec4 outputColour;

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec4 base = texelFetch(background, pixel, 0);
#ifdef PREPARE_LEGACY_LAYER
    outputColour = vec4(base.rgb, 1.0);
#else
    vec4 legacy = texelFetch(legacyLayer, pixel, 0);
    vec3 bounded = clamp(base.rgb, 0.0, 1.0);
    // Keep untouched HDR pixels at their original precision.
    if (legacy.a >= 1.0 && all(lessThanEqual(abs(legacy.rgb - bounded), vec3(0.5 / 255.0)))) discard;
    vec3 colour = legacy.rgb;
    if (legacy.a > 0.0 && any(greaterThan(base.rgb, vec3(1.0)))) {
        vec3 residual = hdrDecode(max(base.rgb, vec3(1.0))) - 1.0;
        colour = hdrEncode(hdrDecode(colour) + residual * legacy.a);
    }
    outputColour = vec4(colour, base.a);
#endif
}
