#version 450
#extension GL_GOOGLE_include_directive : require
#define NORTHLIGHT_GLSL
#include "world_effects_reference.hlsl"
#ifdef ATMOSPHERE_FROXEL
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 17, rgba16f) uniform writeonly image2D froxels;
#else
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 volume;
#endif
#ifndef SPELL_FOG_CURVE
layout(set = 0, binding = 1) uniform sampler2D depth;
#endif
#ifndef NORTHLIGHT_VKLAYER_EARLY_SPELL_FOG
layout(set = 0, binding = 5) uniform sampler2D staticSun;
layout(set = 0, binding = 7) uniform sampler2D farSun;
#endif
#ifndef NORTHLIGHT_VKLAYER_ATMOSPHERE
layout(set = 0, binding = 4) uniform sampler2D engineSun;
layout(set = 0, binding = 6) uniform sampler2D modelSun;
layout(set = 0, binding = 8) uniform sampler2D regionalSun;
#endif
#if !defined(NORTHLIGHT_VKLAYER_ATMOSPHERE) || defined(NORTHLIGHT_VKLAYER_TERRAIN)
layout(set = 0, binding = 13) uniform sampler2D region;
#endif
#if !defined(NORTHLIGHT_VKLAYER_ATMOSPHERE) || defined(NORTHLIGHT_VKLAYER_NOISE)
layout(set = 0, binding = 14) uniform sampler3D noiseVolume;
#endif
#ifdef NORTHLIGHT_VKLAYER_FOG_REFLECTION
layout(set = 0, binding = 12) uniform sampler2D mirrorRays; // xyz: reflected direction * reach, w: eye to water
#endif
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;

#if !defined(NORTHLIGHT_VKLAYER_ATMOSPHERE) || defined(NORTHLIGHT_VKLAYER_TERRAIN)
#include "RegionalField.glsl"
#endif
#ifndef SPELL_FOG_CURVE
#include "FogReceiverDepth.glsl"
#endif
#ifndef NORTHLIGHT_VKLAYER_EARLY_SPELL_FOG
#include "DirectionalCascade.glsl"
#include "AtmosphereShadows.glsl"
#endif

#if !defined(NORTHLIGHT_VKLAYER_ATMOSPHERE) || defined(NORTHLIGHT_VKLAYER_TERRAIN)
vec4 regionalField(vec3 p, out float valid, out bool inside) {
    vec2 grid = (p.xy - regs.c[31].xy) / regs.c[31].z;
    ivec2 size = textureSize(region, 0);
    inside = regs.c[7].y > 0.5 && all(greaterThanEqual(grid, vec2(0.0))) && all(lessThanEqual(grid, vec2(size - 1)));
    valid = 0.0;
    return inside ? fieldAt(grid, valid) : vec4(regs.c[40].w, 0.0, 0.0, 0.0);
}
#endif

#if !defined(NORTHLIGHT_VKLAYER_ATMOSPHERE) || defined(NORTHLIGHT_VKLAYER_NOISE)
vec3 importedNoise(vec3 p, vec3 density) {
    vec3 scale = vec3(1.0);
    for (int i = 0; i < 3; ++i) {
        float amount = regs.c[74][i];
        if (amount <= 0.0 || density[i] <= 0.0) continue;
        float a = textureLod(noiseVolume, (p - regs.c[7].z * regs.c[65 + i].xyz) * regs.c[64][i], 0.0).r;
        float b = textureLod(noiseVolume, (p - regs.c[7].z * regs.c[68 + i].xyz) * regs.c[71][i], 0.0).r;
        scale[i] = mix(1.0, clamp(2.0 * (a * regs.c[72][i] + b * regs.c[73][i]), 0.0, 1.0), amount);
    }
    return scale;
}
#endif

vec3 importedPhase(vec3 g, float cosine) {
    return 0.07957747 * (1.0 - g * g) * pow(max(1.0 + g * g - 2.0 * g * cosine, 1e-6), vec3(-1.5));
}

struct ImportedLighting {
    vec3 direct;
    vec3 alternate;
    bool twoLights;
    bool castShadow;
};

