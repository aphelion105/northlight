#pragma once
#include <cmath>

namespace NorthlightSceneCoverage {
// A 288-unit world crop leaves this much travel for an in-flight build.
// Refresh and retention thresholds belong to the consumers of the crop.
inline constexpr float BuildDistance=96.f;

template<class Position>
inline bool within(Position center,Position eye,double radius=BuildDistance){
    const double x=double(center.x)-eye.x,y=double(center.y)-eye.y,z=double(center.z)-eye.z;
    return std::isfinite(x)&&std::isfinite(y)&&std::isfinite(z)&&x*x+y*y+z*z<=radius*radius;
}
}
