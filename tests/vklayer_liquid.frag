#version 450
// tests/vklayer_gpu.cpp: the water quad. The test manifest names it psLiquid, so the layer classes it liquid.
layout(push_constant) uniform Quad { vec4 rect; vec4 color; float depth; } quad;
layout(location = 0) out vec4 result;

void main()
{
#ifdef NORTHLIGHT_TEST_SURFACE
    if (gl_FragCoord.x >= 215 && gl_FragCoord.x < 228 && gl_FragCoord.y >= 119 && gl_FragCoord.y < 145)
        discard;
#endif
#ifdef NORTHLIGHT_TEST_MAGMA
    if (gl_FragCoord.x >= 110 && gl_FragCoord.x < 122 && gl_FragCoord.y >= 119 && gl_FragCoord.y < 145)
        discard;
#endif
    result = vec4(quad.color.rgb, min(quad.color.a, 1.0));
}
