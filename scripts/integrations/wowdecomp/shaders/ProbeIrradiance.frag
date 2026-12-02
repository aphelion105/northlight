#version 450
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

float probeVisibility(sampler2D planes, int index, int columns, vec3 delta) {
    ivec2 tile = ivec2(index % columns, index / columns) * tileSide;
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
        float w = trilinear * facing * probeVisibility(planes, index, columns, delta);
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
    vec3 light = max(transport.rgb, vec3(0.0));
    colour = vec4(mix(light * 12.92, 1.055 * pow(light, vec3(1.0 / 2.4)) - 0.055,
                      step(vec3(0.0031308), light)), 1.0);
#endif
}
