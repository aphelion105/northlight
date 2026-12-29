// Only called by a proven additive draw. The native blend unit owns alpha.
#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
#include "hdr_emission.hlsli"
vec3 nlHdrEmission(vec3 encoded) {
    vec3 light = hdrDecode(clamp(encoded, 0.0, 16.0));
    return hdrEncode(hdrEmitterRadiance(light));
}


#ifdef NORTHLIGHT_HDR_MRT
layout(location = 1) out vec4 nlEmission;
void nlSplitEmission(inout vec4 colour, uint flags) {
    // Both targets use the native RGB blend. Drop the additive source from
    // the encoded attachment and let the blend unit apply its alpha once.
    // Ordinary alpha-over draws attenuate prior light by the same coverage.
    float opacity = clamp(colour.a, 0.0, 1.0);
    if ((flags & 8u) != 0u) {
        nlEmission = vec4(hdrDecode(colour.rgb), opacity);
        colour.rgb = vec3(0.0);
    } else {
        nlEmission = vec4((flags & 32u) != 0u ? colour.rgb : vec3(0.0), opacity);
    }
    colour.a = opacity;
}
#endif
