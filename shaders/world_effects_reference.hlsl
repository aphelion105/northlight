// The D3D9, D3D11 and Vulkan world passes share these reference values.
// Pass the host's register values explicitly. Layouts differ between APIs.
#ifdef NORTHLIGHT_GLSL
#define float3 vec3
#endif

// Only layers measured from terrain lose coverage over missing ground data.
// Absolute air continues above gaps in the height field, including city roofs.
float3 foreverCoverage(float coverage, float3 groundRelative) {
    return 1.0 + (coverage - 1.0) * groundRelative;
}

// A baked surface already contains directional lighting. Estimating its
// ambient share from reconstructed facet normals imprints triangles on
// smooth vertex lighting. Use a horizontal reference for the whole surface.
float3 bakedLightingReference(float3 ambient, float3 direct, float elevation) {
    return max(ambient + direct * clamp(elevation, 0.0, 1.0), 0.15);
}

float ambientLightingShare(float3 ambient, float3 baseline) {
    const float3 luma = float3(0.2126, 0.7152, 0.0722);
    return clamp(dot(ambient, luma) / dot(baseline, luma), 0.0, 1.0);
}

#ifdef NORTHLIGHT_GLSL
#undef float3
#endif
