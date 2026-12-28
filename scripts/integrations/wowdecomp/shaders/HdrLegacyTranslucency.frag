#version 450
layout(set = 0, binding = 0) uniform sampler2D background;
#ifndef PREPARE_LEGACY_LAYER
layout(set = 0, binding = 1) uniform sampler2D legacyLayer;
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
    // The BGRA8 layer has already blended the bounded background in encoded
    // RGB. Apply the same transmission to its missing FP16 highlight range.
    vec3 colour = legacy.rgb + max(base.rgb - 1.0, vec3(0.0)) * legacy.a;
    outputColour = vec4(colour, base.a);
#endif
}
