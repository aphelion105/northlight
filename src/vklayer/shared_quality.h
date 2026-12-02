#pragma once

#include "vklayer_logic.h"
#include "../core/quality_settings.h"

namespace nlvk {
inline void applySharedQuality(AoSettings& settings, const NorthlightQuality::Settings& quality) {
    const bool active = quality.effects != 0;
    const bool worldFog = active && quality.worldFog;
    const bool weather = active && quality.weather;
    settings.radius = quality.aoRadius * .01f;
    settings.strength = active && quality.contactAO ? .6f * quality.aoStrength / 100.f : 0.f;
    settings.method = quality.aoMethod;
    settings.quality = quality.aoQuality;
    settings.haze = worldFog ? quality.horizonHaze : 0;
    settings.hazeStart = quality.horizonHazeStart;
    settings.hazeBand = quality.horizonHazeBand;
    settings.hazeTerrain = quality.horizonHazeTerrain != 0;
    settings.worldFog = worldFog;
    settings.regionalFog = worldFog && settings.regionalFog;
    settings.wmoCavity = active && quality.autoCavity && settings.wmoCavity;
    if (!active || !quality.worldShadows) settings.staticShadows = 0;
    settings.staticShadowSoftness = quality.shadowSoftness;
    settings.staticShadowContactRadius = quality.shadowContactRadius;
    settings.catalogueLamps = active && quality.localLights && settings.catalogueLamps;
    settings.catalogueFog = worldFog && quality.localLights && settings.catalogueFog;
    settings.equipmentFog = worldFog && quality.localLights && quality.equipmentLights && settings.equipmentFog;
    settings.cataloguePointShadows = active && quality.localLights && quality.worldShadows && quality.pointShadows &&
                                     quality.pointShadowLimit && settings.cataloguePointShadows;
    settings.cataloguePointShadowDistance = quality.pointShadowDistance;
    settings.catalogueLampLimit = std::min(settings.catalogueLampLimit, quality.localLightLimit);
    settings.probeGi = active && quality.gi && settings.probeGi;
    settings.probeGiStrength = quality.giStrength;
    settings.probeGiRays = quality.giRays;
    settings.probeGiBounces = quality.giBounces;
    settings.probeGiFast = quality.giFastBVH != 0;
    settings.fogClouds = worldFog && quality.fogClouds;
    settings.fogCloudDensity = quality.fogCloudDensity;
    settings.godrays = worldFog && quality.godrays;
    settings.rainFog = weather ? quality.rainFog : 0;
    settings.nightBrightness = active ? quality.nightBrightness : 0;
    settings.aurora = active ? quality.auroraStrength : 0;
    settings.skyClouds = active && quality.skyClouds;
    settings.skyCloudCoverage = quality.skyCloudCoverage;
    settings.foreverCelestial = NorthlightQuality::foreverCelestial(quality);
    settings.celestialEffects = active && quality.celestialEffects;
    settings.rainLens = weather && quality.rainLens;
    settings.rainRivulets = quality.rainRivulets != 0;
    settings.rainLensStrength = quality.rainLensStrength * .01f;
    settings.rainLensSize = quality.rainLensSize * .01f;
    settings.snowLens = weather && quality.snowLens;
    settings.snowLensStrength = quality.snowLensStrength * .01f;
    settings.snowLensSize = quality.snowLensSize * .01f;
    settings.snowFrost = weather && quality.snowFrost;
    settings.snowFrostStrength = quality.snowFrostStrength * .01f;
    settings.sandLens = weather && quality.sandLens;
    settings.sandLensStrength = quality.sandLensStrength * .01f;
    settings.sandLensSize = quality.sandLensSize * .01f;
    settings.weatherWindDirection = quality.weatherWindDirection;
    settings.weatherWindStrength = quality.weatherWindStrength;
    settings.weatherCameraMotion = quality.weatherCameraMotion != 0;
    settings.bloom = active && settings.bloom;
}
} // namespace nlvk
