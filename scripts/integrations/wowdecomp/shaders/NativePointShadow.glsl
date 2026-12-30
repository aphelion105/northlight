layout(set = 0, binding = 14) uniform sampler2D nlPointOpaque;
layout(set = 0, binding = 15) uniform sampler2D nlPointActors;

float nlNativePointWeight(int slot, vec3 position) {
    float bank = nlLights.c[27 + slot / 4][slot % 4];
    if (bank < 1.0) return 1.0;
    vec4 cube = nlLights.c[19 + slot];
#ifdef NL_TERRAIN_POINT_SHADOW
    vec3 world = slot < 3 ? regs.v[28 + slot * 3].xyz : nlLights.c[(slot - 3) * 3].xyz;
    vec3 delta = position - (regs.v[0].xyz * world.x + regs.v[1].xyz * world.y + regs.v[2].xyz * world.z);
    vec3 ray = vec3(dot(delta, regs.v[0].xyz), dot(delta, regs.v[1].xyz), dot(delta, regs.v[2].xyz)) + cube.xyz;
#else
    vec3 light = slot < 4 ? regs.v[21 + slot].xyz : nlLights.c[slot].xyz;
    vec3 delta = position - light;
    vec3 ray = vec3(dot(delta, nlLights.c[16].xyz), dot(delta, nlLights.c[17].xyz), dot(delta, nlLights.c[18].xyz)) + cube.xyz;
#endif
    vec3 extent = abs(ray);
    float depthInCube = max(max(extent.x, extent.y), extent.z);
    if (depthInCube >= cube.w) return 1.0;
    float lit = pointVisibility(nlPointOpaque, nlPointActors, ray, cube.w, int(bank) - 1, fract(bank) > 0.0,
                                nlLights.c[31 + slot / 4][slot % 4]);
    float coverage = 1.0 - smoothstep(cube.w * 0.9, cube.w, depthInCube);
    return mix(1.0, lit, coverage * nlLights.c[29 + slot / 4][slot % 4]);
}
