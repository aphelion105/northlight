#version 450
// static_sun_convert.frag with the actor casters merged in: the actors are rastered with the same rows and
// orientation as the layer map, as conventional depth (1 - the reversed depth, cleared to 1), so the merged
// D3D9-form value is the nearer of the static caster and the actor over the same four taps. Texture 1 is
// the actor depth map for this cascade.
layout(set = 0, binding = 0) uniform sampler2D map;
layout(set = 0, binding = 1) uniform sampler2D actors;
layout(location = 0) out float converted;

void main() {
    ivec2 size = textureSize(map, 0);
    ivec2 asize = textureSize(actors, 0);
    ivec2 texel = ivec2(gl_FragCoord.xy);
    float nearest = 0.0;
    float actor = 1.0;
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x) {
            ivec2 tap = clamp(ivec2(texel.x - 1 + x, size.y - 1 - texel.y + y), ivec2(0), size - 1);
            nearest = max(nearest, texelFetch(map, tap, 0).r);
            actor = min(actor, texelFetch(actors, clamp(tap, ivec2(0), asize - 1), 0).r);
        }
    converted = min(1.0 - nearest, actor);
}
