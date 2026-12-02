#version 450
layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D bloom;
layout(location = 0) out vec4 outputColour;
void main() {
    vec4 colour = texture(scene, uv);
    vec3 glow = texture(bloom, uv).rgb;
    outputColour = vec4(clamp(colour.rgb + glow * (1.0 - clamp(colour.rgb, 0.0, 1.0)), 0.0, 1.0), colour.a);
}
