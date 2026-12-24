#pragma once
// The slime style of the area the player is in. A new area eases in, so the pools never change colour at once.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include "../../tideglass/src/settings/config.h"

namespace nlvk {

struct SlimeArea {
    unsigned zone = 0, subzone = 0;   // AreaTable ids, 0 when unknown
    bool operator==(const SlimeArea& other) const { return zone == other.zone && subzone == other.subzone; }
};

struct RegionalSlime {
    LiquidStyle style{};
    float strength = 0;
};

inline RegionalSlime regionalSlime(const Config& config, SlimeArea area) {
    return {ConfigFile::SlimeStyle(config, area.zone, area.subzone), config.slimeStrengthFor(area.zone, area.subzone)};
}

class SlimeTransition {
public:
    static constexpr double Seconds = 2, Gap = 1;

    // Another map, or slime that wasn't drawn for a while, takes the new style at once.
    RegionalSlime update(const Config& config, const char* map, SlimeArea next, double clock) {
        const auto target = regionalSlime(config, next);
        if (!drawn || std::strcmp(name, map) || !(clock >= last && clock - last <= Gap)) {
            start = clock - Seconds;
            std::snprintf(name, sizeof name, "%s", map);
        } else if (!(next == area)) {
            from = shown;
            start = clock;
        }
        drawn = true;
        area = next;
        last = clock;
        const float t = float(std::clamp((clock - start) / Seconds, 0., 1.));
        shown = t < 1 ? mix(from, target, t * t * (3 - 2 * t)) : target;
        return shown;
    }

private:
    // Only what SlimeStyle changes per region. The rest follows the settings right away.
    static RegionalSlime mix(const RegionalSlime& a, const RegionalSlime& b, float t) {
        const auto ease = [t](float x, float y) { return x + (y - x) * t; };
        RegionalSlime out = b;
        for (int i = 0; i < 3; ++i) {
            out.style.shallowColor[i] = ease(a.style.shallowColor[i], b.style.shallowColor[i]);
            out.style.deepColor[i] = ease(a.style.deepColor[i], b.style.deepColor[i]);
            out.style.abyssColor[i] = ease(a.style.abyssColor[i], b.style.abyssColor[i]);
            out.style.foamColor[i] = ease(a.style.foamColor[i], b.style.foamColor[i]);
        }
        out.style.bodyGlow = ease(a.style.bodyGlow, b.style.bodyGlow);
        out.style.foamStrength = ease(a.style.foamStrength, b.style.foamStrength);
        out.strength = ease(a.strength, b.strength);
        return out;
    }

    RegionalSlime from, shown;
    SlimeArea area;
    char name[64] = {};
    double start = 0, last = 0;
    bool drawn = false;
};

} // namespace nlvk
