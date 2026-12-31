// Included inside the layer's namespace before readAoSettings. The shared D3D9 settings drive every layer
// feature (see docs/plans/vulkan-layer-d3d9-parity): files are created and migrated at start, the settings
// Service applies panel changes live. northlight.debug.ini keeps only diagnostics.

struct LayerSettings {
    std::shared_ptr<NorthlightSettings::Service> service;
    std::string revision;
    NorthlightQuality::Settings quality;
    std::shared_ptr<const ShimmerModels> shimmerModels;
    nlvk::WaterFrames water;   // guarded by aoLock after startup
    std::array<float,NorthlightHdrSettingsContract::Count> hdr=NorthlightHdrSettingsContract::defaults();
    std::shared_ptr<const NorthlightCelestialProfiles::Table> celestial;
    nlvk::Evidence evidence;
    int instances = 0;
};
LayerSettings layerSettings;
bool fogFamilyOn() { return nlvk::familyOn(nlvk::Family::Fog, layerSettings.evidence); }
bool lightsFamilyOn() { return nlvk::familyOn(nlvk::Family::Lights, layerSettings.evidence); }
bool materialsFamilyOn() { return nlvk::familyOn(nlvk::Family::Materials,layerSettings.evidence); }
bool skyFamilyOn() { return nlvk::familyOn(nlvk::Family::Sky, layerSettings.evidence); }
bool shadowsFamilyOn() { return nlvk::familyOn(nlvk::Family::Shadows, layerSettings.evidence); }
bool tideglassFamilyOn() { return nlvk::familyOn(nlvk::Family::Tideglass, layerSettings.evidence); }
bool screenWeatherFamilyOn() { return nlvk::familyOn(nlvk::Family::ScreenWeather, layerSettings.evidence); }

std::string waterSettingsPath() { return (settingsRoot() / "water.ini").string(); }

