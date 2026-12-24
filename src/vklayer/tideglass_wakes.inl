// The stock layer uses the shared analytic wake shader. The short paths fit
// alongside the water constants in the effect host register bank.
constexpr size_t WakePathFirst = 112;
constexpr size_t WakeRowCount = WakePathFirst + kWaterMaxBoats * kWaterBoatTrailPoints;
static_assert(WakeRowCount <= NorthlightEffectRegisters::Rows);

unsigned bindTideglassWakes(Device* dev, const nlvk::FrameState& state, float (&rows)[WakeRowCount][4]) {
    using namespace NorthlightTideglassX64;
    WaterFrameValues values{};
    std::copy_n(state.position, 3, values.cameraPosition);
    {
        std::lock_guard<std::mutex> guard(dev->wakeLock);
        if (dev->wakeMap != state.map) {
            dev->wakeMap = state.map;
            dev->wakeTracks.reset();
        }
        Inputs inputs;
        const auto& layout = waterLayout();
        const auto base = NorthlightX64World::worldImage().base;
        if (base && layout.ships) readShips(base, layout, inputs);
        dev->wakeTracks.sample(inputs, GetTickCount(), values);
    }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    const char* scene=std::getenv("NORTHLIGHT_TEST_WATER_SCENE");
    const bool overhead=scene&&!std::strcmp(scene,"reflection-ceiling-ship");
    if(overhead||(scene&&!std::strcmp(scene,"reflection"))){
        values.boatCount=1;
        auto& boat=values.boats[0];
        boat.position[0]=state.position[0]+14.f;
        boat.position[1]=state.position[1];
        boat.position[2]=state.position[2]+(overhead?4.f:-1.f);
        boat.direction[0]=1.f;
        boat.speed=8.f;
        boat.trailCount=kWaterBoatTrailPoints;
        for(int i=0;i<boat.trailCount;++i)
            boat.trail[i]={boat.position[0]-float(i)*4.f,boat.position[1],float(i)*.5f,boat.speed};
    }
#endif
    for (int i = 0; i < values.boatCount; ++i) {
        const auto& boat = values.boats[i];
        if (boat.trailCount < 1) continue;
        constexpr float HalfLength = 20.f, HalfBeam = 6.f, Ahead = HalfLength + 7.f, Reach = 150.f;
        std::copy_n(boat.position, 3, rows[34 + i]);
        rows[34 + i][3] = boat.speed;
        auto& shape = rows[38 + i];
        shape[0] = boat.direction[0];
        shape[1] = boat.direction[1];
        shape[2] = HalfLength;
        shape[3] = HalfBeam;
        auto& bounds = rows[51 + i];
        for (int axis = 0; axis < 2; ++axis) {
            const float bow = boat.position[axis] + boat.direction[axis] * Ahead;
            bounds[axis] = std::min(bow, boat.position[axis]);
            bounds[axis + 2] = std::max(bow, boat.position[axis]);
        }
        for (int j = 0; j < kWaterBoatTrailPoints; ++j) {
            const auto& sample = boat.trail[std::min(j, boat.trailCount - 1)];
            auto& row = rows[WakePathFirst + i * kWaterBoatTrailPoints + j];
            row[0] = sample.x;
            row[1] = sample.y;
            row[2] = sample.age;
            row[3] = sample.speed;
            bounds[0] = std::min(bounds[0], sample.x);
            bounds[1] = std::min(bounds[1], sample.y);
            bounds[2] = std::max(bounds[2], sample.x);
            bounds[3] = std::max(bounds[3], sample.y);
        }
        bounds[0] -= Reach;
        bounds[1] -= Reach;
        bounds[2] += Reach;
        bounds[3] += Reach;
    }
    return unsigned(values.boatCount);
}
