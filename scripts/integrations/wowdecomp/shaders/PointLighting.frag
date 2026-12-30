#version 450
#extension GL_GOOGLE_include_directive : require
#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D depth;
#ifdef NORTHLIGHT_VKLAYER_CATALOGUE_LIGHTS
layout(set = 0, binding = 2) uniform sampler2D waterMask;
layout(set = 0, binding = 3) uniform sampler2D effectMask;
#ifdef NORTHLIGHT_VKLAYER_CATALOGUE_SHADOWS
layout(set = 0, binding = 5) uniform sampler2D shadowAtlas;
#endif
#else
#ifdef MATERIAL_REFLECTION
layout(set = 0, binding = 2) uniform usampler2D receiverStencil;
#endif
layout(set = 0, binding = 4) uniform sampler2D pointLights;
layout(set = 0, binding = 5) uniform sampler2D shadowAtlas;
layout(set = 0, binding = 6) uniform sampler2D actorShadowAtlas;
layout(set = 0, binding = 11) uniform sampler2D movingShadowAtlas;
layout(set = 0, binding = 12) uniform sampler2D movingActorShadowAtlas;
#ifdef FLASH_SHADOWS
layout(set = 0, binding = 7) uniform sampler2D flashNear0;
layout(set = 0, binding = 8) uniform sampler2D flashFar0;
layout(set = 0, binding = 9) uniform sampler2D flashNear1;
layout(set = 0, binding = 10) uniform sampler2D flashFar1;
#endif
#endif
layout(set = 0, binding = 14) uniform sampler2D normals;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 colour;
#ifndef NORTHLIGHT_VKLAYER_CATALOGUE_LIGHTS
#include "world_effects_reference.hlsl"
#include "vulkan_receiver_fog.glsl"
#endif
#if !defined(NORTHLIGHT_VKLAYER_CATALOGUE_LIGHTS) || defined(NORTHLIGHT_VKLAYER_CATALOGUE_SHADOWS)
#include "PointShadowFaces.glsl"
#endif
#ifdef MATERIAL_REFLECTION
#include "MaterialNormals.glsl"
#endif


#ifdef FLASH_SHADOWS
vec3 flashProject(vec3 p, vec3 normal, int row) {
    float radius = 1.0 / length(regs.c[row].xyz);
    float facing = abs(dot(normal, normalize(regs.c[row + 2].xyz)));
    vec4 at = vec4(p + normal * ((1.0 - facing) * 2.0 * radius / 1024.0), 1.0);
    return vec3(dot(at, regs.c[row]), dot(at, regs.c[row + 1]), dot(at, regs.c[row + 2]));
}

float flashMap(sampler2D shadowMap, vec3 projected, vec3 normal, int row, float bias) {
    float edge = max(abs(projected.x), abs(projected.y));
    if (edge >= 0.994 || projected.z <= 0.0 || projected.z >= 1.0) return 1.0;
    vec3 x = regs.c[row].xyz, y = regs.c[row + 1].xyz, direction = regs.c[row + 2].xyz;
    float facing = dot(normal, normalize(direction));
    facing = (facing < 0.0 ? -1.0 : 1.0) * max(abs(facing), 0.15);
    vec2 slope = -vec2(dot(normal, x) / dot(x, x), dot(normal, y) / dot(y, y)) *
                 (2.0 / 1024.0 * length(direction) / facing);
    vec2 pixel = (projected.xy * 0.5 + 0.5) * 1024.0 - 0.5;
    float support = regs.c[7].z;
    ivec2 first = ivec2(floor(pixel - support)) + 1;
    ivec2 end = ivec2(ceil(pixel + support));
    float sum = 0.0, total = 0.0;
    for (int j = first.y; j < end.y; ++j) {
        for (int i = first.x; i < end.x; ++i) {
            ivec2 at = ivec2(i, j);
            vec2 offset = vec2(at) - pixel;
            vec2 w = max(vec2(support) - abs(offset), vec2(0.0));
            float stored = texelFetch(shadowMap, clamp(at, ivec2(0), ivec2(1023)), 0).r;
            float expected = projected.z + dot(slope, offset) + bias;
            sum += w.x * w.y * float(expected >= stored);
            total += w.x * w.y;
        }
    }
    float lit = total > 0.0 ? sum / total :
        float(projected.z + bias >= texelFetch(shadowMap, ivec2(round(pixel)), 0).r);
    return mix(1.0, lit, clamp((1.0 - edge) / 0.12, 0.0, 1.0));
}

