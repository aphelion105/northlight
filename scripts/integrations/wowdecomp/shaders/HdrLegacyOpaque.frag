#version 450
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 worldDepth; } regs;
layout(location = 0) out vec4 colour;

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec4 source = texelFetch(scene, pixel, 0);
    vec3 bounded = clamp(source.rgb, 0.0, 1.0);
    if (all(equal(bounded, source.rgb))) discard;
    // The sky and distant horizon occupy a separate range above the world viewport.
    if (texelFetch(depth, pixel, 0).r > regs.worldDepth.x) discard;
    colour = vec4(bounded, source.a);
}
