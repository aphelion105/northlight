#version 450
// tests/vklayer_gpu.cpp: the water quad. The test manifest names it psLiquid, so the layer classes it liquid.
layout(push_constant) uniform Quad { vec4 rect; vec4 color; float depth; } quad;
layout(location = 0) out vec4 result;

void main()
{
    result = vec4(quad.color.rgb, min(quad.color.a, 1.0));
}
