#version 450
// ContactBloomRgb from shaders/effects.hlsl, at half resolution.
layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 outputColour;

vec3 bright(vec2 at) {
    vec3 colour = texture(scene, at).rgb;
    float luminance = dot(colour, vec3(0.2126, 0.7152, 0.0722));
    return colour * clamp((luminance - 0.72) / 0.28, 0.0, 1.0);
}

void main() {
    vec2 stepSize = 4.0 * regs.c[0].xy;
    vec2 x = vec2(stepSize.x, 0.0), y = vec2(0.0, stepSize.y);
    vec3 glow = 4.0 * bright(uv) + bright(uv - x) + bright(uv + x) + bright(uv - y) + bright(uv + y);
    outputColour = vec4(glow * (0.125 * regs.c[2].x), 1.0);
}
