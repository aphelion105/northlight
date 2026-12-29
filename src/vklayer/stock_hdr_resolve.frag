#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 colour;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D radiance;
layout(set = 0, binding = 2) uniform sampler2D nameMask;
layout(set = 0, binding = 3) uniform sampler2D additiveMask;
layout(set = 0, binding = 4) uniform sampler2D materialOrReference;
layout(set = 0, binding = 5) uniform sampler2D skyEmission;
layout(set = 0, binding = 6) uniform sampler2D skyLayers;
layout(set = 0, binding = 7) uniform sampler2D sceneDepth;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
#include "hdr_emission.hlsli"
#include "sky_dome_gradient.hlsli"

vec3 composedSky(ivec2 pixel,vec3 native,vec4 layers){
    // Match discRay at the pixel corner used by the shared sky shader.
    vec2 ndc=vec2(pixel)/vec2(textureSize(scene,0))*vec2(2,-2)+vec2(-1,1);
    vec2 ray=ndc/regs.c[1].xy;
    float height=normalize(ray.x*regs.c[2].xyz+ray.y*regs.c[3].xyz+regs.c[4].xyz).z;
    vec3 sky=skyDomePalette(height,regs.c[5].rgb,regs.c[6].rgb,regs.c[7].rgb,regs.c[8].rgb,regs.c[9].rgb,regs.c[10].rgb);
    return skyDomeBackground(native,sky,layers.rgb,layers.a);
}

vec3 additiveExcess(vec3 emitter) {
    // The mask accumulates multiple already-blended emitters. Extend
    // linearly after white so two sparks do not become five light units.
    vec3 source = hdrDecode(clamp(emitter, vec3(0.0), vec3(1.0))) +
              clamp(emitter - 1.0, vec3(0.0), vec3(15.0));
    return max(source - 1.0, vec3(0.0)) + hdrEmitterExcess(source);
}

void main() {
    vec4 stock = texture(scene, uv);
    if (regs.c[0].x < -0.5) {
        // Compare the final visible UNORM triplet against the depth-equal
        // replay. Preserve overlays, water, unrecognised draws and all alpha.
        ivec2 pixel = ivec2(gl_FragCoord.xy);
        vec4 surface = texelFetch(radiance, pixel, 0);
        vec3 raw = surface.rgb;
        vec3 error = abs(stock.rgb - clamp(raw, 0.0, 1.0));
        bool match = regs.c[0].x > -2.5 && all(greaterThanEqual(raw, vec3(0.0))) && all(lessThanEqual(raw, vec3(16.0))) &&
                     all(lessThanEqual(error, vec3(0.58 / 255.0)));
        vec4 effects = texelFetch(additiveMask, pixel, 0);
        bool liquid = texelFetch(nameMask, pixel, 0).r > 0.0;
        bool covered = any(greaterThan(effects, vec4(0))) || liquid;
        // The original and lifted variants have identical depth, material
        // discard and alpha. Validate visibility with the original only.
        if (match && !covered && surface.a > 0.5 && regs.c[0].w > 0.5) {
            vec3 lifted = texelFetch(materialOrReference, pixel, 0).rgb;
            if (all(greaterThanEqual(lifted, vec3(0.0))) && all(lessThanEqual(lifted, vec3(16.0))))
                raw = max(raw, lifted);
        }
        vec3 encoded = match && !covered ? raw : stock.rgb;
        if (regs.c[0].x < -1.5 && !liquid) {
            vec3 extra = vec3(0.0);
            if (any(greaterThan(effects.rgb, vec3(0.735)))) extra = additiveExcess(effects.rgb);
            if (regs.c[0].y > 1.5 && effects.a < 1.0 &&
                texelFetch(sceneDepth, pixel, 0).r >= 1.0 - 1.0 / 16777216.0) {
                vec4 layers = regs.c[1].w > 0.5 ? texelFetch(skyLayers, pixel, 0) : vec4(0,0,0,1);
                if (regs.c[1].x != 0.0 && regs.c[1].y != 0.0)
                    encoded = mix(composedSky(pixel, encoded, layers), encoded, effects.a);
                if (regs.c[1].z > 0.5)
                    extra += texelFetch(skyEmission, pixel, 0).rgb * (layers.a * (1.0 - effects.a));
            }
            if (any(greaterThan(extra, vec3(0.0)))) encoded = hdrEncode(hdrDecode(encoded) + extra);
        }
        colour = vec4(encoded, stock.a);
        return;
    }
    vec3 light = max(texture(radiance, uv).rgb, vec3(0));
    if (regs.c[0].x < 0.5) {
        // The stock client and subsequent effects still expect encoded RGB.
        colour = vec4(hdrEncode(regs.c[0].y > 1.5 ? light : min(light, vec3(1))), stock.a);
        return;
    }

    // Apply later changes (AO, atmosphere, water, weather) to the FP16
    // composite. Compare against exactly the UNORM colour they received.
    // Darkening also attenuates the excess above white. Brightening stays
    // additive, so an air-light contribution cannot amplify a lamp.
    vec3 reference = regs.c[0].w > 0.5
        ? hdrDecode(texelFetch(materialOrReference, ivec2(gl_FragCoord.xy), 0).rgb)
        : hdrDecode(round(hdrEncode(min(light, vec3(1))) * 255.0) / 255.0);
    vec3 observed = hdrDecode(stock.rgb);
    // The stored colour already includes the restored glyph. Its inverse
    // alpha bounds how much radiance lost to UNORM can still be visible,
    // even for a white name over a saturated light of the same colour.
    float keep = regs.c[0].y > 0.5 ? texelFetch(nameMask, ivec2(gl_FragCoord.xy), 0).r : 1.0;
    vec3 transmission = min((observed + 1e-6) / (reference + 1e-6), vec3(keep));
    // Mask RGB is the surviving additive draw contribution. Alpha layers
    // have already attenuated it, and glyph and weather transmission apply
    // once to the remaining excess. Opaque textures alone cannot light up.
    if (regs.c[0].z > 0.5) {
        vec3 emitter = texelFetch(additiveMask, ivec2(gl_FragCoord.xy), 0).rgb;
        light += additiveExcess(emitter);
    }
    colour = vec4(max(observed + (light - reference) * transmission, vec3(0)), stock.a);
}
