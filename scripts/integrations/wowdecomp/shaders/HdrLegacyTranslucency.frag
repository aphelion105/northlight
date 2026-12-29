#version 450
#extension GL_GOOGLE_include_directive : require
layout(set = 0, binding = 0) uniform sampler2D background;
#ifndef PREPARE_LEGACY_LAYER
layout(set = 0, binding = 1) uniform sampler2D legacyLayer;
#endif
layout(location = 0) out vec4 outputColour;

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec4 base = texelFetch(background, pixel, 0);
#ifdef PREPARE_LEGACY_LAYER
    outputColour = vec4(clamp(base.rgb, 0.0, 1.0), 1.0);
#else
    vec4 legacy = texelFetch(legacyLayer, pixel, 0);
    vec3 bounded = clamp(base.rgb, 0.0, 1.0);
    // Keep untouched HDR pixels at their original precision.
    if (legacy.a >= 1.0 && all(equal(legacy.rgb, bounded))) discard;
    // The separate FP16 layer blends on a bounded copy, retaining even a
    // sub-code addition against white. Restore the unblended excess once.
    // Multiplicative materials darken RGB without reducing transmission.
    // For channels above white the layer starts at one, so its remaining
    // value bounds transmission even for a fully black banner or decal.
    vec3 visible = max(legacy.rgb, vec3(0.0));
    vec3 retained = min(visible, vec3(clamp(legacy.a, 0.0, 1.0)));
    vec3 colour = visible + max(base.rgb - 1.0, vec3(0.0)) * retained;
    outputColour = vec4(colour, base.a);
#endif
}
