#version 450
// NameMaskDebug: the name restore, 50 % magenta over the marked pixels (D3D9 draws the same over its stencil mask).
layout(set = 0, binding = 0) uniform sampler2D restored;   // the pre-effects scene copy
layout(set = 0, binding = 1) uniform sampler2D nameMask;   // R: 1 - glyph alpha
layout(location = 0) out vec4 colour;
void main()
{
    const ivec2 at = ivec2(gl_FragCoord.xy);
    const float keep = texelFetch(nameMask, at, 0).r;
    if (keep >= 1.0)
        discard;
    colour = vec4(mix(texelFetch(restored, at, 0).rgb, vec3(1.0, 0.0, 1.0), 0.5), 1.0 - keep);
}
