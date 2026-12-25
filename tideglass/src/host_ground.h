#pragma once
#include <cstdint>

// Borrowed only for copy_frame. No C++ ownership crosses the DLL boundary.
struct WaterHostGround {
    uint64_t revision=0;
    uint32_t side=0;
    float origin[2]{}, nearby=0, range=0;
    const float* bed=nullptr;   // ground, validity, nearest water, trust
    const float* shore=nullptr; // shore and land distances
    const float* liquid=nullptr; // unextended surface heights
};
