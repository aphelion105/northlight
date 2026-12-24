#pragma once
// The fixed test scene of ReflectionProducer=1: two boxes over the river in Elwynn Forest.
#include <array>
#include <cstdint>

namespace water
{
struct OwnedFixtureBox
{
    std::array<float, 3> centre{}, halfExtent{};
    uint32_t colour = 0xffffffff;
    std::array<float, 4> plane{0, 0, 1, 0}; // unit world normal and plane distance

    std::array<float, 3> Corner(unsigned corner) const
    {
        std::array<float, 3> position{};
        for (unsigned axis = 0; axis < 3; ++axis)
            position[axis] = centre[axis] + ((corner >> axis) & 1 ? 1.f : -1.f) * halfExtent[axis];
        return position;
    }
};
// Outward triangle winding over the eight corners of a box.
inline constexpr std::array<uint16_t, 36> OwnedFixtureTriangles = {
    0,2,1,1,2,3,4,5,6,5,7,6,0,1,4,1,5,4,
    2,6,3,3,6,7,0,4,2,2,4,6,1,3,5,3,7,5};

struct OwnedFixtureDescription
{
    static constexpr unsigned MaxBoxes = 8;
    std::array<OwnedFixtureBox, MaxBoxes> boxes{};
    unsigned count = 0;
    // Diagnostic controls travel with the request; no live settings are read by the worker.
    unsigned delayMilliseconds = 0;
    bool fail = false;
};

inline OwnedFixtureDescription RiverFixture()
{
    // Source: the frozen October 22 ADT survey recorded in PLAN.md. Distinct
    // colours make the two receiving planes recognisable before material import.
    OwnedFixtureDescription fixture;
    fixture.count = 2;
    fixture.boxes[0] = {{{-9418.75f, -160.417318f, 63.631035f}}, {{1, 2, 3}}, 0xffff6030,
                        {{0, 0, 1, 57.631035f}}};
    fixture.boxes[1] = {{{-9285.416016f, -160.417318f, 68.967882f}}, {{1, 2, 3}}, 0xff30b0ff,
                        {{-.0741011821f, .0038793515f, .9972431827f, 750.2322793f}}};
    return fixture;
}
}
