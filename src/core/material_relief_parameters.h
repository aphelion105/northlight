#pragma once
#include "quality_settings.h"

namespace NorthlightMaterialRelief {
constexpr float heightOffset(unsigned balance) { return (float(balance)-50.f)*.005f; }

struct Displacement {
    float strength, distance;
    unsigned detail;
    void write(float (&row)[3]) const {
        row[0]=strength;
        row[1]=distance;
        row[2]=float(detail);
    }
};
inline Displacement displacement(const NorthlightQuality::Settings& q, bool model) {
    return {.0012f*(model?q.autoModelDisplacementStrength:q.autoDisplacementStrength),
            float(model?q.autoModelDisplacementDistance:q.autoDisplacementDistance),
            model?q.autoModelDisplacementDetail:q.autoDisplacementDetail};
}

// Terrain, walls, grass, models. The host can suppress individual draws
// without changing the configured relief or the displacement cache key.
struct Parameters {
    unsigned modes[4];
    float strength, distance, depth, reach, steps;
    float shadow, shadowSteps, cavity, occlusionDistance;

    explicit Parameters(const NorthlightQuality::Settings& q)
        : modes{q.autoBumpTerrain,q.autoBumpWalls,q.autoBumpGrass,q.autoBumpModels},
          strength(.01f*q.autoBumpStrength), distance(float(q.autoBumpDistance)),
          depth(.00018f*q.autoParallaxDepth), reach(float(q.autoParallaxDistance)), steps(float(q.autoParallaxSteps)),
          shadow(q.autoParallaxShadows?.01f*q.autoParallaxShadowStrength:0.f), shadowSteps(float(q.autoParallaxShadowSteps)),
          cavity(q.autoCavity?.01f*q.autoCavityStrength:0.f), occlusionDistance(float(q.autoMaterialOcclusionDistance)) {}
};
} // namespace NorthlightMaterialRelief
