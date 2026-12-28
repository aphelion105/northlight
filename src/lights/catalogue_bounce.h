#pragma once
#include "world_local_lights.h"
#include "../gi/world_gi.h"

namespace NorthlightLocalLights {
inline constexpr float BounceRadius=520.f;

// Indirect light uses the complete geometry neighbourhood, independent of the
// visible lamp budget. Native-only emitters have no stable catalogue position.
inline void appendBounce(const std::vector<Light>& sources,std::vector<NorthlightGI::PointLight>& out) {
    using NorthlightGI::Vec3;
    constexpr float pi=3.14159265f;
    for (const auto& source:sources) {
        if (source.flags&RequiresNative) continue;
        const auto& p=source.position;
        const auto& c=source.diffuse;
        out.push_back({Vec3(p[0],p[1],p[2]),Vec3(c[0],c[1],c[2])*pi,
                       source.attenuationStart,source.attenuationEnd});
    }
}
}