ImportedLighting importedLighting(vec3 ray) {
    vec3 g = regs.c[46].xyz;
    vec3 strength = regs.c[51].xyz * regs.c[51].w;
    bool twoLights = regs.c[100].w > 0.5;
    return ImportedLighting(importedPhase(g, dot(ray, regs.c[16].xyz)) * strength,
        twoLights ? importedPhase(g, dot(ray, regs.c[106].xyz)) * strength : vec3(0.0),
        twoLights, dot(regs.c[49].xyz, vec3(1.0)) > 0.0);
}

vec4 importedCoefficients(vec3 ray, vec3 viewRay, vec3 eye, float t, ImportedLighting lighting) {
    if (t < regs.c[74].w) return vec4(0.0);
    vec3 p = eye + ray * t;
#if defined(NORTHLIGHT_VKLAYER_ATMOSPHERE) && !defined(NORTHLIGHT_VKLAYER_TERRAIN)
    float ground = regs.c[40].w, coverage = 1.0;
    bool inside = false;
#else
    float coverage;
    bool inside;
    vec4 field = regionalField(p, coverage, inside);
    float ground = coverage > 0.0 ? field.x : regs.c[40].w;
#ifdef WATER_FOG_DEPTH
    if ((regs.c[7].y > 0.5 && !inside) || p.z < ground) return vec4(0.0);
#endif
#endif
    vec3 height = p.z - ground * regs.c[50].xyz;
    vec3 shape = exp(min(vec3(0.0), (regs.c[42].xyz - height) * regs.c[43].xyz) +
                     min(vec3(0.0), (height - regs.c[44].xyz) * regs.c[45].xyz));
    vec3 curve = 1.0 + regs.c[47].xyz * pow(max(clamp((t - regs.c[41].xyz) * 0.001, 0.0, 1.0), 1e-8), regs.c[48].xyz);
    vec3 valid = foreverCoverage(inside ? coverage : 1.0, regs.c[50].xyz);
    vec3 density = regs.c[40].xyz * shape * curve * step(regs.c[41].xyz, vec3(t)) * valid;
    if (dot(density, vec3(1.0)) < 1e-8) return vec4(0.0);
#if defined(NORTHLIGHT_VKLAYER_ATMOSPHERE) && !defined(NORTHLIGHT_VKLAYER_NOISE)
    vec3 noise = vec3(1.0);
#else
    vec3 noise = importedNoise(p, density);
    density *= noise;
#endif
    vec3 incoming = vec3(0.0);
#ifndef WATER_FOG_DEPTH
#if defined(NORTHLIGHT_VKLAYER_EARLY_SPELL_FOG)
    float visible = 1.0, otherVisible = 1.0;
#elif defined(NORTHLIGHT_VKLAYER_ATMOSPHERE)
    float visible = lighting.castShadow && regs.c[28].y > 0.5 ?
        mix(atmosphereStaticVisibility(ray * t), 1.0, regs.c[28].w) : 1.0;
#ifdef NORTHLIGHT_VKLAYER_ALTERNATE
    float otherVisible = lighting.twoLights && lighting.castShadow ? alternateVisibility(ray * t) : 1.0;
#else
    float otherVisible = 1.0;
#endif
#else
    float visible = lighting.castShadow ? sunVisibility(ray * t, viewRay * t) : 1.0;
    float otherVisible = lighting.twoLights && lighting.castShadow ? alternateVisibility(ray * t) : 1.0;
#endif
    vec3 lit = mix(vec3(1.0), vec3(visible), regs.c[49].xyz);
    vec3 otherLit = mix(vec3(1.0), vec3(otherVisible), regs.c[49].xyz);
    // The reference injects ambient once on the first active source, the sun when both are active.
    vec3 ambientLit = lighting.twoLights && regs.c[108].w > 0.5 ? otherLit : lit;
    for (int i = 0; i < 3; ++i) {
        vec3 source = regs.c[52+i].rgb * (lit[i] * lighting.direct[i]);
        if (lighting.twoLights) source += regs.c[108+i].rgb * (otherLit[i] * lighting.alternate[i]);
        source += mix(regs.c[75+i].rgb, regs.c[55+i].rgb, noise[i]) * ambientLit[i];
        source += regs.c[58+i].rgb * (1.0 - ambientLit[i]);
        incoming += source * density[i];
    }
#endif
    return vec4(incoming, dot(density, vec3(1.0)));
}

