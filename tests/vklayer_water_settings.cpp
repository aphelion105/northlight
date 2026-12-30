// water.ini snapshots and capture demand of the Vulkan layer (src/vklayer/water_frame_settings.h).
#include <cstdio>
#include <fstream>
#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include "../src/vklayer/water_frame_settings.h"
#include "../src/vklayer/slime_region.h"
#include "../tideglass/src/reflection/reflection_extent.h"

using nlvk::AoSettings;
using nlvk::Evidence;
using nlvk::Family;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static void write(const std::string& path, const char* keys) {
    std::ofstream(path, std::ios::trunc) << "[Water]\n" << keys;
}

namespace NorthlightCelestialProfiles {
struct Table {
    int id = 0;
    inline static bool failCopy = false;
    Table() = default;
    Table(const Table& other) : id(other.id) { if (failCopy) throw std::bad_alloc(); }
};
}

namespace publication {
using Table = NorthlightCelestialProfiles::Table;
struct Runtime {
    NorthlightQuality::Settings quality;
    std::array<float, 1> hdr{};
    Table celestial;
};
struct Update { std::string revision; std::shared_ptr<const Runtime> runtime; bool preview; };
struct Service {
    mutable std::mutex mutex;
    std::shared_ptr<const Update> update;
    std::shared_ptr<const Runtime> active;
    struct Revision : std::string {
        bool fail = false;
        void operator=(const std::string& s) { if (fail) throw std::bad_alloc(); assign(s); }
    } activeRevision;
#include "vklayer_settings_ack.inl"
};
struct {
    std::shared_ptr<Service> service = std::make_shared<Service>();
    std::string revision;
    NorthlightQuality::Settings quality;
    std::array<float, 1> hdr{};
    std::shared_ptr<const Table> celestial;
    std::shared_ptr<const NorthlightHeat::Models> shimmerModels;
    Evidence evidence{};
    nlvk::WaterFrames water;
} layerSettings;
namespace NorthlightDiagnostics {
bool enabled = false;
void configure(bool value) { enabled = value; }
}
std::string file;
bool failPath = false;
std::string waterSettingsPath() { if (failPath) throw std::bad_alloc(); return file; }
void logf(const char*, const char*) {}
#include "vklayer_settings_poll.inl"

void check(const std::string& path) {
    file = path;
    auto& L = layerSettings;
    auto& service = *L.service;
    const auto queue = [&](const char* revision, int id, bool preview = false) {
        auto runtime = std::make_shared<Runtime>();
        runtime->quality.diagnostics = id % 2;
        runtime->hdr[0] = float(id);
        runtime->celestial.id = id;
        service.update = std::make_shared<Update>(Update{revision, runtime, preview});
    };
    write(path, "WaveStrength=1\n");
    queue("a", 1);
    CHECK(layerSettingsPoll());
    const auto first = service.active;
    const auto water = L.water.current();
    AoSettings held;
    applyLayerSettings(held);
    const auto unchanged = [&] {
        CHECK(L.quality.diagnostics == 1 && NorthlightDiagnostics::enabled && L.hdr[0] == 1);
        CHECK(L.celestial->id == 1 && L.water.current() == water && L.revision == "a");
        CHECK(service.active == first && service.activeRevision == "a");
    };
    write(path, "WaveStrength=2\n");
    queue("b", 2);
    Table::failCopy = true;
    failPath = true;
    CHECK(!layerSettingsPoll());
    unchanged();
    Table::failCopy = false;
    CHECK(!layerSettingsPoll());
    unchanged();
    failPath = false;
    service.activeRevision.fail = true;
    CHECK(!layerSettingsPoll());
    unchanged();
    service.activeRevision.fail = false;
    Table::failCopy = true;
    CHECK(layerSettingsPoll());
    CHECK(L.celestial.get() == &service.update->runtime->celestial && L.hdr[0] == 2);
    CHECK(L.water.current()->config.waveStrength == 2 && service.activeRevision == "b");
    CHECK(!L.quality.diagnostics && !NorthlightDiagnostics::enabled && !layerSettingsPoll());
    const auto saved = L.water.current();
    queue("b+preview1", 3, true);
    failPath = true;
    CHECK(layerSettingsPoll());
    CHECK(service.activeRevision == "b" && L.celestial->id == 3 && L.water.current() == saved);
    AoSettings next;
    applyLayerSettings(next);
    CHECK(next.celestial->id == 3 && next.water == saved);
    CHECK(held.celestial->id == 1 && held.water == water);
    failPath = false;
    Table::failCopy = false;
}
}

