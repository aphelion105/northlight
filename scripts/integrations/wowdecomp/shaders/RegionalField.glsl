vec4 fieldAt(vec2 grid, out float coverage) {
    ivec2 base = ivec2(floor(grid));
    vec2 f = fract(grid);
    vec4 result = vec4(0.0);
    float weightSum = 0.0;
    ivec2 limit = textureSize(region, 0) - 1;
    for (int i = 0; i < 4; ++i) {
        ivec2 corner = ivec2(i & 1, i >> 1);
        vec4 sampleValue = texelFetch(region, clamp(base + corner, ivec2(0), limit), 0);
        vec2 axes = mix(1.0 - f, f, vec2(corner));
        float weight = axes.x * axes.y;
        float valid = sampleValue.w > 0.0 ? weight : 0.0;
        result += sampleValue * vec4(valid, weight, weight, valid);
        weightSum += valid;
    }
    vec2 edges = min(grid, vec2(limit) - grid);
    coverage = weightSum * smoothstep(0.0, 2.0, min(edges.x, edges.y));
    result.xw /= max(weightSum, 1e-6);
    return result;
}

#ifdef WATER_FOG_DEPTH
const float waterFogRange = 48.0;

vec3 waterFogRay(vec3 eye, bool hasRegion) {
    vec2 forward = regs.c[5].xy;
    float len = length(forward);
    vec2 heading = len > 0.05 ? forward / len : vec2(1.0, 0.0);
    float rise = 0.0;
    if (hasRegion) {
        float coverage;
        vec2 end = eye.xy + heading * waterFogRange;
        vec4 field = fieldAt((end - regs.c[31].xy) / regs.c[31].z, coverage);
        if (coverage > 0.0)
            rise = clamp(field.x + 2.5 - eye.z, -0.9 * waterFogRange, 0.9 * waterFogRange);
    }
    return vec3(heading * sqrt(waterFogRange * waterFogRange - rise * rise), rise) / waterFogRange;
}
#endif

float regionalGroundDensity(vec4 field, float altitude) {
    float night = regs.c[31].w;
    float profile = clamp((field.w - 2.5) / 2.5, 0.0, 1.0);
    float groundHeight = mix(field.w, 6.0, night * (1.0 - profile));
    float groundVertical = clamp(1.0 - altitude / max(groundHeight, 0.001), 0.0, 1.0);
    float density = max(field.y + field.z * night, 0.0) * groundVertical * groundVertical;
#ifdef NORTHLIGHT_VKLAYER_FOG_STRENGTH
    density *= regs.c[111].z;
#endif
    return density;
}

float regionalDensity(vec4 field, float altitude) {
    float profile = clamp((field.w - 2.5) / 2.5, 0.0, 1.0);
    float generalForest = 1.0 - clamp((field.w - 1.25) / 1.25, 0.0, 1.0);
    vec4 air = regs.c[32];
    float airHeight = mix(air.w, air.z, profile);
    float airVertical = clamp(1.0 - altitude / airHeight, 0.0, 1.0);
    float dryAir = mix(mix(air.y, air.x, profile), regs.c[111].x, generalForest);
    float airSigma = regs.c[59].w + dryAir * clamp(field.w * 1.6 - 1.0, 0.0, 1.0);
    return regionalGroundDensity(field, altitude) + airSigma * airVertical * airVertical;
}
