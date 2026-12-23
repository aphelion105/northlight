void probeLightingCoefficients(vec4 transport, vec4 normal, vec3 ambient, vec3 controls, float ambientLift,
                               out vec3 correction, out vec4 prelit) {
    float coverage = clamp(transport.a, 0.0, 1.0);
    vec3 measured = transport.rgb / max(coverage, 1e-5);
    float skyView = clamp(0.5 + 0.5 * normal.z, 0.0, 1.0);
    vec3 fallback = max(ambient * ((skyView - 1.0) * controls.x), -ambient);
    vec3 resident = max((measured * controls.y - ambient) * controls.x, -ambient);
    correction = mix(fallback, resident, coverage);
    correction = min(correction, 0.0) + max(correction, 0.0) * clamp(normal.w, 0.0, 1.0);
    correction += max(ambient + correction, vec3(0.0)) * ambientLift;

    const vec3 luma = vec3(0.2126, 0.7152, 0.0722);
    float occlusion = clamp(1.0 - dot(measured, luma) / max(dot(ambient, luma), 0.0001), 0.0, 1.0);
    vec3 shelteredBounce = measured * (controls.y * controls.x * normal.w * occlusion);
    prelit = vec4(max(correction, shelteredBounce), clamp(occlusion * controls.x, 0.0, 1.0)) * (coverage * controls.z);
}
