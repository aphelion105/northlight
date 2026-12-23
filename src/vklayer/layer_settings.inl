// Included inside the layer's namespace before readAoSettings. The shared D3D9 settings drive every layer
// feature (see docs/plans/vulkan-layer-d3d9-parity): files are created and migrated at start, the settings
// Service applies panel changes live. northlight.debug.ini keeps only diagnostics.

struct LayerSettings {
    std::shared_ptr<NorthlightSettings::Service> service;
    std::string revision;
    NorthlightQuality::Settings quality;
    nlvk::SharedWater water;
    std::array<float,NorthlightHdrSettingsContract::Count> hdr=NorthlightHdrSettingsContract::defaults();
    std::mutex celestialLock;
    std::shared_ptr<const NorthlightCelestialProfiles::Table> celestial;
    bool celestialValid=false;
    nlvk::Evidence evidence;
    int instances = 0;
};
LayerSettings layerSettings;
bool fogFamilyOn() { return nlvk::familyOn(nlvk::Family::Fog, layerSettings.evidence); }
bool skyFamilyOn() { return nlvk::familyOn(nlvk::Family::Sky, layerSettings.evidence); }
bool shadowsFamilyOn() { return nlvk::familyOn(nlvk::Family::Shadows, layerSettings.evidence); }
bool screenWeatherFamilyOn() { return nlvk::familyOn(nlvk::Family::ScreenWeather, layerSettings.evidence); }
std::shared_ptr<const NorthlightCelestialProfiles::Table> layerCelestialTable() {
    std::lock_guard<std::mutex> guard(layerSettings.celestialLock);
    return layerSettings.celestialValid ? layerSettings.celestial : nullptr;
}

nlvk::SharedWater readSharedWater() {
    tideglassSurfaceConfigReload();
    const auto& c = tideglassSurfaceConfig();
    nlvk::SharedWater w;
    w.underwater = c.underwater;
    w.lava = c.lava;
    w.reflection = c.reflection;
    return w;
}

// The families whose evidence gate is open, comma separated (empty: none).
std::string layerAcceptedFamilies() {
    std::string accepted;
    for (unsigned i = 0; i < unsigned(nlvk::Family::Count); ++i)
        if (nlvk::familyAccepted[i]) accepted += (accepted.empty() ? "" : ", ") + std::string(nlvk::familyName(nlvk::Family(i)));
    return accepted;
}

// The families with evidence, comma separated ("none" when empty).
std::string layerEvidenceFamilies() {
    std::string on;
    for (unsigned i = 0; i < unsigned(nlvk::Family::Count); ++i)
        if (layerSettings.evidence.has(nlvk::Family(i))) on += (on.empty() ? "" : ",") + std::string(nlvk::familyToken(nlvk::Family(i)));
    return on.empty() ? "none" : on;
}

// Once per process after layerDir is known: the D3D9 proxy's startup sequence, file creation, first read.
void layerSettingsStartup() {
    namespace S = NorthlightSettings;
    auto& L = layerSettings;
    std::string unknown;
    L.evidence = nlvk::parseEvidence(getenv("NORTHLIGHT_VKLAYER_EVIDENCE"), &unknown);
    for (size_t pos = 0; !unknown.empty() && pos <= unknown.size();) {
        size_t end = unknown.find(',', pos);
        if (end == std::string::npos) end = unknown.size();
        logf("GATE evidence: unknown family %s", unknown.substr(pos, end - pos).c_str());
        pos = end + 1;
    }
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
        S::Documents docs;
        docs[1] = S::Document(S::readImage(root / "northlight-renderer.ini").raw);
        L.hdr = S::configOf(docs, "").hdr;
        auto celestial = std::make_shared<NorthlightCelestialProfiles::Table>();
        std::string celestialError;
        bool celestialOk = NorthlightCelestialProfiles::load(NorthlightFiles::pathUtf8(root / "celestial-profiles.ini"), *celestial, celestialError);
        if (celestialOk && !S::applyAppearancePreset(*celestial, root)) {
            celestialOk = false;
            celestialError = "selected appearance preset unavailable";
        }
        const size_t celestialZones = celestialOk ? celestial->zones.size() : 0;
        {
            std::lock_guard<std::mutex> guard(L.celestialLock);
            L.celestialValid = celestialOk;
            L.celestial = celestialOk ? std::move(celestial) : nullptr;
        }
        logf("CELESTIAL profiles loaded=%d zones=%zu %s", int(celestialOk), celestialZones, celestialError.c_str());
        logf("QUALITY shared profile preset=%s effects=%u", NorthlightQuality::name(L.quality.preset), L.quality.effects);
    } catch (const std::exception& ex) {
        logf("SETTINGS failed, using built-in defaults: %s", ex.what());
    } catch (...) {
        logf("SETTINGS failed, using built-in defaults");
    }
    NorthlightDiagnostics::configure(L.quality.diagnostics != 0);
    L.water = readSharedWater();
    const std::string accepted = layerAcceptedFamilies();
    logf("GATE evidence=%s accepted=%s", layerEvidenceFamilies().c_str(), accepted.empty() ? "none" : accepted.c_str());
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

