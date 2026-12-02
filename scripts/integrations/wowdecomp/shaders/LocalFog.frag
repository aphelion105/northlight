#version 450
#ifdef NORTHLIGHT_VKLAYER_LOCAL_FOG
#extension GL_GOOGLE_include_directive : require
const int lampPositionRow = 128;
const int lampColourRow = 192;
#else
const int lampPositionRow = 8;
const int lampColourRow = 12;
#endif
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 fog;

#include "LocalFogCommon.glsl"

float atanFast(float x) {
    float a = abs(x);
    float r = a <= 1.0 ? a * (0.785398 + 0.273 * (1.0 - a)) :
                        1.570796 - (0.785398 + 0.273 * (1.0 - 1.0 / a)) / a;
    return x < 0.0 ? -r : r;
}

void main() {
    vec2 at = halfResolutionDepthUV(ivec2(gl_FragCoord.xy));
    vec3 view = vec3((at * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) / regs.c[1].xy, 1.0);
    vec3 ray = normalize(view.x * regs.c[3].xyz + view.y * regs.c[4].xyz + regs.c[5].xyz);
    float surface = viewDepth(at) * length(view);
    vec3 scatter = vec3(0.0);
    for (int i = 0; i < int(regs.c[7].x); ++i) {
        vec4 lamp = regs.c[lampPositionRow + i];
        vec3 oc = regs.c[6].xyz - lamp.xyz;
        float b = dot(oc, ray);
        float h2 = max(dot(oc, oc) - b * b, 0.0);
        float disc = lamp.w * lamp.w - h2;
        if (disc <= 0.0) continue;
        float root = sqrt(disc);
        float first = max(-b - root, 3.5), last = min(-b + root, surface);
        if (last <= first) continue;
        float core = max(0.75, lamp.w * 0.06);
        float invH = inversesqrt(h2 + core * core);
        float boundary = 1.0 / (lamp.w * lamp.w + core * core);
        float integral = max((atanFast((last + b) * invH) - atanFast((first + b) * invH)) * invH -
                             (last - first) * boundary, 0.0);
        float fade = smoothstep(3.5, 15.5, clamp(-b, first, last));
        scatter += regs.c[lampColourRow + i].rgb * (integral * fade);
    }
    fog = vec4(scatter, 0.0);
}
