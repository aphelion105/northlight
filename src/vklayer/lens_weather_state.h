#pragma once
#include "../sky/weather_sand_lens.h"

// Included inside the Vulkan layer's namespace, before Device.
struct LensWeatherState {
    std::mutex lock;
    NorthlightWeatherLens::State drops;
    NorthlightWeatherSand::State sand;
    NorthlightWeatherMotion::Tracker motion;
    std::unique_ptr<nlvk::LensWeatherWorld> world;
    nlvk::LensExposure exposure=nlvk::LensExposure::Unavailable;
    bool worldTried=false,rainLogged=false,snowLogged=false,sandLogged=false,frostLogged=false,heatLogged=false;
};
