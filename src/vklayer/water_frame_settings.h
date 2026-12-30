#pragma once
// The water.ini settings of one frame, and the capture work they ask for.
#include <memory>
#include <string>
#include <string_view>
#include "shared_quality.h"
#include "../../tideglass/src/settings/config.h"
#include "../../tideglass/src/reflection/reflection_selection.h"

namespace nlvk {

inline SharedWater sharedWater(const Config& c) {
    SharedWater w;
    w.underwater = c.underwater;
    w.lava = c.lava;
    // The layer's host view is the visible scene. It has no host scenery to add.
    const auto reflection = water::SelectReflection(c);
    w.screenReflections = reflection.screen;
    w.reflectionScenery = reflection.producer == water::ReflectionProducer::Owned;
    w.reflectedActors = w.reflectionScenery && c.reflectionProducer == 3;
    w.underwaterScenery = c.underwaterScenery;
    w.enable = c.enable;
    w.surface = c.surface;
    w.slime = c.slime;
    w.ripples = c.ripples;
    w.puddles = c.puddles;
    return w;
}

struct WaterFrame {
    Config config;
    SharedWater shared;
};

// Written at startup and at present only. Readers hold the snapshot they were given, never the store.
class WaterFrames {
public:
    const std::shared_ptr<const WaterFrame>& current() const { return frame; }
    // A file that can't be used keeps the last good values.
    void load(const std::string& path) {
        file.Load(path);
        frame = std::make_shared<const WaterFrame>(WaterFrame{file.Get(), sharedWater(file.Get())});
    }
    // Takes the settings revision in use and the new one. Drafts only add a "+..." suffix and never touch the file.
    static bool fileChanged(std::string_view applied, std::string_view next) {
        return applied.substr(0, applied.find('+')) != next.substr(0, next.find('+'));
    }
    // Returns whether the file was read.
    bool update(const std::string& path, const std::string& applied, const std::string& next) {
        if (!fileChanged(applied, next)) return false;
        load(path);
        return true;
    }

private:
    ConfigFile file;
    std::shared_ptr<const WaterFrame> frame = std::make_shared<const WaterFrame>();
};

// What device creation has to prepare. Pipelines are only seen once, so this can't follow the settings later.
struct CaptureCapability {
    bool water = false, actorMirror = false;
};
inline CaptureCapability captureCapability(const AoSettings& s, Evidence evidence, bool spellFog) {
    const bool tideglass = familyOn(Family::Tideglass, evidence);
    return {tideglass || s.wantsWaterScene() || spellFog, tideglass || s.tideglassActorMirror || s.tideglassSlime};
}

// What the recordings capture right now.
struct CaptureDemand {
    bool waterScene = false, waterJournal = false, actorMirror = false;
    uint32_t hiddenClasses = 0;   // draw classes left out of the frame
};
inline CaptureDemand captureDemand(const AoSettings& s, bool spellFog) {
    CaptureDemand d;
    d.waterScene = s.wantsWaterScene();
    d.waterJournal = d.waterScene || spellFog;
    d.actorMirror = s.tideglassActorMirror || s.tideglassSlime;
    d.hiddenClasses = s.hideClasses;
    // The client's wading rings belong to its own water surface.
    if (s.tideglassSurface) d.hiddenClasses |= drawClassBit(DrawClass::Ripples);
    return d;
}

} // namespace nlvk
