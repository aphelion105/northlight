#version 450
#ifdef NORTHLIGHT_VKLAYER_LOCAL_FOG
#extension GL_GOOGLE_include_directive : require
layout(set = 0, binding = 3) uniform sampler2D waterMask;
layout(set = 0, binding = 5) uniform sampler2D effectMask;
#endif
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(set = 0, binding = 4) uniform sampler2D fog;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 colour;

#include "LocalFogCommon.glsl"

vec3 decodeSrgb(vec3 encoded) {
    return mix(encoded / 12.92, pow((encoded + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), encoded));
}

vec3 encodeSrgb(vec3 linear) {
    return mix(linear * 12.92, 1.055 * pow(linear, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), linear));
}

void main() {
    vec2 uv = gl_FragCoord.xy * regs.c[0].xy;
#ifdef NORTHLIGHT_VKLAYER_LOCAL_FOG
    if (texture(waterMask, uv).r > 0.0 || any(greaterThan(texture(effectMask, uv), vec4(0.0)))) discard;
#endif
    float z = viewDepth(uv);
    ivec2 size = textureSize(fog, 0);
    vec2 pixel = uv * vec2(size) - 0.5;
    ivec2 base = ivec2(floor(pixel));
    vec2 fraction = fract(pixel);
    vec3 scatter = vec3(0.0), fallback = vec3(0.0);
    float total = 0.0, closest = 1e20;
    for (int i = 0; i < 4; ++i) {
        ivec2 corner = ivec2(i & 1, i >> 1);
        ivec2 tap = clamp(base + corner, ivec2(0), size - 1);
        vec2 w = mix(1.0 - fraction, fraction, vec2(corner));
        float delta = abs(viewDepth(halfResolutionDepthUV(tap)) - z);
        float weight = w.x * w.y * exp(-delta / max(0.2, z * 0.02));
        vec3 light = texelFetch(fog, tap, 0).rgb;
        // Apply the shared cap once, after all batches, and before filtering.
        float cap = regs.c[7].y;
        light *= cap / (cap + max(light.r, max(light.g, light.b)));
        scatter += light * weight;
        total += weight;
        if (delta < closest) {
            closest = delta;
            fallback = light;
        }
    }
    scatter = total > 1e-5 ? scatter / total : fallback;
    if (max(scatter.r, max(scatter.g, scatter.b)) < 1e-6) discard;
    if (regs.c[32].x > 0.5) {
        colour = vec4(scatter, 0.0);
        return;
    }
    vec4 source = textureLod(scene, uv, 0.0);
    colour = vec4(encodeSrgb(decodeSrgb(max(source.rgb, vec3(0.0))) + scatter), source.a);
}
