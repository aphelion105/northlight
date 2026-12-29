#pragma once
#include "../sky/regional_fog_cache.h"
#include "region_retry.h"
#include <algorithm>
#include <cmath>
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
    enum class Outcome {Complete,Partial,Failed};
    struct Region {
        Location location;
        std::shared_ptr<const Field> field;
        Outcome outcome=Outcome::Complete;
    };
    Location requested;
    Region resident;
    std::future<Region> pending;
    RegionRetry retry;

public:
    std::shared_ptr<const Field> published(const char* map,const float* position) const {
        const Location here{map,{position[0],position[1],position[2]}};
        return resident.location.nearby(here,2.f*NorthlightRegionalFog::RefreshDistance)?resident.field:nullptr;
    }

    std::shared_ptr<const Field> update(const std::string& cache,const char* map,const float* position){
        using namespace NorthlightRegionalFog;
        const Location here{map,{position[0],position[1],position[2]}};
        const float overlap=2.f*RefreshDistance;
        const auto now=GetTickCount64();
        if(pending.valid()&&pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            try {
                auto result=pending.get();
                if(result.outcome==Outcome::Complete)retry={};
                else retry.fail(now);
                if(result.outcome!=Outcome::Failed&&result.location.nearby(here,overlap))resident=std::move(result);
            } catch(const std::exception&){retry.fail(now);}
        }
        if(!resident.location.nearby(here,overlap))resident={};
        if(!pending.valid()){
            if(!requested.nearby(here,RefreshDistance))retry={};
            else if(!retry.delay||retry.waiting(now))return resident.field;
            requested=here;
            try {
                const bool partial=resident.outcome==Outcome::Partial&&resident.location.nearby(here,RefreshDistance);
                pending=std::async(std::launch::async,[cache,here,partial]{
                    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                    Region result{here,{},Outcome::Failed};
                    const auto& eye=here.eye;
                    const auto areas=loadRegion(cache+"/fog",here.map,eye.x,eye.y);
                    // Unsupported maps issue no tile reads. Failed tile reads can recover.
                    if(areas.tiles.empty()){
                        if(!areas.missing)result.outcome=Outcome::Complete;
                        return result;
                    }
                    // A missing edge tile is normal. If only neighbours are available,
                    // use their field while waiting for the camera's tile to arrive.
                    const int x=int(std::floor((WorldZero-eye.y)/TileSize)),y=int(std::floor((WorldZero-eye.x)/TileSize));
                    const bool missing=areas.missing&&std::none_of(areas.tiles.begin(),areas.tiles.end(),
                        [=](const auto& tile){return tile.x==x&&tile.y==y;});
                    if(missing&&partial)return result;
                    auto field=std::make_shared<Field>();
                    std::string error;
                    if(!buildCachedField(cache,here.map,eye,areas,*field,error))return result;
                    result.outcome=missing?Outcome::Partial:Outcome::Complete;
                    // A successful empty field (e.g. at altitude) clears the old ground.
                    if(field->groundCells)result.field=std::move(field);
                    return result;
                });
            } catch(const std::exception&){retry.fail(now);}
        }
        return resident.field;
    }
};
} // namespace nlvk
