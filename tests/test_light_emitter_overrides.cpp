#include "carried_light_types.h"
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

    // 4. Carried lights: grouped by colour and falloff, edited per type
    using NorthlightEquipmentLights::Native;
    const Native torch{{1, 2, 3}, {2.f, 1.2f, .4f}, {0.f, .7f, .03f}};
    Native flicker = torch;
    for (float& c : flicker.color) c *= .2f;
    flicker.color[1] += .01f;
    const Native lantern{{4, 5, 6}, {.4f, .6f, 1.f}, {0.f, .7f, .03f}};
    Native wide = torch;
    wide.attenuation[1] = .2f;

    Store carriedStore;
    CarriedTypes types;
    const std::string torchId = types.of(torch, carriedStore)->id;
    assert(types.of(flicker, carriedStore)->id == torchId);
    assert(types.of(lantern, carriedStore)->id != torchId);
    assert(types.of(wide, carriedStore)->id != torchId);
    assert(types.known.size() == 3);
    assert(categoryName(CarriedCategory) == std::string("Carried light") && !isM2Category(CarriedCategory));
    assert(carriedName(*types.of(torch, carriedStore)) == "Carried light, orange #FF9933");
    assert(carriedName(*types.of(lantern, carriedStore)) == "Carried light, blue #6699FF");

    // An edit scales the whole type, so a flickering torch keeps flickering.
    const auto lit = NorthlightEquipmentLights::light(torch, 1, 1.f);
    const auto dim = NorthlightEquipmentLights::light(flicker, 2, 1.f);
    assert(baseIntensity(dim) < baseIntensity(lit));
    Override bright{};
    bright.hasIntensity = true;
    bright.intensity = 3.f;
    bright.hasDistance = true;
    bright.distance = 20.f;
    carriedStore.setType(torchId, bright);
    auto litEdit = lit, dimEdit = dim, otherEdit = NorthlightEquipmentLights::light(lantern, 3, 1.f);
    const auto otherBase = otherEdit;
    editCarried(litEdit, torch, types, carriedStore);
    editCarried(dimEdit, flicker, types, carriedStore);
    editCarried(otherEdit, lantern, types, carriedStore);
    assert(std::fabs(baseIntensity(litEdit) - 3.f) < 1e-4f && std::fabs(litEdit.attenuationEnd - 20.f) < 1e-4f);
    assert(std::fabs(baseIntensity(dimEdit) / baseIntensity(litEdit) - baseIntensity(dim) / baseIntensity(lit)) < 1e-4f);
    assert(baseIntensity(otherEdit) == baseIntensity(otherBase) && otherEdit.attenuationEnd == otherBase.attenuationEnd);

    // The saved type is found again in a later session, whichever frame of the flicker comes first.
    Store later;
    assert(later.parseJson(carriedStore.toJson(), &err));
    CarriedTypes laterTypes;
    assert(laterTypes.of(flicker, later)->id == torchId);
    // Loading it after the light was seen drops the name the light had until then.
    CarriedTypes earlyTypes;
    assert(earlyTypes.of(flicker, Store{})->id != torchId);
    assert(earlyTypes.of(flicker, later)->id == torchId && earlyTypes.known.size() == 1);
    // Damaged names in the file are ignored.
    Store damaged;
    for (const char* id : {"carried:", "carried:ff9933", "carried:zz9933:0,0.7,0.03", "carried:000000:0,0.7,0.03", "carried:ff9933:0,nan,1"})
        damaged.setType(id, bright);
    CarriedTypes damagedTypes;
    assert(damagedTypes.of(torch, damaged)->id == torchId && damagedTypes.known.size() == 1);

    std::printf("{\"fgm_roundtrip\":true,\"overrides_precedence\":true,\"json_roundtrip\":true,\"carried_types\":true}\n");
    return 0;
}
