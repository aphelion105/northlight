#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
#include "world_effects_reference.hlsl"
#include "vulkan_receiver_fog.glsl"

float viewDepth(vec2 at) {
    float d = clamp((textureLod(depth, at, 0.0).r - regs.c[1].w) * regs.c[2].x, 0.0, 1.0);
    vec2 clip = regs.c[0].zw;
    return clip.x * clip.y / max(clip.y - d * (clip.y - clip.x), 0.00001);
}

float opaqueLightingWeight(float tentWeight, float depthScore, float centerLuma, float tapLuma, out float score) {
    float guide = 16.0 * abs(centerLuma - tapLuma) / (centerLuma + tapLuma + 0.02);
    score = 0.25 * depthScore + guide;
    return tentWeight * exp2(-depthScore - guide);
}

vec3 outdoorLightingChange(vec3 encoded, float z, vec3 ambient, vec3 incidentSun, vec3 correction, bool hasProbe) {
    float transmission = legacyFogTransmission(z, regs.c[23].xy, regs.c[24].w);
    vec3 transported = transportedSurface(encoded, regs.c[24].rgb, transmission);
    vec3 baseline = max(ambient + incidentSun, 0.15);
    vec3 albedo = boundedAlbedo(transported, baseline, transmission);
    float ambientShare = ambientLightingShare(ambient, baseline);
    float directLimit = 0.45 + 0.4 * clamp(regs.c[21].x - 1.0, 0.0, 1.0);
    float shadowLimit = hasProbe ? max(directLimit, clamp(regs.c[22].x, 0.0, 1.0)) : directLimit;
    return max(albedo * correction, -mix(directLimit, shadowLimit, ambientShare) * transported);
}

vec3 nightAmbientLight(vec3 encoded, vec3 diffuseLight, float z) {
    float transmission = legacyFogTransmission(z, regs.c[23].xy, regs.c[24].w);
    vec3 transported = transportedSurface(encoded, regs.c[24].rgb, transmission);
    return boundedAlbedo(transported, diffuseLight, transmission) * regs.c[19].rgb;
}

#ifdef AUTHORED_RECEIVERS
struct AuthoredSurface {
    vec3 transported;
    vec3 albedo;
    float occlusionShare;
};

AuthoredSurface authoredSurface(uint receiver, float z, vec3 encoded, vec3 ambient) {
    uint material = receiverMaterial(receiver);
    vec3 fog;
    vec3 baseline = bakedLightingReference(ambient, regs.c[17].rgb, regs.c[16].z);
    vec3 materialLight = ambient;
    float occlusionShare = regs.c[27].z; // WMO fill from the shared room policy.
    float transmission = receiverTransmission(z, material, receiver >> 4u, 23u, 40u, fog);
    if (material >= 4u) {
        uint grade = material - 4u;
        occlusionShare = regs.c[26u + grade / 4u][grade % 4u];
        if (occlusionShare >= 0.5 && grade != 5u) materialLight = baseline;
    }
    vec3 transported = transportedSurface(encoded, fog, transmission);
    vec3 albedo = boundedAlbedo(transported, materialLight, transmission);
    // WMO room banks and the shared-tint grade contain no regional sun.
    float ambientShare = material < 4u || material == 9u ? 1.0 : ambientLightingShare(ambient, baseline);
    return AuthoredSurface(transported, albedo, occlusionShare * ambientShare);
}
#endif
