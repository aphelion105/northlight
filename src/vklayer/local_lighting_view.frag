#version 450
// Fixture-only debug view of the local-lighting buffer (NORTHLIGHT_TEST_LOCAL_LIGHTING_VIEW): the half-resolution image,
// stretched over the world target.
layout(set = 0, binding = 0) uniform sampler2D lighting;
layout(location = 0) in vec2 effectUV;
layout(location = 0) out vec4 colour;
void main()
{
    colour = texture(lighting, effectUV);
}
