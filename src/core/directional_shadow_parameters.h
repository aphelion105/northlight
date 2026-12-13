#pragma once
#include <algorithm>

namespace NorthlightDirectionalShadow {
struct Tuning {
    float strength, softness, radius;
    constexpr Tuning(unsigned percent, unsigned softnessPercent, unsigned radiusPercent)
        : strength(percent*.01f), softness(softnessPercent*.01f), radius(radiusPercent*.01f) {}

    // Some hosts reuse .w for a feature flag or probe history.
    void write(float (&row)[4]) const {
        row[0]=strength;
        row[1]=softness;
        row[2]=radius;
    }
};

// The raw value also gates shadow creation and can be zero. The active
// world receiver requires a positive denominator and saturates at one.
constexpr float gain(unsigned percent) { return percent*.0085f; }
constexpr float receiverGain(unsigned percent) { return std::clamp(gain(percent),.01f,1.f); }
} // namespace NorthlightDirectionalShadow
