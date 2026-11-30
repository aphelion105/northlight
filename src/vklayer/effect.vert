#version 450
// The effect host's fullscreen triangle (effect_host.inl). effectUV runs 0..1 across the viewport, as the
// translated effects (build_vulkan_effects.py) expect at location 0.
layout(location = 0) out vec2 effectUV;
void main()
{
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    effectUV = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