static void snapshots(const std::string& path) {
    nlvk::WaterFrames frames;
    CHECK(frames.current() && frames.current()->shared.lava);

    write(path, "WaveStrength=2\nLava=0\nSlime=0\nRipples=0\nPuddles=0.5\nUnderwaterVisibility=80\n");
    frames.load(path);
    const auto startup = frames.current();
    CHECK(startup->config.waveStrength == 2.f && startup->config.underwaterVisibility == 80.f);
    CHECK(!startup->shared.lava && !startup->shared.slime && !startup->shared.ripples && startup->shared.puddles == .5f);
    CHECK(startup->shared.enable && startup->shared.surface);

    // A save publishes a new snapshot. The frame that holds the old one keeps its values.
    write(path, "WaveStrength=3\nLava=1\n");
    CHECK(frames.update(path, "a", "b"));
    const auto saved = frames.current();
    CHECK(saved != startup && saved->config.waveStrength == 3.f && saved->shared.lava);
    CHECK(startup->config.waveStrength == 2.f && !startup->shared.lava);

    // Drafts change the revision's suffix but not the files.
    write(path, "WaveStrength=1\n");
    CHECK(!frames.update(path, "b", "b+preview1"));
    CHECK(!frames.update(path, "b+preview1", "b+display:sdr"));
    CHECK(!frames.update(path, "b+display:sdr", "b"));
    CHECK(frames.current() == saved);
    // A draft can replace a save that was never applied.
    CHECK(frames.update(path, "b", "c+preview2"));
    CHECK(frames.current()->config.waveStrength == 1.f);

    // A file that can't be used keeps the last good values.
    write(path, "WaveStrength=broken\nLava=0\n");
    CHECK(frames.update(path, "c", "d"));
    CHECK(frames.current()->config.waveStrength == 1.f && frames.current()->shared.lava);
    std::remove(path.c_str());
    CHECK(frames.update(path, "d", "e"));
    CHECK(frames.current()->config.waveStrength == 1.f && frames.current()->shared.lava);
    write(path, "WaveStrength=2.5\n");
    CHECK(frames.update(path, "e", "f"));
    CHECK(frames.current()->config.waveStrength == 2.5f);
}

static AoSettings settingsOf(const nlvk::SharedWater& water, Evidence evidence, unsigned effects = 1,
                             NorthlightQuality::Preset preset = NorthlightQuality::Preset::Quality) {
    NorthlightQuality::Settings q{};
    q.effects = effects;
    q.preset = preset;
    AoSettings s;
    nlvk::applySharedQuality(s, q, water, evidence);
    return s;
}

