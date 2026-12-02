#pragma once
#include "../sky/weather_sand_lens.h"

// Included inside the Vulkan layer's namespace, before Device.
struct SnowSandLensState {
    std::mutex lock;
    NorthlightWeatherLens::State snow;
    NorthlightWeatherSand::State sand;
    NorthlightWeatherMotion::Tracker motion;
    std::unique_ptr<nlvk::LensWeatherWorld> world;
    nlvk::LensExposure exposure=nlvk::LensExposure::Unavailable;
    HostImmutableTexture snowArt,frostArt,sandArt;
    double previous=0;
    bool worldTried=false,snowLogged=false,sandLogged=false,frostLogged=false,heatLogged=false;
};

struct Device;
void freeSnowSandLens(Device* dev);
