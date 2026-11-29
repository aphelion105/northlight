vec3 shadowProject(vec4 p, int row) {
    return vec3(dot(p, regs.c[row]), dot(p, regs.c[row + 1]), dot(p, regs.c[row + 2]));
}

float cascadeCoverage(vec3 local, vec3 projected, vec2 fade, bool nearMap) {
    if (projected.z <= 0.0 || projected.z >= 1.0) return 0.0;
    vec3 extent = abs(local);
    float radius = max(extent.x, extent.y);
    if (nearMap) radius = max(radius, extent.z);
    float edge = max(abs(projected.x), abs(projected.y));
    return (1.0 - smoothstep(fade.x, fade.y, radius)) * (1.0 - smoothstep(0.80, 0.96, edge));
}

float regionalCascadeCoverage(vec3 relative, vec3 normalOffset, out vec3 projected) {
    if (regs.c[84].x < 0.5) return 0.0;
    vec3 local = relative + regs.c[83].xyz;
    projected = shadowProject(vec4(local + normalOffset, 1.0), 80);
    return cascadeCoverage(local, projected, regs.c[84].yz, false);
}
