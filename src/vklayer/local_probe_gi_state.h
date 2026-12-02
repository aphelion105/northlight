#pragma once

#include "catalogue_lamps_state.h"
#include "../gi/scene_source_cache.h"
#include "../gi/world_probe_cache.h"
#include <atomic>
#include <future>

namespace nlvk {
struct LocalProbeGi {
    using V=NorthlightGI::Vec3;
    static constexpr unsigned Side=3,Count=Side*Side*Side,FirstRow=64,RowsPerProbe=7,RowCount=FirstRow+Count*RowsPerProbe;
    static constexpr float Spacing=8.f;

    struct Request {
        std::string map;
        V center,direction,direct;
        unsigned rays=32,bounces=2;
        bool fast=true;
        std::array<NorthlightGI::PointLight,CatalogueLamps::Capacity> points{};
        unsigned pointCount=0;

        bool samePoints(const Request& other)const{
            if(pointCount!=other.pointCount)return false;
            for(unsigned i=0;i<pointCount;++i){
                const auto& a=points[i];const auto& b=other.points[i];
                const auto d=a.position-b.position,e=a.irradiance-b.irradiance;
                if(dot(d,d)>.01f||dot(e,e)>.0025f||a.attenuationStart!=b.attenuationStart||a.attenuationEnd!=b.attenuationEnd)
                    return false;
            }
            return true;
        }

        bool similar(const Request& other)const{
            const auto displacement=other.center-center,angle=other.direction-direction,energy=other.direct-direct;
            return map==other.map&&dot(displacement,displacement)<1.f&&dot(angle,angle)<.04f*.04f&&
                dot(energy,energy)<.05f*.05f&&rays==other.rays&&bounces==other.bounces&&fast==other.fast&&samePoints(other);
        }
    };
    struct Field {
        Request source;
        V origin;
        std::array<std::array<float,4>,Count*RowsPerProbe> rows{};
        unsigned valid=0;
    };
    struct Worker {
        std::atomic<bool> stop{false};
        NorthlightGI::SceneSourceCache sources;
        NorthlightGI::LocalSceneCache cache{NorthlightGI::LocalSceneCache::Limits{16u*1024u*1024u}};
        NorthlightGI::BVH geometry;
        Request geometrySource;
    };

    std::shared_ptr<Worker> worker;
    std::future<Field> pending;
    Request submitted;
    Field resident;
    uint64_t retryAt=0;
    bool logged=false,pointBounceLogged=false;

    ~LocalProbeGi(){
        if(worker)worker->stop.store(true);
        if(pending.valid())pending.wait();
    }
};
}
