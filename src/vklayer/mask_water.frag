#version 450
// Replaces the pixel shader of liquid draws replayed into the water mask (attachment 1 of the mask pass):
// a liquid fragment that passes the depth test against the finished world depth marks its pixel.
layout(location = 1) out vec4 water;

void main()
{
    water = vec4(1.0);
}