static void independentWork() {
    const Evidence tideglass{1u << unsigned(Family::Tideglass)};
    const auto all = settingsOf({}, tideglass);
    CHECK(all.tideglassSurface && all.tideglassSlime && all.tideglassMagma && all.tideglassUnderwater);
    CHECK(all.tideglassReflections && all.tideglassRipples && all.tideglassWakes && all.tideglassGround && all.tideglassWetness);

    nlvk::SharedWater w;
    w.surface = false;
    auto s = settingsOf(w, tideglass);
    CHECK(!s.tideglassSurface && s.tideglassWakes && !s.tideglassReflections && !s.tideglassStaticMirror && !s.tideglassActorMirror);
    CHECK(s.tideglassSlime && s.tideglassMagma && s.tideglassUnderwater && s.tideglassRipples && s.tideglassGround);
    w = {};
    w.slime = false;
    s = settingsOf(w, tideglass);
    CHECK(!s.tideglassSlime && s.tideglassSurface && s.tideglassMagma && s.tideglassReflections);
    CHECK(!s.tideglassSlimeReflections && !s.tideglassSlimeMirror);
    w = {};
    w.surface = w.lava = false;
    s = settingsOf(w, tideglass);
    CHECK(s.tideglassSlimeReflections && s.tideglassSlimeMirror && s.wantsStaticMirror());
    CHECK(!s.wantsMagmaReceiver() && s.wantsMagmaShaders() && s.wantsLiquidSurface());
    w.reflectionScenery = false;
    s = settingsOf(w, tideglass);
    CHECK(s.tideglassSlimeReflections && !s.tideglassSlimeMirror && !s.wantsStaticMirror());
    w.screenReflections = false;
    CHECK(!settingsOf(w, tideglass).tideglassSlimeReflections);
    // The view from below stands on its own, and slime brings its own.
    w = {};
    w.surface = w.lava = w.slime = false;
    s = settingsOf(w, tideglass);
    CHECK(s.tideglassUnderwater && s.tideglassUnderwaterScenery && s.wantsStaticMirror() && s.wantsWaterScene() && !s.wantsLiquidSurface());
    w.reflectedActors = false;
    CHECK(!settingsOf(w, tideglass).tideglassUnderwaterScenery);
    w.reflectedActors = true;
    w.underwater = false;
    s = settingsOf(w, tideglass);
    CHECK(!s.tideglassUnderwaterScenery && !s.tideglassWakes && !s.wantsWaterScene());
    w.slime = true;
    CHECK(settingsOf(w, tideglass).tideglassUnderwaterScenery);
    w.underwaterScenery = false;
    CHECK(!settingsOf(w, tideglass).tideglassUnderwaterScenery);
    w = {};
    w.ripples = false;
    s = settingsOf(w, tideglass);
    CHECK(!s.tideglassRipples && s.tideglassWakes && s.tideglassSurface);
    w = {};
    w.puddles = 0;
    s = settingsOf(w, tideglass);
    CHECK(!s.tideglassGround && s.tideglassWetness && s.tideglassSurface && s.tideglassRipples);
    // The ground gets wet without any liquid in view, and that needs no copy of the scene.
    w.surface = w.lava = w.slime = w.underwater = false;
    s = settingsOf(w, tideglass);
    CHECK(s.tideglassWetness && !s.wantsWaterScene());
    w = {};
    w.enable = false;
    s = settingsOf(w, tideglass);
    CHECK(!s.tideglassSurface && !s.tideglassSlime && !s.wantsMagmaReceiver() && !s.tideglassUnderwater);
    CHECK(!s.tideglassReflections && !s.tideglassActorMirror && !s.tideglassRipples && !s.tideglassWakes && !s.tideglassGround && !s.tideglassWetness);
}

static void reflectionSources() {
    using water::ReflectionProducer;
    const Evidence tideglass{1u << unsigned(Family::Tideglass)};
    for (int producer = 0; producer <= 3; ++producer) for (const bool scenery : {false, true}) for (const bool screen : {false, true}) {
        Config c;
        c.reflectionProducer = producer;
        c.reflectionScenery = scenery;
        c.screenReflections = screen;
        const auto choice = water::SelectReflection(c);
        const bool owned = screen && (producer == 1 || (producer == 3 && scenery));
        CHECK((choice.producer == ReflectionProducer::Owned) == owned);
        CHECK((choice.producer == ReflectionProducer::HostView) == (producer == 0));
        CHECK(choice.screen == (owned || (producer == 0 && screen)));
        CHECK(choice.scenery == (owned || (producer == 0 && screen && scenery)));

        // Owned geometry that can't be had leaves the sky. Other choices don't depend on it.
        const auto failed = water::ResolveReflection(choice, false);
        CHECK(owned ? failed.producer == ReflectionProducer::Sky && !failed.screen && !failed.scenery
                    : failed.producer == choice.producer && failed.screen == choice.screen && failed.scenery == choice.scenery);
        const auto ready = water::ResolveReflection(choice, true);
        CHECK(ready.producer == choice.producer && ready.screen == choice.screen && ready.scenery == choice.scenery);
        const auto host = water::ResolveReflection(choice, false, true);
        CHECK(!owned || (host.producer == ReflectionProducer::HostView && host.screen && !host.scenery));

        const auto s = settingsOf(nlvk::sharedWater(c), tideglass);
        CHECK(s.tideglassSurface && s.tideglassReflections == choice.screen);
        CHECK(s.tideglassStaticMirror == owned);
        CHECK(s.tideglassActorMirror == (owned && producer == 3));
    }
}

