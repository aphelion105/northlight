#pragma once

#include "../sky/grade_lut_worker.h"
#include "../settings/settings_schema.h"
#include "layer_zone.h"

struct StockAppearance {
    struct Profiles {
        bool valid=false;
        NorthlightCelestialProfiles::Table table;
        std::string error;
    };
    std::mutex lock;
    bool supported=false,profilesRequested=false,waiting=false,logged=false;
    unsigned uploads=0;
    std::unordered_map<VkCommandBuffer,bool> recording;
    std::future<Profiles> profileLoad;
    Profiles profiles;
    LayerZone zone;
    NorthlightTone::BakeKeys requested{};
    NorthlightGradeLut::Worker worker;
};
