#pragma once
// Types and overrides for lights that move with a character: torches, lanterns and other model lights outside the world cache.
// Portable; no Win32/Vulkan/ImGui dependencies.
#include "equipment_lights.h"
#include "light_emitter_overrides.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace NorthlightLightOverrides {
inline constexpr char CarriedPrefix[] = "carried:";
inline constexpr size_t MaxCarriedTypes = 256;

// The game's light data names no model, so a carried light's type is its colour and falloff.
struct CarriedType {
    std::string id;
    NorthlightEquipmentLights::Native look; // colour with a peak of 1, and the falloff denominator
    float intensity = 0.f;                  // the brightest this type has been, so flicker survives an edit
};

struct CarriedLight {
    NorthlightLocalLights::Light light; // before overrides
    std::string typeId;
};

namespace detail {
inline unsigned hueByte(float value) { return unsigned(std::lround(std::clamp(value, 0.f, 1.f) * 255.f)); }

inline bool parseCarriedId(const std::string& id, NorthlightEquipmentLights::Native& look) {
    const size_t prefix = sizeof CarriedPrefix - 1;
    if (id.compare(0, prefix, CarriedPrefix) || id.size() < prefix + 7 || id[prefix + 6] != ':') return false;
    uint64_t rgb = 0;
    if (!parseSourceId("0x" + id.substr(prefix, 6), rgb)) return false;
    look = {};
    for (unsigned k = 0; k < 3; ++k) look.color[k] = float((rgb >> (16 - 8 * k)) & 255) / 255.f;
    if (std::max({look.color[0], look.color[1], look.color[2]}) < 1.f) return false;
    const char* at = id.c_str() + prefix + 7;
    for (unsigned k = 0; k < 3; ++k) {
        char* end = nullptr;
        look.attenuation[k] = std::strtof(at, &end);
        if (end == at || *end != (k < 2 ? ',' : '\0') || !std::isfinite(look.attenuation[k]) ||
            look.attenuation[k] < 0.f || look.attenuation[k] > 10000.f)
            return false;
        at = end + 1;
    }
    return true;
}
} // namespace detail

struct CarriedTypes {
    std::vector<CarriedType> known;

    // Null when the light has no colour or the list is full.
    const CarriedType* of(const NorthlightEquipmentLights::Native& light, const Store& store) {
        const float peak = std::max({light.color[0], light.color[1], light.color[2]});
        if (!(peak > 0.f)) return nullptr;
        addSaved(store);
        CarriedType* best = nullptr;
        float bestDistance = INFINITY;
        for (auto& type : known) {
            if (!matches(type, light)) continue;
            float distance = 0.f;
            for (unsigned k = 0; k < 3; ++k) {
                const float d = light.color[k] / peak - type.look.color[k];
                distance += d * d;
            }
            if (distance < bestDistance) { best = &type; bestDistance = distance; }
        }
        if (!best) {
            if (known.size() >= MaxCarriedTypes) return nullptr;
            CarriedType type;
            unsigned rgb[3];
            for (unsigned k = 0; k < 3; ++k) {
                rgb[k] = detail::hueByte(light.color[k] / peak);
                type.look.color[k] = float(rgb[k]) / 255.f;
                type.look.attenuation[k] = light.attenuation[k];
            }
            char id[96];
            std::snprintf(id, sizeof id, "%s%02x%02x%02x:%.6g,%.6g,%.6g", CarriedPrefix, rgb[0], rgb[1], rgb[2],
                          double(light.attenuation[0]), double(light.attenuation[1]), double(light.attenuation[2]));
            type.id = id;
            known.push_back(std::move(type));
            best = &known.back();
        }
        best->intensity = std::max(best->intensity, baseIntensity(NorthlightEquipmentLights::light(light, 0, 1.f)));
        return best;
    }

private:
    uint64_t revision_ = UINT64_MAX;

    static bool matches(const CarriedType& type, const NorthlightEquipmentLights::Native& light) {
        return NorthlightEquipmentLights::sameAttenuation(type.look, light.attenuation) &&
               NorthlightEquipmentLights::hueClose(type.look.color, light.color);
    }

    // A saved type replaces one that was only seen this session, or its edit could miss the light it was made for.
    void addSaved(const Store& store) {
        if (revision_ == store.revision) return;
        revision_ = store.revision;
        for (auto it = store.byType.lower_bound(CarriedPrefix); it != store.byType.end(); ++it) {
            CarriedType saved;
            saved.id = it->first;
            if (saved.id.compare(0, sizeof CarriedPrefix - 1, CarriedPrefix)) break;
            if (!detail::parseCarriedId(saved.id, saved.look) ||
                std::any_of(known.begin(), known.end(), [&](const CarriedType& type) { return type.id == saved.id; }))
                continue;
            known.erase(std::remove_if(known.begin(), known.end(), [&](const CarriedType& type) {
                return matches(type, saved.look) && !store.byType.count(type.id);
            }), known.end());
            known.push_back(std::move(saved));
        }
    }
};

inline std::string carriedName(const CarriedType& type) {
    const float* c = type.look.color;
    const float high = std::max({c[0], c[1], c[2]}), low = std::min({c[0], c[1], c[2]}), range = high - low;
    const char* colour = "white";
    if (range > .12f) {
        float hue = c[0] == high ? (c[1] - c[2]) / range : c[1] == high ? 2.f + (c[2] - c[0]) / range : 4.f + (c[0] - c[1]) / range;
        hue = hue < 0.f ? hue * 60.f + 360.f : hue * 60.f;
        colour = hue < 15.f || hue >= 345.f ? "red" : hue < 45.f ? "orange" : hue < 70.f ? "yellow" : hue < 165.f ? "green" :
                 hue < 200.f ? "cyan" : hue < 260.f ? "blue" : hue < 300.f ? "purple" : "pink";
    }
    char name[64];
    std::snprintf(name, sizeof name, "Carried light, %s #%02X%02X%02X", colour, detail::hueByte(c[0]), detail::hueByte(c[1]), detail::hueByte(c[2]));
    return name;
}

// Edits `light`, made from `source`, with the override of its type. Returns the type.
inline const CarriedType* editCarried(NorthlightLocalLights::Light& light, const NorthlightEquipmentLights::Native& source,
                                      CarriedTypes& types, const Store& store) {
    const CarriedType* type = types.of(source, store);
    if (!type) return nullptr;
    const auto it = store.byType.find(type->id);
    if (it == store.byType.end()) return type;
    Override edit = it->second;
    if (edit.hasIntensity) {
        const float scale = type->intensity > 1e-6f ? clampIntensity(edit.intensity) / type->intensity : 0.f;
        for (float& c : light.diffuse) c *= scale;
        edit.hasIntensity = false;
    }
    Store::applyOne(light, edit);
    return type;
}

struct CarriedLights {
    CarriedTypes types;
    std::vector<CarriedLight> live;

    // Lists and edits the lights the tracker just published.
    void apply(NorthlightEquipmentLights::Tracker& equipment, const Store& store) {
        live.clear();
        for (unsigned i = 0, at = 0; i < equipment.count; ++i) {
            const auto& entry = equipment.entries[i];
            if (!entry.published) continue;
            auto& light = equipment.output[at++];
            auto base = NorthlightEquipmentLights::light(entry.source, entry.id, 1.f);
            std::copy_n(light.position, 3, base.position);
            if (const auto* type = editCarried(light, entry.source, types, store)) live.push_back({base, type->id});
        }
    }
};
} // namespace NorthlightLightOverrides
