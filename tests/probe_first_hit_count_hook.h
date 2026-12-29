#pragma once
#include "world_gi.h"
#include <vector>
// Test-only record of the CPU searches: probe first hits, then the ones along each path.
inline std::vector<NorthlightGI::RayHit> northlightFirstSearches;
inline unsigned northlightPathSearches=0;
inline NorthlightGI::RayHit northlightCountFirstHit(const NorthlightGI::BVH& bvh,NorthlightGI::Vec3 origin,NorthlightGI::Vec3 direction,float reach){
    northlightFirstSearches.push_back(bvh.trace(origin,direction,.0005f,reach));return northlightFirstSearches.back();
}
inline NorthlightGI::RayHit northlightCountPathHit(const NorthlightGI::BVH& bvh,NorthlightGI::Vec3 origin,NorthlightGI::Vec3 direction,float reach){
    ++northlightPathSearches;return bvh.trace(origin,direction,.0005f,reach);
}
