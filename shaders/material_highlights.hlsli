// Eye, normals and light are unit vectors in world space. Keep this transfer
// independent of either renderer's register table and of the surface lookup.
#ifdef NORTHLIGHT_MATERIAL_GLSL
#define NL_M2 vec2
#define NL_M3 vec3
#define NL_MIX mix
#define NL_FRACT fract
#define NL_RSQRT inversesqrt
#else
#define NL_M2 float2
#define NL_M3 float3
#define NL_MIX lerp
#define NL_FRACT frac
#define NL_RSQRT rsqrt
#endif

NL_M3 surfaceWeatherTint(float amount, float snow) {
    return NL_MIX(NL_M3(0.15, 0.17, 0.19), NL_M3(0.17, 0.20, 0.25), snow) * amount;
}

float surfaceWeatherPositiveLobe(NL_M3 eye, NL_M3 normal, NL_M3 detail, NL_M3 light, float z, float farZ,
                                 bool terrain, float wet, float ice, float snow) {
    float side = dot(eye.xy, NL_M2(-light.y, light.x));
    float power = terrain ? 24.0 - 8.0 * ice - 12.0 * snow : 40.0 + 60.0 * wet;
    NL_M3 halfway = light + eye;
    halfway *= NL_RSQRT(max(dot(halfway, halfway), 1e-8));
    float finish = terrain ? (0.75 - 0.32 * snow) * NL_MIX(1.0, exp2(-22.0 * side * side), ice) : 0.48 + 0.24 * wet;
    float front = clamp(4.0 * min(dot(normal, light), dot(normal, eye)), 0.0, 1.0);
    float fade = clamp((farZ - z) / max(0.25 * farZ, 1.0), 0.0, 1.0);
    return pow(clamp(dot(detail, halfway), 0.00001, 1.0), power) * front * fade * finish;
}

float surfaceMoonLobe(NL_M3 eye, NL_M3 normal, NL_M3 detail, NL_M3 light, float z, float farZ,
                     NL_M2 ground, float screenHeight) {
    float side = dot(eye.xy, NL_M2(-light.y, light.x));
    float height = eye.z - light.z - dot(normal.xy, light.xy);
    float direction = exp2(-180.0 * side * side - 5.0 * height * height) * clamp(-4.0 * dot(eye.xy, light.xy), 0.0, 1.0);
    float warp = NL_FRACT(dot(ground, NL_M2(-0.068, 0.15))) - 0.5;
    float phase = dot(ground, NL_M2(0.79, 0.40)) + 1.1 * warp * (0.5 - abs(warp));
    float crest = clamp(1.0 - 3.6 * abs(NL_FRACT(phase) - 0.5), 0.0, 1.0);
    float angle = clamp(dot(normal, eye), 0.0, 1.0);
    float resolved = clamp(angle * screenHeight / (22.0 * z), 0.0, 1.0);
    float weight = resolved * resolved;
    float ridge = NL_MIX(0.26, 0.17 + 1.10 * crest * crest, weight * (1.0 + 0.8 * (1.0 - weight)));
    float grazing = 1.0 - 0.8 * angle;
    float fade = clamp((farZ - z) * 0.0125, 0.0, 1.0);
    float grain = clamp(0.88 + 2.0 * dot(detail - normal, light), 0.0, 1.0);
    return direction * grazing * grazing * ridge * grain * clamp(4.0 * (normal.z - 0.65), 0.0, 1.0) * fade;
}

float surfaceLampLobe(float z, float farZ, NL_M3 eye, NL_M3 normal, NL_M3 light, bool rim) {
    NL_M3 halfway = light + eye;
    float alignment = clamp(dot(normal, halfway) * NL_RSQRT(max(dot(halfway, halfway), 1e-8)), 0.0, 1.0);
    float facing = clamp(4.0 * dot(normal, light), 0.0, 1.0);
    float lobe = pow(max(alignment, 0.00001), 38.0) * facing;
    if (rim) lobe = max(lobe, (0.20 + 0.5 * alignment * alignment) * (0.45 + 0.55 * facing));
    return lobe * clamp((farZ - z) / 12.0, 0.0, 1.0);
}

#undef NL_M2
#undef NL_M3
#undef NL_MIX
#undef NL_FRACT
#undef NL_RSQRT
