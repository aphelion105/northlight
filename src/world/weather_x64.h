#pragma once
#include "../sky/weather_memory.h"

namespace NorthlightX64World {
inline bool plausibleStockWeatherPointer(uint64_t ptr) {
    return ptr >= 0x10000 && ptr <= UINT64_C(0x7fffffffffff) && !(ptr & 7);
}

// The caller verifies the slot and the field layout. Only inspect the
// precipitation pointers for presence, never follow them.
template<class Reader>
NorthlightWeatherMemory::Reading readWeatherObject(Reader&& get, uintptr_t address, uint64_t& object,
                                                   uintptr_t intensityField, uintptr_t emittersField) {
    const auto read = [&](uintptr_t at, auto& value) { return get(at, &value, sizeof value); };
    uint64_t afterWeather = 0;
    NorthlightWeatherMemory::Reading sample;
    if (!address || address > UINTPTR_MAX - sizeof object ||
        !intensityField || (intensityField & 3) || (emittersField & 7) ||
        emittersField > 0x10000 || intensityField >= emittersField ||
        !read(address, object) || !plausibleStockWeatherPointer(object)) return {};

    uint64_t precipitation[3]{}, afterPrecipitation[3]{};
    uint32_t raw = 0, afterRaw = 0;
    if (!read(object + intensityField, raw) || !read(object + emittersField, precipitation) ||
        !read(object + emittersField, afterPrecipitation) || !read(object + intensityField, afterRaw) ||
        raw != afterRaw || std::memcmp(precipitation, afterPrecipitation, sizeof precipitation) ||
        !read(address, afterWeather) || afterWeather != object) return {};
    std::memcpy(&sample.stormIntensity, &raw, sizeof raw);
    if (!(sample.stormIntensity >= 0.f && sample.stormIntensity <= 1.001f)) return {};
    for (unsigned slot = 0; slot < 3; ++slot) {
        if (!precipitation[slot]) continue;
        if (!plausibleStockWeatherPointer(precipitation[slot]) || sample.kind != NorthlightWeather::Kind::None) return {};
        sample.kind = NorthlightWeather::nativeKind(slot + 1);
    }
    if (sample.kind != NorthlightWeather::Kind::None) sample.intensity = NorthlightWeather::nativeIntensity(sample.stormIntensity);
    sample.valid = true;
    return sample;
}

template<class Reader, class Image>
NorthlightWeatherMemory::Reading readWorldWeather(Reader&& get, const Image& image) {
    const auto& layout = image.layout;
    if (!image.base || !layout.weather || layout.weather > UINTPTR_MAX - image.base ||
        !layout.weatherIntensity || !layout.weatherEmitters) return {};
    uint64_t object = 0;
    return readWeatherObject(get, image.base + layout.weather, object, layout.weatherIntensity, layout.weatherEmitters);
}
}
