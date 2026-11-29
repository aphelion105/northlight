
vec3 decodeContactColour(vec3 encoded) {
    return mix(encoded / 12.92, pow((encoded + 0.055) / 1.055, vec3(2.4)),
               greaterThanEqual(encoded, vec3(0.04045)));
}

void main() {
    sampleContactVisibility();
    float visibility = clamp(oC0.r, 0.0, 1.0);
    if (visibility >= 1.0) discard;

    vec4 base = textureLod(s0, effectUV, 0.0);
    vec3 radiance = decodeContactColour(max(base.rgb, vec3(0.0)));
    vec3 fog = vec3(0.0);
    if (regs.c[5].w > 0.0) {
        float d = clamp((textureLod(s1, effectUV, 0.0).r - regs.c[3].x) * regs.c[3].y, 0.0, 1.0);
        vec2 clip = regs.c[0].zw;
        float z = clip.x * clip.y / max(clip.y - d * (clip.y - clip.x), 0.00001);
        float transmission = pow(clamp(z * regs.c[5].x + regs.c[5].y, 0.0, 1.0), regs.c[5].z);
        vec3 transport = max(base.rgb - (1.0 - transmission) * regs.c[6].rgb, vec3(0.0));
        fog = radiance - decodeContactColour(transport);
    }
    // The later HDR boundary still expects the encoded FP16 scene, including values above 1.
    vec3 shaded = mix(fog, radiance, visibility);
    oC0 = vec4(mix(shaded * 12.92, 1.055 * pow(shaded, vec3(1.0 / 2.4)) - 0.055,
                   greaterThanEqual(shaded, vec3(0.0031308))), base.a);
}
