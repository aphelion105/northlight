#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace NorthlightCelestialHalo {
// Opposite pairs on eight equal-area annuli. A straight edge across the
// centre transmits half the energy regardless of its orientation.
constexpr unsigned SolarSamples=16;
using SolarPattern=std::array<std::array<float,2>,SolarSamples>;
inline const SolarPattern& solarPattern(){
    static const SolarPattern taps=[]{
        SolarPattern p{};
        for(unsigned i=0;i<SolarSamples/2;++i){
            const float radius=std::sqrt((2*i+1.f)/SolarSamples);
            const float angle=(float(i)+.5f)*2.39996323f;
            p[2*i]={radius*std::cos(angle),radius*std::sin(angle)};
            p[2*i+1]={-p[2*i][0],-p[2*i][1]};
        }
        return p;
    }();
    return taps;
}

constexpr unsigned Samples=32;
// Fixed equal-area disc samples for native cloud transmission.
inline void offset(unsigned i,float& x,float& y){
    const float radius=std::sqrt((float(i)+.5f)/Samples);
    const float angle=float(i)*2.39996322972865332f;
    x=radius*std::cos(angle);y=radius*std::sin(angle);
}

}
