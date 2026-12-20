#pragma once

#include "stock_renderer_frame_x64.h"
#include "weather_x64.h"

namespace NorthlightX64World {

struct StockPrecipitationSource {
    StockRendererFrame frame;
    uintptr_t mapLoaded = 0, worldFrame = 0, worldFrameType = 0, weatherSlot = 0, updateTick = 0;
};

template<class Reader>
StockPrecipitationSource verifyStockPrecipitation(Reader&& get, uintptr_t base, ImageRange text, ImageRange data,
                                                 ImageRange readOnly, const Layout& world,
                                                 const NorthlightClientBuilds::Build& build) {
    const auto frame = verifyStockRendererFrame(get, base, text, data, build.frame);
    const auto& stock = build.precipitation;
    const uintptr_t quarter = stock.quarter, fourThirds = stock.fourThirds;
    uint32_t first = 0, second = 0;
    if (!frame.base || !stock.weatherSlot || !stock.updateTick || !quarter || !fourThirds ||
        base > UINTPTR_MAX - stock.weatherSlot - sizeof(uint64_t) ||
        !data.contains(stock.weatherSlot, sizeof(uint64_t)) || !data.contains(stock.updateTick, sizeof(uint32_t)) ||
        !data.contains(world.mapLoaded, sizeof(uint32_t)) || !data.contains(world.worldFrame, sizeof(uint64_t)) ||
        !readOnly.contains(world.worldFrameVtable, sizeof(uint64_t)) || world.worldFrameVtable > UINTPTR_MAX - base ||
        !readOnly.contains(quarter, sizeof first) || !readOnly.contains(fourThirds, sizeof second) ||
        !verifyStockCode(get, base, text, stock.proofs) ||
        !get(base + quarter, &first, sizeof first) || !get(base + fourThirds, &second, sizeof second) ||
        first != UINT32_C(0x3e800000) || second != UINT32_C(0x3faaaaab)) return {};
    return {frame, base + world.mapLoaded, base + world.worldFrame, base + world.worldFrameVtable, stock.weatherSlot, stock.updateTick};
}

struct StockPrecipitationSample {
    uint64_t frameSerial = 0;
    uint32_t updateTick = 0;
    uint64_t worldFrame = 0, weather = 0;
    NorthlightWeather::Kind kind = NorthlightWeather::Kind::None;
    float rawIntensity = 0, intensity = 0;
};

enum class StockPrecipitationStatus { Ready, Image, Frame, Tick, TickChanged, World, Weather };

template<class Reader>
StockPrecipitationStatus probeStockPrecipitation(Reader&& get, const StockPrecipitationSource& source,
                                                 StockPrecipitationSample& out) {
    using Status = StockPrecipitationStatus;
    const uintptr_t base = source.frame.base;
    if (!base) return Status::Image;
    const auto read = [&](uintptr_t at, auto& value) { return get(at, &value, sizeof value); };
    StockPrecipitationSample sample;
    uint64_t worldType = 0, afterWorld = 0, afterFrame = 0;
    uint32_t mapLoaded = 0, afterTick = 0;
    if (!readStockRendererFrame(get, source.frame, sample.frameSerial)) return Status::Frame;
    if (!read(base + source.updateTick, sample.updateTick) || !sample.updateTick) return Status::Tick;
    if (!read(source.mapLoaded, mapLoaded) || mapLoaded != 1 ||
        !read(source.worldFrame, sample.worldFrame) || !plausibleStockWeatherPointer(sample.worldFrame) ||
        !read(sample.worldFrame, worldType) || worldType != source.worldFrameType) return Status::World;
    const auto weather = readWeatherObject(get, base + source.weatherSlot, sample.weather);
    if (!weather.valid) return Status::Weather;
    if (!read(source.worldFrame, afterWorld) || afterWorld != sample.worldFrame ||
        !read(source.mapLoaded, mapLoaded) || mapLoaded != 1) return Status::World;
    if (!read(base + source.updateTick, afterTick)) return Status::Tick;
    if (afterTick != sample.updateTick) return Status::TickChanged;
    if (!readStockRendererFrame(get, source.frame, afterFrame) || afterFrame != sample.frameSerial) return Status::Frame;

    sample.rawIntensity = weather.stormIntensity;
    sample.intensity = weather.intensity;
    sample.kind = weather.kind;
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
