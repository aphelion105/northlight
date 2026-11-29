struct ProbeLighting {
    vec3 correction;
    vec3 incidentSun;
    float occlusion;
};

bool readProbeLighting(vec2 uv, float z, vec3 encoded, vec3 ambient, vec3 sun, bool outdoor, out ProbeLighting result) {
    if (z >= regs.c[0].w * 0.99) return false;
    vec2 halfPixel = uv * regs.c[33].zw - 0.5;
    ivec2 origin = ivec2(floor(halfPixel));
    vec2 f = fract(halfPixel);
    ivec2 limit = ivec2(regs.c[33].zw) - 1;
    int halfHeight = limit.y + 1;
    bool coefficientAtlas = textureSize(indirectLight, 0).y == 2 * halfHeight;
    ivec2 plane = ivec2(0, coefficientAtlas && !outdoor ? halfHeight : 0);
    vec4 gi = vec4(0.0);
    vec4 normal = vec4(0.0);
    float total = 0.0;
    const vec3 guideLuma = vec3(0.299, 0.587, 0.114);
    float centerLuma = dot(max(encoded, vec3(0.0)), guideLuma);
    float depthBits = 1.4427 / max(0.15, z * 0.01);
    float closest = 1e20;
    ivec2 fallback = origin;
    for (int k = 0; k < 4; ++k) {
        ivec2 corner = ivec2(k & 1, k >> 1);
        ivec2 cell = clamp(origin + corner, ivec2(0), limit);
        ivec2 tap = 2 * cell + 1;
        float tapDepth = viewDepth((vec2(tap) + 0.5) * regs.c[0].xy);
        if (tapDepth >= regs.c[0].w * 0.99) continue;
        vec2 weights = mix(1.0 - f, f, vec2(corner));
        float tapLuma = dot(max(texelFetch(scene, tap, 0).rgb, vec3(0.0)), guideLuma);
        float depthScore = abs(z - tapDepth) * depthBits;
        float score;
        float weight = opaqueLightingWeight(weights, depthScore, centerLuma, tapLuma, score);
        if (score < closest) {
            closest = score;
            fallback = cell;
        }
        gi += weight * texelFetch(indirectLight, cell + plane, 0);
        normal += weight * texelFetch(normals, cell, 0);
        total += weight;
    }
    if (total < 0.02 && closest < 1e20) {
        // Keep a receiver at thin silhouettes and downweight depth when ranking the fallback, as in D3D9.
        gi = texelFetch(indirectLight, fallback + plane, 0);
        normal = texelFetch(normals, fallback, 0);
        total = 1.0;
    }
    if (total < 0.02 || dot(normal.xyz, normal.xyz) < 1e-6) return false;
    vec3 facing = normalize(normal.xyz);
    result.incidentSun = sun * max(dot(facing, regs.c[16].xyz), 0.0);
    vec4 resolved = gi / total;
    if (!coefficientAtlas) {
        // A device without FP16 storage can still draw the probe transport as a colour target.
        vec3 correction;
        vec4 prelit;
        probeLightingCoefficients(resolved, vec4(facing, normal.w / total), ambient,
                                  regs.c[22].xyz, regs.c[18].w, correction, prelit);
        resolved = outdoor ? vec4(correction, 0.0) : prelit;
    }
    result.correction = resolved.rgb;
    result.occlusion = resolved.a;
    return true;
}

#ifdef AUTHORED_RECEIVERS
vec3 authoredProbeLight(ProbeLighting probe, AuthoredSurface surface) {
    vec3 bounce = surface.albedo * probe.correction;
    vec3 ambientRemoval = surface.transported * (clamp(probe.occlusion, 0.0, 1.0) * surface.occlusionShare);
    return bounce - ambientRemoval;
}
#endif
