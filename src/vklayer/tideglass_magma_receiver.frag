#version 450
layout(set = 0, binding = 0) uniform sampler2D visibleMagma;
layout(set = 0, binding = 1) uniform sampler2D visibleWater;
layout(set = 0, binding = 2) uniform sampler2D worldDepth;
layout(set = 0, binding = 3) uniform sampler2D preLiquidDepth;
layout(set = 0, binding = 4) uniform sampler2D effectCoverage;
layout(set = 0, binding = 5) uniform sampler2D afterMagma;
layout(set = 0, binding = 6) uniform sampler2D visibleFel;
layout(set = 0, binding = 16, std140) uniform RegisterRows { vec4 bracket; }; // x: native depth bracket, y: fel draws exist
layout(location = 0) out vec2 receiver;

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float z = texelFetch(worldDepth, pixel, 0).r;
    bool magma = texelFetch(visibleMagma, pixel, 0).r < .5;
    bool water = texelFetch(visibleWater, pixel, 0).r < .5;
    bool covered = any(greaterThan(texelFetch(effectCoverage, pixel, 0), vec4(0)));
    float before = texelFetch(preLiquidDepth, pixel, 0).r;
    float after = bracket.x > .5 ? texelFetch(afterMagma, pixel, 0).r : z;
    bool marked = magma && !water && !covered && z > 0.0 && z < 1.0 && z == after && after < before;
    // Native Tideglass surface columns use material 3 for magma.
    // A negative depth marks fel magma.
    bool fel = bracket.y > .5 && texelFetch(visibleFel, pixel, 0).r < .5;
    receiver = marked ? vec2(fel ? -z : z, 3.0) : vec2(1.0, 0.0);
}
