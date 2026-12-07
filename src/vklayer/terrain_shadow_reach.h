#pragma once
// Which terrain reach the Vulkan layer loads shadow casters out to: D3D9's rule (world_region_build.inl), minus the
// memory tiers, which need a sample the layer does not have (its ArenaBudget is the only limit).
#include "../shadows/regional_shadow_range.h"
#include "../world/terrain_reach_fallback.h"
#include <algorithm>
#include <string>
namespace nlvk {
// The zone's `terrain_radius` (an unknown zone or map takes the table's default, 1120).
inline float terrainProfileReach(const NorthlightRegionalShadow::Table& table,const std::string& map,uint32_t zone){
    return std::min(table.at(map,zone),NorthlightRegionalShadow::MaximumRadius);
}
// The reach of the next terrain build: the larger of the zone's and the flight reach, through the shared fallback state.
inline float terrainWantedReach(NorthlightTerrainReach::State& state,float profile,float flight,uint32_t nowMs){
    return NorthlightTerrainReach::choose(state,std::max(profile,std::min(flight,NorthlightRegionalShadow::MaximumRadius)),nowMs).reach;
}
}
