vec3 decodeSrgb(vec3 encoded) {
    return mix(encoded / 12.92, pow((encoded + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), encoded));
}

vec3 encodeSrgb(vec3 linear) {
    return mix(linear * 12.92, 1.055 * pow(linear, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), linear));
}

float viewDepth(vec2 at) {
    float d = clamp((textureLod(depth, at, 0.0).r - regs.c[1].w) * regs.c[2].x, 0.0, 1.0);
    vec2 clip = regs.c[0].zw;
    return clip.x * clip.y / max(clip.y - d * (clip.y - clip.x), 0.00001);
}

float opaqueLightingWeight(vec2 weights, float depthScore, float centerLuma, float tapLuma, out float score) {
    float guide = 16.0 * abs(centerLuma - tapLuma) / (centerLuma + tapLuma + 0.02);
    score = 0.25 * depthScore + guide;
    return weights.x * weights.y * exp2(-depthScore - guide);
}

float fogTransmission(float linearTransmission, float exponent) {
    if (exponent <= 0.0) return 1.0;
    return pow(clamp(linearTransmission, 0.0, 1.0), exponent);
}

float legacyFogTransmission(float z, vec2 range, float exponent) {
    return fogTransmission((range.y - z) / max(range.y - range.x, 0.00001), exponent);
}

vec3 transportedSurface(vec3 encoded, vec3 fog, float transmission) {
    // Native fog is blended into the encoded scene. Separate it there before
    // applying signed lighting corrections in linear light.
    return decodeSrgb(max(encoded - (1.0 - transmission) * fog, vec3(0.0)));
}

vec3 boundedLightingAlbedo(vec3 transported, vec3 lighting, float transmission) {
    vec3 albedo = transported / max(lighting, 0.15);
    float brightest = max(albedo.r, max(albedo.g, albedo.b));
    return albedo * (transmission / max(brightest, max(transmission, 0.00001)));
}

float ambientLightingShare(vec3 ambient, vec3 baseline) {
    const vec3 luma = vec3(0.2126, 0.7152, 0.0722);
    return clamp(dot(ambient, luma) / dot(baseline, luma), 0.0, 1.0);
}

vec3 outdoorLightingChange(vec3 encoded, float z, vec3 ambient, vec3 incidentSun, vec3 correction, bool hasProbe) {
    float transmission = legacyFogTransmission(z, regs.c[23].xy, regs.c[24].w);
    vec3 transported = transportedSurface(encoded, regs.c[24].rgb, transmission);
    vec3 baseline = max(ambient + incidentSun, 0.15);
    vec3 albedo = boundedLightingAlbedo(transported, baseline, transmission);
    float ambientShare = ambientLightingShare(ambient, baseline);
    float directLimit = 0.45 + 0.4 * clamp(regs.c[21].x - 1.0, 0.0, 1.0);
    float shadowLimit = hasProbe ? max(directLimit, clamp(regs.c[22].x, 0.0, 1.0)) : directLimit;
    return max(albedo * correction, -mix(directLimit, shadowLimit, ambientShare) * transported);
}

vec3 nightAmbientLight(vec3 encoded, vec3 diffuseLight, float z) {
    float transmission = legacyFogTransmission(z, regs.c[23].xy, regs.c[24].w);
    vec3 transported = transportedSurface(encoded, regs.c[24].rgb, transmission);
    return boundedLightingAlbedo(transported, diffuseLight, transmission) * regs.c[19].rgb;
}

#ifdef AUTHORED_RECEIVERS
struct AuthoredSurface {
    vec3 transported;
    vec3 albedo;
    float occlusionShare;
};

AuthoredSurface authoredSurface(uint receiver, float z, vec3 encoded, vec3 ambient, vec3 incidentSun) {
    uint material = receiverMaterial(receiver);
    vec3 fog = regs.c[24].rgb;
    vec3 materialLight = ambient;
    float occlusionShare = 1.0;
    float transmission = legacyFogTransmission(z, regs.c[23].xy, regs.c[24].w);
    if (material >= 4u) {
        uint grade = material - 4u;
        occlusionShare = regs.c[26u + grade / 4u][grade % 4u];
        if (occlusionShare >= 0.5 && grade != 5u) materialLight += incidentSun;
        uint bank = receiver >> 4u;
        if (bank == 0u) {
            transmission = 1.0;
        } else if (bank == 15u) {
            transmission = legacyFogTransmission(z, regs.c[23].zw, regs.c[25].w);
            fog = regs.c[25].rgb;
        } else {
            uint row = 40u + 2u * (bank - 1u);
            transmission = fogTransmission(z * regs.c[row].x + regs.c[row].y, regs.c[row].z);
            fog = regs.c[row + 1u].rgb;
        }
    } else if (material == 2u) {
        transmission = legacyFogTransmission(z, regs.c[23].zw, regs.c[25].w);
        fog = regs.c[25].rgb;
    } else if (material == 3u) {
        transmission = 1.0;
    }
    vec3 transported = transportedSurface(encoded, fog, transmission);
    vec3 albedo = boundedLightingAlbedo(transported, materialLight, transmission);
    // Probe visibility can remove only the ambient fraction of the native
    // baked lighting. The room grade further limits that fraction.
    float ambientShare = ambientLightingShare(ambient, max(ambient + incidentSun, 0.15));
    return AuthoredSurface(transported, albedo, occlusionShare * ambientShare);
}
#endif