static void reflectionExtents(const std::string& path) {
    using water::ReflectionDistance;
    CHECK(water::ReflectionReach(ReflectionDistance::Short) == 480.f);
    CHECK(water::ReflectionReach(ReflectionDistance::Standard) == 528.f);
    CHECK(water::ReflectionReach(ReflectionDistance::Far) == 816.f);

    CHECK(water::ReflectionExtent(1920, 100) == 1920 && water::ReflectionExtent(1919, 100) == 1919);
    CHECK(water::ReflectionExtent(1920, 75) == 1440 && water::ReflectionExtent(1919, 75) == 1440 && water::ReflectionExtent(1081, 75) == 811);
    CHECK(water::ReflectionExtent(1080, 50) == 540 && water::ReflectionExtent(1081, 50) == 541);
    for (const unsigned percent : {50u, 75u, 100u}) CHECK(water::ReflectionExtent(1, percent) == 1);

    // The old switch counts only while the new key is absent.
    const struct { const char* keys; ReflectionDistance distance; } files[] = {
        {"", ReflectionDistance::Standard}, {"ShortReflectionDistance=1\n", ReflectionDistance::Short},
        {"ShortReflectionDistance=2\n", ReflectionDistance::Short}, {"ShortReflectionDistance=1\nReflectionDistance=0\n", ReflectionDistance::Standard},
        {"ShortReflectionDistance=1\nReflectionDistance=2\n", ReflectionDistance::Far}, {"ReflectionDistance=1\n", ReflectionDistance::Short}};
    for (const auto& file : files) {
        nlvk::WaterFrames frames;
        write(path, file.keys);
        frames.load(path);
        CHECK(frames.current()->config.reflectionDistance == file.distance);
    }

    // Water seen at a glancing angle still mirrors the scenery at zero strength, so the passes stay on.
    Config still;
    still.reflection = 0;
    CHECK(settingsOf(nlvk::sharedWater(still), Evidence{1u << unsigned(Family::Tideglass)}).tideglassReflections);
}

static bool anyDemand(const nlvk::CaptureDemand& d) { return d.waterScene || d.waterJournal || d.actorMirror; }

static void demand() {
    using NorthlightQuality::Preset;
    const Evidence none{}, fog{1u << unsigned(Family::Fog)}, tideglass{1u << unsigned(Family::Tideglass)};
    for (const auto evidence : {Evidence{0, tideglass.families}, Evidence{fog.families, tideglass.families}}) {   // Tideglass withheld
        const auto s = settingsOf({}, evidence);
        CHECK(!anyDemand(nlvk::captureDemand(s, false)));
        const auto ready = nlvk::captureCapability(s, evidence, false);
        CHECK(!ready.water && !ready.actorMirror);
        // Spell fog keeps its own claim on the journal.
        CHECK(nlvk::captureCapability(s, evidence, true).water);
        const auto spell = nlvk::captureDemand(s, true);
        CHECK(spell.waterJournal && !spell.waterScene && !spell.actorMirror);
    }
    for (const auto evidence : {none, fog, tideglass, Evidence::all()}) {
        for (const auto preset : {Preset::Performance, Preset::Balanced, Preset::Quality}) {
            const auto d = nlvk::captureDemand(settingsOf({}, evidence, 1, preset), false);
            CHECK(d.waterScene && d.waterJournal && d.actorMirror);
        }
        // Everything off at startup: no work, but a later save must be able to turn it on.
        nlvk::SharedWater dry;
        dry.surface = dry.lava = dry.slime = dry.underwater = false;
        for (const auto& s : {settingsOf(dry, evidence), settingsOf({}, evidence, 0)}) {
            CHECK(!anyDemand(nlvk::captureDemand(s, false)));
            const auto ready = nlvk::captureCapability(s, evidence, false);
            CHECK(ready.water && ready.actorMirror);
        }
        nlvk::SharedWater belowOnly = dry;
        belowOnly.underwater = true;
        const auto below = nlvk::captureDemand(settingsOf(belowOnly, evidence), false);
        CHECK(below.waterScene && below.waterJournal && !below.actorMirror);
        nlvk::SharedWater lavaOnly;
        lavaOnly.surface = lavaOnly.slime = false;
        const auto lava = nlvk::captureDemand(settingsOf(lavaOnly, evidence), false);
        CHECK(lava.waterScene && lava.waterJournal && !lava.actorMirror);
        nlvk::SharedWater slimeOnly;
        slimeOnly.surface = slimeOnly.lava = false;
        const auto slime = nlvk::captureDemand(settingsOf(slimeOnly, evidence), false);
        CHECK(slime.waterScene && slime.waterJournal && slime.actorMirror);
        const auto fogOnly = nlvk::captureDemand(settingsOf(dry, evidence), true);
        CHECK(!fogOnly.waterScene && fogOnly.waterJournal && !fogOnly.actorMirror);
    }
}

