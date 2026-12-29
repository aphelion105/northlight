#version 450
#extension GL_GOOGLE_include_directive : require
#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
layout(location = 0) in vec2 uv;
layout(set = 0, binding = 1) uniform sampler2D depth;
#ifndef NORTHLIGHT_VKLAYER_ATMOSPHERE
layout(set = 0, binding = 4) uniform sampler2D engineSun;
layout(set = 0, binding = 5) uniform sampler2D staticSun;
layout(set = 0, binding = 6) uniform sampler2D modelSun;
layout(set = 0, binding = 7) uniform sampler2D farSun;
layout(set = 0, binding = 8) uniform sampler2D regionalSun;
#elif defined(NORTHLIGHT_VKLAYER_SHAFTS)
layout(set = 0, binding = 5) uniform sampler2D staticSun;
layout(set = 0, binding = 7) uniform sampler2D farSun;
#endif
layout(set = 0, binding = 13) uniform sampler2D region;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 fog;

#include "RegionalField.glsl"
#include "FogReceiverDepth.glsl"
#if !defined(NORTHLIGHT_VKLAYER_ATMOSPHERE) || defined(NORTHLIGHT_VKLAYER_SHAFTS)
#include "DirectionalCascade.glsl"
#include "AtmosphereShadows.glsl"
#endif

float density(vec3 point) {
    vec4 regionalInfo = regs.c[31];
    float coverage;
    vec4 field = fieldAt((point.xy - regionalInfo.xy) / regionalInfo.z, coverage);
    float altitude = point.z - field.x;
    if (altitude < 0.0 || coverage <= 0.0) return 0.0;
    return regionalDensity(field, altitude) * coverage;
}

float shaftPhase(vec3 ray, vec3 light) {
    float cosine = dot(ray, normalize(light));
    float narrow = 0.2775 * pow(max(1.7225 - 1.7 * cosine, 0.01), -1.5);
    return 0.03 * narrow + 0.033 * cosine + 0.22;
}

