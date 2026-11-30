#version 450
// The effect host's scene copy: the world colour, texel for texel.
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(location = 0) out vec4 colour;
void main()
{
    colour = texelFetch(scene, ivec2(gl_FragCoord.xy), 0);
}
