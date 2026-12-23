#version 450
#extension GL_GOOGLE_include_directive : require
#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
#ifdef PROBE_COEFFICIENTS
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 17, rgba16f) uniform writeonly image2D coefficients;
#include "ProbeLightingCoefficients.glsl"
#else
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 colour;
#endif
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(set = 0, binding = 4) uniform sampler2D probes;
layout(set = 0, binding = 5) uniform sampler2D previousProbes;
layout(set = 0, binding = 6) uniform sampler2D localVisibility;
layout(set = 0, binding = 7) uniform sampler2D previousLocalVisibility;
layout(set = 0, binding = 8) uniform sampler2D coarseProbes;
layout(set = 0, binding = 9) uniform sampler2D previousCoarseProbes;
layout(set = 0, binding = 10) uniform sampler2D coarseVisibility;
layout(set = 0, binding = 11) uniform sampler2D previousCoarseVisibility;
layout(set = 0, binding = 12) uniform sampler2D detailProbes;
layout(set = 0, binding = 14) uniform sampler2D normals;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
#ifdef MATERIAL_IRRADIANCE
layout(set = 0, binding = 2) uniform usampler2D receiverStencil;
#include "MaterialNormals.glsl"
#endif

const float spacing = 8.0;
const float coarseSpacing = 4.0 * spacing;
const int tileSide = 9;
#include "ProbeIrradianceBasis.glsl"

vec4 probeTexel(sampler2D atlas, ivec3 cell, int side, int plane) {
    return texelFetch(atlas, ivec2(cell.x + cell.z * side, cell.y + plane * side), 0);
}

float planeVisibility(vec3 plane, vec3 delta) {
    float distance = (dot(plane, delta) - 1.0) * inversesqrt(max(dot(plane, plane), 1e-16));
    return clamp((0.04 - distance) * 25.0, 0.0, 1.0);
}

float tileVisibility(sampler2D planes, ivec2 tile, vec3 delta) {
    vec3 direction = delta / max(dot(abs(delta), vec3(1.0)), 1e-6);
    if (direction.z < 0.0) {
        direction.xy = (1.0 - abs(direction.yx)) * mix(vec2(-1.0), vec2(1.0), greaterThanEqual(direction.xy, vec2(0.0)));
    }
    vec2 q = clamp(direction.xy * 0.5 + 0.5, 0.0, 1.0) * float(tileSide - 1);
    ivec2 base = ivec2(q);
    ivec2 origin = tile + base;
    vec4 plane = texelFetch(planes, origin, 0);
    if (plane.w < -0.5) return 0.0;
    float v = planeVisibility(plane.xyz, delta);
    if (plane.w <= 0.5) {
        ivec2 step = min(ivec2(1), ivec2(tileSide - 1) - base);
        float b = planeVisibility(texelFetch(planes, origin + ivec2(step.x, 0), 0).xyz, delta);
        float c = planeVisibility(texelFetch(planes, origin + ivec2(0, step.y), 0).xyz, delta);
        float d = planeVisibility(texelFetch(planes, origin + step, 0).xyz, delta);
        vec2 fraction = fract(q);
        v = mix(mix(v, b, fraction.x), mix(c, d, fraction.x), fraction.y);
    }
    v *= v;
    return v * v;
}

