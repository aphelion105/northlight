#version 450
#extension GL_GOOGLE_include_directive : require
#include "ProbeIrradianceBasis.glsl"

layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(set = 0, binding = 2) uniform sampler2D waterMask;
layout(set = 0, binding = 3) uniform sampler2D effectMask;
layout(set = 0, binding = 14) uniform sampler2D normals;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 colour;

const int probeRows = 64;
const int side = 3;
const float spacing = 8.0;

float visibility(int base, vec3 delta) {
    float distance = length(delta);
    if (distance <= 0.05) return 1.0;
    vec3 n = delta / distance;
    vec3 momentsWeight = n * n;
    vec2 x = n.x < 0.0 ? regs.c[base + 4].zw : regs.c[base + 4].xy;
    vec2 y = n.y < 0.0 ? regs.c[base + 5].zw : regs.c[base + 5].xy;
    vec2 z = n.z < 0.0 ? regs.c[base + 6].zw : regs.c[base + 6].xy;
    vec2 moments = x * momentsWeight.x + y * momentsWeight.y + z * momentsWeight.z;
    float gap = max(0.0, distance - moments.x - 0.05);
    if (gap == 0.0) return 1.0;
    float variance = max(0.0, moments.y - moments.x * moments.x);
    float probability = variance / (variance + gap * gap + 1e-8);
    return probability * probability * probability;
}

vec3 decodeSrgb(vec3 rgb) {
    return mix(rgb / 12.92, pow((rgb + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), rgb));
}

vec3 encodeSrgb(vec3 rgb) {
    return mix(12.92 * rgb, 1.055 * pow(rgb, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), rgb));
}

void main() {
    if (textureLod(waterMask, uv, 0.0).r > 0.0 ||
        any(greaterThan(textureLod(effectMask, uv, 0.0), vec4(0.0)))) discard;
    vec4 clip = regs.c[0], projection = regs.c[1];
    float d = clamp((textureLod(depth, uv, 0.0).r - projection.w) * regs.c[2].x, 0.0, 1.0);
    if (d >= 0.99999) discard;
    vec3 normal = textureLod(normals, uv, 0.0).xyz;
    if (dot(normal, normal) < 1e-8) discard;
    normal = normalize(normal);
    float z = clip.z * clip.w / max(clip.w - d * (clip.w - clip.z), 1e-5);
    vec3 view = vec3((uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) / projection.xy, 1.0) * z;
    vec3 relative = view.x * regs.c[3].xyz + view.y * regs.c[4].xyz + view.z * regs.c[5].xyz;
    vec3 grid = (relative + regs.c[6].xyz + normal * 0.25) / spacing;
    if (any(lessThanEqual(grid, vec3(-1.0))) || any(greaterThanEqual(grid, vec3(side)))) discard;
    ivec3 cell0 = ivec3(floor(grid));
    vec3 fraction = fract(grid);
    vec4 basis = probeIrradianceBasis(normal);
    vec3 bounce = vec3(0.0);
    // Keep the trilinear weight lost at an invalid probe or field edge. Visibility
    // rejection reduces energy instead of normalizing a mostly occluded field back up.
    for (int corner = 0; corner < 8; ++corner) {
        ivec3 offset = ivec3(corner & 1, (corner >> 1) & 1, (corner >> 2) & 1);
        ivec3 cell = cell0 + offset;
        if (any(lessThan(cell, ivec3(0))) || any(greaterThanEqual(cell, ivec3(side)))) continue;
        int base = probeRows + 7 * (cell.x + side * (cell.y + side * cell.z));
        if (regs.c[base + 3].x == 0.0) continue;
        vec3 weights = mix(1.0 - fraction, fraction, vec3(offset));
        vec3 delta = (grid - vec3(cell)) * spacing;
        float facing = clamp((0.15 - dot(normal, delta) * inversesqrt(max(dot(delta, delta), 1e-10))) / 1.15, 0.0, 1.0);
        float contribution = weights.x * weights.y * weights.z * facing * visibility(base, delta);
        bounce += max(vec3(dot(regs.c[base], basis), dot(regs.c[base + 1], basis),
                           dot(regs.c[base + 2], basis)), vec3(0.0)) * contribution;
    }
    float visibilityToCamera = regs.c[23].z > 0.0
        ? pow(clamp(z * regs.c[23].x + regs.c[23].y, 0.0, 1.0), regs.c[23].z) : 1.0;
    bounce *= regs.c[7].x * visibilityToCamera / 3.14159265;
    if (!any(greaterThan(bounce, vec3(0.0001)))) discard;
    vec4 native = textureLod(scene, uv, 0.0);
    vec3 linear = decodeSrgb(native.rgb);
    vec3 reflectance = clamp(linear / max(regs.c[7].y, 0.12), vec3(0.04), vec3(1.0));
    colour = vec4(encodeSrgb(linear + reflectance * bounce), native.a);
}
