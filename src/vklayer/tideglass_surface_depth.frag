#version 450
layout(set = 0, binding = 0) uniform sampler2D visibleWater;
layout(set = 0, binding = 1) uniform sampler2D worldDepth;
layout(set = 0, binding = 2) uniform sampler2D preWaterDepth;
layout(set = 0, binding = 3) uniform sampler2D effectCoverage;
layout(location = 0) out vec2 surface;
layout(location = 1) out vec2 receiver;

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float z = texelFetch(worldDepth, pixel, 0).r;
    float opaque = texelFetch(preWaterDepth, pixel, 0).r;
    bool water = texelFetch(visibleWater, pixel, 0).r < .5 && z < opaque;
    // A single texel stands for no mask: the effects are put back after the liquid is painted.
    bool protect = textureSize(effectCoverage, 0).x > 1 && any(greaterThan(texelFetch(effectCoverage, pixel, 0), vec4(0)));
    receiver = water && !protect ? vec2(opaque, z) : vec2(z, 0.);
    surface = vec2(water ? z : 1., float(protect));
}
