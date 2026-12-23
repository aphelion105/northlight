#include "light_emitter_overrides.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace NorthlightLightOverrides;

int main(int argc, char** argv) {
    assert(argc == 2);
    const std::filesystem::path dir(argv[1]);

    // 1. Read FGM1 metadata written by Python world_lights_builder.write_metadata
    Metadata meta;
    assert(readMetadata((dir / "TestMap.fgm").string(), meta));
    assert(meta.types.size() == 3);
    assert(meta.records.size() == 3);

    uint64_t uid = 0;
    const TypeEntry* t1 = meta.find(0x1001ull, &uid);
    assert(t1 && t1->name == "stormwindstreetlamp01" && t1->category == 5 && isM2Category(t1->category) && uid == ((123ull << 32) | 42ull));
    const TypeEntry* t2 = meta.find(0x2002ull, &uid);
    assert(t2 && t2->name == "stormwind (window)" && t2->category == 3 && !isM2Category(t2->category) && uid == 77ull);
    const TypeEntry* t3 = meta.find(0x3003ull, &uid);
    assert(t3 && t3->name == "stormwind (lamp)" && t3->category == 2 && !isM2Category(t3->category) && uid == 99ull);
    assert(meta.find(0x9999ull) == nullptr);
    assert(modelKeyForType(t1->id).size() == 64);

    // Reject corrupt metadata files without overwriting existing metadata.
    Metadata badCopy = meta;
    {
        std::ofstream f(dir / "corrupt.fgm", std::ios::binary);
        f.write("BAD!", 4);
    }
    assert(!readMetadata((dir / "corrupt.fgm").string(), badCopy));
    assert(badCopy.records.size() == 3);

    // 2. Override resolution: type, instance, and per-field precedence
    Store store;
    Override lampType{};
    lampType.hasIntensity = true;
    lampType.intensity = 4.0f;
    lampType.hasDistance = true;
    lampType.distance = 20.0f;
    lampType.hasSkipOwnShadow = true;
    lampType.skipOwnShadow = true;
    store.setType(t1->id, lampType);

    Override windowType{};
    windowType.hasIntensity = true;
    windowType.intensity = 0.0f; // turn off
    store.setType(t2->id, windowType);

    Override lampInstance{};
    lampInstance.hasIntensity = true;
    lampInstance.intensity = 1.5f; // overrides type intensity, inherits type distance & skipOwnShadow
    store.setInstance(0x1001ull, lampInstance);

    Override resolved{};
    assert(store.resolve(0x1001ull, &meta, resolved));
    assert(resolved.hasSkipOwnShadow && resolved.skipOwnShadow);
    lampInstance.hasSkipOwnShadow = true;
    lampInstance.skipOwnShadow = false;
    store.setInstance(0x1001ull, lampInstance);
    assert(store.resolve(0x1001ull, &meta, resolved));
    assert(resolved.hasSkipOwnShadow && !resolved.skipOwnShadow);

    std::vector<NorthlightLocalLights::Light> base = {
        {{0, 0, 0}, {2.0f, 1.0f, 0.5f}, 1.0f, 10.0f, 0x1001ull, 3, NorthlightLocalLights::CastShadow},
        {{5, 0, 0}, {2.5f, 2.0f, 1.0f}, 1.0f, 12.0f, 0x2002ull, 3, NorthlightLocalLights::CastShadow | NorthlightLocalLights::NightOnly},
        {{10, 0, 0}, {2.5f, 1.5f, 0.5f}, 1.0f, 12.0f, 0x3003ull, 3, NorthlightLocalLights::CastShadow | NorthlightLocalLights::GlassEmitter},
    };
    std::vector<NorthlightLocalLights::Light> out;
    store.apply(base, &meta, out);
    assert(out.size() == 3);

    // Instance intensity (1.5) + type distance (20.0), preserving hue (2:1:0.5 -> 1.5:0.75:0.375)
    assert(std::fabs(out[0].diffuse[0] - 1.5f) < 1e-4f);
    assert(std::fabs(out[0].diffuse[1] - 0.75f) < 1e-4f);
    assert(std::fabs(out[0].diffuse[2] - 0.375f) < 1e-4f);
    assert(std::fabs(out[0].attenuationEnd - 20.0f) < 1e-4f);
    assert(std::fabs(out[0].attenuationStart - 2.0f) < 1e-4f);
    assert(NorthlightLocalLights::valid(out[0]));

    // Zero intensity turns the light off (diffuse=0 -> valid() is false)
    assert(out[1].diffuse[0] == 0.f && out[1].diffuse[1] == 0.f && out[1].diffuse[2] == 0.f);
    assert(!NorthlightLocalLights::valid(out[1]));

    // Unmodified light stays identical
    assert(out[2].diffuse[0] == base[2].diffuse[0] && out[2].attenuationEnd == base[2].attenuationEnd);

    // 3. JSON save & reload round-trip (including Windows backslash paths)
    const auto jsonPath = dir / "northlight-light-overrides.json";
    std::string err;
    assert(store.saveJson(jsonPath, &err));

    Store reloaded;
    assert(reloaded.loadJson(jsonPath, &err));
    assert(reloaded.byType.size() == 2);
    assert(reloaded.byInstance.size() == 1);
    assert(reloaded.byType.at(t1->id) == lampType);
    assert(reloaded.byType.at(t2->id) == windowType);
    assert(reloaded.byInstance.at(0x1001ull) == lampInstance);

    // Missing JSON file succeeds with empty store
    Store missing;
    assert(missing.loadJson(dir / "does-not-exist.json", &err));
    assert(missing.empty());

    // Malformed JSON fails without clobbering existing overrides
    const auto badJson = dir / "bad.json";
    {
        std::ofstream f(badJson);
        f << "{ \"version\": 99, \"types\": ";
    }
    assert(!reloaded.loadJson(badJson, &err));
    assert(reloaded.byType.size() == 2);

    std::printf("{\"fgm_roundtrip\":true,\"overrides_precedence\":true,\"json_roundtrip\":true}\n");
    return 0;
}
