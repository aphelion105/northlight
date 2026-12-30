#pragma once
// Stands in for the preflight's bvh.trace in the test's copy of world_gi.cpp.
#include "world_gi.h"

NorthlightGI::RayHit northlightReplayFirstHit(const NorthlightGI::BVH& bvh,NorthlightGI::Vec3 position,
                                              NorthlightGI::Vec3 direction,unsigned ray,float maxDistance);
