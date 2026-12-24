#version 450
layout(set = 0, binding = 0) uniform sampler2D magmaReceiver;
layout(set = 0, binding = 1) uniform sampler2D magmaHalo;
layout(set = 0, binding = 2) uniform sampler2D beforeShade;
layout(set = 0, binding = 3) uniform sampler2D afterShade;
layout(set = 0, binding = 4) uniform sampler2D visibleMagma;
layout(set = 0, binding = 5) uniform sampler2D visibleWater;
layout(set = 0, binding = 6) uniform sampler2D effectCoverage;
layout(set = 0, binding = 7) uniform sampler2D worldDepth;
layout(set = 0, binding = 8) uniform sampler2D beforeMagma;
layout(set = 0, binding = 9) uniform sampler2D afterMagma;
layout(set = 0, binding = 10) uniform sampler2D colourBeforeMagma;
layout(set = 0, binding = 11) uniform sampler2D colourAfterMagma;
layout(set = 0, binding = 12) uniform sampler2D colourFinal;
layout(set = 0, binding = 16, std140) uniform RegisterRows { vec4 display; };
layout(location = 0) out vec4 colour;

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    if (display.x > 4.5) {
        colour = vec4(0);
        if (texelFetch(visibleMagma, pixel, 0).r >= .5) return;
        vec3 before = texelFetch(colourBeforeMagma, pixel, 0).rgb;
        vec3 after = texelFetch(colourAfterMagma, pixel, 0).rgb;
        vec3 delta = abs(after - before);
        float change = max(delta.r, max(delta.g, delta.b));
        if (change == 0.0) return;
        float afterDepth = texelFetch(afterMagma, pixel, 0).r;
        bool depthWritten = afterDepth < texelFetch(beforeMagma, pixel, 0).r;
        bool survived = all(equal(after, texelFetch(colourFinal, pixel, 0).rgb)) &&
            afterDepth == texelFetch(worldDepth, pixel, 0).r;
        colour = vec4(change, float(depthWritten), float(survived), 0);
        return;
    }
    if (display.x > 3.5) {
        colour = texelFetch(visibleMagma, pixel, 0).r < .5 ? vec4(1,1,1,0) : vec4(0);
        return;
    }
    vec2 receiver = texelFetch(magmaReceiver, pixel, 0).rg;
    if (display.x > 2.5) {
        if (receiver.y != 3.0) {
            // Write a complete classification image so native saturated RGB
            // cannot be mistaken for an encoded positive receiver.
            colour = vec4(0);
            if (texelFetch(visibleMagma, pixel, 0).r < .5) {
                if (texelFetch(visibleWater, pixel, 0).r < .5) colour.b = 1;
                else if (any(greaterThan(texelFetch(effectCoverage, pixel, 0), vec4(0)))) colour.g = 1;
                else {
                    colour.r = 1; // failed the opaque prefix or native depth-write test
                    if (display.y > .5) {
                        float before = texelFetch(beforeMagma, pixel, 0).r;
                        float after = texelFetch(afterMagma, pixel, 0).r;
                        if (after < before && texelFetch(worldDepth, pixel, 0).r != after) colour.g = 1;
                    }
                }
            }
            return;
        }
        vec3 delta = abs(texelFetch(afterShade, pixel, 0).rgb - texelFetch(beforeShade, pixel, 0).rgb);
        colour = vec4(max(delta.r, max(delta.g, delta.b)), 1, 1, 0);
        return;
    }
    if (receiver.y != 3.0) discard;
    if (display.x > 1.5) {
        ivec2 cell = min(ivec2(gl_FragCoord.xy) / 4, textureSize(magmaHalo, 0) - 1);
        vec4 halo = texelFetch(magmaHalo, cell, 0);
        colour = vec4(halo.r, halo.g, halo.a, 0);
    } else {
        colour = vec4(abs(receiver.x), 0, 1, 0);
    }
}
