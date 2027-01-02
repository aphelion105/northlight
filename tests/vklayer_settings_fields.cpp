// Panel filter of the Vulkan layer (src/vklayer/layer_settings_fields.h).
#include <cstdio>
#include "../src/vklayer/shared_quality.h"
#include "../src/vklayer/layer_settings_fields.h"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static NorthlightSettings::Field field(unsigned file, const char* key) {
    NorthlightSettings::Field f;
    f.file = file;
    f.key = key;
    return f;
}

int main() {
    const auto hdr = nlvk::parseEvidence("Hdr", nullptr);
    for (const char* key : {"ExperimentalHDR", "HDRColorSpace", "HDRPaperWhite", "HDRUIWhite", "HDRMaxNits", "HDRPeakMode",
                            "HDRContrast", "HDRExposure", "HDRExposureMode", "HDRLegacyExpansion", "HDRDeband", "HDRLightBoost",
                            "HDRAutoMinEV", "HDRAutoMaxEV", "HDRLightAdaptation", "HDRDarkAdaptation"}) {
        auto setting = field(1, key);
        CHECK(nlvk::availableLayerSetting(setting, {}));
        CHECK(!nlvk::availableLayerSetting(setting, {0, hdr.families}));
        CHECK(nlvk::availableLayerSetting(setting, hdr));
        if (setting.key == "ExperimentalHDR" || setting.key == "HDRColorSpace") CHECK(setting.apply == NorthlightSettings::ApplyMode::Restart);
    }
    auto hiddenKey = field(1, "NativeMoreLights");
    CHECK(!nlvk::availableLayerSetting(hiddenKey, nlvk::Evidence::all()));
    CHECK(hiddenKey.hidden);
    auto hostEnable = field(NorthlightSettings::WaterHostFile, "Enable");
    CHECK(!nlvk::availableLayerSetting(hostEnable, nlvk::Evidence::all()));
    CHECK(hostEnable.hidden);
    auto scatter = field(0, "PointLightFogScatter");
    CHECK(nlvk::availableLayerSetting(scatter, nlvk::Evidence{}));
    CHECK(!scatter.hidden);
    auto running = field(0, "AOStrength");
    CHECK(nlvk::availableLayerSetting(running, nlvk::Evidence{}));
    CHECK(!running.hidden);
    NorthlightQuality::Settings quality{};
    nlvk::AoSettings applied{};
    auto apply = [&] { nlvk::applySharedQuality(applied, quality, {}, nlvk::Evidence::all()); };
    apply();
    CHECK(applied.contactShadows);
    quality.contactShadows = 0;
    apply();
    CHECK(!applied.contactShadows);
    quality.contactShadows = 1;
    quality.actorShadowDetail = 0;
    quality.shadowContactRadius = 140;
    apply();
    CHECK(applied.contactShadows && applied.staticShadowContactRadius == 140);
    for (auto key : {&NorthlightQuality::Settings::worldShadows, &NorthlightQuality::Settings::shadowProvider,
                     &NorthlightQuality::Settings::effects, &NorthlightQuality::Settings::shadowStrength,
                     &NorthlightQuality::Settings::contactShadows}) {
        const auto saved = quality.*key;
        quality.*key = 0;
        apply();
        CHECK(!applied.contactShadows);
        quality.*key = saved;
        apply();
        CHECK(applied.contactShadows);
    }
    auto contact = field(0, "ContactShadows");
    CHECK(nlvk::availableLayerSetting(contact, nlvk::Evidence{}));
    auto gated = field(0, "ShadowStrength");
    CHECK(nlvk::availableLayerSetting(gated, nlvk::Evidence{}));   // Directional shadows are accepted
    CHECK(nlvk::availableLayerSetting(gated, nlvk::Evidence::all()));
    const nlvk::Evidence aoBloom{1u << unsigned(nlvk::Family::AoBloom)};
    auto nameMask = field(0, "NameMask");
    CHECK(nlvk::availableLayerSetting(nameMask, nlvk::Evidence{}));   // AO and bloom are accepted
    CHECK(nlvk::availableLayerSetting(nameMask, aoBloom));
    CHECK(nlvk::availableLayerSetting(gated, aoBloom));   // accepted: no evidence needed
    auto sky = field(0, "SkyClouds");
    CHECK(nlvk::availableLayerSetting(sky, nlvk::Evidence{}));   // Sky is accepted
    CHECK(nlvk::availableLayerSetting(sky, aoBloom));
    CHECK(nlvk::availableLayerSetting(sky, nlvk::Evidence::all()));
    const nlvk::Evidence skyEvidence{1u << unsigned(nlvk::Family::Sky)};
    for (const char* key : {"Palette", "sun_disc", "moon_disc", "shadow_contrast", "day_curve", "tone_curve_strength"}) {
        auto f = field(2, key);
        CHECK(nlvk::availableLayerSetting(f, nlvk::Evidence{}));   // Sky is accepted
        CHECK(nlvk::availableLayerSetting(f, aoBloom));
        CHECK(nlvk::availableLayerSetting(f, skyEvidence));
        CHECK(nlvk::availableLayerSetting(f, nlvk::Evidence::all()));
    }
    for (const char* key : {"day_fog_tint", "dusk_fog_tint_strength", "night_fog_brightness"}) {   // the 9 tint/brightness keys are Sky keys
        auto f = field(2, key);
        CHECK(nlvk::availableLayerSetting(f, nlvk::Evidence{}));
        CHECK(nlvk::availableLayerSetting(f, skyEvidence));
        CHECK(nlvk::availableLayerSetting(f, nlvk::Evidence::all()));
    }
    const nlvk::Evidence fogEvidence{1u << unsigned(nlvk::Family::Fog)};
    for (const char* key : {"fog_strength", "sun_fog_density", "moon_fog_density", "sun_fog_gain", "moon_fog_gain", "sun_fog_height_scale", "moon_fog_height_scale"}) {
        auto f = field(2, key);
        CHECK(nlvk::availableLayerSetting(f, nlvk::Evidence{}));   // Fog is accepted
        CHECK(nlvk::availableLayerSetting(f, skyEvidence));
        CHECK(nlvk::availableLayerSetting(f, fogEvidence));
        CHECK(nlvk::availableLayerSetting(f, nlvk::Evidence::all()));
    }
    const auto materials = nlvk::parseEvidence("Materials", nullptr);
    for (const char* key : {"sun_terrain_snow", "moon_foliage_transmission", "local_surface_specular"}) {
        auto setting = field(2, key);
        CHECK(!nlvk::availableLayerSetting(setting, skyEvidence));
        CHECK(nlvk::availableLayerSetting(setting, materials));
    }
    for (const char* key : {"TreeCanopy", "TreeCrown", "AutoBumpTerrain", "AutoBumpGrass", "AutoBumpModels",
                            "AutoParallaxShadowSteps", "AutoCavityStrength", "AutoModelDisplacementDetail"}) {
        auto setting = field(0, key);
        CHECK(!nlvk::availableLayerSetting(setting, nlvk::Evidence{}));
        CHECK(nlvk::availableLayerSetting(setting, materials));
    }
    auto blades = field(0, "AutoBumpGrass");
    CHECK(nlvk::availableLayerSetting(blades, materials) && blades.apply == NorthlightSettings::ApplyMode::Restart);
    for (const char* key : {"SpellLayerClasses", "SpellTrace"}) {
        auto f = field(0, key);
        CHECK(nlvk::availableLayerSetting(f, nlvk::Evidence{}));   // Fog is accepted
        CHECK(nlvk::availableLayerSetting(f, fogEvidence));
    }
    const nlvk::Evidence shadows{1u << unsigned(nlvk::Family::Shadows)};
    for (const char* key : {"ShadowProvider", "WorldShadowResolution", "SoftShadows", "ShadowDirectionSteps", "StaticCacheSlices", "FarShadowInterval", "NearShadowInterval",
                            "ShadowPivotCorrection", "ContactShadows", "ActorShadowDetail", "ActorShadowRadius", "ActorShadowBudgetMiB", "ActorShadowCpuMs",
                            "MinSkinnedTriangles", "BlobShadows", "BlobShadowStrength", "DisableOriginalTerrainShadows", "terrain_radius"}) {
        auto f = field(0, key);
        CHECK(nlvk::availableLayerSetting(f, nlvk::Evidence{}));
        CHECK(nlvk::availableLayerSetting(f, shadows));
    }
    for (const char* key : {"LocalLights", "LocalLightLimit", "EquipmentLights", "AttachedLightShadows", "AttachedShadowInner", "PointShadows",
                            "PointShadowLimit", "PointShadowDistance", "PointShadowRefreshMs", "PointShadowFacesPerFrame",
                            "PointShadowAdaptiveRefresh", "ShadowRefreshCpuMs"}) {
        auto f = field(0, key);
        CHECK(nlvk::availableLayerSetting(f, nlvk::Evidence{}));   // accepted family: available without evidence
    }
    for (const char* key : {"GI", "GIStrength", "GIRays", "GIBounces", "GIFastBVH", "GIRayQuery", "GIBrightness", "GIChunkRadius", "GIDistance",
                            "GIDynamicProbes", "GIPrelitMix", "GIPreserveRigidRoomLight", "GIProbeAhead", "GIProbeMoveStep", "GIThreads"}) {
        auto f = field(0, key);
        CHECK(nlvk::availableLayerSetting(f, nlvk::Evidence{}));   // accepted family: available without evidence
    }
    auto rayQuery = field(0, "GIRayQuery");
    const nlvk::Evidence gi{1u << unsigned(nlvk::Family::Gi)};
    CHECK(!nlvk::availableLayerSetting(rayQuery, {0, gi.families}));
    CHECK(!NorthlightSettings::liveQuality("GIRayQuery"));
    auto rainLens = field(0, "RainLens");
    const nlvk::Evidence screenWeather{1u << unsigned(nlvk::Family::ScreenWeather)};
    CHECK(nlvk::availableLayerSetting(rainLens, nlvk::Evidence{}));   // running either way
    CHECK(nlvk::availableLayerSetting(rainLens, screenWeather));
    for (const char* key : {"RainDropSize", "SnowFlakeSize"}) {
        auto f = field(0, key);
        CHECK(nlvk::availableLayerSetting(f, nlvk::Evidence{}));   // accepted family: available without evidence
        CHECK(nlvk::availableLayerSetting(f, screenWeather));
    }
    auto coldLamp = field(0, "ColdLampBounds");   // not built: never available
    CHECK(!nlvk::availableLayerSetting(coldLamp, nlvk::Evidence::all()));
    auto grass = field(0, "GrassShadows");
    CHECK(nlvk::availableLayerSetting(grass, nlvk::Evidence{}));
    CHECK(nlvk::availableLayerSetting(grass, shadows));
    CHECK(nlvk::availableLayerSetting(grass, nlvk::Evidence::all()));
    // Slime areas are keyed by number, so they go by their section.
    auto area = field(NorthlightSettings::WaterFile, "1497");
    area.section = "RegionalSlime";
    CHECK(nlvk::layer_fields::nameOf(area) == "RegionalSlime");
    // An area id that happens to match a gated key must not borrow its family.
    auto borrowed = field(NorthlightSettings::WaterFile, "Lava");
    CHECK(nlvk::layer_fields::nameOf(borrowed) == "Lava");
    CHECK(nlvk::availableLayerSetting(borrowed, nlvk::Evidence::all()));
    borrowed.section = "RegionalSlime";
    for (auto* f : {&area, &borrowed}) {
        CHECK(nlvk::layer_fields::nameOf(*f) == "RegionalSlime");
        CHECK(!f->hidden);
    }
    const nlvk::Evidence tideglass{1u << unsigned(nlvk::Family::Tideglass)};
    const nlvk::Evidence closed{shadows.families, tideglass.families};
    CHECK(nlvk::availableLayerSetting(area, nlvk::Evidence{}));   // Tideglass is accepted
    CHECK(nlvk::availableLayerSetting(area, tideglass));
    CHECK(!nlvk::availableLayerSetting(area, closed));
    for (const char* key : {"WaveStrength", "WaveSpeed", "WaveCrestShape", "WaveCrestSharpness", "FineHighlights",
                            "FoamStrength", "OpenWaterCrestFoam", "Clarity", "SurfaceBlur", "AntiAliasing", "Caustics", "ShoreWaves", "SlimeShoreWaves",
                            "Slime", "RegionalSlimeStrength", "RainRingStrength", "Ripples", "RippleStrength", "Lava",
                            "Underwater", "UnderwaterVisibility", "UnderwaterScenery", "UnderwaterDaylight",
                            "Reflection", "NearReflection", "ReflectionResolution", "ReflectionDistance", "ShortReflectionDistance",
                            "ReflectionScenery", "ReflectionSceneryDetails", "ScreenReflections", "ReflectionProducer",
                            "Puddles", "PuddleFillSeconds", "PuddleDrySeconds"}) {
        auto f = field(NorthlightSettings::WaterFile, key);
        CHECK(nlvk::availableLayerSetting(f, nlvk::Evidence{}));
        CHECK(nlvk::availableLayerSetting(f, aoBloom));
        CHECK(!nlvk::availableLayerSetting(f, closed));
    }
    auto unknown = field(0, "SomethingElse");
    CHECK(!nlvk::availableLayerSetting(unknown, nlvk::Evidence::all()));
    CHECK(!unknown.hidden); // greyed, not hidden
    CHECK(NorthlightQuality::Settings{}.pointShadowDistance == 70);
    CHECK(NorthlightQuality::preset(NorthlightQuality::Preset::Quality).pointShadowDistance == 70);
    std::printf(failures ? "vklayer settings fields: %d failure(s)\n" : "vklayer settings fields: all checks passed\n", failures);
    return failures ? 1 : 0;
}
