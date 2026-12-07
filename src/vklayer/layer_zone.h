#pragma once
// The regional zone under a world position, from the client cache's fog area tiles (CLIENT/world-cache/fog).
// Appearance and the shadow reach each own one, so neither depends on the other's gate. Not thread-safe:
// the caller holds the lock that guards its instance.
#include "../sky/regional_fog.h"
#include "../core/utf8_path.h"
#include <filesystem>
#include <future>

struct LayerZone {
    struct Area {
        std::string map;
        int x=-1,y=-1;
        bool same(const Area& other)const {return map==other.map&&x==other.x&&y==other.y;}
    };
    struct Tiles {Area center;NorthlightRegionalFog::Region areas;};
    Area requested;
    Tiles tiles;
    std::future<Tiles> load;
    // 0 while the tiles of this position are not loaded yet or the position has no zone. `wait` loads them in place (fixtures).
    uint32_t at(const std::filesystem::path& root,const std::string& map,float x,float y,bool wait){
        using namespace NorthlightRegionalFog;
        const Area here{map,int(std::floor((WorldZero-y)/TileSize)),int(std::floor((WorldZero-x)/TileSize))};
        if(load.valid()&&(wait||load.wait_for(std::chrono::seconds(0))==std::future_status::ready)){
            try {tiles=load.get();}catch(const std::exception&){}
        }
        if(!load.valid()&&!requested.same(here)){
            requested=here;
            try {
                load=std::async(std::launch::async,[root,here,x,y]{
                    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                    return Tiles{here,loadRegion(NorthlightFiles::pathUtf8(root/"world-cache"/"fog"),here.map,x,y)};
                });
                if(wait)tiles=load.get();
            } catch(const std::exception&){}
        }
        return tiles.center.map==map?zoneAt(tiles.areas,x,y):0;
    }
};
