#pragma once
#include "apparent_horizon.h"
#include "celestial_profiles.h"
#include "horizon_haze.h"
#include "sky_lighting_decode.h"
#include "spell_fog_march.h"
#include "sun_hue.h"

namespace nl11 {
struct RegionalHaze {
    NorthlightHorizonHaze::State fog;
    NorthlightApparentHorizon::Smooth edge;

    void upload(float (&rows)[256][4],const NorthlightHorizonHaze::Settings &settings,
                const NorthlightCelestialProfiles::Profile &profile,const NorthlightWmoContext::Lighting *sky,
                const char *map,const NorthlightRegionalFog::Field *field,const NorthlightForever::SkyKey *palette,
                bool authoredFog,bool celestial,bool forever,float surfaceLight,std::uint64_t timeMs) {
        const auto now=static_cast<std::uint32_t>(timeMs);
        const float farZ=rows[0][3];
        if (fog.map!=map) edge.reset();
        fog.update(map,rows[25],rows[26],1,timeMs*.001);
        if (authoredFog) {
            std::fill_n(rows[34],4,0.f);
            return;
        }

        NorthlightCelestial::Context orbit;
        const bool hasSun=sky && celestial && NorthlightCelestial::fromWorldClock(sky->dayFraction,map,orbit);
        float targetEdge=0;
        if (hasSun) {
            NorthlightCelestial::resolveRendererSky(orbit,sky->direct,forever,map);
            NorthlightCelestialProfiles::applyDiscSize(profile,sky->direct,orbit);
            if (field) targetEdge=NorthlightApparentHorizon::sine(rows[6],orbit.sun.direction,farZ,
                [&](float x,float y,float &height) {
                    const auto sample=NorthlightSpellFog::fieldAt(*field,x,y);
                    height=sample.ground;
                    return sample.coverage>.5f;
                });
            NorthlightCelestial::clampLightElevation(orbit.sun.direction);
        }
        rows[64][3]=edge.update(targetEdge,now);

        const auto *slots=sky && sky->slotsProven?sky->slots:nullptr;
        auto hue=NorthlightSunHue::compute(slots,profile.disc[1]);
        if (palette) {
            const auto &c=palette->color;
            const auto *source=std::max({c[6][0],c[6][1],c[6][2]})>1.f/255?c[6]:c[7];
            float solar[3];
            if (NorthlightSunHue::normMax(source,solar))
                hue=NorthlightSunHue::compute(nullptr,profile.disc[1],solar);
        }
        float lift[3];
        NorthlightSunHue::horizonLift(hue,lift);
        const float night=sky?NorthlightRegionalFog::nightFactor(sky->dayFraction):0;
        auto haze=NorthlightHorizonHaze::constants(fog,settings,farZ,NorthlightCelestialProfiles::horizonHaze(profile,night),
            true,hasSun,orbit.sun.direction,orbit.sunWeight*surfaceLight,lift);
        const auto clock=NorthlightTone::clockWeights(sky?sky->dayFraction*24:-1);
        const auto look=NorthlightCelestialProfiles::appearance(profile,fog.color,true,clock);
        for (unsigned i=0;i<3;++i) haze.haze[i]*=1+look[i];
        std::copy_n(haze.haze,4,rows[34]);std::copy_n(haze.shape,3,rows[57]+1);
        std::copy_n(haze.lift,3,rows[35]+1);std::copy_n(haze.sun,2,rows[67]+2);
    }
};
}
