#pragma once
#include <algorithm>
#include <cmath>

namespace NorthlightCelestialHalo {
constexpr unsigned Samples=32;
// Fixed equal-area disc samples for native cloud transmission.
inline void offset(unsigned i,float& x,float& y){
    const float radius=std::sqrt((float(i)+.5f)/Samples);
    const float angle=float(i)*2.39996322972865332f;
    x=radius*std::cos(angle);y=radius*std::sin(angle);
}

}
