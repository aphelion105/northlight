#version 450
// AoBloom name restore: puts the pre-effects colour back under the world names. Drawn with alpha blending after every
// world effect, so a pixel keeps the game's colour in proportion to the glyph alpha the name mask recorded (the mask
// holds 1 - glyph alpha; 1 means no name, and nothing is drawn).
layout(set = 0, binding = 0) uniform sampler2D restored;   // the pre-effects scene copy
layout(set = 0, binding = 1) uniform sampler2D nameMask;   // R: 1 - glyph alpha
layout(location = 0) out vec4 colour;
void main()
{
    const ivec2 at = ivec2(gl_FragCoord.xy);
    const float keep = texelFetch(nameMask, at, 0).r;
    if (keep >= 1.0)
        discard;
    colour = vec4(texelFetch(restored, at, 0).rgb, 1.0 - keep);
}
