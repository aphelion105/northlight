// Uses the original colour and alpha after the stock combiner and alpha test.
vec3 nlCanopy(vec4 color, vec3 position, vec3 dx, vec3 dy) {
    vec3 plane = cross(dx, dy);
    float planeSq = dot(plane, plane);
    vec3 normal = plane * inversesqrt(max(planeSq, 1e-12));
    vec3 eye = -normalize(position);
    float facing = dot(normal, eye);
    if (facing < 0.0) normal = -normal;
    vec4 light = regs.p[18];
    vec4 radiance = regs.p[19];
    float incident = dot(normal, light.xyz);
    float grazing = 1.0 - clamp(abs(facing), 0.0, 1.0);
    float back = clamp(-dot(eye, light.xyz), 0.0, 1.0) * clamp(-incident, 0.0, 1.0);
    float transmission = back * (0.20 + 0.80 * grazing * grazing) * light.w;

    vec3 halfway = eye + light.xyz;
    halfway *= inversesqrt(max(dot(halfway, halfway), 1e-6));
    float lobe = clamp(dot(normal, halfway), 0.0, 1.0);
    float lobe2 = lobe * lobe;
    float lobe4 = lobe2 * lobe2;
    float reflection = lobe4 * lobe4 * clamp(incident * 3.0, 0.0, 1.0) * radiance.w;
    float fade = clamp((75.0 - position.z) / 45.0, 0.0, 1.0);
    // The two estimates overlap. Keep half of the weaker signal so that
    // broad backlighting preserves directional variation between leaves.
    float leafLight = max(transmission, nl.shadow.z) + 0.5 * min(transmission, nl.shadow.z);
    float coverage = clamp(color.a * 1.5, 0.0, 1.0);
    float textureWeight = clamp(0.25 + 2.0 * max(color.r, max(color.g, color.b)), 0.0, 1.0);
    float response = (leafLight + reflection) * fade * coverage * textureWeight;
    return color.rgb + radiance.rgb * response * float(planeSq > 1e-12);
}
