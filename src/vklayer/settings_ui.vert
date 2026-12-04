#version 450
// The settings panel's vertices (settings_overlay.inl): ImGui pixel positions to clip space.
layout(location = 0) in vec2 inPosition;
layout(location = 1) in vec2 inUV;
layout(location = 2) in vec4 inColour;
layout(push_constant) uniform Transform { vec2 scale; vec2 translate; float srgb; } pc;
layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vColour;
void main()
{
    vUV = inUV;
    vColour = inColour;
    gl_Position = vec4(inPosition * pc.scale + pc.translate, 0.0, 1.0);
}
