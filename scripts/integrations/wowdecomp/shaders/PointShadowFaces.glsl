vec3 pointFace(vec3 p, int face) {
    if (face == 0) return vec3(-p.z, -p.y, p.x);
    if (face == 1) return vec3(p.z, -p.y, -p.x);
    if (face == 2) return vec3(p.x, p.z, p.y);
    if (face == 3) return vec3(p.x, -p.z, -p.y);
    if (face == 4) return vec3(p.x, -p.y, p.z);
    return vec3(-p.x, -p.y, -p.z);
}

const float pointShadowNear = 0.10;

float pointClipDepth(float z, float range) {
    return pointShadowNear * (range - z) / (range - pointShadowNear);
}

#define NORTHLIGHT_POINT_ATLAS
#include "point_shadow_taps.hlsli"
#undef NORTHLIGHT_POINT_ATLAS

float pointVisibility(sampler2D opaque, sampler2D actors, vec3 ray, float range, int slot, bool withActors) {
    vec3 extent = abs(ray);
    int face = extent.x >= max(extent.y, extent.z) ? (ray.x >= 0.0 ? 0 : 1) :
        extent.y >= extent.z ? (ray.y >= 0.0 ? 2 : 3) : (ray.z >= 0.0 ? 4 : 5);
    vec3 p = pointFace(ray, face);
    if (p.z <= pointShadowNear) return 1.0;
    const int side = 128;
    const int lampsPerRow = 4;
    ivec2 atlasOrigin = ivec2((slot % lampsPerRow) * 6 + face, slot / lampsPerRow) * side;
    vec2 pixel = (p.xy / p.z * 0.5 + 0.5) * float(side) - 0.5;
    ivec2 first = ivec2(floor(pixel));
    vec2 fraction = fract(pixel);
    float receiverDepth = max(p.z - 0.065, pointShadowNear);
    float expected = pointClipDepth(receiverDepth, range) / receiverDepth;
    // Clamp the two endpoints once. Duplicate border taps retain both weights.
    vec2 low = vec2(clamp(first, ivec2(0), ivec2(side - 1)) + atlasOrigin);
    vec2 high = vec2(clamp(first + 1, ivec2(0), ivec2(side - 1)) + atlasOrigin);
    vec4 weights = pointShadowWeights(fraction, 0.0);
    vec4 endpoints = vec4(low, high);
    float lit = 0.0;
    for (int i = 0; i < 4; ++i) {
        float weight;
        ivec2 tap = ivec2(pointShadowTap(endpoints, i, weights, weight));
        if (expected < texelFetch(opaque, tap, 0).r) continue;
        if (withActors && receiverDepth / range > texelFetch(actors, tap, 0).r) continue;
        lit += weight;
    }
    return lit;
}
