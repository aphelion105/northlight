#pragma once
#include <algorithm>
#include <cmath>

namespace TideglassUnderwater {
constexpr unsigned AirObservationMs = 200;

inline bool observeAir(bool seesSky, bool hasObservation, unsigned long long elapsedMs) {
    return seesSky && (!hasObservation || elapsedMs >= AirObservationMs);
}

struct Lighting {
    float daylight, distanceAsDepth;
};

// c66.zw. Retain the distance falloff even when daylight is disabled.
// Slime and an unknown surface height have no shallow-water contribution.
inline Lighting lighting(bool water, float depth, float gradientDepth, float daylight) {
    const float shallow=water?std::clamp(1.f-depth/(2.f*std::max(.01f,gradientDepth)),0.f,1.f):0.f;
    return {.45f*shallow*daylight, .5f-.35f*shallow};
}

// Slime has no foam of its own. Water shows the mirrored scenery only together with its foam.
struct Passes {
    bool scenery, foam;
};
inline Passes passes(bool slime, bool sharedFoam, bool underwaterScenery, bool screenReflections) {
    const bool scenery=underwaterScenery&&screenReflections;
    return {scenery,!slime&&(sharedFoam||scenery)};
}
enum class Shader { Basic, Foam, Scenery, SlimeScenery };
// foam: the foam pass has drawn this frame.
inline Shader shader(bool slime, bool foam, bool scenery) {
    if (slime) return scenery?Shader::SlimeScenery:Shader::Basic;
    if (!foam) return Shader::Basic;
    return scenery?Shader::Scenery:Shader::Foam;
}

// How overcast the water is, from the game's storm weight and how near its fog closes in, times OvercastWater.
inline float overcast(float stormWeight, float fogEnd, float setting) {
    constexpr float FoggiestFogEnd=200.f, ClearFogEnd=800.f;
    const float clearFog=std::clamp((fogEnd-FoggiestFogEnd)/(ClearFogEnd-FoggiestFogEnd),0.f,1.f);
    return (1.f-(1.f-std::clamp(stormWeight,0.f,1.f))*clearFog)*setting;
}
// Water under fog, cloud or rain: less light reaches the bottom and the grey sky's reflection dominates, so the
// colours turn duller and greyer, shallow and deep closer together, tinted a little by the fog.
template<class Style> Style weathered(Style style, const float* fog, float amount) {
    if (amount<=0.f) return style;
    constexpr float FogTint=.35f, Dimming=.15f;
    const auto luma=[](const float* rgb) { return .2126f*rgb[0]+.7152f*rgb[1]+.0722f*rgb[2]; };
    const float fogLuma=std::max(luma(fog),1.e-3f);
    for (float* rgb : {style.shallowColor, style.deepColor, style.abyssColor}) {
        const float light=luma(rgb);
        for (int i=0;i<3;++i) {
            const float muted=light+(fog[i]/fogLuma*light-light)*FogTint;
            rgb[i]=(rgb[i]+(muted-rgb[i])*amount)*(1.f-Dimming*amount);
        }
    }
    return style;
}

// Remembered sky is valid only for the same map and weather kind. Each
// host checks those identities before computing this continuous fade.
inline float skyWeight(float age, float distance, float lightChange, float intensityChange) {
    return std::clamp(std::min({(120.f-age)/60.f, (96.f-distance)/48.f,
        (.15f-lightChange)/.10f, (.3f-std::abs(intensityChange))/.2f}),0.f,1.f);
}
inline float distance(const float* a, const float* b) {
    float squared=0;
    for (unsigned i=0;i<3;++i) {
        const float delta=a[i]-b[i];
        squared+=delta*delta;
    }
    return std::sqrt(squared);
}
} // namespace TideglassUnderwater