float flashVisibility(sampler2D nearMap, sampler2D farMap, vec3 p, vec3 normal, int row) {
    vec3 nearPoint = flashProject(p, normal, row);
    float edge = max(abs(nearPoint.x), abs(nearPoint.y));
    float farWeight = nearPoint.z > 0.0 && nearPoint.z < 1.0 ? clamp((edge - 0.72) / 0.18, 0.0, 1.0) : 1.0;
    float lit = 0.0;
    if (farWeight < 1.0)
        lit += (1.0 - farWeight) * flashMap(nearMap, nearPoint, normal, row, 0.0512 / 1280.0);
    if (farWeight > 0.0)
        lit += farWeight * flashMap(farMap, flashProject(p, normal, row + 3), normal, row + 3, 0.1024 / 1280.0);
    float facing = dot(normal, normalize(regs.c[row + 2].xyz));
    return lit * clamp(1.0 + 32.0 * facing, 0.0, 1.0);
}
#endif

void main() {
#ifdef NORTHLIGHT_VKLAYER_CATALOGUE_LIGHTS
    vec2 sampleUV = (floor(uv * regs.c[33].xy) + 0.5) * regs.c[0].xy;
    if (textureLod(waterMask, sampleUV, 0.0).r > 0.0 ||
        any(greaterThan(textureLod(effectMask, sampleUV, 0.0), vec4(0.0)))) discard;
#endif
    float d = clamp((textureLod(depth, uv, 0.0).r - regs.c[1].w) * regs.c[2].x, 0.0, 1.0);
    if (d >= 0.99999) discard;
    vec2 clip = regs.c[0].zw;
    float z = clip.x * clip.y / max(clip.y - d * (clip.y - clip.x), 0.00001);
    vec3 view = vec3((uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) / regs.c[1].xy, 1.0) * z;
    vec3 p = view.x * regs.c[3].xyz + view.y * regs.c[4].xyz + view.z * regs.c[5].xyz;
    vec3 normal = textureLod(normals, uv, 0.0).xyz;
    if (dot(normal, normal) < 1e-6) discard;
    normal = normalize(normal);
    vec3 sum = vec3(0.0);
    vec3 lightingNormal = normal;
#ifdef MATERIAL_REFLECTION
    vec3 specular = vec3(0.0);
    vec3 detailed = normal;
    int reflectingLamp = -1;
    bool rim = false;
    uint stencil = texelFetch(receiverStencil, ivec2(gl_FragCoord.xy), 0).r;
    uint receiver = originalReceiver(stencil);
    uint nativeReceivers = packedNativeReceiver(stencil) >> 8u;
    if (hasSkinnedNormal(receiver)) lightingNormal = materialSurfaceNormal(uv, receiver, normal);
    if (z < regs.c[72].z) {
        uint material = materialReceiverClass(receiver);
        bool stone = material == 64u || material == 65u;
        if (stone || material == 128u) {
            reflectingLamp = int(regs.c[72].x);
            detailed = materialSurfaceNormal(uv, receiver, normal);
        }
        rim = stone && regs.c[72].w > 0.0;
    }
#endif
    for (int i = 0; i < int(regs.c[7].x); ++i) {
#ifdef NORTHLIGHT_VKLAYER_CATALOGUE_LIGHTS
        float pulse = 1.0; // Baked into the selected colour by the layer.
        vec4 lamp = regs.c[128 + i];
#else
        // The CPU already attaches a selected stock light to its native draws.
        // A negative pulse is a source bit admitted only by the receiver pass.
        float pulse = regs.c[40 + i / 4][i % 4];
        if (pulse < 0.0) {
#ifdef MATERIAL_REFLECTION
            if ((nativeReceivers & uint(-pulse)) == 0u) continue;
            pulse = 1.0;
#else
            continue;
#endif
        }
        vec4 lamp = texelFetch(pointLights, ivec2(i, 0), 0);
#endif
        vec3 delta = (lamp.xyz - regs.c[6].xyz) - p;
        float distance2 = dot(delta, delta);
        if (distance2 >= lamp.w * lamp.w) continue;
        float inverse = inversesqrt(max(distance2, 0.0025));
        float cosine = max(dot(lightingNormal, delta) * inverse, 0.0);
#ifdef MATERIAL_REFLECTION
        if (cosine <= 0.0 && !(rim && i == reflectingLamp)) continue;
#else
        if (cosine <= 0.0) continue;
#endif
#ifdef NORTHLIGHT_VKLAYER_CATALOGUE_LIGHTS
        vec4 light = regs.c[192 + i];
#else
        vec4 light = texelFetch(pointLights, ivec2(i, 1), 0);
#endif
        float reach = clamp((lamp.w - 1.0 / inverse) * light.w, 0.0, 1.0);
        float energy = reach * reach;
        if (light.w < 0.0) {
            float edge = max(0.0, 1.0 - distance2 / (lamp.w * lamp.w));
            energy = edge * edge * (-light.w) / (distance2 - light.w);
        }
        float lit = 1.0;
#if defined(NORTHLIGHT_VKLAYER_CATALOGUE_SHADOWS)
        float shadow = regs.c[40 + i / 4][i % 4];
        if (shadow >= 0.0)
            lit = pointVisibility(shadowAtlas, shadowAtlas, -delta + lightingNormal * 0.065, lamp.w, int(shadow), false);
#elif !defined(NORTHLIGHT_VKLAYER_CATALOGUE_LIGHTS)
        float shadow = regs.c[8 + i / 4][i % 4];
        if (shadow >= 128.0) {
            int bank = int(shadow) - 128;
            vec4 pose = regs.c[127 + bank];
            vec3 ray = p - (pose.xyz - regs.c[6].xyz);
            if (dot(ray, ray) < pose.w * pose.w) {
                float weight = 1.0 - smoothstep(0.0625, 0.35, length(lamp.xyz - pose.xyz));
                lit = mix(1.0, pointVisibility(movingShadowAtlas, movingActorShadowAtlas,
                    ray + lightingNormal * 0.065, pose.w, bank, fract(shadow) > 0.0, regs.c[85 + bank / 4][bank % 4]), weight);
            }
        } else if (shadow >= 0.0) {
            lit = pointVisibility(shadowAtlas, actorShadowAtlas, -delta + lightingNormal * 0.065,
                lamp.w, int(shadow), fract(shadow) > 0.0);
        }
#ifdef FLASH_SHADOWS
        if (shadow == -2.0) lit = flashVisibility(flashNear0, flashFar0, p, normal, 73);
        if (shadow == -3.0) lit = flashVisibility(flashNear1, flashFar1, p, normal, 79);
#endif
#endif
        sum += light.rgb * (energy * cosine * lit * pulse);
#ifdef MATERIAL_REFLECTION
        if (i == reflectingLamp) {
            vec3 halfway = delta * inverse - normalize(p);
            halfway *= inversesqrt(max(dot(halfway, halfway), 1e-8));
            float alignment = clamp(dot(detailed, halfway), 0.00001, 1.0);
            float facing = clamp(4.0 * cosine, 0.0, 1.0);
            float response = pow(alignment, 38.0) * facing;
            if (rim) response = max(response, (0.20 + 0.50 * alignment * alignment) * (0.45 + 0.55 * facing));
            float fade = clamp((regs.c[72].z - z) / 12.0, 0.0, 1.0);
            specular = light.rgb * (energy * lit * pulse * response * fade * regs.c[72].y);
        }
#endif
    }
#ifdef NORTHLIGHT_VKLAYER_CATALOGUE_LIGHTS
    // Keep an outdoor receiver's authored fog from inheriting direct lamp light.
    float fogBase = clamp(z * regs.c[23].x + regs.c[23].y, 0.0, 1.0);
    if (regs.c[23].z > 0.0) sum *= pow(fogBase, regs.c[23].z);
#endif
#ifdef MATERIAL_REFLECTION
    if (!any(greaterThan(sum + specular, vec3(0.0001)))) discard;
#else
    if (max(max(sum.r, sum.g), sum.b) < 0.0001) discard;
#endif
    vec4 native = textureLod(scene, uv, 0.0);
    vec3 linear = hdrDecode(native.rgb);
    vec3 reflectance = clamp(linear / max(regs.c[7].y, 0.12), vec3(0.04), vec3(1.0));
#ifndef NORTHLIGHT_VKLAYER_CATALOGUE_LIGHTS
    // The FP16 scene is still encoded here. Keep glints independent of
    // diffuse reflectance while attenuating both with the native fog.
    if (regs.c[7].w > 0.5) {
        vec3 fog;
#ifdef MATERIAL_REFLECTION
        float transmission = receiverTransmission(z, receiverMaterial(receiver), receiver >> 4u, 143u, 146u, fog);
        specular *= transmission;
#else
        float transmission = receiverTransmission(z, 0u, 0u, 143u, 146u, fog);
#endif
        vec3 transported = transportedSurface(native.rgb, fog, transmission);
        reflectance = boundedAlbedo(transported, vec3(regs.c[7].y), transmission);
    }
#endif
    vec3 result = linear + reflectance * sum;
#ifdef MATERIAL_REFLECTION
    result += specular;
#endif
    colour = vec4(hdrEncode(result), native.a);
}
