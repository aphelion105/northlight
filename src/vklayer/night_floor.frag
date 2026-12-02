#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(set = 0, binding = 3) uniform sampler2D waterMask;
layout(set = 0, binding = 4) uniform sampler2D effectMask;
layout(set = 0, binding = 14) uniform sampler2D normals;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 colour;

#include "../../scripts/integrations/wowdecomp/shaders/OpaqueSurface.glsl"

void main() {
    if (textureLod(waterMask, uv, 0.0).r > 0.0 ||
        any(greaterThan(textureLod(effectMask, uv, 0.0), vec4(0.0))))
        discard;
    float z = viewDepth(uv);
    if (z >= regs.c[0].w * 0.99)
        discard;
    vec4 native = textureLod(scene, uv, 0.0);
    vec3 normal = textureLod(normals, uv, 0.0).xyz;
    float n2 = dot(normal, normal);
    float directShare = n2 >= 1e-6 ? max(dot(normal * inversesqrt(n2), regs.c[16].xyz), 0.0) : 0.0;
    vec3 diffuse = regs.c[18].rgb + regs.c[17].rgb * directShare;
    // The standalone layer captures the native fog slope and intercept
    // rather than the source-linked client's start and end distances.
    float transmission = fogTransmission(z * regs.c[23].x + regs.c[23].y, regs.c[24].w);
    vec3 transported = transportedSurface(native.rgb, regs.c[24].rgb, transmission);
    vec3 change = boundedLightingAlbedo(transported, diffuse, transmission) * regs.c[19].rgb;
    colour = vec4(encodeSrgb(max(decodeSrgb(native.rgb) + change, vec3(0.0))), native.a);
}