// The families whose evidence gate is open, comma separated (empty: none).
std::string layerAcceptedFamilies() {
    std::string accepted;
    for (unsigned i = 0; i < unsigned(nlvk::Family::Count); ++i)
        if (nlvk::familyOn(nlvk::Family(i), {0, layerSettings.evidence.closed})) accepted += (accepted.empty() ? "" : ", ") + std::string(nlvk::familyName(nlvk::Family(i)));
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
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    L.evidence.closed = nlvk::parseEvidence(getenv("NORTHLIGHT_TEST_CLOSED_FAMILIES"), nullptr).families;
#endif
    for (size_t pos = 0; !unknown.empty() && pos <= unknown.size();) {
        size_t end = unknown.find(',', pos);
        if (end == std::string::npos) end = unknown.size();
        logf("GATE evidence: unknown family %s", unknown.substr(pos, end - pos).c_str());
        pos = end + 1;
    }
    try {
        const auto root = settingsRoot();
        L.shimmerModels=NorthlightHeat::loadModels(root);
        if(!L.shimmerModels)logf("Heat shimmer: missing or invalid northlight-heat-shimmer.json, model shimmer disabled");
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
        L.celestial = celestialOk ? std::move(celestial) : nullptr;
        logf("CELESTIAL profiles loaded=%d zones=%zu %s", int(celestialOk), celestialZones, celestialError.c_str());
        logf("QUALITY shared profile preset=%s effects=%u", NorthlightQuality::name(L.quality.preset), L.quality.effects);
    } catch (const std::exception& ex) {
        logf("SETTINGS failed, using built-in defaults: %s", ex.what());
    } catch (...) {
        logf("SETTINGS failed, using built-in defaults");
    }
    NorthlightDiagnostics::configure(L.quality.diagnostics != 0);
    try {
        L.water.load(waterSettingsPath());
    } catch (const std::exception& ex) {
        logf("SETTINGS water.ini not read, using built-in defaults: %s", ex.what());
    }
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
            NorthlightSettings::WaterSettings::Embedded, true, true);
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
        // Prepare everything that can throw before acknowledging the revision.
        // A staged water.ini load inherits the last valid settings if parsing fails.
        auto revision = update->revision;
        std::optional<nlvk::WaterFrames> water;
        if (nlvk::WaterFrames::fileChanged(L.revision, revision)) {
            water.emplace(L.water);
            water->load(waterSettingsPath());
        }
        // The service already owns an immutable table. Pin it for this revision.
        std::shared_ptr<const NorthlightCelestialProfiles::Table> celestial(update->runtime, &update->runtime->celestial);
        static_assert(noexcept(L.water = std::move(*water)));
        L.service->acknowledge(*update);
        if (water) L.water = std::move(*water);
        L.celestial = std::move(celestial);
        L.quality = update->runtime->quality;
        L.hdr = update->runtime->hdr;
        L.revision.swap(revision);
        NorthlightDiagnostics::configure(L.quality.diagnostics != 0);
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
    s.shimmerModels = L.shimmerModels;
    s.water = L.water.current();
    s.celestial = L.celestial;
    nlvk::applySharedQuality(s, quality, s.water->shared, L.evidence);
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
        if (!s.lights.limit) s.lights.limit = NorthlightQuality::DefaultLocalLights;
        if (!s.lights.shadowDistance) s.lights.shadowDistance = NorthlightQuality::DefaultPointShadowDistance;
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
    flag("NORTHLIGHT_TEST_TIDEGLASS_UNDERWATER_SCENERY", s.tideglassUnderwaterScenery);
    flag("NORTHLIGHT_TEST_TIDEGLASS_MAGMA", s.tideglassMagma);
    flag("NORTHLIGHT_TEST_TIDEGLASS_MAGMA_SHADE", s.tideglassMagmaShade);
    flag("NORTHLIGHT_TEST_TIDEGLASS_MAGMA_GLOW", s.tideglassMagmaGlow);
    flag("NORTHLIGHT_TEST_TIDEGLASS_REFLECTIONS", s.tideglassReflections);
    flag("NORTHLIGHT_TEST_STATIC_MIRROR", s.tideglassStaticMirror);
    flag("NORTHLIGHT_TEST_TIDEGLASS_ACTOR_MIRROR", s.tideglassActorMirror);
    flag("NORTHLIGHT_TEST_TIDEGLASS_WAKES", s.tideglassWakes);
    flag("NORTHLIGHT_TEST_TIDEGLASS_RIPPLES", s.tideglassRipples);
    flag("NORTHLIGHT_TEST_TIDEGLASS_WETNESS", s.tideglassWetness);
    flag("NORTHLIGHT_TEST_TIDEGLASS_PUDDLES", s.tideglassGround);
    flag("NORTHLIGHT_TEST_TIDEGLASS_SLIME", s.tideglassSlime);
    flag("NORTHLIGHT_TEST_TIDEGLASS_SLIME_REFLECTIONS", s.tideglassSlimeReflections);
    flag("NORTHLIGHT_TEST_TIDEGLASS_SLIME_MIRROR", s.tideglassSlimeMirror);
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
    std::atomic<unsigned> activeLightCount{0}, activeLightLimit{0};
    std::atomic<unsigned> lightsWorld{0}, lightsM2{0}, lightsAuthored{0};
    std::atomic<unsigned> lightsAttached{0}, lightsParticle{0}, lightsFlash{0};
    std::atomic<unsigned> lightsNightOnly{0}, lightsPulsing{0}, lightsMoonwell{0};
    std::atomic<unsigned> lightsBatches{0}, lightsWide{0}, lightsFlashBatches{0};
    std::atomic<unsigned> lightsTargetW{0}, lightsTargetH{0};
    std::atomic<float> lightsGpuMs{-1.f};
    std::atomic<unsigned> activeShadowCount{0}, activeShadowTotal{0};
    std::atomic<unsigned> shadowsSun{0}, shadowsMoon{0}, shadowsFar{0}, shadowsDetail{0}, shadowsTerrain{0};
    std::atomic<unsigned> shadowsPoint{0}, shadowsPointTotal{0}, shadowsPointLimit{0};
    std::atomic<unsigned> shadowsPointWorld{0}, shadowsPointM2{0}, shadowsPointAuthored{0}, shadowsPointAttached{0};
    std::atomic<unsigned> shadowsStaticPasses{0}, shadowsStaticReused{0}, shadowsTerrainDraws{0};
    std::atomic<unsigned> shadowsActorDirect{0}, shadowsActorIndirect{0}, shadowsActorMaps{0};
    std::atomic<unsigned> shadowsPointFaces{0}, shadowsPointActorFaces{0}, shadowsPointResolve{0};
    std::atomic<unsigned> shadowsVisW{0}, shadowsVisH{0};
    std::atomic<float> shadowsDirGpuMs{-1.f}, shadowsPointGpuMs{-1.f};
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
    bool loggedOff = false;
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
        "Raw AO", "Masks", "Fog share", "Scene copy", "Actor mask",
        "Active lights", "Active shadows"
    };
    static_assert(std::size(views) == size_t(nlvk::DebugViews) + 1, "one name per debug view");
    int view = layerDiag.debugApplied;
    if (ImGui::Combo("Debug view", &view, views, int(std::size(views)))) {
        layerDiag.debug = view;
        layerSettingsDirty = true;
        logf("LAYER debug view %d", view);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Visualize internal Vulkan layer buffers (AO, depth, normals, masks, fog, active lights, active shadows).");
    bool masks = layerDiag.masksApplied != 0;
    if (ImGui::Checkbox("Actor masks", &masks)) {
        layerDiag.masks = masks ? 1 : 0;
        layerSettingsDirty = true;
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Toggle actor mask generation used to separate characters from world effects.");
    static char hide[128] = {};
    if (ImGui::InputText("Hide classes", hide, sizeof hide, ImGuiInputTextFlags_EnterReturnsTrue)) {
        uint32_t mask = 0;
        if (nlvk::parseDrawClasses(hide, mask)) {
            layerDiag.hide = mask;
            layerSettingsDirty = true;
        } else logf("DRAWCLASS panel hide=%s has an unknown class", hide);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Comma-separated draw class names to hide for debugging. Press Enter to apply.");
    ImGui::Text("Hidden class mask: 0x%llx", (unsigned long long)layerDiag.hideApplied.load());
    ImGui::TextDisabled("Edits here last until northlight.debug.ini changes.");
    const std::string accepted = layerAcceptedFamilies();
    ImGui::Text("Evidence switch: %s", layerSettings.evidence.families ? "on" : "off");
    ImGui::Text("Accepted families: %s", accepted.empty() ? "none" : accepted.c_str());
    ImGui::Text("GPU budget level: %u", gpuBudgetLevel.load());
    const float ms = gpuBudgetReadingMs();
    if (ms >= 0) ImGui::Text("Layer GPU pass time (sum): %.2f ms", ms);
    else ImGui::Text("Layer GPU pass time (sum): n/a");
    if (layerMasterOff.load()) ImGui::TextColored(ImVec4(1.f, .6f, .2f, 1.f), "Live effects are OFF (Ctrl+Shift+F10). Restart to change wall displacement.");
}

bool containsCaseInsensitive(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return true;
    if (needle.size() > haystack.size()) return false;
    for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        size_t j = 0;
        while (j < needle.size() &&
               std::tolower(static_cast<unsigned char>(haystack[i + j])) ==
               std::tolower(static_cast<unsigned char>(needle[j])))
            ++j;
        if (j == needle.size()) return true;
    }
    return false;
}

void layerLightEmitters(float scale) {
    using namespace NorthlightLightOverrides;
    static int mode = 0; // 0 = by object type, 1 = by individual instance
    static char filterText[128] = {};
    static bool nearbyOnly = true;
    static float nearbyRadius = 40.f;
    static bool modifiedOnly = false;
    static std::string statusLine;
    static bool statusError = false;

    const auto overridesFile = settingsRoot() / L"northlight-light-overrides.json";
    auto& control = nlvk::lightEmitterControl();

    std::string map;
    std::array<float, 3> camera{};
    bool hasCamera = false;
    std::shared_ptr<const std::vector<NorthlightLocalLights::Light>> baseLights;
    std::shared_ptr<const Metadata> meta;
    CarriedLights carried;
    bool metaMissing = false;
    bool dirty = false;
    std::string loadError;
    Store storeCopy;
    {
        std::lock_guard<std::mutex> lock(control.mutex);
        control.ensureLoadedLocked(overridesFile);
        map = control.map;
        camera = control.camera;
        hasCamera = control.hasCamera;
        baseLights = control.baseLights;
        meta = control.metadata;
        carried = control.carried;
        metaMissing = control.metadataMissing;
        dirty = control.dirty;
        loadError = control.loadError;
        storeCopy = control.store;
    }

    ImGui::PushID("northlight-light-emitters");
    if (ImGui::Button(dirty ? "Save JSON*" : "Save JSON")) {
        std::string err;
        bool ok = false;
        {
            std::lock_guard<std::mutex> lock(control.mutex);
            ok = control.store.saveJson(overridesFile, &err);
            if (ok) control.dirty = false;
        }
        statusError = !ok;
        statusLine = ok ? "Saved to northlight-light-overrides.json." : ("Save failed: " + err);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Write all light emitter overrides to northlight-light-overrides.json.");
    ImGui::SameLine();
    if (ImGui::Button("Reload")) {
        std::string err;
        bool ok = false;
        {
            std::lock_guard<std::mutex> lock(control.mutex);
            ok = control.store.loadJson(overridesFile, &err);
            if (ok) {
                control.dirty = false;
                control.loadError.clear();
                storeCopy = control.store;
            }
        }
        statusError = !ok;
        statusLine = ok ? "Reloaded northlight-light-overrides.json." : ("Reload failed: " + err);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Reload overrides from northlight-light-overrides.json, discarding unsaved edits.");
    ImGui::SameLine();
    ImGui::BeginDisabled(storeCopy.empty());
    if (ImGui::Button("Reset all")) {
        {
            std::lock_guard<std::mutex> lock(control.mutex);
            control.store.clear();
            control.dirty = true;
            storeCopy = control.store;
        }
        statusError = false;
        statusLine = "Cleared all overrides (press Save JSON to persist).";
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Clear all light emitter overrides in memory. Press Save JSON to persist.");
    if (!statusLine.empty()) {
        ImGui::SameLine();
        if (statusError) ImGui::TextColored(ImVec4(1.f, .45f, .45f, 1.f), "%s", statusLine.c_str());
        else ImGui::TextDisabled("%s", statusLine.c_str());
    }
    if (!loadError.empty())
        ImGui::TextColored(ImVec4(1.f, .6f, .2f, 1.f), "Load warning: %s", loadError.c_str());

    ImGui::RadioButton("By object type", &mode, 0);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Group emitters by model or object type so edits apply to all matching lights.");
    ImGui::SameLine();
    ImGui::RadioButton("By instance", &mode, 1);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("List individual placed and carried light instances.");
    ImGui::SameLine();
    ImGui::Checkbox("Nearby only", &nearbyOnly);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Show only light emitters within the specified distance from the camera.");
    if (nearbyOnly) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(76.f * scale);
        ImGui::DragFloat("##nearby-radius", &nearbyRadius, 1.f, 5.f, 160.f, "%.0f yd");
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
            ImGui::SetTooltip("Maximum distance in yards from the camera when Nearby only is enabled.");
    }
    ImGui::SameLine();
    ImGui::Checkbox("Modified only", &modifiedOnly);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Show only light emitters that have custom overrides.");

    ImGui::SetNextItemWidth(std::max(180.f * scale, ImGui::GetContentRegionAvail().x - 54.f * scale));
    ImGui::InputTextWithHint("##light-filter", "Filter by name, path, UID, or hex ID...", filterText, sizeof filterText);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Filter light emitters by model name, path, instance UID, or hex ID.");
    ImGui::SameLine();
    if (ImGui::Button("Clear")) filterText[0] = '\0';
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("Clear the light emitter filter.");

    static const std::vector<NorthlightLocalLights::Light> noLights;
    const auto& placedLights = baseLights ? *baseLights : noLights;
    if (placedLights.empty() && carried.live.empty()) {
        ImGui::TextDisabled("Enter the world to inspect and adjust nearby light emitters.");
        ImGui::PopID();
        return;
    }
    if (metaMissing) {
        ImGui::TextColored(ImVec4(1.f, .78f, .35f, 1.f),
            "Light metadata (.fgm) not found for %s. Rebuild the lights cache to show object names.",
            map.empty() ? "this map" : map.c_str());
    }

    const std::string query(filterText);
    const auto distToCamera = [&](const NorthlightLocalLights::Light& l) -> float {
        if (!hasCamera) return 0.f;
        const float dx = l.position[0] - camera[0];
        const float dy = l.position[1] - camera[1];
        const float dz = l.position[2] - camera[2];
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    };

    const ImGuiTableFlags tableFlags = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg |
                                       ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;
    const float tableHeight = std::clamp(240.f * scale, 160.f, 360.f);

    if (mode == 0) {
        struct TypeRow {
            std::string typeId;
            std::string displayName;
            uint8_t category = 0;
            unsigned count = 0;
            float nearest = 1e9f;
            float sampleIntensity = 0.f;
            float sampleDistance = 0.f;
            bool overridden = false;
            Override ov;
        };
        std::map<std::string, TypeRow> grouped;
        for (const auto& l : placedLights) {
            const float d = distToCamera(l);
            if (nearbyOnly && hasCamera && d > nearbyRadius) continue;
            uint64_t uid = 0;
            const TypeEntry* entry = meta ? meta->find(l.sourceId, &uid) : nullptr;
            std::string typeId;
            std::string displayName;
            uint8_t category = 0;
            if (entry) {
                typeId = entry->id;
                displayName = entry->name.empty() ? entry->id : entry->name;
                category = entry->category;
            } else {
                typeId = formatSourceId(l.sourceId);
                displayName = "id:" + typeId;
            }
            auto& row = grouped[typeId];
            if (row.count == 0) {
                row.typeId = typeId;
                row.displayName = displayName;
                row.category = category;
                row.sampleIntensity = baseIntensity(l);
                row.sampleDistance = l.attenuationEnd;
                const auto it = storeCopy.byType.find(typeId);
                if (it != storeCopy.byType.end()) {
                    row.overridden = true;
                    row.ov = it->second;
                }
            }
            ++row.count;
            if (d < row.nearest) {
                row.nearest = d;
                row.sampleIntensity = baseIntensity(l);
                row.sampleDistance = l.attenuationEnd;
            }
        }
        for (const auto& c : carried.live) {
            const float d = distToCamera(c.light);
            if (nearbyOnly && hasCamera && d > nearbyRadius) continue;
            const auto type = std::find_if(carried.types.known.begin(), carried.types.known.end(),
                [&](const CarriedType& t) { return t.id == c.typeId; });
            if (type == carried.types.known.end()) continue;
            auto& row = grouped[c.typeId];
            if (row.count == 0) {
                row.typeId = c.typeId;
                row.displayName = carriedName(*type);
                row.category = CarriedCategory;
                row.sampleIntensity = type->intensity;
                row.sampleDistance = c.light.attenuationEnd;
                const auto it = storeCopy.byType.find(c.typeId);
                if (it != storeCopy.byType.end()) {
                    row.overridden = true;
                    row.ov = it->second;
                }
            }
            ++row.count;
            row.nearest = std::min(row.nearest, d);
        }
        std::vector<TypeRow> rows;
        rows.reserve(grouped.size());
        for (auto& kv : grouped) {
            auto& r = kv.second;
            if (modifiedOnly && !r.overridden) continue;
            if (!query.empty() &&
                !containsCaseInsensitive(r.displayName, query) &&
                !containsCaseInsensitive(r.typeId, query) &&
                !containsCaseInsensitive(categoryName(r.category), query))
                continue;
            rows.push_back(std::move(r));
        }
        std::sort(rows.begin(), rows.end(), [](const TypeRow& a, const TypeRow& b) {
            return a.nearest != b.nearest ? a.nearest < b.nearest : a.displayName < b.displayName;
        });

        ImGui::TextDisabled("%s: showing %zu object types (%zu saved type / %zu instance overrides)",
            map.empty() ? "World" : map.c_str(), rows.size(), storeCopy.byType.size(), storeCopy.byInstance.size());

        if (ImGui::BeginTable("light-types-table", 6, tableFlags, ImVec2(0.f, tableHeight))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Object type", ImGuiTableColumnFlags_WidthStretch, 2.2f);
            ImGui::TableSetupColumn("Nearest", ImGuiTableColumnFlags_WidthFixed, 74.f * scale);
            ImGui::TableSetupColumn("Intensity", ImGuiTableColumnFlags_WidthFixed, 76.f * scale);
            ImGui::TableSetupColumn("Distance", ImGuiTableColumnFlags_WidthFixed, 78.f * scale);
            ImGui::TableSetupColumn("No self shadow", ImGuiTableColumnFlags_WidthFixed, 92.f * scale);
            ImGui::TableSetupColumn("##reset", ImGuiTableColumnFlags_WidthFixed, 46.f * scale);
            ImGui::TableHeadersRow();

            ImGuiListClipper clipper;
            clipper.Begin(int(rows.size()));
            while (clipper.Step()) {
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                    const auto& r = rows[i];
                    ImGui::TableNextRow();
                    ImGui::PushID(i);

                    ImGui::TableSetColumnIndex(0);
                    if (r.overridden) ImGui::TextColored(ImVec4(.55f, .88f, 1.f, 1.f), "%s", r.displayName.c_str());
                    else ImGui::TextUnformatted(r.displayName.c_str());
                    if (ImGui::IsItemHovered()) {
                        ImGui::BeginTooltip();
                        ImGui::TextUnformatted(r.typeId.c_str());
                        ImGui::Text("Category: %s | Instances in range: %u", categoryName(r.category), r.count);
                        ImGui::Text("Base intensity: %.2f | Base distance: %.1f yd", r.sampleIntensity, r.sampleDistance);
                        if (r.category == CarriedCategory) {
                            ImGui::TextUnformatted("A torch, lantern or other light that moves with a character.");
                            ImGui::TextUnformatted("The game does not name these, so lights with the same colour and falloff share one row.");
                        }
                        ImGui::EndTooltip();
                    }

                    ImGui::TableSetColumnIndex(1);
                    ImGui::Text("%.0f yd (x%u)", r.nearest, r.count);

                    float intensityVal = r.ov.hasIntensity ? r.ov.intensity : r.sampleIntensity;
                    float distanceVal = r.ov.hasDistance ? r.ov.distance : r.sampleDistance;
                    bool skipSelf = r.ov.hasSkipOwnShadow && r.ov.skipOwnShadow;
                    const bool canSkipSelf = isM2Category(r.category);
                    bool changed = false;
                    Override nextOv = r.ov;

                    ImGui::TableSetColumnIndex(2);
                    ImGui::SetNextItemWidth(-1.f);
                    if (ImGui::DragFloat("##int", &intensityVal, 0.05f, MinIntensity, MaxIntensity, "%.2f")) {
                        nextOv.hasIntensity = true;
                        nextOv.intensity = clampIntensity(intensityVal);
                        changed = true;
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
                        ImGui::SetTooltip("Override the brightness multiplier for this light emitter type.");

                    ImGui::TableSetColumnIndex(3);
                    ImGui::SetNextItemWidth(-1.f);
                    if (ImGui::DragFloat("##dist", &distanceVal, 0.25f, MinDistance, MaxDistance, "%.1f yd")) {
                        nextOv.hasDistance = true;
                        nextOv.distance = clampDistance(distanceVal);
                        changed = true;
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
                        ImGui::SetTooltip("Override the reach radius in yards for this light emitter type.");

                    ImGui::TableSetColumnIndex(4);
                    ImGui::BeginDisabled(!canSkipSelf);
                    if (ImGui::Checkbox("##noself", &skipSelf)) {
                        nextOv.hasSkipOwnShadow = skipSelf;
                        nextOv.skipOwnShadow = skipSelf;
                        changed = true;
                    }
                    ImGui::EndDisabled();
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                        ImGui::SetTooltip("%s", canSkipSelf
                            ? "Stop this M2 model from casting shadows into its own light."
                            : r.category == CarriedCategory
                            ? "Not available for carried lights. Held light caster gap keeps the hand from blocking them."
                            : "Only available for M2 models (WMO lights share the building mesh).");
                    }

                    ImGui::TableSetColumnIndex(5);
                    ImGui::BeginDisabled(!r.overridden);
                    if (ImGui::SmallButton("Reset")) {
                        nextOv = {};
                        changed = true;
                    }
                    ImGui::EndDisabled();
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
                        ImGui::SetTooltip("Remove the custom override and restore this light type's default values.");

                    if (changed) {
                        std::lock_guard<std::mutex> lock(control.mutex);
                        control.store.setType(r.typeId, nextOv);
                        control.dirty = true;
                    }
                    ImGui::PopID();
                }
            }
            ImGui::EndTable();
        }
    } else {
        struct InstanceRow {
            uint64_t sourceId = 0;
            uint64_t placementUid = 0;
            std::string hexId;
            std::string typeId;
            std::string displayName;
            uint8_t category = 0;
            float distance = 0.f;
            float baseInt = 0.f;
            float baseDist = 0.f;
            bool hasInstanceOverride = false;
            bool hasTypeOverride = false;
            Override effective;
            Override instanceOv;
        };
        std::vector<InstanceRow> rows;
        rows.reserve(placedLights.size() + carried.live.size());
        for (const auto& l : placedLights) {
            const float d = distToCamera(l);
            if (nearbyOnly && hasCamera && d > nearbyRadius) continue;
            uint64_t uid = 0;
            const TypeEntry* entry = meta ? meta->find(l.sourceId, &uid) : nullptr;
            InstanceRow r{};
            r.sourceId = l.sourceId;
            r.placementUid = uid;
            r.hexId = formatSourceId(l.sourceId);
            if (entry) {
                r.typeId = entry->id;
                r.displayName = entry->name.empty() ? entry->id : entry->name;
                r.category = entry->category;
            } else {
                r.displayName = "id:" + r.hexId;
            }
            r.distance = d;
            r.baseInt = baseIntensity(l);
            r.baseDist = l.attenuationEnd;
            const auto instIt = storeCopy.byInstance.find(l.sourceId);
            if (instIt != storeCopy.byInstance.end()) {
                r.hasInstanceOverride = true;
                r.instanceOv = instIt->second;
            }
            r.hasTypeOverride = !r.typeId.empty() && storeCopy.byType.count(r.typeId) != 0;
            storeCopy.resolve(l.sourceId, meta.get(), r.effective);
            if (modifiedOnly && !r.hasInstanceOverride && !r.hasTypeOverride) continue;
            if (!query.empty()) {
                const std::string uidStr = uid ? std::to_string(uid) : std::string();
                if (!containsCaseInsensitive(r.displayName, query) &&
                    !containsCaseInsensitive(r.typeId, query) &&
                    !containsCaseInsensitive(r.hexId, query) &&
                    !containsCaseInsensitive(uidStr, query))
                    continue;
            }
            rows.push_back(std::move(r));
        }
        for (const auto& c : carried.live) {
            const float d = distToCamera(c.light);
            if (nearbyOnly && hasCamera && d > nearbyRadius) continue;
            const auto type = std::find_if(carried.types.known.begin(), carried.types.known.end(),
                [&](const CarriedType& t) { return t.id == c.typeId; });
            if (type == carried.types.known.end()) continue;
            InstanceRow r{};
            r.sourceId = c.light.sourceId;
            r.hexId = formatSourceId(c.light.sourceId);
            r.typeId = c.typeId;
            r.displayName = carriedName(*type);
            r.category = CarriedCategory;
            r.distance = d;
            r.baseInt = type->intensity;
            r.baseDist = c.light.attenuationEnd;
            const auto it = storeCopy.byType.find(c.typeId);
            if (it != storeCopy.byType.end()) {
                r.hasTypeOverride = true;
                r.effective = it->second;
            }
            if (modifiedOnly && !r.hasTypeOverride) continue;
            if (!query.empty() && !containsCaseInsensitive(r.displayName, query) &&
                !containsCaseInsensitive(r.typeId, query) && !containsCaseInsensitive(r.hexId, query))
                continue;
            rows.push_back(std::move(r));
        }
        std::sort(rows.begin(), rows.end(), [](const InstanceRow& a, const InstanceRow& b) {
            return a.distance != b.distance ? a.distance < b.distance : a.sourceId < b.sourceId;
        });

        ImGui::TextDisabled("%s: showing %zu instances (%zu saved type / %zu instance overrides)",
            map.empty() ? "World" : map.c_str(), rows.size(), storeCopy.byType.size(), storeCopy.byInstance.size());

        if (ImGui::BeginTable("light-instances-table", 6, tableFlags, ImVec2(0.f, tableHeight))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Instance / ID", ImGuiTableColumnFlags_WidthStretch, 2.2f);
            ImGui::TableSetupColumn("Dist", ImGuiTableColumnFlags_WidthFixed, 60.f * scale);
            ImGui::TableSetupColumn("Intensity", ImGuiTableColumnFlags_WidthFixed, 76.f * scale);
            ImGui::TableSetupColumn("Distance", ImGuiTableColumnFlags_WidthFixed, 78.f * scale);
            ImGui::TableSetupColumn("No self shadow", ImGuiTableColumnFlags_WidthFixed, 92.f * scale);
            ImGui::TableSetupColumn("##reset", ImGuiTableColumnFlags_WidthFixed, 46.f * scale);
            ImGui::TableHeadersRow();

            ImGuiListClipper clipper;
            clipper.Begin(int(rows.size()));
            while (clipper.Step()) {
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                    const auto& r = rows[i];
                    ImGui::TableNextRow();
                    ImGui::PushID(i);

                    ImGui::TableSetColumnIndex(0);
                    const bool isCarried = r.category == CarriedCategory;
                    if (isCarried) {
                        if (r.hasTypeOverride) ImGui::TextColored(ImVec4(.78f, .92f, .72f, 1.f), "%s", r.displayName.c_str());
                        else ImGui::TextUnformatted(r.displayName.c_str());
                    } else if (r.hasInstanceOverride)
                        ImGui::TextColored(ImVec4(.55f, .88f, 1.f, 1.f), "%s [%s]", r.displayName.c_str(), r.hexId.substr(0, 8).c_str());
                    else if (r.hasTypeOverride)
                        ImGui::TextColored(ImVec4(.78f, .92f, .72f, 1.f), "%s [%s]", r.displayName.c_str(), r.hexId.substr(0, 8).c_str());
                    else
                        ImGui::Text("%s [%s]", r.displayName.c_str(), r.hexId.substr(0, 8).c_str());
                    if (ImGui::IsItemHovered()) {
                        ImGui::BeginTooltip();
                        if (!r.typeId.empty()) ImGui::TextUnformatted(r.typeId.c_str());
                        ImGui::Text("Source ID: %s | UID: %llu | Category: %s", r.hexId.c_str(), static_cast<unsigned long long>(r.placementUid), categoryName(r.category));
                        ImGui::Text("Base intensity: %.2f | Base distance: %.1f yd", r.baseInt, r.baseDist);
                        if (r.hasInstanceOverride) ImGui::TextUnformatted("Active override: Instance");
                        else if (r.hasTypeOverride) ImGui::TextUnformatted("Active override: Object type");
                        ImGui::EndTooltip();
                    }

                    ImGui::TableSetColumnIndex(1);
                    ImGui::Text("%.1f yd", r.distance);

                    float intensityVal = r.effective.hasIntensity ? r.effective.intensity : r.baseInt;
                    float distanceVal = r.effective.hasDistance ? r.effective.distance : r.baseDist;
                    bool skipSelf = r.effective.hasSkipOwnShadow && r.effective.skipOwnShadow;
                    const bool canSkipSelf = isM2Category(r.category);
                    bool changed = false;
                    Override nextOv = r.instanceOv;
                    // Carried lights get a new ID each time they come into view, so an instance edit could not be found again.
                    const auto carriedTip = [&](const char* normalTip) {
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
                            ImGui::SetTooltip("%s", isCarried
                                ? "Switch to By object type to edit carried lights. The game gives them no lasting ID."
                                : normalTip);
                    };

                    ImGui::TableSetColumnIndex(2);
                    ImGui::BeginDisabled(isCarried);
                    ImGui::SetNextItemWidth(-1.f);
                    if (ImGui::DragFloat("##int", &intensityVal, 0.05f, MinIntensity, MaxIntensity, "%.2f")) {
                        nextOv.hasIntensity = true;
                        nextOv.intensity = clampIntensity(intensityVal);
                        changed = true;
                    }
                    ImGui::EndDisabled();
                    carriedTip("Override the brightness multiplier for this light instance.");

                    ImGui::TableSetColumnIndex(3);
                    ImGui::BeginDisabled(isCarried);
                    ImGui::SetNextItemWidth(-1.f);
                    if (ImGui::DragFloat("##dist", &distanceVal, 0.25f, MinDistance, MaxDistance, "%.1f yd")) {
                        nextOv.hasDistance = true;
                        nextOv.distance = clampDistance(distanceVal);
                        changed = true;
                    }
                    ImGui::EndDisabled();
                    carriedTip("Override the reach radius in yards for this light instance.");

                    ImGui::TableSetColumnIndex(4);
                    ImGui::BeginDisabled(!canSkipSelf);
                    if (ImGui::Checkbox("##noself", &skipSelf)) {
                        nextOv.hasSkipOwnShadow = true;
                        nextOv.skipOwnShadow = skipSelf;
                        changed = true;
                    }
                    ImGui::EndDisabled();
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                        ImGui::SetTooltip("%s", canSkipSelf
                            ? "Stop this M2 model from casting shadows into its own light."
                            : r.category == CarriedCategory
                            ? "Not available for carried lights. Held light caster gap keeps the hand from blocking them."
                            : "Only available for M2 models (WMO lights share the building mesh).");
                    }

                    ImGui::TableSetColumnIndex(5);
                    ImGui::BeginDisabled(!r.hasInstanceOverride);
                    if (ImGui::SmallButton("Reset")) {
                        nextOv = {};
                        changed = true;
                    }
                    ImGui::EndDisabled();
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
                        ImGui::SetTooltip("Remove the custom override and restore this light instance's default values.");

                    if (changed) {
                        std::lock_guard<std::mutex> lock(control.mutex);
                        control.store.setInstance(r.sourceId, nextOv);
                        control.dirty = true;
                    }
                    ImGui::PopID();
                }
            }
            ImGui::EndTable();
        }
    }
    ImGui::PopID();
}

bool layerDebugHudWanted() {
    const int view = layerDiag.debugApplied.load(std::memory_order_relaxed);
    return view == nlvk::ActiveLightsView || view == nlvk::ActiveShadowsView;
}

void drawDebugHudCard(float unit, const char (*lines)[96], const bool* muted, int lineCount, int sepBefore) {
    const float padX = 12.f * unit, padY = 8.f * unit;
    const float lineGap = 3.f * unit, sepGap = 6.f * unit;
    const float lineH = ImGui::GetTextLineHeight();
    float maxW = 0.f;
    for (int i = 0; i < lineCount; ++i) maxW = std::max(maxW, ImGui::CalcTextSize(lines[i]).x);
    const float w = maxW + 2.f * padX;
    const float h = 2.f * padY + float(lineCount) * lineH + float(lineCount - 1) * lineGap + sepGap;
    const auto display = ImGui::GetIO().DisplaySize;
    const float x = std::max(12.f * unit, display.x - w - 16.f * unit), y = 16.f * unit;
    auto* draw = ImGui::GetForegroundDrawList();
    const float rounding = ImGui::GetStyle().FrameRounding;
    const ImVec2 min(x, y), max(x + w, y + h);
    const ImU32 textCol = ImGui::GetColorU32(ImGuiCol_Text);
    const ImU32 mutedCol = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const ImU32 borderCol = ImGui::GetColorU32(ImGuiCol_Border);
    draw->AddRectFilled(min, max, ImGui::GetColorU32(ImGuiCol_PopupBg), rounding);
    draw->AddRect(min, max, borderCol, rounding);

    float curY = y + padY;
    for (int i = 0; i < lineCount; ++i) {
        if (i == sepBefore) {
            const float sepY = curY + sepGap * 0.5f - lineGap * 0.5f;
            draw->AddLine(ImVec2(x + padX, sepY), ImVec2(x + w - padX, sepY), borderCol, 1.f);
            curY += sepGap;
        }
        draw->AddText(ImVec2(x + padX, curY), muted[i] ? mutedCol : textCol, lines[i]);
        curY += lineH + lineGap;
    }
}

void layerDebugHud(float unit) {
    const int view = layerDiag.debugApplied.load(std::memory_order_relaxed);
    if (view == nlvk::ActiveShadowsView) {
        const unsigned active = layerDiag.activeShadowCount.load(std::memory_order_relaxed);
        const unsigned total = layerDiag.activeShadowTotal.load(std::memory_order_relaxed);
        const unsigned sun = layerDiag.shadowsSun.load(std::memory_order_relaxed);
        const unsigned moon = layerDiag.shadowsMoon.load(std::memory_order_relaxed);
        const unsigned farSrc = layerDiag.shadowsFar.load(std::memory_order_relaxed);
        const unsigned detailSrc = layerDiag.shadowsDetail.load(std::memory_order_relaxed);
        const unsigned terrain = layerDiag.shadowsTerrain.load(std::memory_order_relaxed);
        const unsigned point = layerDiag.shadowsPoint.load(std::memory_order_relaxed);
        const unsigned pointLimit = layerDiag.shadowsPointLimit.load(std::memory_order_relaxed);
        const unsigned pWorld = layerDiag.shadowsPointWorld.load(std::memory_order_relaxed);
        const unsigned pM2 = layerDiag.shadowsPointM2.load(std::memory_order_relaxed);
        const unsigned pAuthored = layerDiag.shadowsPointAuthored.load(std::memory_order_relaxed);
        const unsigned pAttached = layerDiag.shadowsPointAttached.load(std::memory_order_relaxed);
        const unsigned staticPasses = layerDiag.shadowsStaticPasses.load(std::memory_order_relaxed);
        const unsigned staticReused = layerDiag.shadowsStaticReused.load(std::memory_order_relaxed);
        const unsigned terrainDraws = layerDiag.shadowsTerrainDraws.load(std::memory_order_relaxed);
        const unsigned actorDirect = layerDiag.shadowsActorDirect.load(std::memory_order_relaxed);
        const unsigned actorIndirect = layerDiag.shadowsActorIndirect.load(std::memory_order_relaxed);
        const unsigned pointFaces = layerDiag.shadowsPointFaces.load(std::memory_order_relaxed);
        const unsigned pointActorFaces = layerDiag.shadowsPointActorFaces.load(std::memory_order_relaxed);
        const unsigned pointResolve = layerDiag.shadowsPointResolve.load(std::memory_order_relaxed);
        const unsigned visW = layerDiag.shadowsVisW.load(std::memory_order_relaxed);
        const unsigned visH = layerDiag.shadowsVisH.load(std::memory_order_relaxed);
        const float dirMs = layerDiag.shadowsDirGpuMs.load(std::memory_order_relaxed);
        const float pointMs = layerDiag.shadowsPointGpuMs.load(std::memory_order_relaxed);

        char lines[7][96];
        bool muted[7] = {};
        int lineCount = 0;
        std::snprintf(lines[lineCount++], sizeof lines[0], "Active shadows: %u / %u", active, total);
        std::snprintf(lines[lineCount], sizeof lines[0], "Directional: Sun %u  Moon %u  (Far %u, Detail %u, Terrain %u)",
                      sun, moon, farSrc, detailSrc, terrain);
        muted[lineCount++] = true;
        if (pointLimit)
            std::snprintf(lines[lineCount], sizeof lines[0], "Point: %u / %u  (World %u, M2 %u, Authored %u, Attached %u)",
                          point, pointLimit, pWorld, pM2, pAuthored, pAttached);
        else
            std::snprintf(lines[lineCount], sizeof lines[0], "Point: %u  (World %u, M2 %u, Authored %u, Attached %u)",
                          point, pWorld, pM2, pAuthored, pAttached);
        muted[lineCount++] = true;

        const int sepBefore = lineCount;
        const unsigned staticBatches = staticPasses + terrainDraws;
        const unsigned actorBatches = actorDirect + actorIndirect;
        const unsigned pointBatches = pointFaces + pointActorFaces + pointResolve;
        const unsigned totalBatches = staticBatches + actorBatches + pointBatches;
        std::snprintf(lines[lineCount++], sizeof lines[0], "Batches: %u (static %u, actor %u, point %u)",
                      totalBatches, staticBatches, actorBatches, pointBatches);
        if (actorIndirect)
            std::snprintf(lines[lineCount], sizeof lines[0], "Cached %u  |  Actor ind %u  |  Faces %u (+%u actor), resolve %u",
                          staticReused, actorIndirect, pointFaces, pointActorFaces, pointResolve);
        else
            std::snprintf(lines[lineCount], sizeof lines[0], "Cached %u  |  Faces %u (+%u actor), resolve %u",
                          staticReused, pointFaces, pointActorFaces, pointResolve);
        muted[lineCount++] = true;

        const bool haveDir = dirMs >= 0.f;
        const bool havePoint = pointMs >= 0.f;
        if (haveDir || havePoint) {
            const float sumMs = (haveDir ? dirMs : 0.f) + (havePoint ? pointMs : 0.f);
            if (visW && visH)
                std::snprintf(lines[lineCount], sizeof lines[0], "Shadows GPU: %.2f ms (dir %.2f, point %.2f)  |  %ux%u",
                              double(sumMs), double(haveDir ? dirMs : 0.f), double(havePoint ? pointMs : 0.f), visW, visH);
            else
                std::snprintf(lines[lineCount], sizeof lines[0], "Shadows GPU: %.2f ms (dir %.2f, point %.2f)",
                              double(sumMs), double(haveDir ? dirMs : 0.f), double(havePoint ? pointMs : 0.f));
        } else if (visW && visH) {
            std::snprintf(lines[lineCount], sizeof lines[0], "Shadows GPU: n/a  |  %ux%u", visW, visH);
        } else {
            std::snprintf(lines[lineCount], sizeof lines[0], "Shadows GPU: n/a");
        }
        muted[lineCount++] = true;
        drawDebugHudCard(unit, lines, muted, lineCount, sepBefore);
        return;
    }

    const unsigned count = layerDiag.activeLightCount.load(std::memory_order_relaxed);
    const unsigned limit = layerDiag.activeLightLimit.load(std::memory_order_relaxed);
    const unsigned world = layerDiag.lightsWorld.load(std::memory_order_relaxed);
    const unsigned m2 = layerDiag.lightsM2.load(std::memory_order_relaxed);
    const unsigned authored = layerDiag.lightsAuthored.load(std::memory_order_relaxed);
    const unsigned attached = layerDiag.lightsAttached.load(std::memory_order_relaxed);
    const unsigned particle = layerDiag.lightsParticle.load(std::memory_order_relaxed);
    const unsigned flash = layerDiag.lightsFlash.load(std::memory_order_relaxed);
    const unsigned nightOnly = layerDiag.lightsNightOnly.load(std::memory_order_relaxed);
    const unsigned pulsing = layerDiag.lightsPulsing.load(std::memory_order_relaxed);
    const unsigned moonwell = layerDiag.lightsMoonwell.load(std::memory_order_relaxed);
    const unsigned batches = layerDiag.lightsBatches.load(std::memory_order_relaxed);
    const unsigned wide = layerDiag.lightsWide.load(std::memory_order_relaxed);
    const unsigned flashBatches = layerDiag.lightsFlashBatches.load(std::memory_order_relaxed);
    const unsigned targetW = layerDiag.lightsTargetW.load(std::memory_order_relaxed);
    const unsigned targetH = layerDiag.lightsTargetH.load(std::memory_order_relaxed);
    const float gpuMs = layerDiag.lightsGpuMs.load(std::memory_order_relaxed);

    char lines[6][96];
    bool muted[6] = {};
    int lineCount = 0;
    if (limit) std::snprintf(lines[lineCount], sizeof lines[0], "Active lights: %u / %u", count, limit);
    else std::snprintf(lines[lineCount], sizeof lines[0], "Active lights: %u", count);
    ++lineCount;

    std::snprintf(lines[lineCount], sizeof lines[0], "World: %u  M2: %u  Authored: %u", world, m2, authored);
    muted[lineCount++] = true;
    std::snprintf(lines[lineCount], sizeof lines[0], "Attached: %u  Particle: %u  Flash: %u", attached, particle, flash);
    muted[lineCount++] = true;
    if (nightOnly || pulsing || moonwell) {
        std::snprintf(lines[lineCount], sizeof lines[0], "Flags: Night %u  Pulse %u  Moonwell %u", nightOnly, pulsing, moonwell);
        muted[lineCount++] = true;
    }
    const int sepBefore = lineCount;
    std::snprintf(lines[lineCount], sizeof lines[0], "Batches: %u (wide %u, flash %u)", batches, wide, flashBatches);
    ++lineCount;
    if (gpuMs >= 0.f && targetW && targetH)
        std::snprintf(lines[lineCount], sizeof lines[0], "Lights GPU: %.2f ms  |  %ux%u", double(gpuMs), targetW, targetH);
    else if (gpuMs >= 0.f)
        std::snprintf(lines[lineCount], sizeof lines[0], "Lights GPU: %.2f ms", double(gpuMs));
    else if (targetW && targetH)
        std::snprintf(lines[lineCount], sizeof lines[0], "Lights GPU: n/a  |  %ux%u", targetW, targetH);
    else
        std::snprintf(lines[lineCount], sizeof lines[0], "Lights GPU: n/a");
    muted[lineCount++] = true;
    drawDebugHudCard(unit, lines, muted, lineCount, sepBefore);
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
    const double rawLightsMs = sample.familyGpuAvailable ? sample.effectsGpuByFamilyMs[unsigned(nlvk::Family::Lights)] : -1.0;
    layerDiag.lightsGpuMs.store(rawLightsMs >= 0.0 ? float(rawLightsMs) : -1.f, std::memory_order_relaxed);
    const double rawShadowsMs = sample.familyGpuAvailable ? sample.effectsGpuByFamilyMs[unsigned(nlvk::Family::Shadows)] : -1.0;
    layerDiag.shadowsDirGpuMs.store(rawShadowsMs >= 0.0 ? float(rawShadowsMs) : -1.f, std::memory_order_relaxed);
    if (layerDiag.debugApplied.load(std::memory_order_relaxed) == nlvk::ActiveShadowsView)
        layerDiag.shadowsPointGpuMs.store(hostPointShadowGpuMs(dev), std::memory_order_relaxed);
    const bool debugHud = layerDebugHudWanted();
    const bool foreground = GetForegroundWindow() == hwnd;
    if (!p.overlay && !p.tried && drawable) {
        const auto config = NorthlightOverlay::readPanelConfig(settingsRoot() / L"northlight-renderer.ini");
        const bool settingsInput=nlvk::panelWanted(config.enabled, layerSettings.service != nullptr);
        if (settingsInput||warmup||debugHud) {
            p.tried = true;
            p.hwnd = hwnd;
            auto host = overlayHost(dev);
            host.unavailableReason = "Not active on the Vulkan layer yet.";
            host.diagnostics = &layerDiagnostics;
            host.lightEmitters = &layerLightEmitters;
            host.debugHudWanted = &layerDebugHudWanted;
            host.debugHud = &layerDebugHud;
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
        } else if (!p.loggedOff) {
            p.loggedOff = true;
            logf("OVERLAY panel off (SettingsOverlay=0 or no settings service)");
        }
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
    if (p.overlay && p.hwnd == hwnd && (p.overlay->visible()||warmup||debugHud)){
        if(layerSettings.service&&p.overlay->visible()){
            float peak=0.f;
            bool pq=false;
            {
                std::lock_guard<std::mutex> guard(dev->presentationLock);
                const auto& wsi=dev->hdrWsi;
                for(uint32_t i=0;i<info->swapchainCount;++i){
                    const auto it=wsi.swaps.find(info->pSwapchains[i]);
                    if(it==wsi.swaps.end()||it->second->images.empty())continue;
                    peak=it->second->peak;
                    pq=NorthlightVulkanHdr::packed(it->second->images.front().frame.world.colorFormat);
                    break;
                }
            }
            layerSettings.service->setHdrStatus(NorthlightSettings::vulkanHdrStatus(
                layerSettings.service->hdrValues(),peak,peak>0.f,pq));
        }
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
