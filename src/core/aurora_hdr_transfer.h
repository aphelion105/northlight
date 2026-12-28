#pragma once
#include <algorithm>
#include <cmath>

namespace NorthlightAuroraSource {
inline float hdrGain(float legacyExpansion){
    return std::exp2(std::isfinite(legacyExpansion)?std::clamp(legacyExpansion,0.f,2.f):0.f);
}
// Encoded additive targets cannot sample their destination. Approximate
// overlap with a pair of equal contributions. Preserve the native sum,
// add only linear excess, then split the encoded result between draws.
// D3D9 can accumulate the excess directly in its separate linear sky.
inline constexpr float AdditivePair=2.f;
}
