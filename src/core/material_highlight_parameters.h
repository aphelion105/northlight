#pragma once
#include <algorithm>

namespace NorthlightMaterialHighlights {
// Inputs common to the D3D11 and Vulkan register layouts.
struct Surface {
    float sun,moon;
    template<class Profile> Surface(const Profile& profile,float weight,float wetness)
        : sun(std::max(profile.sunSurfaceSpecular,profile.sunWetStoneSpecular*wetness)*
              std::clamp((weight-.6f)*2.5f,0.f,1.f)),
          moon(profile.moonTerrainSpecular*(1-weight)*
               (profile.sunSurfaceSpecular>0?std::clamp((.6f-weight)*2.5f,0.f,1.f):1.f)) {}
};

struct Foliage {
    float transmission,reflection,crown;
    Foliage(bool leaves,bool crowns,bool moon,float gain,float elevation,float facing)
        : transmission(leaves?gain*.22f:0.f),reflection(leaves?gain*(moon?.65f:.54f):0.f),
          crown(crowns?gain*(moon?1.f:std::clamp((.8f-elevation)*2.2f,0.f,1.f))*
                std::clamp(facing,0.f,1.f)*.35f:0.f) {}
};
}