vec4 importedFog(vec3 ray, vec3 viewRay, vec3 eye, float end) {
    ImportedLighting lighting = importedLighting(ray);
    float transmission = 1.0;
    vec3 scatter = vec3(0.0);
#ifdef WATER_FOG_DEPTH
    const int steps = 48;
#else
    int steps = regs.c[7].w == 40.0 ? 40 : 48;
#endif
    float segments = float(steps * steps);
    for (int j = 0; j < steps; ++j) {
        float a = end * float(j * j) / segments, b = end * float((j + 1) * (j + 1)) / segments;
        vec4 coefficients = importedCoefficients(ray, viewRay, eye, (a + b) * 0.5, lighting);
        float absorbed = 1.0 - exp(-coefficients.a * (b - a));
#ifndef WATER_FOG_DEPTH
        scatter += transmission * absorbed * coefficients.rgb / max(coefficients.a, 1e-8);
#endif
        transmission *= 1.0 - absorbed;
        if (transmission < 0.001) break;
    }
    return vec4(scatter, 1.0 - transmission);
}

#if !defined(NORTHLIGHT_VKLAYER_ATMOSPHERE) || defined(NORTHLIGHT_VKLAYER_FOG_CLOUDS)
#ifdef NORTHLIGHT_VKLAYER_FOG_REFLECTION
// The march starts on the water, but the noise stays relative to the camera and the near fade counts the whole path.
vec3 waterPoint;
float waterDistance;
#define CLOUD_NOISE_POINT(relative) (waterPoint + (relative))
#define CLOUD_PATH(t) (waterDistance + (t))
#define CLOUD_START max(3.5 - waterDistance, 0.0)
#else
#define CLOUD_NOISE_POINT(relative) (relative)
#define CLOUD_PATH(t) (t)
#define CLOUD_START 3.5
#endif
vec4 movingClouds(vec3 ray, vec3 viewRay, vec3 eye, float surface) {
    vec2 origin = regs.c[31].xy;
    vec2 extent = vec2(textureSize(region, 0) - 1) * regs.c[31].z;
    vec3 invRay = mix(vec3(-1.0), vec3(1.0), greaterThanEqual(ray, vec3(0.0))) / max(abs(ray), 1e-8);
    vec3 q0 = (vec3(origin, regs.c[19].x) - eye) * invRay;
    vec3 q1 = (vec3(origin + extent, regs.c[19].y) - eye) * invRay;
    vec3 entry = min(q0, q1), leave = max(q0, q1);
    float start = max(CLOUD_START, max(entry.x, entry.y));
    float end = min(surface, min(leave.x, min(leave.y, leave.z)));
    if (start >= end || entry.z > surface) return vec4(0.0);
    vec3 axis = abs(ray);
    vec2 major = axis.x >= axis.y ? vec2(ray.x, eye.x) : vec2(ray.y, eye.y);
    if (abs(major.x) < axis.z) major = vec2(ray.z, eye.z);
    const float spacing = 128.0 / 40.0;
    float stepLength = spacing / abs(major.x);
    float offset = fract(major.y * sign(major.x) / spacing);
    int first = int(floor(start / stepLength + offset));
    float transmission = 1.0, tauBase = 0.0, sunlight = 0.0;
    bool twoLights = regs.c[100].w > 0.5;
    float alternateLight = 0.0;
    for (int j = first; j < 41; ++j) {
        float a = max(start, (j - offset) * stepLength);
        if (a >= end) break;
        float b = min(end, (j + 1 - offset) * stepLength), t = (a + b) * 0.5;
        vec3 relative = ray * t, p = eye + relative;
        bool inside;
        float coverage;
        vec4 field = regionalField(p, coverage, inside);
        float height = p.z - field.x;
        if (height < 0.0 || coverage <= 0.0) continue;
        float fade = coverage * smoothstep(3.5, 15.5, CLOUD_PATH(t));
        if (height < regs.c[62].x) {
            float large = textureLod(noiseVolume, CLOUD_NOISE_POINT(relative) * regs.c[63].y + regs.c[60].yzw, 0.0).r;
            if (large > regs.c[61].x) {
                float low = clamp(1.0 - height / max(large * regs.c[62].z + regs.c[59].y, 0.001), 0.0, 1.0);
                if (low > 0.0) {
                    float small = textureLod(noiseVolume, CLOUD_NOISE_POINT(relative) * regs.c[63].z + regs.c[61].yzw, 0.0).r;
                    float shape = clamp(large * regs.c[63].w + small * regs.c[63].x + regs.c[62].y, 0.0, 1.0);
                    float zone = mix(1.0, 0.7, clamp((field.w - 1.25) / 3.75, 0.0, 1.0));
                    float absorbed = 1.0 - exp(-shape * low * low * zone * regs.c[62].w * fade * (b - a));
#ifndef WATER_FOG_DEPTH
                    if (absorbed > 0.0 && regs.c[16].w > 0.0) {
                        float scatter = exp(-tauBase) * transmission * absorbed;
#ifdef NORTHLIGHT_VKLAYER_FOG_CLOUDS
#ifdef NORTHLIGHT_VKLAYER_SHAFTS
                        sunlight += scatter * sunVisibility(relative, viewRay * t);
#else
                        sunlight += scatter;
#endif
#else
                        sunlight += scatter * sunVisibility(relative, viewRay * t);
                        if (twoLights) alternateLight += scatter * alternateVisibility(relative);
#endif
                    }
#endif
                    transmission *= 1.0 - absorbed;
                }
            }
        }
        // The cloud lighting uses the ground term and constant air floor from the D3D9 cloud pass.
        tauBase += (regionalGroundDensity(field, height) + regs.c[59].w) * fade * (b - a);
        if (transmission < 0.001) break;
    }
    float phase = 0.22 + 0.033 * dot(ray, regs.c[16].xyz);
    vec3 direct = regs.c[17].rgb * (phase * sunlight);
    if (twoLights) direct += regs.c[107].rgb * ((0.22 + 0.033 * dot(ray, regs.c[106].xyz)) * alternateLight);
    float cap = regs.c[19].z;
    direct *= cap / (cap + max(direct.r, max(direct.g, direct.b)));
    return vec4(regs.c[18].rgb * (1.0 - transmission) + direct, 1.0 - transmission);
}
#endif