// Shared DetailProbeVolume packing: a 9x9 first-hit tile followed by
// current SH, validity/coverage and the previous SH on row ten.
vec3 detailLight(ivec2 row, vec4 basis) {
    return vec3(dot(texelFetch(detailProbes, row, 0), basis),
                dot(texelFetch(detailProbes, row + ivec2(1, 0), 0), basis),
                dot(texelFetch(detailProbes, row + ivec2(2, 0), 0), basis));
}
float innerMargin(vec3 extent) { return min(extent.x, min(extent.y, extent.z)); }
vec4 coveredIrradiance(vec3 p, vec3 normal, vec3 geometric) {
    vec3 grid = p * 0.5 - regs.c[84].xyz;
    vec3 edge = vec3(19, 19, 9);
    float support = min(innerMargin(min(grid, edge - grid)),
                        innerMargin(vec3(7, 7, 3) - 0.5 * abs(p - regs.c[6].xyz)));
    if (support <= 0.0) return vec4(0.0);
    float age = regs.c[84].w;
    vec3 previous = p * 0.5 - regs.c[85].xyz;
    support = min(support, max(0.0, innerMargin(min(previous, edge - previous))) + 1.5 * age);
    vec4 basis = probeIrradianceBasis(normal);
    vec3 f = fract(grid), light = vec3(0.0);
    float sum = 0.0, resident = 0.0, valid = 0.0;
    for (int i = 0; i < 8; ++i) {
        ivec3 bit = ivec3(i & 1, (i >> 1) & 1, i >> 2);
        ivec3 cell = ivec3(floor(grid)) + bit;
        ivec2 tile = ivec2((cell.x + cell.z * 20) * tileSide, cell.y * (tileSide + 1));
        ivec2 row = tile + ivec2(0, tileSide);
        vec4 flags = texelFetch(detailProbes, row + ivec2(3, 0), 0);
        vec3 t = mix(1.0 - f, f, vec3(bit));
        float w = t.x * t.y * t.z;
        resident += w * mix(flags.w, flags.y, age);
        w *= flags.x;
        valid += w;
        if (w <= 0.0) continue;
        vec3 delta = 2.0 * (f - vec3(bit));
        float facing = max(0.0, (dot(geometric, -delta) * inversesqrt(max(dot(delta, delta), 1e-10)) + 0.15) / 1.15);
        w *= facing * tileVisibility(detailProbes, tile, delta);
        if (w <= 0.0) continue;
        vec3 value = detailLight(row, basis);
        if (age < 1.0 && flags.z > 0.0) value = mix(detailLight(row + ivec2(4, 0), basis), value, age);
        light += max(value, vec3(0.0)) * w;
        sum += w;
    }
    float coverage = smoothstep(0.0, 1.5, support) * clamp(resident, 0.0, 1.0) * clamp(32.0 * valid, 0.0, 1.0);
    return coverage * vec4(light / max(3.14159265 * sum, 1e-5), 1.0);
}

vec4 irradiance(sampler2D atlas, sampler2D planes, vec3 origin, float step, vec3 world, vec3 normal, vec3 geometric) {
    ivec2 size = textureSize(atlas, 0);
    int side = size.y / 4; // Three SH coefficient planes and one validity plane.
    int columns = textureSize(planes, 0).x / tileSide;
    ivec3 dimensions = ivec3(side, side, size.x / side);
    vec3 grid = (world + 0.25 * geometric - origin) / step;
    if (any(lessThanEqual(grid, vec3(-1.0))) || any(greaterThanEqual(grid, vec3(dimensions)))) return vec4(0.0);
    ivec3 base = ivec3(floor(grid));
    vec3 fraction = fract(grid);
    vec4 basis = probeIrradianceBasis(normal);
    vec3 light = vec3(0.0);
    float sum = 0.0;
    float coverage = 0.0;
    float support = 0.0;
    for (int k = 0; k < 8; ++k) {
        ivec3 corner = ivec3(k & 1, (k >> 1) & 1, k >> 2);
        ivec3 cell = base + corner;
        if (any(lessThan(cell, ivec3(0))) || any(greaterThanEqual(cell, dimensions))) continue;
        vec3 delta = (grid - vec3(cell)) * step;
        vec3 weight = mix(1.0 - fraction, fraction, vec3(corner));
        float trilinear = weight.x * weight.y * weight.z;
        if (trilinear <= 0.0) continue;
        vec2 validity = probeTexel(atlas, cell, side, 3).xy;
        coverage += trilinear * validity.y;
        if (validity.x == 0.0) continue;
        support += trilinear;
        float facing = max(0.0, (dot(geometric, -delta) * inversesqrt(max(dot(delta, delta), 1e-10)) + 0.15) / 1.15);
        if (facing <= 0.0) continue;
        int index = cell.x + cell.z * side + cell.y * size.x;
        float w = trilinear * facing * tileVisibility(planes, ivec2(index % columns, index / columns) * tileSide, delta);
        if (w <= 0.0) continue;
        light += max(vec3(dot(probeTexel(atlas, cell, side, 0), basis), dot(probeTexel(atlas, cell, side, 1), basis),
                          dot(probeTexel(atlas, cell, side, 2), basis)), vec3(0.0)) * w;
        sum += w;
    }
    // Valid but occluded probes still own this receiver and block the sky fallback.
    return clamp(min(coverage, 32.0 * support), 0.0, 1.0) * vec4(light / max(3.14159265 * sum, 1e-5), 1.0);
}

