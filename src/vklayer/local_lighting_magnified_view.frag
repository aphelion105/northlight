#version 450
// Fixture-only debug view of the lighting buffer and the light history (NORTHLIGHT_TEST_LOCAL_LIGHTING_VIEW=2 or 3): the buffer's
// magnitude, scaled up (its values are small), stretched over the world target.
layout(set = 0, binding = 0) uniform sampler2D lighting;
layout(location = 0) in vec2 effectUV;
layout(location = 0) out vec4 colour;
void main()
{
    colour = vec4(clamp(abs(texture(lighting, effectUV).rgb) * 8192.0, 0.0, 1.0), 1.0);
}
