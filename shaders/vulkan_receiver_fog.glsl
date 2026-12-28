// Native fog is blended into the encoded scene. Both the directional and
// point-light passes need the transmitted surface before estimating albedo.
float fogTransmission(float linearTransmission, float exponent) {
    if (exponent <= 0.0) return 1.0;
    return pow(clamp(linearTransmission, 0.0, 1.0), exponent);
}

float legacyFogTransmission(float z, vec2 range, float exponent) {
    return fogTransmission((range.y - z) / max(range.y - range.x, 0.00001), exponent);
}

vec3 transportedSurface(vec3 encoded, vec3 fog, float transmission) {
    return hdrDecode(encoded - (1.0 - transmission) * fog);
}

// Model receivers carry their own fog bank in the stencil. Bank zero is
// unfogged and bank fifteen uses the interior WMO profile.
float receiverTransmission(float z, uint material, uint bank, uint ranges, uint models, out vec3 fog) {
    fog = regs.c[ranges + 1u].rgb;
    if (material == 3u || (material >= 4u && bank == 0u)) return 1.0;
    if (material == 2u || (material >= 4u && bank == 15u)) {
        fog = regs.c[ranges + 2u].rgb;
        return legacyFogTransmission(z, regs.c[ranges].zw, regs.c[ranges + 2u].w);
    }
    if (material >= 4u) {
        uint row = models + 2u * (bank - 1u);
        fog = regs.c[row + 1u].rgb;
        return fogTransmission(z * regs.c[row].x + regs.c[row].y, regs.c[row].z);
    }
    return legacyFogTransmission(z, regs.c[ranges].xy, regs.c[ranges + 1u].w);
}
