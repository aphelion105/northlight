#version 450
// tests/vklayer_gpu.cpp: the effect quad. Unlisted in the test manifest, so the layer classes it fixedfunction.
layout(push_constant) uniform Quad { vec4 rect; vec4 color; float depth; } quad;
layout(location = 0) out vec4 result;

void main()
{
    result = quad.color;
}
