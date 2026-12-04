// Included inside the layer's namespace before readAoSettings. The shared D3D9 settings drive every layer
// feature (see docs/plans/vulkan-layer-d3d9-parity): files are created and migrated at start, the settings
// Service applies panel changes live. ao.ini keeps only diagnostics.

struct LayerSettings {
    std::shared_ptr<NorthlightSettings::Service> service;
    std::string revision;
    NorthlightQuality::Settings quality;
    nlvk::SharedWater water;
    bool evidence = false;
    int instances = 0;
};
LayerSettings layerSettings;

nlvk::SharedWater readSharedWater() {
    tideglassSurfaceConfigReload();
    const auto& c = tideglassSurfaceConfig();
    nlvk::SharedWater w;
    w.underwater = c.underwater;
    w.lava = c.lava;
    w.reflection = c.reflection;
    return w;
}

// Once per process after layerDir is known: the D3D9 proxy's startup sequence, file creation, first read.
void layerSettingsStartup() {
    namespace S = NorthlightSettings;
    auto& L = layerSettings;
    const char* e = getenv("NORTHLIGHT_VKLAYER_EVIDENCE");
    L.evidence = e && atoi(e) != 0;
    try {
        const auto root = settingsRoot();
        std::error_code ec;
        std::filesystem::create_directories(root, ec);
        bool had[2];
        for (unsigned i = 0; i < 2; ++i) had[i] = std::filesystem::exists(root / S::FileNames[i], ec);
        std::string problem = S::Store::recoverAtStartup(root);
        if (problem.empty()) problem = S::migrateLightLimits(root);
        if (problem.empty()) problem = S::migrateHdr(root);
        if (!problem.empty()) logf("SETTINGS startup: %s", problem.c_str());
        if (!had[0]) {
            S::Store store(root);
            auto before = store.read();
            auto after = before;
            if (!before[0].exists) {
                after[0] = {true, S::factoryDocuments()[0].bytes()};
                store.commit(before, after);
            }
        }
        for (unsigned i = 0; i < 2; ++i)
            logf(had[i] ? "SETTINGS kept existing %s" : "SETTINGS created %s", S::FileNames[i]);
        L.quality = S::qualityOf(S::Document(S::readImage(root / "northlight-quality.ini").raw),
                                 NorthlightQuality::narrow(S::readImage(root / "shadow-experiment.ini").raw));
        logf("QUALITY shared profile preset=%s effects=%u", NorthlightQuality::name(L.quality.preset), L.quality.effects);
    } catch (const std::exception& ex) {
        logf("SETTINGS failed, using built-in defaults: %s", ex.what());
    } catch (...) {
        logf("SETTINGS failed, using built-in defaults");
    }
    L.water = readSharedWater();
    std::string accepted;
    for (unsigned i = 0; i < unsigned(nlvk::Family::Count); ++i)
        if (nlvk::familyAccepted[i]) accepted += (accepted.empty() ? "" : ", ") + std::string(nlvk::familyName(nlvk::Family(i)));
    logf("GATE evidence=%d accepted=%s", int(L.evidence), accepted.empty() ? "none" : accepted.c_str());
}

// One Service per process, shared by every instance; the last DestroyInstance joins its worker.
void layerSettingsCreateService() {
    auto& L = layerSettings;
    ++L.instances;
    if (L.service) return;
    try {
        L.service = std::make_shared<NorthlightSettings::Service>(
            settingsRoot(), true,
            [](NorthlightSettings::Field& f) { return nlvk::availableLayerSetting(f, layerSettings.evidence); },
            NorthlightSettings::WaterSettings::Embedded, true);
        L.revision = L.service->revision();
    } catch (...) {
        logf("SETTINGS panel service unavailable");
    }
}
void layerSettingsReleaseService() {
    auto& L = layerSettings;
    if (--L.instances > 0) return;
    L.instances = 0;
    L.service.reset();
}

// Once per present: panel changes reach the layer through the Service, never by polling the files.
bool layerSettingsPoll() {
    auto& L = layerSettings;
    if (!L.service) return false;
    try {
        const auto update = L.service->after(L.revision);
        if (!update) return false;
        L.quality = update->runtime->quality;
        L.revision = update->revision;
        L.service->acknowledge(*update);
        L.water = readSharedWater();
        logf("SETTINGS applied preset=%s", NorthlightQuality::name(L.quality.preset));
        return true;
    } catch (...) {
        return false;
    }
}

