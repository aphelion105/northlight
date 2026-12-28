#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 colour;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D radiance;
layout(set = 0, binding = 2) uniform sampler2D nameMask;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"

void main() {
    vec4 stock = texture(scene, uv);
    vec3 light = max(texture(radiance, uv).rgb, vec3(0));
    if (regs.c[0].x < 0.5) {
        // The stock client and subsequent effects still expect encoded RGB.
        colour = vec4(hdrEncode(min(light, vec3(1))), stock.a);
        return;
    }

    // Apply later changes (AO, atmosphere, water, weather) to the FP16
    // composite. Compare against exactly the UNORM colour they received.
    // Darkening also attenuates the excess above white. Brightening stays
    // additive, so an air-light contribution cannot amplify a lamp.
    vec3 reference = hdrDecode(round(hdrEncode(min(light, vec3(1))) * 255.0) / 255.0);
    vec3 observed = hdrDecode(stock.rgb);
    // The stored colour already includes the restored glyph. Its inverse
    // alpha bounds how much radiance lost to UNORM can still be visible,
    // even for a white name over a saturated light of the same colour.
    float keep = regs.c[0].y > 0.5 ? texelFetch(nameMask, ivec2(gl_FragCoord.xy), 0).r : 1.0;
    vec3 transmission = min((observed + 1e-6) / (reference + 1e-6), vec3(keep));
    colour = vec4(max(observed + (light - reference) * transmission, vec3(0)), stock.a);
}
