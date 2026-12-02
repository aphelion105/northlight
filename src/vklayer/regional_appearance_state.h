#pragma once

#include "../sky/grade_lut_worker.h"
#include "../settings/settings_schema.h"

struct StockAppearance {
    struct Profiles {
        bool valid=false;
        NorthlightCelestialProfiles::Table table;
        std::string error;
    };
    struct Area {
        std::string map;
        int x=-1,y=-1;
        bool same(const Area& other)const {return map==other.map&&x==other.x&&y==other.y;}
    };
    struct Tiles {Area center;NorthlightRegionalFog::Region areas;};
    std::mutex lock;
    bool supported=false,profilesRequested=false,waiting=false,logged=false;
    unsigned uploads=0;
    std::unordered_map<VkCommandBuffer,bool> recording;
    std::future<Profiles> profileLoad;
    Profiles profiles;
    Area requestedArea;
    Tiles tiles;
    std::future<Tiles> areaLoad;
    NorthlightTone::BakeKeys requested{};
    NorthlightGradeLut::Worker worker;
};
