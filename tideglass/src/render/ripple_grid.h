#pragma once
// The ripple grid of the D3D9 renderer and the Vulkan layer: its size and physics, how it steps, the constants of
// ripple_ps.hlsl and what a swimmer does to it.
#include "frame_values.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace ripples
{
constexpr unsigned kRippleCells = 1024;
constexpr float kRippleCellSize = 0.15f;
constexpr float kRippleArea = kRippleCells * kRippleCellSize;
// The grid moves in whole ground map cells, so the two always line up.
constexpr float kRippleOriginStep = 0.6f;
constexpr float kRippleWaveSpeed = 2.8f;
constexpr float kRippleStepSeconds = 1.0f / 60.0f;
constexpr int kMaxRippleStepsPerFrame = 4;
constexpr float kRippleDamping = 0.99f;
// The foam where something stands in the water rises towards what is there now over about this long (seconds; see
// contact_spread_ps).
constexpr float kContactFoamRiseSeconds = 0.06f;
// How much of the contact foam fades each ripple step (ripple_ps), so it lingers a moment behind something moving.
constexpr float kContactFoamFade = 0.04f;
constexpr float kShoreWaveAmplitude = 0.002f;
constexpr float kShoreWavesPerYard = 2.2f;
constexpr float kShoreWaveSpeed = 1.65f;
// Slime is thick: its waves spread slower than water's and die out sooner, and viscosity smooths away the small,
// fast ripples first so it wobbles rather than splashes. (Much slower waves would turn a swimmer's wake into a
// narrow, sharp chevron.)
constexpr float kSlimeDamping = 0.97f;
constexpr float kSlimeViscosity = 0.06f;
// A contact touches the surface between these heights around it (yards). Same as in ripple_ps.hlsl.
constexpr float kContactAbove = 0.6f;
constexpr float kContactBelow = 3.0f;

constexpr unsigned kRippleMoverRegister = 4;
constexpr unsigned kRippleRadiusRegister = kRippleMoverRegister + kWaterMaxMovers;
constexpr unsigned kRippleViscosityRegister = kRippleRadiusRegister + kWaterMaxMovers;
constexpr unsigned kRippleRows = kRippleViscosityRegister + 1;

struct SurfacePhysics
{
    float waveSpeed;
    float damping;
    float shoreWaves;
    bool usesGround;
    float viscosity;
    float rippleResponse;
    // How much of the contact foam fades each step; 0 where the marks are eased both ways instead (slime).
    float contactFade;
};

inline SurfacePhysics WaterPhysics(float shoreWaves)
{
    return {kRippleWaveSpeed, kRippleDamping, shoreWaves, true, 0.0f, 1.0f, kContactFoamFade};
}

// Slime lies over building floors as often as terrain, so it does not use the ground map: where it meets the world
// is found on screen (its depth, and the marks of contact_ps).
inline SurfacePhysics SlimePhysics(float rippleSpeed, float rippleResponse, float regionalStrength)
{
    return {rippleSpeed * (1.0f - 0.25f * regionalStrength), kSlimeDamping, 0.0f, false, kSlimeViscosity, rippleResponse, 0.0f};
}

inline float OriginFor(float cameraCoordinate)
{
    return std::floor((cameraCoordinate - kRippleArea * 0.5f) / kRippleOriginStep) * kRippleOriginStep;
}

// The time since the last frame. A harness sets the clock itself (testSeconds, -1 without one): then the grid goes on by
// as much as that clock moved, and not at all while it is held.
inline double FrameSeconds(float testSeconds, float lastTestSeconds, double realSeconds)
{
    if (testSeconds < 0.0f)
        return realSeconds;
    return lastTestSeconds >= 0.0f ? std::max(testSeconds - lastTestSeconds, 0.0f) : 0.0;
}

struct GridState
{
    bool valid = false;
    float origin[2] = {};
    double backlog = 0.0;
};

struct GridPlan
{
    bool clear = false;         // empty the grid before the first pass
    bool transportOnly = false; // the pass moves the grid or adds a pulse, without a step of time
    int passes = 0;
    float shift[2] = {};        // cells, for the first pass
};

// What this frame does to the grid. The caller marks the state invalid again when a pass fails.
inline GridPlan AdvanceGrid(GridState& grid, const float (&origin)[2], double frameSeconds, bool pulsePending)
{
    GridPlan plan;
    grid.backlog += frameSeconds;
    for (int axis = 0; axis < 2; ++axis)
        plan.shift[axis] = (origin[axis] - grid.origin[axis]) / kRippleCellSize;
    if (!grid.valid || std::fabs(plan.shift[0]) >= kRippleCells || std::fabs(plan.shift[1]) >= kRippleCells)
    {
        plan.clear = true;
        plan.shift[0] = plan.shift[1] = 0.0f;
        grid.valid = true;
        grid.backlog = 0.0;
    }
    std::copy(origin, origin + 2, grid.origin);
    int steps = static_cast<int>(grid.backlog / kRippleStepSeconds);
    grid.backlog -= steps * kRippleStepSeconds;
    steps = std::min(steps, kMaxRippleStepsPerFrame);
    // Moving the grid and one-shot pulses take no simulation time. Borrowing a future step for them made the backlog
    // negative at high frame rates, and the origin then moved without the waves.
    plan.transportOnly = steps == 0;
    plan.passes = steps ? steps : (plan.shift[0] != 0.0f || plan.shift[1] != 0.0f || pulsePending ? 1 : 0);
    return plan;
}

inline int MoverCount(int count)
{
    return std::clamp(count, 0, kWaterMaxMovers);
}

// The constants of one ripple_ps pass (c0 onwards). seconds: the liquid clock at the frame's first pass.
inline void StepRows(float (&rows)[kRippleRows][4], const SurfacePhysics& physics, const GridState& grid,
                     const GridPlan& plan, int pass, float seconds, const WaterMover* movers, int moverCount)
{
    moverCount = MoverCount(moverCount);
    std::memset(rows, 0, sizeof(rows));
    const auto set = [&rows](unsigned row, float x, float y, float z, float w) {
        rows[row][0] = x;
        rows[row][1] = y;
        rows[row][2] = z;
        rows[row][3] = w;
    };
    const bool first = pass == 0;
    set(0, 1.0f / kRippleCells, std::pow(physics.waveSpeed * kRippleStepSeconds / kRippleCellSize, 2.0f), physics.damping,
        kRippleCellSize);
    set(1, grid.origin[0], grid.origin[1], first ? plan.shift[0] : 0.0f, first ? plan.shift[1] : 0.0f);
    set(2, static_cast<float>(moverCount), first ? 1.0f : 0.0f, first && plan.transportOnly ? 1.0f : 0.0f, 0.0f);
    set(3, seconds + pass * kRippleStepSeconds, kShoreWaveAmplitude * physics.shoreWaves, kShoreWavesPerYard, kShoreWaveSpeed);
    for (int i = 0; i < moverCount; ++i)
    {
        const WaterMover& mover = movers[i];
        set(kRippleMoverRegister + i, mover.position[0], mover.position[1], mover.position[2], mover.strength);
        set(kRippleRadiusRegister + i, mover.radius, mover.continuous ? 1.0f : 0.0f, 0.0f, 0.0f);
    }
    set(kRippleViscosityRegister, physics.viscosity, physics.contactFade, 0.0f, 0.0f);
}

constexpr float kMoverRange = 45.0f;
constexpr float kMovingSpeed = 0.4f;
constexpr float kUnitWakeStrength = 0.022f;
constexpr float kIdleRingStrength = 0.06f;
constexpr float kSplashStrength = 0.25f;
constexpr uint32_t kIdlePulseMs = 1100;
constexpr uint32_t kSplashPulseMs = 350;
constexpr float kSplashVerticalSpeed = 3.0f;
constexpr float kSplashFullSpeed = 12.0f;
constexpr float kMaxWakeSpeed = 8.0f;
constexpr uint32_t kMotionStepMs = 30;

struct UnitMotion
{
    float position[3] = {};
    uint32_t seen = 0;
    float speed = 0.0f;
    float verticalSpeed = 0.0f;
    float heading[2] = {};
};

// Smooths a unit's speed and heading from where it is now. Samples closer together than kMotionStepMs are left out.
inline void TrackUnit(UnitMotion& unit, const float* position, uint32_t now)
{
    const uint32_t elapsed = now - unit.seen;
    if (elapsed < kMotionStepMs)
        return;
    const float seconds = elapsed / 1000.0f;
    const float dx = position[0] - unit.position[0];
    const float dy = position[1] - unit.position[1];
    const float dz = position[2] - unit.position[2];
    const float moved = std::sqrt(dx * dx + dy * dy);
    unit.speed = unit.speed * 0.6f + std::min(moved / seconds, 40.0f) * 0.4f;
    if (moved > 1.0e-3f)
    {
        const float hx = unit.heading[0] * 0.6f + dx / moved * 0.4f;
        const float hy = unit.heading[1] * 0.6f + dy / moved * 0.4f;
        const float length = std::sqrt(hx * hx + hy * hy);
        if (length > 1.0e-3f)
        {
            unit.heading[0] = hx / length;
            unit.heading[1] = hy / length;
        }
    }
    unit.verticalSpeed = std::clamp(dz / seconds, -40.0f, 40.0f);
    std::copy(position, position + 3, unit.position);
    unit.seen = now;
}

struct UnitSize
{
    float radius = 0.25f;
    float strength = 1.0f;
    float lead = 0.125f;
};

struct UnitPulses
{
    uint32_t splash = 0;
    uint32_t idle = 0;
};

// What a unit does to the water it touches: a splash, a wake while it moves, or a slow ring while it rests. Strength 0
// when nothing is due.
inline WaterMover UnitMover(const float* position, float speed, float verticalSpeed, const float* heading,
                            const UnitSize& size, uint32_t now, UnitPulses& pulses)
{
    WaterMover mover = {{position[0], position[1], position[2]}, size.radius, 0.0f, 0u};
    const float vertical = std::fabs(verticalSpeed);
    if (vertical > kSplashVerticalSpeed && now - pulses.splash >= kSplashPulseMs)
    {
        mover.radius = size.radius * 2;
        mover.strength = kSplashStrength * std::min(vertical / kSplashFullSpeed, 1.0f);
        pulses.splash = now;
        pulses.idle = now;
    }
    else if (speed > kMovingSpeed)
    {
        const float wake = std::min(speed / kMaxWakeSpeed, 1.0f);
        // Ahead of the position the game gives (about the hips) in the way it moves: a swimmer's head and shoulders
        // lead, and at swimming speed its ripples started behind the body.
        const float lead = std::min(speed * .05f, size.lead);
        mover.position[0] += heading[0] * lead;
        mover.position[1] += heading[1] * lead;
        mover.strength = kUnitWakeStrength * (0.4f + 0.6f * wake);
        mover.continuous = 1u;
    }
    else if (now - pulses.idle >= kIdlePulseMs)
    {
        mover.strength = kIdleRingStrength;
        pulses.idle = now;
    }
    mover.strength *= size.strength;
    return mover;
}
} // namespace ripples
