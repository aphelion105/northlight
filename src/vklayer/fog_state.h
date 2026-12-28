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
    NorthlightImportedFog::scaleLayers(scaled, fog.medium, fog.sourceWeights[0]);
    return scaled;
}

// One light source's imported-fog bank over the scaled profile. `cloudTransmission` is
// the camera estimate of the sky-cloud shadow on that light (1 when it is not applied).
inline void fogImportedBank(const FogFrame& fog, const SkyFrame& sky, const NorthlightForever::Frame& scaled,
                            unsigned source, float farZ, float rain, float ground, float shadowGain, bool noise,
                            bool godrays, float underwaterScale, float cloudTransmission, float (&bank)[38][4], float weather=1.f) {
    NorthlightImportedFog::base(scaled, farZ, 1.f, rain, ground, shadowGain, noise, bank);
    NorthlightImportedFog::source(scaled, sky.profile, source, fog.clockOnly, godrays, fog.sourceWeights[source],
                                  underwaterScale, NorthlightImportedFog::skyTransmission(scaled,source,fog.transmission[source],weather) * cloudTransmission, bank);
}

// Which sources light the shafts. The primary is D3D9's `firstSource` (the sun while it is active, else the moon);
// the moon is the alternate only when both are active and Godrays is on.
struct FogSources {
    unsigned primary = 0;
    bool alternate = false;
};
inline FogSources resolveFogSources(const FogFrame& fog, bool godrays) {
    FogSources out;
    out.primary = fog.sourceActive[0] || !fog.sourceActive[1] ? 0u : 1u;
    out.alternate = godrays && out.primary == 0 && fog.sourceActive[1] && fog.sourceWeights[1] > 0.f;
    return out;
}

// D3D9's fog direct colour for one source before the pass's own shader gain (world_renderer.h
// sourceRGB + fogGainFor): glow colour x sky visibility x underwater x camera cloud transmission,
// the sun's glow hue, then the profile fog gain and the weather's shaft gain. Zero without Godrays.
inline void fogShaftColour(const SkyFrame& sky, const FogFrame& fog, unsigned source, bool godrays,
                           float underwaterScale, float cloudTransmission, float weatherShaftGain, float (&out)[3]) {
    const float keep = godrays ? underwaterScale * fog.transmission[source] * cloudTransmission : 0.f;
    float rgb[3];
    for (unsigned i = 0; i < 3; ++i) rgb[i] = sky.sourceGlowColors[source][i] * keep;
    if (source == 0) NorthlightSunHue::fogDirect(rgb, sky.glowHue, rgb);
    const float gain = godrays ? sky.profile.fogGain[source] * weatherShaftGain : 0.f;
    for (unsigned i = 0; i < 3; ++i) out[i] = rgb[i] * gain;
}

} // namespace nlvk