void main() {
#ifdef WATER_FOG_DEPTH
    vec3 eye = regs.c[6].xyz;
    vec3 ray = waterFogRay(eye, true);
    const float stepLength = waterFogRange / 24.0;
    float tau = 0.0;
    for (int i = 0; i < 24; ++i) {
        float t = (float(i) + 0.5) * stepLength;
        tau += density(eye + ray * t) * smoothstep(3.5, 15.5, t) * stepLength;
    }
    fog = vec4(tau, 0.0, 0.0, 0.0);
#else
#ifdef SPELL_FOG_CURVE
#ifdef NORTHLIGHT_VKLAYER_EARLY_SPELL_FOG
    // The layer's curve is NORTHLIGHT_SPELL_FOG_ROWS rows: row r is the curve along the centre column at screen height
    // (r + 0.5) / rows. A last row holds the viewport height in pixels for the fold.
    int row = min(int(uv.y * float(NORTHLIGHT_SPELL_FOG_ROWS + 1)), NORTHLIGHT_SPELL_FOG_ROWS);
    if (row == NORTHLIGHT_SPELL_FOG_ROWS) { fog = vec4(regs.c[33].y, 0.0, 0.0, 0.0); return; }
    float screenY = (float(row) + 0.5) / float(NORTHLIGHT_SPELL_FOG_ROWS);
    vec3 view = vec3(0.0, (1.0 - 2.0 * screenY) / regs.c[1].y, 1.0);
#else
    vec3 view = vec3(0.0, 0.0, 1.0);
#endif
    float z = exp2(12.0 * uv.x) - 1.0;
#else
    vec2 at = (2.0 * (gl_FragCoord.xy - 0.5) + 1.5) * regs.c[0].xy;
    vec2 clip = regs.c[0].zw;
    float raw = fogReceiverDepth(at, true);
    if (raw < 0.0) { fog = vec4(0.0, 0.0, 0.0, -1.0); return; }
    float d = clamp((raw - regs.c[1].w) * regs.c[2].x, 0.0, 1.0);
    float z = clip.x * clip.y / max(clip.y - d * (clip.y - clip.x), 0.00001);
    vec3 view = vec3((at * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) / regs.c[1].xy, 1.0);
#endif
    vec3 ray = normalize(view.x * regs.c[3].xyz + view.y * regs.c[4].xyz + view.z * regs.c[5].xyz);
    vec3 eye = regs.c[6].xyz;
    float surface = min(z * length(view), 128.0);
#ifdef SPELL_FOG_CURVE
    fog = vec4(0.0);
#else
    fog = vec4(0.0, 0.0, 0.0, z);
#endif
    if (surface <= 3.5) return;

    vec2 origin = regs.c[31].xy;
    vec2 extent = vec2(textureSize(region, 0) - 1) * regs.c[31].z;
    vec3 invRay = mix(vec3(-1.0), vec3(1.0), greaterThanEqual(ray, vec3(0.0))) / max(abs(ray), 1e-8);
    vec3 boxA = (vec3(origin, regs.c[65].x) - eye) * invRay;
    vec3 boxB = (vec3(origin + extent, regs.c[65].y) - eye) * invRay;
    vec3 entry = min(boxA, boxB);
    vec3 leave = max(boxA, boxB);
    float start = max(3.5, max(entry.x, max(entry.y, entry.z)));
    float end = min(surface, min(leave.x, min(leave.y, leave.z)));
    if (start >= end) return;

    vec3 axis = abs(ray);
    vec2 major = axis.x >= axis.y ? vec2(ray.x, eye.x) : vec2(ray.y, eye.y);
    if (abs(major.x) < axis.z) major = vec2(ray.z, eye.z);
    int steps = regs.c[7].w == 40.0 ? 40 : 48;
    float spacing = 128.0 / float(steps);
    float stepLength = spacing / abs(major.x);
    float offset = fract(major.y * sign(major.x) / spacing);
    int firstStep = int(floor(start / stepLength + offset));
    float opticalDepth = 0.0;
    float directWeight = 0.0;
    bool sunActive = regs.c[16].w > 0.0;
    bool alternate = regs.c[100].w > 0.5;
    float alternateWeight = 0.0;
    vec3 viewRay = normalize(view);
    for (int i = firstStep; i <= steps; ++i) {
        float nearT = max(start, (i - offset) * stepLength);
        if (nearT >= end) break;
        float farT = min(end, (i + 1 - offset) * stepLength);
        float t = (nearT + farT) * 0.5;
        float extinction = density(eye + ray * t) * smoothstep(3.5, 15.5, t) * (farT - nearT);
#if !defined(NORTHLIGHT_VKLAYER_ATMOSPHERE) || defined(NORTHLIGHT_VKLAYER_SHAFTS)
        if (sunActive && extinction > 0.0) {
            float scatter = exp(-opticalDepth) * (1.0 - exp(-extinction));
            directWeight += scatter * sunVisibility(ray * t, viewRay * t);
#if !defined(NORTHLIGHT_VKLAYER_ATMOSPHERE) || defined(NORTHLIGHT_VKLAYER_ALTERNATE)
            if (alternate) alternateWeight += scatter * alternateVisibility(ray * t);
#endif
        }
#endif
        opticalDepth += extinction;
    }
    float opacity = 1.0 - exp(-opticalDepth);
    float direct = directWeight > 0.0 ? directWeight * shaftPhase(ray, regs.c[16].xyz) : 0.0;
    float additional = alternateWeight > 0.0 ? alternateWeight * shaftPhase(ray, regs.c[106].xyz) : 0.0;
#ifdef SPELL_FOG_CURVE
    vec3 ambient = hdrDecode(regs.c[18].rgb) * 0.35;
    vec3 shaft = (regs.c[17].rgb * direct + regs.c[107].rgb * additional) * hdrDecode(regs.c[29].rgb) * 1.2;
    float cap = regs.c[19].z > 0.0 ? regs.c[19].z : 0.38;
    shaft *= cap / (cap + max(shaft.r, max(shaft.g, shaft.b)));
    fog = vec4(ambient * opacity + shaft, opacity);
#else
    fog.rgb = vec3(opacity, direct, additional);
#endif
#endif
}