vec4 sampleTransport(vec2 uv, bool preview, out vec4 surfaceNormal) {
    vec4 clip = regs.c[0];
    vec4 projection = regs.c[1];
    vec2 depthUv = preview ? uv : (2.0 * floor(uv * regs.c[33].zw) + 1.5) * clip.xy;
    float d = clamp((textureLod(depth, depthUv, 0.0).r - projection.w) * regs.c[2].x, 0.0, 1.0);
    surfaceNormal = vec4(0.0);
    if (d >= 0.99999) return vec4(0.0);
    float z = clip.z * clip.w / max(clip.w - d * (clip.w - clip.z), 0.00001);
    vec3 view = vec3((depthUv * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) / projection.xy, 1.0) * z;
    vec3 world = view.x * regs.c[3].xyz + view.y * regs.c[4].xyz + view.z * regs.c[5].xyz + regs.c[6].xyz;
    surfaceNormal = textureLod(normals, uv, 0.0);
    vec3 geometric = surfaceNormal.xyz;
    vec3 normal = geometric;
#ifdef MATERIAL_IRRADIANCE
    uint receiver = originalReceiver(textureLod(receiverStencil, depthUv, 0.0).r);
    normal = materialSurfaceNormal(depthUv, receiver, geometric);
#endif
    vec4 current = regs.c[21].x > 0.5
        ? irradiance(probes, localVisibility, regs.c[19].xyz, spacing, world, normal, geometric) : vec4(0.0);
    float blend = regs.c[20].w;
    vec4 previous = regs.c[21].w > 0.5
        ? irradiance(previousProbes, previousLocalVisibility, regs.c[20].xyz, spacing, world, normal, geometric) : vec4(0.0);
    vec4 transport = mix(previous, current, blend);
    if (regs.c[85].w > 0.5) {
        vec4 fine = coveredIrradiance(world + 0.25 * geometric, normal, geometric);
        transport = fine + (1.0 - fine.a) * transport;
    }
    if (regs.c[23].w > 0.5 && transport.a <= 0.9999) {
        vec4 far = irradiance(coarseProbes, coarseVisibility, regs.c[23].xyz, coarseSpacing, world, normal, geometric);
        vec4 farPrevious = regs.c[25].x > 0.5
            ? irradiance(previousCoarseProbes, previousCoarseVisibility, regs.c[24].xyz, coarseSpacing, world, normal, geometric)
            : vec4(0.0);
        // Irradiance is premultiplied by coverage. The outer layer owns only the unclaimed fraction.
        transport += (1.0 - transport.a) * mix(farPrevious, far, regs.c[24].w);
    }
    return transport;
}

void main() {
    vec4 normal;
#ifdef PROBE_COEFFICIENTS
    ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
    ivec2 size = ivec2(regs.c[33].zw);
    if (any(greaterThanEqual(pixel, size))) return;
    vec4 transport = sampleTransport((vec2(pixel) + 0.5) / vec2(size), false, normal);
    vec3 correction = vec3(0.0);
    vec4 prelit = vec4(0.0);
    if (dot(normal.xyz, normal.xyz) > 1e-6) {
        normal.xyz = normalize(normal.xyz);
        probeLightingCoefficients(transport, normal, regs.c[18].rgb, regs.c[22].xyz, regs.c[18].w, correction, prelit);
    }
    imageStore(coefficients, pixel, vec4(correction, 0.0));
    imageStore(coefficients, pixel + ivec2(0, size.y), prelit);
#else
    bool preview = regs.c[19].w > 0.5;
    vec4 transport = sampleTransport(uv, preview, normal);
    if (!preview || dot(normal.xyz, normal.xyz) < 1e-6) { colour = transport; return; }
    colour = vec4(hdrEncode(transport.rgb), 1.0);
#endif
}
