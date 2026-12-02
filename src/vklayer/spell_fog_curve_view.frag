#version 450
// Offscreen fixture view of opacity along the native logarithmic depth curve.
layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D curve;
layout(location = 0) out vec4 colour;

void main() {
    colour = vec4(vec3(textureLod(curve, vec2(uv.x, 0.5), 0.0).a), 1.0);
}
