#pragma once
#include "tideglass_static_mirror_state.h"
#include "../water/water_mirror_ships.h"

namespace nlvk::ship_reflections {
using NorthlightWaterShips::Displays;
using NorthlightWaterShips::Instances;
using NorthlightWaterShips::NoModel;
using NorthlightWaterShips::ModelBudget;
using NorthlightWaterShips::DisplaySlots;
using NorthlightWaterShips::instanceRows;
using Build=NorthlightWaterShips::BuildFor<static_mirror::Arena>;
using Models=NorthlightWaterShips::ModelCache<static_mirror::Arena,static_mirror::DeviceArena>;
}