// Features from the shared settings; diagnostic fields of s stay as they are.
void applyLayerSettings(nlvk::AoSettings& s) {
    const auto& L = layerSettings;
    nlvk::applySharedQuality(s, L.quality, L.water, L.evidence);
    const auto extras = nlvk::gatedExtras(L.quality, L.evidence);
    gatedSpellFog.store(extras.spellFog, std::memory_order_relaxed);
    gatedRegionalAppearance.store(extras.regionalAppearance, std::memory_order_relaxed);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    auto flag = [](const char* name, bool& value) { if (const char* v = getenv(name)) value = atoi(v) != 0; };
    flag("NORTHLIGHT_TEST_BLOOM", s.bloom);
    flag("NORTHLIGHT_TEST_HAZE_EDGE", s.hazeEdge);
    flag("NORTHLIGHT_TEST_HAZE_SOLAR", s.hazeSolar);
    flag("NORTHLIGHT_TEST_FOG_TERRAIN", s.fogTerrain);
    flag("NORTHLIGHT_TEST_FOG_NOISE", s.fogNoise);
    flag("NORTHLIGHT_TEST_AO_ACTOR", s.actorAo);
    flag("NORTHLIGHT_TEST_STATIC_SHADOW_FAR", s.staticShadowFar);
    flag("NORTHLIGHT_TEST_SKYCLOUD_VOLUME", s.skyCloudVolume);
    // The mapping gates haze on WorldFog; haze-only fixture cases pin it without the rest of the fog.
    if (const char* v = getenv("NORTHLIGHT_TEST_HAZE")) s.haze = unsigned(std::max(0, atoi(v)));
    flag("NORTHLIGHT_TEST_FOG_CLOUDS", s.fogClouds);
    flag("NORTHLIGHT_TEST_GODRAYS", s.godrays);
    // Per-pass isolation: the shared keys cannot switch one gated pass off while a sibling stays on.
    flag("NORTHLIGHT_TEST_CATALOGUE_LAMPS", s.catalogueLamps);
    flag("NORTHLIGHT_TEST_CATALOGUE_FOG", s.catalogueFog);
    flag("NORTHLIGHT_TEST_EQUIPMENT_FOG", s.equipmentFog);
    flag("NORTHLIGHT_TEST_CATALOGUE_POINT_SHADOWS", s.cataloguePointShadows);
    flag("NORTHLIGHT_TEST_REGIONAL_FOG", s.regionalFog);
    flag("NORTHLIGHT_TEST_TIDEGLASS_SURFACE", s.tideglassSurface);
    flag("NORTHLIGHT_TEST_TIDEGLASS_UNDERWATER", s.tideglassUnderwater);
    flag("NORTHLIGHT_TEST_TIDEGLASS_MAGMA", s.tideglassMagma);
    flag("NORTHLIGHT_TEST_TIDEGLASS_MAGMA_SHADE", s.tideglassMagmaShade);
    flag("NORTHLIGHT_TEST_TIDEGLASS_MAGMA_GLOW", s.tideglassMagmaGlow);
    flag("NORTHLIGHT_TEST_TIDEGLASS_REFLECTIONS", s.tideglassReflections);
    flag("NORTHLIGHT_TEST_STATIC_MIRROR", s.tideglassStaticMirror);
    flag("NORTHLIGHT_TEST_TIDEGLASS_ACTOR_MIRROR", s.tideglassActorMirror);
    flag("NORTHLIGHT_TEST_TIDEGLASS_WAKES", s.tideglassWakes);
    if (const char* v = getenv("NORTHLIGHT_TEST_REGIONAL_APPEARANCE")) gatedRegionalAppearance.store(atoi(v) != 0);
#endif
}

// Startup terrain-weather options from the mapping (and the fixture-only overrides).
TerrainWeatherOptions layerTerrainWeather() {
    TerrainWeatherOptions o;
    const auto extras = nlvk::gatedExtras(layerSettings.quality, layerSettings.evidence);
    o.mode = extras.terrainWeather == nlvk::TerrainSheen::Auto ? TerrainWeather::Auto : TerrainWeather::None;
    return o;
}
void layerTerrainWeatherFixture(TerrainWeatherOptions& o) {
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if (const char* v = getenv("NORTHLIGHT_TEST_TERRAIN_WEATHER_MODE")) o.mode = parseTerrainWeather(v).value_or(TerrainWeather::None);
    if (const char* v = getenv("NORTHLIGHT_TEST_TERRAIN_WEATHER_TRACE")) o.trace = atoi(v) != 0;
#else
    (void)o;
#endif
}