void main() {
#if defined(ATMOSPHERE_FROXEL)
    uvec2 cell = gl_GlobalInvocationID.xy;
    ivec2 grid = imageSize(froxels) / 8;
    if (any(greaterThanEqual(cell, uvec2(grid)))) return;
    vec2 at = (vec2(cell) + 0.5) / vec2(grid);
    vec3 viewRay = normalize(vec3((at * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) / regs.c[1].xy, 1.0));
    vec3 ray = viewRay.x * regs.c[3].xyz + viewRay.y * regs.c[4].xyz + viewRay.z * regs.c[5].xyz;
    vec3 eye = regs.c[6].xyz;
    ImportedLighting lighting = importedLighting(ray);
    bool noisy = any(greaterThan(regs.c[74].xyz * regs.c[40].xyz, vec3(0.0)));
    float scale = regs.c[41].w * (1.0 / 262144.0);
    float transmittance = 1.0;
    vec3 scatter = vec3(0.0);
    for (int slice = 0; slice < 64; ++slice) {
        float first = float(slice), last = first + 1.0;
        float a = scale * first * first * first;
        float b = scale * last * last * last;
        vec4 coefficients = vec4(0.0);
        if (b > regs.c[74].w && transmittance > 0.0) {
            if (noisy) {
                coefficients = (importedCoefficients(ray, viewRay, eye, mix(a, b, 0.211324865), lighting) +
                                importedCoefficients(ray, viewRay, eye, mix(a, b, 0.788675135), lighting)) * 0.5;
            } else {
                float centre = first + 0.5;
                coefficients = importedCoefficients(ray, viewRay, eye, scale * centre * centre * centre, lighting);
            }
#ifndef ATMOSPHERE_COEFFICIENTS
            float segment = exp(-coefficients.a * (b - a));
            scatter += transmittance * (1.0 - segment) * coefficients.rgb / max(coefficients.a, 1e-8);
            transmittance *= segment;
#endif
        }
        ivec2 tile = ivec2(slice & 7, slice >> 3);
#ifdef ATMOSPHERE_COEFFICIENTS
        imageStore(froxels, tile * grid + ivec2(cell), coefficients);
#else
        imageStore(froxels, tile * grid + ivec2(cell), vec4(scatter, 1.0 - transmittance));
#endif
    }
#elif defined(WATER_FOG_DEPTH)
    vec3 eye = regs.c[6].xyz;
    vec3 ray = waterFogRay(eye, regs.c[7].y > 0.5);
    float opacity = regs.c[7].x > 0.5
        ? importedFog(ray, vec3(0.0), eye, min(waterFogRange, regs.c[41].w)).a
        : movingClouds(ray, vec3(0.0), eye, waterFogRange).a;
    volume = vec4(-log(max(1.0 - opacity, 0.001)), 0.0, 0.0, 0.0);
#elif defined(NORTHLIGHT_VKLAYER_FOG_REFLECTION)
    vec4 mirror = texelFetch(mirrorRays, ivec2(gl_FragCoord.xy), 0);
    float reach = length(mirror.xyz);
    if (mirror.w <= 0.0 || reach <= 0.0) { volume = vec4(0.0); return; }
    vec3 viewRay = normalize(vec3((uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) / regs.c[1].xy, 1.0));
    waterDistance = mirror.w;
    waterPoint = waterDistance * (viewRay.x * regs.c[3].xyz + viewRay.y * regs.c[4].xyz + viewRay.z * regs.c[5].xyz);
    volume = movingClouds(mirror.xyz / reach, vec3(0.0), regs.c[6].xyz + waterPoint, min(reach, 128.0 - waterDistance));
#else
#ifdef SPELL_FOG_CURVE
#ifdef NORTHLIGHT_VKLAYER_EARLY_SPELL_FOG
    // The layer's curve is NORTHLIGHT_SPELL_FOG_ROWS rows: row r is the curve along the centre column at screen height
    // (r + 0.5) / rows. A last row holds the viewport height in pixels for the fold.
    int row = min(int(uv.y * float(NORTHLIGHT_SPELL_FOG_ROWS + 1)), NORTHLIGHT_SPELL_FOG_ROWS);
    if (row == NORTHLIGHT_SPELL_FOG_ROWS) { volume = vec4(regs.c[33].y, 0.0, 0.0, 0.0); return; }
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
    if (raw < 0.0) { volume = vec4(0.0); return; }
    float d = clamp((raw - regs.c[1].w) * regs.c[2].x, 0.0, 1.0);
    float z = clip.x * clip.y / max(clip.y - d * (clip.y - clip.x), 0.00001);
    vec3 view = vec3((at * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) / regs.c[1].xy, 1.0);
#endif
    vec3 viewRay = normalize(view);
    vec3 ray = viewRay.x * regs.c[3].xyz + viewRay.y * regs.c[4].xyz + viewRay.z * regs.c[5].xyz;
    vec3 eye = regs.c[6].xyz;
    float distance = z * length(view);
#if defined(NORTHLIGHT_VKLAYER_FOG_CLOUDS)
    volume = movingClouds(ray, viewRay, eye, min(distance, 128.0));
#elif defined(NORTHLIGHT_VKLAYER_ATMOSPHERE)
    volume = importedFog(ray, viewRay, eye, min(distance, regs.c[41].w));
#else
    volume = regs.c[7].x > 0.5 ? importedFog(ray, viewRay, eye, min(distance, regs.c[41].w)) :
        movingClouds(ray, viewRay, eye, min(distance, 128.0));
#endif
#endif
}
