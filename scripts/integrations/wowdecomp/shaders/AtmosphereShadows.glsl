float atmosphereShadow(sampler2D map, vec3 p, float bias, bool reversed) {
    float border = max(abs(p.x), abs(p.y));
    if (border >= 0.98 || p.z <= 0.0 || p.z >= 1.0) return 1.0;
    float caster = textureLod(map, p.xy * 0.5 + 0.5, 0.0).r;
    float lit = reversed ? float(p.z + bias >= caster) : float(p.z - bias <= caster);
    return mix(lit, 1.0, smoothstep(0.82, 0.98, border));
}

float atmosphereStaticVisibility(vec3 relative) {
    vec3 nearLocal = relative + regs.c[23].xyz;
    vec3 nearProjected = shadowProject(vec4(nearLocal, 1.0), 20);
    float nearWeight = cascadeCoverage(nearLocal, nearProjected, regs.c[38].xy, true);
    float terrain = 1.0;
    if (nearWeight < 1.0 && regs.c[39].x > 0.5) {
        vec3 farLocal = relative + regs.c[37].xyz;
        vec3 farProjected = shadowProject(vec4(farLocal, 1.0), 34);
        float farWeight = cascadeCoverage(farLocal, farProjected, regs.c[38].zw, false);
        if (farWeight > 0.0)
            terrain = mix(1.0, atmosphereShadow(farSun, farProjected, regs.c[37].w, true), farWeight);
    }
    if (nearWeight > 0.0)
        terrain = mix(terrain, atmosphereShadow(staticSun, nearProjected, 0.10 * length(regs.c[22].xyz), true), nearWeight);
    return terrain;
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
    float lit = 1.0;
    vec3 nearLocal = relative + regs.c[97].xyz;
    vec3 nearProjected = shadowProject(vec4(nearLocal, 1.0), 85);
    float nearWeight = cascadeCoverage(nearLocal, nearProjected, regs.c[101].xy, true);
    if (nearWeight < 1.0 && regs.c[102].x > 0.5) {
        vec3 farLocal = relative + regs.c[98].xyz;
        vec3 farProjected = shadowProject(vec4(farLocal, 1.0), 88);
        float farWeight = cascadeCoverage(farLocal, farProjected, regs.c[101].zw, false);
        if (farWeight > 0.0)
            lit = mix(lit, atmosphereShadow(alternateFar, farProjected, regs.c[98].w, true), farWeight);
    }
    if (nearWeight > 0.0)
        lit = mix(lit, atmosphereShadow(alternateNear, nearProjected, 0.10 * length(regs.c[87].xyz), true), nearWeight);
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
    float lit = 1.0;
    vec3 nearLocal = relative + regs.c[97].xyz;
    vec3 nearProjected = shadowProject(vec4(nearLocal, 1.0), 85);
    float nearWeight = cascadeCoverage(nearLocal, nearProjected, regs.c[101].xy, true);
    if (nearWeight < 1.0 && regs.c[102].x > 0.5) {
        vec3 farLocal = relative + regs.c[98].xyz;
        vec3 farProjected = shadowProject(vec4(farLocal, 1.0), 88);
        float farWeight = cascadeCoverage(farLocal, farProjected, regs.c[101].zw, false);
        if (farWeight > 0.0)
            lit = mix(lit, atmosphereShadow(alternateFar, farProjected, regs.c[98].w, true), farWeight);
    }
    if (nearWeight > 0.0)
        lit = mix(lit, atmosphereShadow(alternateNear, nearProjected, 0.10 * length(regs.c[87].xyz), true), nearWeight);
    return mix(lit, 1.0, regs.c[102].w);
}
#endif