static void nativeRipples() {
    const auto evidence = Evidence::all();
    const auto ripples = nlvk::drawClassBit(nlvk::DrawClass::Ripples), detail = nlvk::drawClassBit(nlvk::DrawClass::Detail);
    CHECK(nlvk::captureDemand(settingsOf({}, evidence), false).hiddenClasses == ripples);
    // Contact ripples can be off, and the game's rings still don't belong on Tideglass water.
    nlvk::SharedWater still;
    still.ripples = false;
    CHECK(nlvk::captureDemand(settingsOf(still, evidence), false).hiddenClasses == ripples);
    // Stock water keeps its rings.
    nlvk::SharedWater stock;
    stock.surface = false;
    CHECK(nlvk::captureDemand(settingsOf(stock, evidence), false).hiddenClasses == 0);
    CHECK(nlvk::captureDemand(settingsOf({}, evidence, 0), false).hiddenClasses == 0);
    CHECK(nlvk::captureDemand(settingsOf({}, Evidence{0, 1u << unsigned(Family::Tideglass)}), false).hiddenClasses == 0);
    auto diagnostic = settingsOf(stock, evidence);
    diagnostic.hideClasses = detail;
    CHECK(nlvk::captureDemand(diagnostic, false).hiddenClasses == detail);
    diagnostic.tideglassSurface = true;
    CHECK(nlvk::captureDemand(diagnostic, false).hiddenClasses == (detail | ripples));
}

static bool same(const nlvk::RegionalSlime& a, const nlvk::RegionalSlime& b) {
    return a.strength == b.strength && !std::memcmp(a.style.shallowColor, b.style.shallowColor, sizeof a.style.shallowColor) &&
           a.style.bodyGlow == b.style.bodyGlow;
}

static void slimeAreas(const std::string& path) {
    using nlvk::regionalSlime;
    std::ofstream(path, std::ios::trunc) << "[Water]\nRegionalSlimeStrength=0.8\n[RegionalSlime]\n10=0.6\n20=0.3\n";
    nlvk::WaterFrames frames;
    frames.load(path);
    auto config = frames.current()->config;
    CHECK(regionalSlime(config, {10, 20}).strength == .3f);      // the child area's own value
    CHECK(regionalSlime(config, {10, 21}).strength == .6f);      // from its zone
    CHECK(regionalSlime(config, {1497, 0}).strength == .8f);
    CHECK(regionalSlime(config, {11, 0}).strength == 0.f);
    CHECK(regionalSlime(config, {}).strength == 0.f);
    std::ofstream(path, std::ios::trunc) << "[Water]\nRegionalSlimeStrength=0.8\n[RegionalSlime]\nDefault=0.4\n10=1\n";
    CHECK(frames.update(path, "a", "b"));
    config = frames.current()->config;
    CHECK(regionalSlime(config, {11, 0}).strength == .4f && regionalSlime(config, {1497, 0}).strength == .4f);
    CHECK(regionalSlime(config, {}).strength == 0.f);
    CHECK(!same(regionalSlime(config, {10, 0}), regionalSlime(config, {11, 0})));

    nlvk::SlimeTransition region;
    const auto from = regionalSlime(config, {11, 0}), to = regionalSlime(config, {10, 0});
    CHECK(same(region.update(config, "Azeroth", {11, 0}, 100), from));
    CHECK(same(region.update(config, "Azeroth", {10, 0}, 100.5), from));
    float last = from.strength;
    for (double clock = 100.75; clock < 102.5; clock += .25) {
        const float now = region.update(config, "Azeroth", {10, 0}, clock).strength;
        CHECK(now > last && now < to.strength && now - last < .2f);
        last = now;
    }
    // Turning back halfway starts from what is on screen.
    CHECK(region.update(config, "Azeroth", {11, 0}, 102.25).strength >= last - .001f);
    for (double clock = 102.5; clock < 104.5; clock += .25) region.update(config, "Azeroth", {11, 0}, clock);
    CHECK(same(region.update(config, "Azeroth", {11, 0}, 104.5), from));

    auto edited = config;
    edited.slimeRegions.reset();
    CHECK(region.update(edited, "Azeroth", {11, 0}, 104.6).strength == 0.f);
    CHECK(same(region.update(config, "Northrend", {10, 0}, 104.7), to));
    CHECK(same(region.update(config, "Northrend", {11, 0}, 110), from));
    CHECK(same(region.update(config, "Northrend", {10, 0}, 5), to));
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    publication::check(argv[1]);
    snapshots(argv[1]);
    independentWork();
    reflectionSources();
    reflectionExtents(argv[1]);
    demand();
    nativeRipples();
    slimeAreas(argv[1]);
    std::printf(failures ? "vklayer water settings: %d failure(s)\n" : "vklayer water settings: all checks passed\n", failures);
    return failures ? 1 : 0;
}
