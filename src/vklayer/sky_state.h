#pragma once
// Unified per-frame Sky state resolver for the Vulkan layer (mirrors D3D9's
// world_renderer.h:2982-3005, 3268-3348 and world_frame_constants.inl:104-146).
// Kept free of Vulkan and Windows so tests/vklayer_logic.cpp can test it directly.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#ifndef NORTHLIGHT_CELESTIAL_NO_NATIVE_READER
#define NORTHLIGHT_CELESTIAL_NO_NATIVE_READER
#define NLVK_SKY_STATE_DEFINED_NO_NATIVE_READER
#endif
#include "../sky/celestial_profiles.h"
#include "../sky/celestial_glow.h"
#include "../sky/celestial_sources.h"
#include "../sky/expansion_atmosphere.h"
#include "../sky/forever_atmosphere.h"
#include "../sky/horizon_haze.h"
#include "../sky/moon_cloud_field.h"
#include "../sky/night_floor.h"
#include "../sky/sun_hue.h"
#include "../sky/twilight_fill.h"
#ifdef NLVK_SKY_STATE_DEFINED_NO_NATIVE_READER
#undef NORTHLIGHT_CELESTIAL_NO_NATIVE_READER
#undef NLVK_SKY_STATE_DEFINED_NO_NATIVE_READER
#endif
#include "../core/directional_shadow_parameters.h"
#include "../world/world_math.h"
#include "vklayer_logic.h"
#include "frame_state.h"

