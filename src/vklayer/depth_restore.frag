#version 450
// Restores a sampled R32_SFLOAT depth copy into a depth attachment, texel for texel.
layout(set = 0, binding = 0) uniform sampler2D depthCopy;
void main()
{
    gl_FragDepth = texelFetch(depthCopy, ivec2(gl_FragCoord.xy), 0).r;
}
