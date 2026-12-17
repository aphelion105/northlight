#pragma once
#include <cmath>
#include <cstdint>

namespace water {
// All hosts use positive view distance. The native terrain shader raises
// visibility to the zone's density exponent before mixing in the fog colour.
struct SurfaceFog {
    float start = 0, end = 0, power = 0;
    std::uint32_t color = 0; // Optional ARGB from a later terrain observation.

    bool valid() const {
        return std::isfinite(start) && std::isfinite(end) && end > start &&
               power > 0 && power <= 64;
    }

    template<class Settings>
    void controls(const Settings& settings, float* row) const {
        const bool enabled = settings.waterAtmosphere == 2 && settings.waterGameFog && valid();
        row[0] = enabled ? 1.f : 0.f;
        row[1] = enabled ? power : 1.f;
        row[2] = enabled ? -1.f / (end - start) : 0.f;
        row[3] = enabled ? -end * row[2] : 1.f;
    }
};
}
