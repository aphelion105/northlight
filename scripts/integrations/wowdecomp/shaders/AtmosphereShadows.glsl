float atmosphereShadow(sampler2D map, vec3 p, float bias, bool reversed) {
    float border = max(abs(p.x), abs(p.y));
    if (border >= 0.98 || p.z <= 0.0 || p.z >= 1.0) return 1.0;
    float caster = textureLod(map, p.xy * 0.5 + 0.5, 0.0).r;
    float lit = reversed ? float(p.z + bias >= caster) : float(p.z - bias <= caster);
    return mix(lit, 1.0, smoothstep(0.82, 0.98, border));
}

// Keep a single shadow footprint along each volume ray. As in
// fogShadowProjected, filter four depth comparisons, never the depths.
// A single gather returns the lower pair first, then the upper pair.
float atmosphereCascade(vec3 relative, sampler2D closeMap, sampler2D distantMap,
                        int nearRow, int farRow, int nearOffset, int farOffset, int fadeRow, bool hasFar) {
    if (hasFar) {
        vec3 local = relative + regs.c[farOffset].xyz;
        vec3 p = shadowProject(vec4(local, 1.0), farRow);
        // Match fogShadowCoverage in the shared world shader. A distant
        // volume sample can still project onto the near side of a caster.
        // Surface cascade radius is not a bound on the shadowed air column.
        if (p.z <= 0.0 || p.z >= 1.0) return 1.0;
        // Cached maps can be larger than the logical far footprint and
        // snapped to a different origin. Keep the lookup in cache space,
        // but evaluate the fade around the eye in the same light basis.
        vec3 axis = regs.c[farRow].xyz;
        vec2 projected = vec2(dot(relative, axis), dot(relative, regs.c[farRow + 1].xyz));
        float scale = regs.c[fadeRow].w * length(axis);
        float edge = max(abs(p.x), abs(p.y));
        if (scale > 0.0) edge = max(edge, max(abs(projected.x), abs(projected.y)) / scale);
        float weight = clamp((1.0 - edge) / 0.12, 0.0, 1.0);
        if (weight <= 0.0) return 1.0;
        vec2 uv = p.xy * 0.5 + 0.5;
        vec2 f = fract(uv * vec2(textureSize(distantMap, 0)) - 0.5);
        vec4 taps = step(textureGather(distantMap, uv), vec4(p.z + regs.c[farOffset].w));
        float lit = mix(mix(taps.w, taps.z, f.x), mix(taps.x, taps.y, f.x), f.y);
        return mix(1.0, lit, weight);
    }
    vec3 local = relative + regs.c[nearOffset].xyz;
    vec3 p = shadowProject(vec4(local, 1.0), nearRow);
    float weight = cascadeCoverage(local, p, regs.c[fadeRow].xy, true);
    if (weight <= 0.0) return 1.0;
    return mix(1.0, atmosphereShadow(closeMap, p, 0.10 * length(regs.c[nearRow + 2].xyz), true), weight);
}

float atmosphereStaticVisibility(vec3 relative) {
    return atmosphereCascade(relative, staticSun, farSun, 20, 34, 23, 37, 38, regs.c[39].x > 0.5);
}

#ifndef NORTHLIGHT_VKLAYER_ATMOSPHERE
float sunVisibility(vec3 relative, vec3 viewPoint) {
    float lit = 1.0;
    vec4 sources = regs.c[28];
    if (sources.x > 0.5)
        lit = atmosphereShadow(engineSun, shadowProject(vec4(viewPoint, 1.0), 13), 0.05 * length(regs.c[15].xyz), false);
    if (sources.y > 0.5) {
        float terrain = atmosphereStaticVisibility(relative);
        vec3 regionalProjected;
        float regionalWeight = regionalCascadeCoverage(relative, vec3(0.0), regionalProjected);
        if (regionalWeight > 0.0)
            terrain = min(terrain, mix(1.0, atmosphereShadow(regionalSun, regionalProjected, regs.c[83].w, true), regionalWeight));
        lit = min(lit, terrain);
    }
    if (sources.z > 0.5)
        lit = min(lit, atmosphereShadow(modelSun, shadowProject(vec4(relative + regs.c[27].xyz, 1.0), 24), 0.12 / 4000.0, false));
    return mix(lit, 1.0, sources.w);
}
layout(set = 0, binding = 9) uniform sampler2D alternateNear;
layout(set = 0, binding = 10) uniform sampler2D alternateFar;
layout(set = 0, binding = 11) uniform sampler2D alternateRegional;
layout(set = 0, binding = 12) uniform sampler2D alternateModels;


float alternateVisibility(vec3 relative) {
    float lit = atmosphereCascade(relative, alternateNear, alternateFar, 85, 88, 97, 98, 101, regs.c[102].x > 0.5);
    if (regs.c[102].y > 0.5) {
        vec3 local = relative + regs.c[99].xyz;
        vec3 projected = shadowProject(vec4(local, 1.0), 91);
        float weight = cascadeCoverage(local, projected, regs.c[103].xy, false);
        if (weight > 0.0)
            lit = min(lit, mix(1.0, atmosphereShadow(alternateRegional, projected, regs.c[99].w, true), weight));
    }
    if (regs.c[102].z > 0.5)
        lit = min(lit, atmosphereShadow(alternateModels, shadowProject(vec4(relative + regs.c[100].xyz, 1.0), 94),
                                       0.12 / 4000.0, false));
    return mix(lit, 1.0, regs.c[28].w);
}
#endif
#ifdef NORTHLIGHT_VKLAYER_SHAFTS
// Layer shafts: the static sun cascades only (engine, model and regional maps are Native's).
float sunVisibility(vec3 relative, vec3 viewPoint) {
    return regs.c[28].y > 0.5 ? mix(atmosphereStaticVisibility(relative), 1.0, regs.c[28].w) : 1.0;
}
#endif
#ifdef NORTHLIGHT_VKLAYER_ALTERNATE
// The moon's static cascades, packed like the sun's inside c85..c103 (the host owns the map):
//   c85..c87 near rows, c97.xyz near offset, c101.xy near fade, c88..c90 far rows, c98.xyz far offset,
//   c98.w far bias, c101.zw far fade, c102.x far present, c102.w 1 - strength, c103.z map present.
layout(set = 0, binding = 9) uniform sampler2D alternateNear;
layout(set = 0, binding = 10) uniform sampler2D alternateFar;

float alternateVisibility(vec3 relative) {
    if (regs.c[103].z < 0.5) return 1.0;
    float lit = atmosphereCascade(relative, alternateNear, alternateFar, 85, 88, 97, 98, 101, regs.c[102].x > 0.5);
    return mix(lit, 1.0, regs.c[102].w);
}
#endif
