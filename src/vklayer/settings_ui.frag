#version 450
// The settings panel's pixels. ImGui colours are sRGB-encoded; an sRGB swapchain wants linear values.
layout(set = 0, binding = 0) uniform sampler2D fontAtlas;
layout(push_constant) uniform Transform { vec2 scale; vec2 translate; float srgb; } pc;
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vColour;
layout(location = 0) out vec4 colour;
void main()
{
    vec3 c = vColour.rgb;
    if (pc.srgb > 0.5)
        c = mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
    colour = vec4(c, vColour.a) * texture(fontAtlas, vUV);
}
