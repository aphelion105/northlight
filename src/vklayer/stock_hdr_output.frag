#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 colour;
layout(set = 0, binding = 0) uniform sampler2D presented;
layout(set = 0, binding = 1) uniform sampler2D beforeInterface;
layout(set = 0, binding = 2) uniform sampler2D graded;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
#include "hdr_interface_transfer.glsl"
#include "hdr_output.hlsli"

vec4 composeDisplay() {
    vec4 finalColour = texture(presented, uv);
    // Compare both inputs in the client's bounded drawing space, even
    // when the proxy is backed by the high-precision reference itself.
    finalColour.rgb = clamp(finalColour.rgb, 0.0, 1.0);
    if (regs.c[0].y < 0.5) {
        return vec4(hdrDecode(finalColour.rgb) * regs.c[0].x, finalColour.a);
    }
    // Compare the same bounded reference the client received. The private
    // scene can retain highlights without being mistaken for UI coverage.
    vec3 before = clamp(texture(beforeInterface, uv).rgb, 0.0, 1.0);
    vec3 world = texture(graded, uv).rgb;
    vec3 delta = finalColour.rgb - before;
    if (all(lessThanEqual(abs(delta), vec3(1.0 / 255.0)))) {
        return vec4(world, finalColour.a);
    }
    // Stock alpha is not a transmission mask. Bound the background fraction
    // using the distance to black/white in each channel. This is exact for
    // black veils and white glyphs, an estimate for coloured translucent UI.
    vec3 room = mix(before, 1.0 - before, greaterThan(delta, vec3(0)));
    vec3 cover = abs(delta) / max(room, vec3(1.0 / 255.0));
    float transmission = clamp(1.0 - max(cover.r, max(cover.g, cover.b)), 0.0, 1.0);
    return vec4(hdrInterfaceTransfer(world, before, finalColour.rgb, transmission, regs.c[0].x), finalColour.a);
}

void main() {
    colour = composeDisplay();
    // The panel specifies absolute linear values for its clipped calibration
    // patches. Apply the same final transfer as the rest of the display.
    for (int i = int(regs.c[0].w) - 1; i >= 0; --i) {
        vec4 rect = regs.c[1+2*i];
        if (all(greaterThanEqual(gl_FragCoord.xy, rect.xy)) && all(lessThan(gl_FragCoord.xy, rect.zw))) {
            colour = vec4(regs.c[2+2*i].rgb, 1.0);
            break;
        }
    }
    if (regs.c[0].z > 0.5) colour = vec4(hdr10Transfer(colour.rgb, gl_FragCoord.xy), 1.0);
}
