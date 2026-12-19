#pragma once
// Per-frame fog medium for the Vulkan layer under fogParity. Mirrors the D3D9 frame
// (world_atmosphere_frame.inl: medium, dense-zone damping, scaled layers) and its
// per-source imported bank (world_atmospheric_fog.inl). Free of Vulkan and Windows
// so tests/vklayer_logic.cpp can test it directly.
#include "sky_state.h"
#include "../sky/fog_clouds.h"
#include "../sky/imported_fog_bank.h"
#include "../sky/regional_fog.h"

namespace nlvk {

struct FogFrame {
    NorthlightImportedFog::Medium medium;
    float night = 0.f;
    float denseDamp = 1.f;
    float sourceWeights[2] = {1.f, 0.f};
    bool sourceActive[2] = {false, false};
    float transmission[2] = {1.f, 1.f};
    bool clockOnly = false;
    bool valid = false;
};

// `denseZone` is the smoothed regional dense-zone profile at the camera (0 without a field).
inline FogFrame resolveFogFrame(const SkyFrame& sky, const FrameState& state, float denseZone) {
    FogFrame out;
    if (!sky.valid) return out;
    out.night = NorthlightRegionalFog::nightFactor(state.dayFraction);
    out.medium = NorthlightImportedFog::medium(sky.profile, out.night);
    out.denseDamp = NorthlightFogClouds::denseZoneDamp(denseZone);
    for (unsigned i = 0; i < 2; ++i) {
        out.sourceWeights[i] = sky.sourceWeights[i];
        out.sourceActive[i] = sky.sourceActive[i];
        out.transmission[i] = sky.nativeSkyVisibility[i];
    }
    out.clockOnly = sky.orbit.clockOnly;
    out.valid = true;
    return out;
}

// D3D9 scales the authored layers in place; the layer scales a copy.
inline NorthlightForever::Frame scaledFogProfile(const NorthlightForever::Frame& profile, const FogFrame& fog) {
    NorthlightForever::Frame scaled = profile;
    NorthlightImportedFog::scaleLayers(scaled, fog.medium);
    return scaled;
}

// One light source's imported-fog bank over the scaled profile. `cloudTransmission` is
// the camera estimate of the sky-cloud shadow on that light (1 when it is not applied).
inline void fogImportedBank(const FogFrame& fog, const SkyFrame& sky, const NorthlightForever::Frame& scaled,
                            unsigned source, float farZ, float rain, float ground, float shadowGain, bool noise,
                            bool godrays, float underwaterScale, float cloudTransmission, float (&bank)[38][4]) {
    NorthlightImportedFog::base(scaled, farZ, 1.f, rain, ground, shadowGain, noise, bank);
    NorthlightImportedFog::source(scaled, sky.profile, source, fog.clockOnly, godrays, fog.sourceWeights[source],
                                  underwaterScale, fog.transmission[source] * cloudTransmission, bank);
}

} // namespace nlvk
