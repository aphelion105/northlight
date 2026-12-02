#pragma once

#include "stock_renderer_frame_x64.h"
#include "../sky/weather_state.h"

namespace NorthlightX64World {

inline constexpr uintptr_t StockWeatherSlot = 0x1e4f510, StockWeatherUpdateTick = 0x1e4e428;
inline constexpr uintptr_t StockStormIntensity = 0x08, StockRainPointer = 0x140;
inline constexpr StockCodeProof StockPrecipitationProofs[] = {
    {0x831370, 48, UINT64_C(0x3a2b51c705510e38)}, // Weather::GetType tests rain, snow, and sand pointers.
    {0x8731ad, 12, UINT64_C(0xeff386b40e384673)}, // World update loads the weather slot and calls Weather::Update.
    {0x903e74, 22, UINT64_C(0x0ae31104eea83037)}, // World scene uses the same slot for weather bounds.
    {0x831d0c, 25, UINT64_C(0x43b5106c7f256cfc)}, // Store the storm level, subtract 0.25, and scale by 4/3.
    {0x82f5ab, 14, UINT64_C(0x828e8cbd35a14967)}, // FrameTime::Update publishes the game clock.
};

struct StockPrecipitationSource {
    StockRendererFrame frame;
    uintptr_t mapLoaded = 0, worldFrame = 0, worldFrameType = 0;
};

template<class Reader>
StockPrecipitationSource verifyStockPrecipitation(Reader&& get, uintptr_t base, ImageRange text, ImageRange data,
                                                 ImageRange readOnly, const Layout& world) {
    const auto frame = verifyStockRendererFrame(get, base, text, data);
    constexpr uintptr_t quarter = 0xd597c4, fourThirds = 0xd93ea0;
    uint32_t first = 0, second = 0;
    if (!frame.base || base > UINTPTR_MAX - StockWeatherSlot - sizeof(uint64_t) ||
        !data.contains(StockWeatherSlot, sizeof(uint64_t)) || !data.contains(StockWeatherUpdateTick, sizeof(uint32_t)) ||
        !data.contains(world.mapLoaded, sizeof(uint32_t)) || !data.contains(world.worldFrame, sizeof(uint64_t)) ||
        !readOnly.contains(world.worldFrameVtable, sizeof(uint64_t)) || world.worldFrameVtable > UINTPTR_MAX - base ||
        !readOnly.contains(quarter, sizeof first) || !readOnly.contains(fourThirds, sizeof second) ||
        !verifyStockCode(get, base, text, StockPrecipitationProofs) ||
        !get(base + quarter, &first, sizeof first) || !get(base + fourThirds, &second, sizeof second) ||
        first != UINT32_C(0x3e800000) || second != UINT32_C(0x3faaaaab)) return {};
    return {frame, base + world.mapLoaded, base + world.worldFrame, base + world.worldFrameVtable};
}

struct StockPrecipitationSample {
    uint64_t frameSerial = 0;
    uint32_t updateTick = 0;
    uint64_t worldFrame = 0, weather = 0;
    NorthlightWeather::Kind kind = NorthlightWeather::Kind::None;
    float rawIntensity = 0, intensity = 0;
};

enum class StockPrecipitationStatus { Ready, Image, Frame, Tick, TickChanged, World, Weather };

inline bool plausibleStockWeatherPointer(uint64_t ptr) {
    return ptr >= 0x10000 && ptr <= UINT64_C(0x7fffffffffff) && !(ptr & 7);
}

template<class Reader>
StockPrecipitationStatus probeStockPrecipitation(Reader&& get, const StockPrecipitationSource& source,
                                                 StockPrecipitationSample& out) {
    using Status = StockPrecipitationStatus;
    const uintptr_t base = source.frame.base;
    if (!base) return Status::Image;
    const auto read = [&](uintptr_t at, auto& value) { return get(at, &value, sizeof value); };
    StockPrecipitationSample sample;
    uint64_t worldType = 0, afterWeather = 0, afterWorld = 0, afterFrame = 0;
    uint32_t mapLoaded = 0, afterTick = 0;
    if (!readStockRendererFrame(get, source.frame, sample.frameSerial)) return Status::Frame;
    if (!read(base + StockWeatherUpdateTick, sample.updateTick) || !sample.updateTick) return Status::Tick;
    if (!read(source.mapLoaded, mapLoaded) || mapLoaded != 1 ||
        !read(source.worldFrame, sample.worldFrame) || !plausibleStockWeatherPointer(sample.worldFrame) ||
        !read(sample.worldFrame, worldType) || worldType != source.worldFrameType) return Status::World;
    if (!read(base + StockWeatherSlot, sample.weather) || !plausibleStockWeatherPointer(sample.weather)) return Status::Weather;

    uint64_t precipitation[3]{}, afterPrecipitation[3]{};
    uint32_t raw = 0, afterRaw = 0;
    if (!read(sample.weather + StockStormIntensity, raw) || !read(sample.weather + StockRainPointer, precipitation) ||
        !read(sample.weather + StockRainPointer, afterPrecipitation) || !read(sample.weather + StockStormIntensity, afterRaw) ||
        raw != afterRaw || std::memcmp(precipitation, afterPrecipitation, sizeof precipitation) ||
        !read(base + StockWeatherSlot, afterWeather) || afterWeather != sample.weather) return Status::Weather;
    if (!read(source.worldFrame, afterWorld) || afterWorld != sample.worldFrame ||
        !read(source.mapLoaded, mapLoaded) || mapLoaded != 1) return Status::World;
    if (!read(base + StockWeatherUpdateTick, afterTick)) return Status::Tick;
    if (afterTick != sample.updateTick) return Status::TickChanged;
    if (!readStockRendererFrame(get, source.frame, afterFrame) || afterFrame != sample.frameSerial) return Status::Frame;

    std::memcpy(&sample.rawIntensity, &raw, sizeof raw);
    if (!(sample.rawIntensity >= 0.f && sample.rawIntensity <= 1.001f)) return Status::Weather;
    for (unsigned slot = 0; slot < 3; ++slot) {
        if (!precipitation[slot]) continue;
        if (!plausibleStockWeatherPointer(precipitation[slot]) || sample.kind != NorthlightWeather::Kind::None) return Status::Weather;
        sample.kind = NorthlightWeather::nativeKind(slot + 1);
    }
    if (sample.kind != NorthlightWeather::Kind::None) sample.intensity = NorthlightWeather::nativeIntensity(sample.rawIntensity);
    out = sample;
    return Status::Ready;
}

template<class Reader>
bool readStockPrecipitation(Reader&& get, const StockPrecipitationSource& source, StockPrecipitationSample& out) {
    return probeStockPrecipitation(get, source, out) == StockPrecipitationStatus::Ready;
}

// Match the recording's active serial and a fresh sample. A renderer must also
// associate this check with its command-buffer generation at the recording site.
inline bool admitStockPrecipitation(const StockPrecipitationSample& early, const StockPrecipitationSample& current,
                                    uint64_t recordingFrameSerial) {
    return recordingFrameSerial != 0 && early.frameSerial == recordingFrameSerial && current.frameSerial == recordingFrameSerial &&
           early.updateTick == current.updateTick && early.worldFrame == current.worldFrame && early.weather == current.weather &&
           early.kind == current.kind && early.rawIntensity == current.rawIntensity;
}

} // namespace NorthlightX64World
