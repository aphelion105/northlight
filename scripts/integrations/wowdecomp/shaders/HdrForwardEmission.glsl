// Only called by a proven additive draw. The native blend unit owns alpha.
#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
#include "hdr_emission.hlsli"
vec3 nlHdrEmission(vec3 encoded) {
    vec3 light = hdrDecode(clamp(encoded, 0.0, 16.0));
    return hdrEncode(hdrEmitterRadiance(light));
}
