// The D3D9, D3D11 and Vulkan world passes share these reference values.
// Pass the host's register values explicitly. Layouts differ between APIs.
#ifdef NORTHLIGHT_GLSL
#define float2 vec2
#define float3 vec3
#define float4 vec4
#endif

// Four half-resolution neighbours in raster order. Clamp the two endpoints
// independently so a clipped edge repeats its texel with both original weights.
struct WorldTent {
    float2 columns;
    float4 rows;
    float4 weights;
};
WorldTent worldTent(float2 origin, float2 dimensions, float2 fraction) {
    float4 corners = clamp(float4(origin, origin + 1.0), float4(0.0, 0.0, 0.0, 0.0), dimensions.xyxy - 1.0);
    float4 axes = float4(1.0 - fraction, fraction);
    WorldTent tent;
    tent.columns = corners.xz;
    tent.rows = corners.yyww;
    tent.weights = axes.xzxz * axes.yyww;
    return tent;
}
// Advance before any depth rejection. Strict closest-depth ties keep the first tap.
float2 nextWorldTap(inout WorldTent tent, out float weight) {
    float2 cell = float2(tent.columns.x, tent.rows.x);
    weight = tent.weights.x;
    tent.columns = tent.columns.yx;
    tent.rows = tent.rows.yzwx;
    tent.weights = tent.weights.yzwx;
    return cell;
}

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

// The transported surface excludes the native fog colour. Bound the material,
// never the incident light or the resulting radiance. One scale preserves hue
// even on bright coloured surfaces and leaves a fully obscured receiver dark.
float3 boundedAlbedo(float3 surface,float3 lighting,float transmission) {
    float3 albedo=surface/max(lighting,.15);
    return albedo*(transmission/max(max(albedo.r,max(albedo.g,albedo.b)),max(transmission,.00001)));
}

#ifdef NORTHLIGHT_GLSL
#undef float2
#undef float3
#undef float4
#endif
