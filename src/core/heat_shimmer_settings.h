#pragma once
#include "quality_settings.h"

namespace NorthlightHeat {
struct Models;
struct Options {
    bool campfires=true,forges=true,bonfires=true,burningScenery=true,volcanic=true,braziers=true,lava=true;
    bool fires() const {return campfires||forges||bonfires||burningScenery||volcanic||braziers;}
};

inline Options options(const NorthlightQuality::Settings& q,bool lights=true,bool water=true){
    const bool catalogue=q.effects&&lights&&q.localLights&&q.localLightLimit;
    return {catalogue&&q.heatShimmerCampfires,catalogue&&q.heatShimmerForges,catalogue&&q.heatShimmerBonfires,
            q.effects&&lights&&q.heatShimmerBurningScenery,catalogue&&q.heatShimmerVolcanic,
            catalogue&&q.heatShimmerBraziers,q.effects&&water&&q.heatShimmerLava};
}
}
