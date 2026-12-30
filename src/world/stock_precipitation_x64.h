#pragma once

#ifdef _WIN32
#include "world_context_x64_image.h"
#endif
#include "stock_renderer_frame_x64.h"
#include "weather_x64.h"

namespace NorthlightX64World {

struct StockPrecipitationSource {
    StockRendererFrame frame;
    uintptr_t mapLoaded = 0, worldFrame = 0, worldFrameType = 0, weatherSlot = 0, updateTick = 0;
    uintptr_t intensityField = 0, emittersField = 0;
};

#ifdef _WIN32
// All RVAs come from the same inspected image. Never substitute assumed field
// positions if the weather update and the type reader disagree.
inline StockPrecipitationSource stockPrecipitationSource(const VerifiedImage& image) {
    const auto base=image.world.base;
    const auto& world=image.world.layout;
    if(!base || !image.vulkanDeviceVtable || image.rendererFrame.base!=base ||
       !image.data.fitsAt(base) || !image.readOnly.fitsAt(base) ||
       !image.data.contains(image.rendererFrame.open,2) || !image.data.contains(image.rendererFrame.serial,8) ||
       !image.rendererFrame.open || !image.rendererFrame.serial || !image.updateTick ||
       !world.weather || !world.weatherIntensity || !world.weatherEmitters ||
       !image.data.contains(world.weather,8) || !image.data.contains(image.updateTick,4) ||
       !image.data.contains(world.mapLoaded,4) || !image.data.contains(world.worldFrame,8) ||
       !image.readOnly.contains(world.worldFrameVtable,8))return {};
    const ImageRange inputs[]={{image.rendererFrame.open,2},{image.rendererFrame.serial,8},{world.weather,8},
                               {image.updateTick,4},{world.mapLoaded,4},{world.worldFrame,8}};
    for(unsigned i=1;i<sizeof(inputs)/sizeof(*inputs);++i)
        for(unsigned j=0;j<i;++j)if(inputs[i].overlaps(inputs[j]))return {};
    return {image.rendererFrame,base+world.mapLoaded,base+world.worldFrame,base+world.worldFrameVtable,
            world.weather,image.updateTick,world.weatherIntensity,world.weatherEmitters};
}
#endif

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
    const auto weather = readWeatherObject(get, base + source.weatherSlot, sample.weather,
                                           source.intensityField, source.emittersField);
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
