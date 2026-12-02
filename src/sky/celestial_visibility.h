#pragma once
#include <algorithm>
#include <cmath>

namespace NorthlightCelestial {
// Disc area above the true horizon, weighted by the native billboard fade.
// DNPlanet::ClipGeometry is opaque .4 yards above the eye on its 12-yard plane.
inline constexpr float NativeFadeSine=.4f/12;
inline float discVisibility(float elevationSine,float angularRadius){
    if(!std::isfinite(elevationSine)||!std::isfinite(angularRadius)||!(angularRadius>0))return 0;
    const float r=std::sin(angularRadius);
    if(elevationSine-r>=NativeFadeSine)return 1;
    if(elevationSine+r<=0)return 0;
    constexpr int Rows=32;float seen=0,area=0;
    for(int i=0;i<Rows;++i){
        const float v=-1+(i+.5f)*2/Rows,width=std::sqrt(1-v*v);
        seen+=width*std::clamp((elevationSine+v*r)/NativeFadeSine,0.f,1.f);area+=width;
    }
    return seen/area;
}
}
