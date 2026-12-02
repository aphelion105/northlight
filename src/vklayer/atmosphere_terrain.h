#pragma once
#include "../sky/regional_fog_cache.h"
#include <future>
#include <memory>

namespace nlvk {
// A worker builds the same terrain field as the source-linked renderer. The
// render thread only polls the result and keeps a snapshot while recording.
class AtmosphereTerrain {
    using Field=NorthlightRegionalFog::Field;
    using V=NorthlightGI::Vec3;
    struct Location {
        std::string map;
        V eye{};
        bool nearby(const Location& other,float radius) const {
            const auto travel=eye-other.eye;
            return map==other.map&&dot(travel,travel)<radius*radius;
        }
    };
    struct Region {
        Location location;
        std::shared_ptr<const Field> field;
    };
    Location requested;
    Region resident;
    std::future<Region> pending;

public:
    std::shared_ptr<const Field> published(const char* map,const float* position) const {
        const Location here{map,{position[0],position[1],position[2]}};
        return resident.location.nearby(here,2.f*NorthlightRegionalFog::RefreshDistance)?resident.field:nullptr;
    }

    std::shared_ptr<const Field> update(const std::string& cache,const char* map,const float* position){
        using namespace NorthlightRegionalFog;
        const Location here{map,{position[0],position[1],position[2]}};
        const float overlap=2.f*RefreshDistance;
        if(pending.valid()&&pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            try {
                auto result=pending.get();
                if(result.location.nearby(here,overlap))resident=std::move(result);
            } catch(const std::exception&){}
        }
        if(!resident.location.nearby(here,overlap))resident={};
        if(!pending.valid()&&!requested.nearby(here,RefreshDistance)){
            requested=here;
            try {
                pending=std::async(std::launch::async,[cache,here]{
                    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                    Region result{here,{}};
                    const auto& eye=here.eye;
                    const auto areas=loadRegion(cache+"/fog",here.map,eye.x,eye.y);
                    if(areas.tiles.empty())return result;
                    auto field=std::make_shared<Field>();
                    std::string error;
                    if(buildCachedField(cache,here.map,eye,areas,*field,error)&&field->groundCells)
                        result.field=std::move(field);
                    return result;
                });
            } catch(const std::system_error&){}
        }
        return resident.field;
    }
};
} // namespace nlvk
