// Shared by the HLSL and GLSL directional-light passes. Define nlContactPixel
// (view position to full-resolution pixel) and nlContactDistance (integer
// pixel to positive eye depth, <= 0 for sky/water) before including this file.
#ifndef NORTHLIGHT_CONTACT_SHADOWS_INCLUDED
#define NORTHLIGHT_CONTACT_SHADOWS_INCLUDED

#ifdef NL_CONTACT_GLSL
#define NL_CONTACT_VEC2 vec2
#define NL_CONTACT_VEC3 vec3
#else
#define NL_CONTACT_VEC2 float2
#define NL_CONTACT_VEC3 float3
#endif

// The caller supplies its view-space handedness and the shadow map edge fade.
// Return unscaled visibility so contact and map shadows combine with min()
// before the renderer applies the user's shadow strength.
float nlContactTrace(NL_CONTACT_VEC3 start, NL_CONTACT_VEC3 direction,
                     NL_CONTACT_VEC2 origin, NL_CONTACT_VEC2 size,
                     float zSign, float footprint, float normalFacing, float coverage) {
    float z = start.z * zSign;
    if (coverage <= 0.0 || z <= 0.0) return 1.0;

    // Limit both world distance and screen extent. The perspective divide
    // changes along the ray, so clip to twelve pixels in projected space.
    float reach = 0.35;
    float endZ = z + direction.z * zSign * reach;
    if (endZ <= 0.0) return 1.0;
    float span = length(nlContactPixel(start + direction * reach) - origin);
    if (span <= 1.0) return 1.0;
    if (span > 12.0) reach *= 12.0 * z / ((span - 12.0) * endZ + 12.0 * z);

    float bias = 0.005 + min(0.02, footprint * (1.0 - abs(normalFacing)) * 0.25);
    float hit = 0.0;
    // The sixth endpoint has zero weight. Skip its depth and mask reads.
    const int taps = 6;
#ifndef NL_CONTACT_GLSL
    [loop]
#endif
    for (int i = 1; i < taps; ++i) {
        float t = float(i) / float(taps);
        NL_CONTACT_VEC3 ray = start + direction * (reach * t);
        float rayZ = ray.z * zSign;
        // Both endpoints are in front of the camera, so every tap has
        // positive depth. Use a single loop exit for the SM3 compiler.
        NL_CONTACT_VEC2 px = nlContactPixel(ray);
        NL_CONTACT_VEC2 tap = floor(px);
        if (px.x >= 0.0 && px.y >= 0.0 && px.x < size.x && px.y < size.y &&
            (tap.x != floor(origin.x) || tap.y != floor(origin.y))) {
            float surfaceZ = nlContactDistance(tap);
            if (surfaceZ > 0.0) {
                // Reject distant silhouettes. Fade the ray tip and screen edge.
                float gap = rayZ - surfaceZ;
                NL_CONTACT_VEC2 edge = min(px, size - px);
                float weight = smoothstep(bias, bias + 0.01, gap) * (1.0 - smoothstep(0.06, 0.08, gap));
                hit = max(hit, weight * clamp((1.0 - t) * 4.0, 0.0, 1.0) *
                          clamp(min(edge.x, edge.y) * 0.25, 0.0, 1.0));
            }
        }
    }
    return 1.0 - 0.35 * coverage * hit * clamp(span - 1.0, 0.0, 1.0);
}

#undef NL_CONTACT_VEC3
#undef NL_CONTACT_VEC2
#endif
