#pragma once
// How far reflections reach and how large they are drawn. No graphics API here, the hosts share it.
#include "settings/reflection_distance.h"
#include "world/owned_world_streaming.h"

namespace water
{
// Yards of water around the camera that may reflect.
inline float ReflectionReach(ReflectionDistance distance)
{
    using Region = world::OwnedWorldRegion;
    if (distance == ReflectionDistance::Far) return Region::ExtendedWaterReach;
    return distance == ReflectionDistance::Short ? Region::ShortWaterFarReach : Region::WaterFarReach;
}

// One side of the reflection image, rounded up so that an odd side keeps its last pixel.
inline unsigned ReflectionExtent(unsigned full, unsigned percent) { return (full * percent + 99) / 100; }
}