// Live panel session state (Ctrl+Shift+F10 master toggle, diagnostics edits); changes ask for a rebuild.
std::atomic<bool> layerMasterOff{false}, layerSettingsDirty{false};
std::atomic<bool> layerEffectsOn{true};
// Once per present: panel changes reach the layer through the Service, never by polling the files.
bool layerSettingsPoll() {
    auto& L = layerSettings;
    const bool dirty = layerSettingsDirty.exchange(false);
    if (!L.service) return dirty;
    try {
        const auto update = L.service->after(L.revision);
        if (!update) return dirty;
        L.quality = update->runtime->quality;
        NorthlightDiagnostics::configure(L.quality.diagnostics != 0);
        L.hdr = update->runtime->hdr;
        {
            std::lock_guard<std::mutex> guard(L.celestialLock);
            L.celestial = std::make_shared<NorthlightCelestialProfiles::Table>(update->runtime->celestial);
            L.celestialValid = true;
        }
        L.revision = update->revision;
        L.service->acknowledge(*update);
        L.water = readSharedWater();
        logf("SETTINGS applied preset=%s", NorthlightQuality::name(L.quality.preset));
        return true;
    } catch (...) {
        return dirty;
    }
}

// Features from the shared settings; diagnostic fields of s stay as they are.
void applyLayerSettings(nlvk::AoSettings& s) {
    const auto& L = layerSettings;
    NorthlightQuality::Settings quality = L.quality;
    if (layerMasterOff.load(std::memory_order_relaxed)) quality.effects = 0;   // Ctrl+Shift+F10: Effects=0 on top
    layerEffectsOn.store(quality.effects != 0, std::memory_order_relaxed);
    nlvk::applySharedQuality(s, quality, L.water, L.evidence);
    s.bloomStrength = L.hdr[NorthlightHdrSettingsContract::BloomStrength];
    s.wideBloom = NorthlightBloom::useWide(s.bloomStrength, L.hdr[NorthlightHdrSettingsContract::WideBloom]);
    const auto extras = nlvk::gatedExtras(quality, L.evidence);
    gatedSpellFog.store(extras.spellFog, std::memory_order_relaxed);
    spellFogClasses.store(s.spellClasses, std::memory_order_relaxed);
    spellTraceFrames.store(quality.diagnostics != 0 && NorthlightQuality::renderProfile(quality) ? s.spellTrace : 0, std::memory_order_relaxed);
    gatedRegionalAppearance.store(extras.regionalAppearance, std::memory_order_relaxed);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    auto flag = [](const char* name, bool& value) { if (const char* v = getenv(name)) value = atoi(v) != 0; };
    flag("NORTHLIGHT_TEST_BLOOM", s.bloom);
    flag("NORTHLIGHT_TEST_HAZE_EDGE", s.hazeEdge);
    flag("NORTHLIGHT_TEST_HAZE_SOLAR", s.hazeSolar);
    flag("NORTHLIGHT_TEST_FOG_TERRAIN", s.fogTerrain);
    flag("NORTHLIGHT_TEST_FOG_NOISE", s.fogNoise);
    flag("NORTHLIGHT_TEST_STATIC_SHADOW_FAR", s.staticShadowFar);
    flag("NORTHLIGHT_TEST_SKYCLOUD_VOLUME", s.skyCloudVolume);
    // The mapping gates haze on WorldFog; haze-only fixture cases pin it without the rest of the fog, and keep the conventional (pre-fogParity) haze.
    if (const char* v = getenv("NORTHLIGHT_TEST_HAZE")) { s.haze = unsigned(std::max(0, atoi(v))); if (s.haze) s.fogParity = false; }
    flag("NORTHLIGHT_TEST_FOG_CLOUDS", s.fogClouds);
    flag("NORTHLIGHT_TEST_GODRAYS", s.godrays);
    // Per-pass isolation: the shared keys cannot switch one gated pass off while a sibling stays on.
    flag("NORTHLIGHT_TEST_CATALOGUE_LAMPS", s.lights.on);
    flag("NORTHLIGHT_TEST_CATALOGUE_FOG", s.catalogueFog);
    flag("NORTHLIGHT_TEST_EQUIPMENT_FOG", s.equipmentFog);
    flag("NORTHLIGHT_TEST_CATALOGUE_POINT_SHADOWS", s.lights.pointShadows);
    // The flags above set only the switches; give the tuning the D3D9 Quality values the shared mapping would have set.
    if (s.lights.on || s.catalogueFog || s.equipmentFog || s.lights.pointShadows) {
        if (!s.lights.limit) s.lights.limit = 64;
        if (!s.lights.shadowDistance) s.lights.shadowDistance = 48;
        if (s.lights.pointShadows) {
            if (!s.lights.shadowLimit) s.lights.shadowLimit = 4;
            if (!s.lights.facesPerFrame) s.lights.facesPerFrame = 6;
            if (const char* v = getenv("NORTHLIGHT_TEST_POINT_SHADOW_LIMIT")) s.lights.shadowLimit = unsigned(atoi(v));
            if (const char* v = getenv("NORTHLIGHT_TEST_POINT_SHADOW_FACES")) s.lights.facesPerFrame = unsigned(atoi(v));
        }
    }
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

// ---- panel session (the shared ImGui settings panel, drawn by settings_overlay.inl) ------------------------------
// Live-only diagnostics edits from the panel's "Vulkan layer" section (-1: not edited). A later northlight.debug.ini change resets
// them. Trivial members only: no static destructor runs at unload.
struct LayerDiag {
    std::atomic<int> debug{-1}, masks{-1};
    std::atomic<long long> hide{-1};
    std::atomic<int> debugApplied{0}, masksApplied{1};
    std::atomic<long long> hideApplied{0};
};
LayerDiag layerDiag;
void layerDiagReset() {
    layerDiag.debug = -1;
    layerDiag.masks = -1;
    layerDiag.hide = -1;   // the caller (readAoFile) is already rebuilding: no dirty flag, or the next present rebuilds again
}
void layerDiagApply(nlvk::AoSettings& s) {
    if (layerDiag.debug >= 0) s.debug = layerDiag.debug;
    if (layerDiag.masks >= 0) s.masks = layerDiag.masks != 0;
    if (layerDiag.hide >= 0) s.hideClasses = uint32_t(layerDiag.hide);
    layerDiag.debugApplied = s.debug;
    layerDiag.masksApplied = s.masks ? 1 : 0;
    layerDiag.hideApplied = s.hideClasses;
}

struct PanelSession {   // trivial: the overlay is deleted by layerPanelGone (swapchain / device teardown), never statically
    NorthlightOverlay::Overlay* overlay = nullptr;
    HWND hwnd = nullptr;
    bool tried = false;
    KeyEdge masterKey, debugKey;
};
PanelSession panelSession;
bool panelPinned = false;

void layerPanelGone(HWND window) {
    auto& p = panelSession;
    if (window && p.hwnd != window) return;
    if (p.overlay) {
        delete p.overlay;   // restores the window procedure
        logf("OVERLAY panel closed");
    }
    p = PanelSession{};
}

// The panel's "Vulkan layer" section of the Diagnostics page (called inside the panel's ImGui frame).
void layerDiagnostics(float) {
    static const char* const views[] = {
        "Off", "AO", "Depth", "Normals", "Filtered AO",
        "Raw AO", "Masks", "Fog share", "Scene copy", "Actor mask"
    };
    static_assert(std::size(views) == size_t(nlvk::DebugViews) + 1, "one name per debug view");
    int view = layerDiag.debugApplied;
    if (ImGui::Combo("Debug view", &view, views, int(std::size(views)))) {
        layerDiag.debug = view;
        layerSettingsDirty = true;
        logf("LAYER debug view %d", view);
    }
    bool masks = layerDiag.masksApplied != 0;
    if (ImGui::Checkbox("Actor masks", &masks)) {
        layerDiag.masks = masks ? 1 : 0;
        layerSettingsDirty = true;
    }
    static char hide[128] = {};
    if (ImGui::InputText("Hide classes", hide, sizeof hide, ImGuiInputTextFlags_EnterReturnsTrue)) {
        uint32_t mask = 0;
        if (nlvk::parseDrawClasses(hide, mask)) {
            layerDiag.hide = mask;
            layerSettingsDirty = true;
        } else logf("DRAWCLASS panel hide=%s has an unknown class", hide);
    }
    ImGui::Text("Hidden class mask: 0x%llx", (unsigned long long)layerDiag.hideApplied.load());
    ImGui::TextDisabled("Edits here last until northlight.debug.ini changes.");
    const std::string accepted = layerAcceptedFamilies();
    ImGui::Text("Evidence switch: %s", layerSettings.evidence.families ? "on" : "off");
    ImGui::Text("Accepted families: %s", accepted.empty() ? "none" : accepted.c_str());
    ImGui::Text("GPU budget level: %u", gpuBudgetLevel.load());
    const float ms = gpuBudgetReadingMs();
    if (ms >= 0) ImGui::Text("Layer GPU pass time (sum): %.2f ms", ms);
    else ImGui::Text("Layer GPU pass time (sum): n/a");
    if (layerMasterOff.load()) ImGui::TextColored(ImVec4(1.f, .6f, .2f, 1.f), "Layer effects are OFF (Ctrl+Shift+F10)");
}

// Once per present, before overlayPresent: creates the panel session, polls the hotkeys, feeds the performance monitor.
// Returns the draw callback when the panel is open (an empty one leaves the present untouched).
OverlayDrawFn layerPanelFrame(Device* dev, const VkPresentInfoKHR* info, NorthlightPerformance::Frame sample) {
    OverlayDrawFn draw;
    if (!dev->overlay) return draw;
    HWND hwnd = nullptr;
    VkExtent2D extent{};
    bool drawable = false;
    VkFormat format=VK_FORMAT_UNDEFINED;
    if (!overlayWindowOf(dev, info, hwnd, extent, drawable, format)) return draw;
    std::lock_guard<std::mutex> frame(dev->overlay->frameLock);
    auto& p = panelSession;
    const auto* warmup=advanceVulkanWarmup(dev,format);
    const bool foreground = GetForegroundWindow() == hwnd;
    if (!p.overlay && !p.tried && drawable) {
        p.tried = true;
        p.hwnd = hwnd;
        const auto config = NorthlightOverlay::readPanelConfig(settingsRoot() / L"northlight-renderer.ini");
        const bool settingsInput=nlvk::panelWanted(config.enabled, layerSettings.service != nullptr);
        if (settingsInput||warmup) {
            auto host = overlayHost(dev);
            host.unavailableReason = "Not active on the Vulkan layer yet.";
            host.diagnostics = &layerDiagnostics;
            try {
                p.overlay = NorthlightOverlay::createVulkan(hwnd, host, config.hotkey, layerSettings.service,
                                                            [](const char* line) { logf("%s", line); }, settingsInput).release();
            } catch (...) {
                logf("OVERLAY disabled: panel creation failed");
            }
            if (settingsInput && p.overlay && !panelPinned) {   // a still-chained window procedure must never point into unloaded code
                HMODULE self = nullptr;
                panelPinned = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                                                 reinterpret_cast<LPCWSTR>(&layerPanelGone), &self) != 0;
            }
            logf(p.overlay ? "OVERLAY panel ready" : "OVERLAY panel not created");
        } else logf("OVERLAY panel off (SettingsOverlay=0 or no settings service)");
    }
    const bool modifiers = NorthlightOverlay::chordModifiersDown();
    if (NorthlightOverlay::masterHotkeyPressed(p.overlay, p.masterKey, foreground, modifiers)) {
        const bool off = !layerMasterOff.load();
        layerMasterOff = off;
        layerSettingsDirty = true;
        logf("NORTHLIGHT Vulkan layer effects %s (Ctrl+Shift+F10)", off ? "OFF" : "ON");
    }
    if (p.debugKey.press(foreground && modifiers && NorthlightOverlay::keyDown(VK_F12))) {
        const int current = layerDiag.debug >= 0 ? layerDiag.debug.load() : layerDiag.debugApplied.load();
        const int next = nlvk::nextDebugView(current);
        layerDiag.debug = next;
        layerSettingsDirty = true;
        logf("LAYER debug view %d", next);
    }

    auto& monitor = NorthlightPerformance::store();
    const auto owner = reinterpret_cast<std::uintptr_t>(hwnd);
    if (monitor.wanted(owner)) {
        LARGE_INTEGER now{}, frequency{};
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&frequency);
        sample.at = NorthlightPerformance::nowMs();
        sample.sceneWidth = extent.width;
        sample.sceneHeight = extent.height;
        monitor.publish(owner, now.QuadPart, frequency.QuadPart, foreground, sample);
    }
    if (p.overlay && p.hwnd == hwnd && (p.overlay->visible()||warmup)){
        const auto status=warmup?*warmup:NorthlightOverlay::ShaderWarmupProgress{};
        draw = [status](HWND window, uint32_t width, uint32_t height) {
            if (panelSession.overlay) panelSession.overlay->drawVulkan(window, width, height,status.total?&status:nullptr);
        };
    }
    return draw;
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