namespace nlvk {

struct SkyFrame {
    NorthlightCelestialProfiles::Profile profile;
    NorthlightTone::BakeKeys gradeKeys{};
    NorthlightTone::TimeWeights clock{};
    std::array<float, 4> appearance{};
    NorthlightCelestial::Context orbit;
    NorthlightCelestial::Context orbitLight;
    NorthlightSunHue::GlowHue glowHue;
    NorthlightSunHue::GlowHue celestialGlowHue;
    NorthlightCelestialGlow::Hue glareHue;
    float hazeLift[3] = {NorthlightSunHue::Warm[0], NorthlightSunHue::Warm[1], NorthlightSunHue::Warm[2]};
    float renderDirect[3] = {};
    float renderAmbient[3] = {};
    NorthlightForever::Frame environment;
    bool foreverSkyActive = false;
    float sourceDirections[2][3] = {{0.f, 0.f, 1.f}, {0.f, 0.f, 1.f}};
    float rawSourceDirections[2][3] = {{0.f, 0.f, 1.f}, {0.f, 0.f, 1.f}};
    float sourceColors[2][3] = {};
    float sourceGlowColors[2][3] = {};
    float sourceWeights[2] = {1.f, 0.f};
    bool sourceActive[2] = {false, false};
    float authoredFill = 0.f;
    NorthlightHorizonHaze::Constants hazeConstants{};
    float horizonSine = 0.f;
    float nativeSkyVisibility[2] = {1.f, 1.f};
    uint32_t zone = 0;
    bool valid = false;
};

struct SkyDeviceState {
    NorthlightCelestialProfiles::Transition paletteTransition;
    NorthlightForever::Table foreverTable;
    NorthlightForever::Transition foreverTransition;
    bool foreverLoaded = false;
};

inline SkyFrame resolveSkyFrame(SkyDeviceState& dev, const FrameState& state, const AoSettings& s,
                                const NorthlightCelestialProfiles::Table* table,
                                const NorthlightRegionalFog::Region* areas,
                                float storm, double nowSec,
                                const NorthlightForever::Table* externalForever = nullptr,
                                bool fogOn = true, const float* fogColor = nullptr) {
    SkyFrame out;
    if (!s.skyParity || !state.camera || !state.sky) return out;
    const std::string map = state.map;
    const float x = state.position[0], y = state.position[1];

    // 1. Sample zone profile (un-smoothed target for LUT bake keys, smoothed transition for runtime profile).
    NorthlightCelestialProfiles::Profile target;
    if (table) {
        if (areas && NorthlightCelestialProfiles::hasRegionalAreaData(map))
            target = NorthlightCelestialProfiles::sample(*table, *areas, map, x, y);
        else
            target = table->fallbackFor(map);
    }
    out.gradeKeys = NorthlightTone::makeBakeKeys(target.grade, target.toneStrength);
    out.profile = dev.paletteTransition.update(target, map, x, y, nowSec);

    // 2. Forever atmosphere / Expansion atmosphere fallback + transition.
    const auto& foreverTbl = externalForever ? *externalForever : dev.foreverTable;
    const float defaultFog[3] = {state.fog.r, state.fog.g, state.fog.b};
    NorthlightForever::Frame env = foreverTbl.sample(map, state.position, state.dayFraction, storm);
    if (!env.valid && areas && (map == "Expansion01" || map == "Northrend"))
        env = NorthlightExpansionAtmosphere::sample(*areas, map, state.position, state.dayFraction, storm, state.direct, state.ambient,
                                                   fogColor ? fogColor : state.fog.on ? defaultFog : nullptr);
    out.environment = dev.foreverTransition.update(env, map, state.position, nowSec);
    out.foreverSkyActive = s.foreverCelestial && out.environment.skyValid;
    const float* directSrc = out.foreverSkyActive ? out.environment.direct : state.direct;
    const float* ambientSrc = out.foreverSkyActive ? out.environment.ambient : state.ambient;
    std::copy_n(directSrc, 3, out.renderDirect);
    std::copy_n(ambientSrc, 3, out.renderAmbient);

    // 3. Celestial orbit + profile disc size / lighting tinting.
    const bool orbitOk = NorthlightCelestial::fromWorldClock(state.dayFraction, map.c_str(), out.orbit, env.valid);
    if (orbitOk) {
        NorthlightCelestial::resolveRendererSky(out.orbit, out.renderDirect, s.foreverCelestial, map.c_str());
        if (s.celestialEffects) NorthlightCelestialProfiles::applyDiscSize(out.profile, out.renderDirect, out.orbit);
        out.orbitLight = out.orbit;
        NorthlightCelestialProfiles::apply(out.profile, out.renderDirect, out.orbit);
        NorthlightCelestialProfiles::apply(out.profile, out.renderDirect, out.orbitLight);
    }

    // 4. Glow hue, glare hue, and horizon lift colour.
    out.glowHue = NorthlightSunHue::compute(nullptr, out.profile.disc[1]);
    out.celestialGlowHue = out.glowHue;
    if (s.celestialEffects && out.foreverSkyActive) {
        float solar[3];
        const auto& colors = out.environment.sky.color;
        const float* tint = std::max({colors[6][0], colors[6][1], colors[6][2]}) > 1.f / 255.f ? colors[6] : colors[7];
        if (NorthlightSunHue::normMax(tint, solar)) {
            out.glowHue = NorthlightSunHue::compute(nullptr, out.profile.disc[1], solar);
            out.celestialGlowHue = out.glowHue;
        }
    }
    std::copy_n(out.celestialGlowHue.sun, 3, out.glareHue.sun);
    std::copy_n(out.celestialGlowHue.sunCore, 3, out.glareHue.sunCore);
    std::copy_n(out.celestialGlowHue.moon, 3, out.glareHue.moon);
    out.glareHue.nativeSun = out.celestialGlowHue.nativeColors;
    out.glareHue.strength = out.celestialGlowHue.strength;
    out.glareHue.moonStrength = out.celestialGlowHue.moonStrength;
    NorthlightSunHue::horizonLift(out.glowHue, out.hazeLift);

    // 5. Dual-source (sun + moon) light/shadow resolution.
    auto vec3 = [](const float* p) { return NorthlightGI::Vec3(p[0], p[1], p[2]); };
    auto store3 = [](const NorthlightGI::Vec3& v, float (&dst)[3]) { dst[0] = v.x; dst[1] = v.y; dst[2] = v.z; };
    if (orbitOk) {
        float sunLightDir[3], moonLightDir[3];
        std::copy_n(out.orbitLight.sun.direction, 3, sunLightDir);
        std::copy_n(out.orbitLight.moon.direction, 3, moonLightDir);
        NorthlightCelestial::clampLightElevation(sunLightDir);
        NorthlightCelestial::clampLightElevation(moonLightDir);
        auto resolved = NorthlightCelestialSources::resolve(
            vec3(state.lightDirection), vec3(state.direct),
            vec3(sunLightDir), vec3(moonLightDir),
            out.orbitLight.sunWeight, out.orbitLight.moonWeight);
        resolved.sources[0].color = vec3(out.orbitLight.sunColor);
        resolved.sources[1].color = vec3(out.orbitLight.moonColor);
        if (out.orbit.clockOnly) resolved.authoredFill = 0.f;
        out.authoredFill = resolved.authoredFill;
        const float steps = s.shadow.directionSteps ? float(s.shadow.directionSteps) : 2048.f;
        for (unsigned i = 0; i < 2; ++i) {
            const auto& rawDir = resolved.sources[i].direction;
            const auto qDir = NorthlightWorldMath::quantizeDirection(rawDir, steps);
            store3(rawDir, out.rawSourceDirections[i]);
            store3(qDir, out.sourceDirections[i]);
            store3(resolved.sources[i].color, out.sourceColors[i]);
            std::copy_n(i == 0 ? out.orbitLight.sunGlowColor : out.orbitLight.moonGlowColor, 3, out.sourceGlowColors[i]);
            out.sourceWeights[i] = resolved.sources[i].weight;
            const float energy = out.sourceColors[i][0] * out.sourceColors[i][0]
                               + out.sourceColors[i][1] * out.sourceColors[i][1]
                               + out.sourceColors[i][2] * out.sourceColors[i][2];
            out.sourceActive[i] = out.sourceWeights[i] > 0.f && energy > 1e-10f;
        }
    } else {
        std::copy_n(state.lightDirection, 3, out.rawSourceDirections[0]);
        std::copy_n(state.lightDirection, 3, out.sourceDirections[0]);
        std::copy_n(state.direct, 3, out.sourceColors[0]);
        std::copy_n(state.direct, 3, out.sourceGlowColors[0]);
        out.sourceWeights[0] = 1.f;
        const float energy = out.sourceColors[0][0] * out.sourceColors[0][0]
                           + out.sourceColors[0][1] * out.sourceColors[0][1]
                           + out.sourceColors[0][2] * out.sourceColors[0][2];
        out.sourceActive[0] = energy > 1e-10f;
        out.sourceWeights[1] = 0.f;
        out.sourceActive[1] = false;
        out.authoredFill = 0.f;
    }

    // 6. Clock weights and appearance offset (fog tint/brightness + shadow_contrast in .w).
    out.clock = NorthlightTone::clockWeights(state.dayFraction * 24.f);
    out.appearance = NorthlightCelestialProfiles::appearance(out.profile, fogColor ? fogColor : defaultFog, fogOn, out.clock);
    out.valid = true;
    return out;
}

// Selected natural solar/lunar schedule for ambient policies (NightBrightness and TwilightFill).
inline NorthlightCelestialOrbit::Result naturalSkyOrbit(const FrameState& state, const AoSettings& s, const SkyFrame& sky) {
    if (s.skyParity) {
        const bool forever = s.foreverCelestial && (!sky.valid || sky.orbit.lunarBody);
        return NorthlightForeverSky::evaluateSelected(state.dayFraction, forever);
    }
    return NorthlightCelestialOrbit::evaluateNative(state.dayFraction);
}

// NightBrightness ambient floor from the selected schedule and SkyFrame's renderAmbient.
inline void resolveNightAmbient(const FrameState& state, const AoSettings& s, const SkyFrame& sky, float (&out)[3]) {
    out[0] = out[1] = out[2] = 0.f;
    if (!s.nightBrightness) return;
    const auto natural = naturalSkyOrbit(state, s, sky);
    const float* ambient = (s.skyParity && sky.valid) ? sky.renderAmbient : state.ambient;
    NorthlightNightFloor::nightAmbient(s.nightBrightness,
                                       NorthlightNightFloor::weight(natural.valid, natural.sun.direction[2]),
                                       ambient, out);
}

// WorldLighting c18.w: twilight ambient bridge + rain ambient lift (0 when Sky parity is off).
inline float resolveTwilightFill(const FrameState& state, const AoSettings& s, const SkyFrame& sky, float rainAmbientLift) {
    if (!s.skyParity) return 0.f;
    const auto natural = naturalSkyOrbit(state, s, sky);
    return NorthlightTwilightFill::gain(natural.valid, state.dayFraction,
                                        natural.sun.direction[2], natural.moon.direction[2]) +
           rainAmbientLift;
}

// Per-frame 2D cloud shadow field (mirrors D3D9 world_moon_clouds.inl:21-31).
inline NorthlightMoonClouds::Field updateLayerMoonClouds(const FrameState& state, const AoSettings& s,
                                                         const SkyFrame& sky, double seconds) {
    NorthlightMoonClouds::Field field{};
    if (!s.skyParity || !sky.valid || !(s.celestialEffects || (s.skyClouds && s.skyCloudCoverage)))
        return field;
    if (sky.orbit.clockOnly)
        field.moon[3] = std::max(0.f, 1.f - sky.sourceWeights[0] - sky.sourceWeights[1]);
    NorthlightMoonClouds::sources(field.moon, field.sun,
                                  sky.orbit.moon.direction, sky.orbit.sun.direction,
                                  sky.sourceWeights[0]);
    if (s.skyCloudCoverage > 0)
        NorthlightMoonClouds::layer(field.layer, float(s.skyCloudCoverage) * 0.01f, state.map, seconds);
    return field;
}

// Shadow receiver gain with per-zone shadow_contrast (D3D9 world_frame_constants.inl:142).
inline float resolveShadowReceiverGain(unsigned staticShadows, const AoSettings& s, const SkyFrame& sky) {
    const float base = NorthlightDirectionalShadow::receiverGain(staticShadows);
    if (!s.skyParity || !sky.valid) return base;
    return std::min(1.f, base * (1.f + sky.appearance[3]));
}

// Rain & underwater direct shadow softening (D3D9 world_frame_constants.inl:66).
inline float resolveShadowSoften(const AoSettings& s, float rainShadowSoften, float underwaterScale) {
    if (!s.skyParity) return 0.f;
    return std::max(rainShadowSoften, 1.f - underwaterScale);
}

// The sun's share of the daylight that dims a lamp. A lamp's light and its shadow must use the same one.
inline float lampSunWeight(const AoSettings& s, const SkyFrame& sky) {
    return s.skyParity && sky.valid ? sky.sourceWeights[0] : 1.f;
}

// Primary directional lighting source index (0 = sun, 1 = moon), matching D3D9 world_screen_lighting.h.
inline unsigned resolveFirstLightSource(const SkyFrame& sky) {
    return sky.sourceActive[0] || !sky.sourceActive[1] ? 0u : 1u;
}

// Side-effect-free admission check for early spell-fog curve (mirrors drawWorldEffects sun shadow admission).
inline bool skySourceMayCast(const FrameState& state, const AoSettings& s, unsigned source) {
    if (!s.skyParity) return source == 0u && state.lightDirection[2] > .15f;
    NorthlightCelestial::Context orbit;
    if (!NorthlightCelestial::fromWorldClock(state.dayFraction, state.map, orbit))
        return source == 0u && state.lightDirection[2] > .15f;
    NorthlightCelestial::resolveRendererSky(orbit, state.direct, s.foreverCelestial, state.map);
    const float weight = source == 0u ? orbit.sunWeight : orbit.moonWeight;
    return weight > 0.f;
}

} // namespace nlvk
