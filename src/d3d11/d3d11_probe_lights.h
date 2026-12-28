#pragma once
#include "catalogue_bounce.h"
#include "utf8_path.h"

namespace nl11 {
// Owned by the probe worker. Camera selection and direct shadow budgets
// must not restrict the catalogue that illuminates the geometry region.
class ProbeLights {
    NorthlightLocalLights::Cache cache;
    NorthlightGI::Lighting input;
    NorthlightGI::PreparedLighting prepared;
public:
    explicit ProbeLights(const std::filesystem::path &root):cache(NorthlightFiles::pathUtf8(root/"lights")) {}
    void world(const std::string &map,NorthlightGI::Vec3 center) {
        const float eye[]={center.x,center.y,center.z};
        std::vector<NorthlightLocalLights::Light> sources;
        input.points.clear();
        if (cache.loadLights(map,eye,NorthlightLocalLights::BounceRadius,sources))
            NorthlightLocalLights::appendBounce(sources,input.points);
    }
    void captured(const std::vector<NorthlightGI::PointLight> &points) { input.points=points; }
    const NorthlightGI::PreparedLighting &relight(std::shared_ptr<const NorthlightAuroraSource::Snapshot> aurora) {
        input.aurora=std::move(aurora);
        prepared=NorthlightGI::prepareLighting(input);
        return prepared;
    }
    const NorthlightGI::PreparedLighting &begin(NorthlightGI::Vec3 direction,NorthlightGI::Vec3 direct,
            NorthlightGI::Vec3 ambient,unsigned bounces,std::shared_ptr<const NorthlightAuroraSource::Snapshot> aurora) {
        input.sunDirection=direction;input.sunIrradiance=direct*3.14159265f;
        input.skyRadiance=ambient;input.maxBounces=bounces;
        return relight(std::move(aurora));
    }
    const NorthlightGI::PreparedLighting &current() const { return prepared; }
};
}
