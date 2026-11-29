#version 450
layout(set = 0, binding = 0) uniform sampler2D froxels;
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 volume;

#include "FogReceiverDepth.glsl"

vec4 sampleSlice(vec2 uv, int slice) {
    vec2 tile = vec2(slice & 7, slice >> 3);
    vec2 margin = 4.0 / vec2(textureSize(froxels, 0));
    return textureLod(froxels, (tile + clamp(uv, margin, 1.0 - margin)) / 8.0, 0.0);
}

void main() {
    vec2 at = (2.0 * (gl_FragCoord.xy - 0.5) + 1.5) * regs.c[0].xy;
    vec2 clip = regs.c[0].zw;
    float raw = fogReceiverDepth(at, true);
    if (raw < 0.0) { volume = vec4(0.0); return; }
    float d = clamp((raw - regs.c[1].w) * regs.c[2].x, 0.0, 0.99999);
    float z = clip.x * clip.y / max(clip.y - d * (clip.y - clip.x), 0.00001);
    vec3 view = vec3((at * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) / regs.c[1].xy, 1.0);
    float range = regs.c[41].w;
    float distance = min(z * length(view), range);
    int slice = min(int(floor(pow(distance / range, 1.0 / 3.0) * 64.0)), 63);
    float scale = range * (1.0 / 262144.0);
    float first = float(slice), last = first + 1.0;
    float a = scale * first * first * first;
    float b = scale * last * last * last;
    vec4 nearFog = slice > 0 ? sampleSlice(at, slice - 1) : vec4(0.0);
    vec4 farFog = sampleSlice(at, slice);
    float fraction = clamp((distance - a) / max(b - a, 1e-8), 0.0, 1.0);
#ifdef ATMOSPHERE_RESOLVE_WITNESS
    volume = vec4(z, distance, nearFog.a, fraction);
#else
    float ratio = clamp((1.0 - farFog.a) / max(1.0 - nearFog.a, 1e-8), 1e-8, 1.0);
    float segment = pow(ratio, fraction);
    float weight = ratio < 0.99999 ? (1.0 - segment) / (1.0 - ratio) : fraction;
    volume = vec4(mix(nearFog.rgb, farFog.rgb, weight), 1.0 - (1.0 - nearFog.a) * segment);
#endif
}
