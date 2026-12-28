#pragma once
// The imported-fog medium and per-source constant bank, shared by every backend
// that draws the Forever atmosphere. The profile scales the authored layers, then
// each light source overwrites its own rows. All backends use the same medium.
#include "forever_atmosphere.h"
#include "celestial_profiles.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace NorthlightImportedFog {
// The stock full-screen glow reads the finished scene. Applying it after
// authored fog lights the integrated shafts twice. SDR bloom has already
// run here, while HDR bloom is scheduled later in the linear resolve.
inline constexpr bool ownsWorldGlow(bool hdr,bool fogDrawn,bool sdrBloomDrawn,float hdrBloomStrength=0.f){
    return fogDrawn&&(hdr?hdrBloomStrength>0.f:sdrBloomDrawn);
}

struct Medium {float airDensity=0,heightScale=1,fogStrength=1;};

// Profile density at this time of day, multiplied by the profile's fog strength.
inline Medium medium(const NorthlightCelestialProfiles::Profile& profile,float night){
    Medium m;
    m.airDensity=NorthlightCelestialProfiles::fogDensity(profile,night)*profile.fogStrength;
    m.heightScale=NorthlightCelestialProfiles::fogHeightScale(profile,night);
    m.fogStrength=profile.fogStrength;
    return m;
}

// The layer's night response follows the resolved sun. The clock separately
// interpolates the regional density and height in medium(). Apply each once.
inline void scaleLayers(NorthlightForever::Frame& frame,const Medium& m,float sunWeight=1.f){
    if(!frame.valid)return;
    const float night=std::isfinite(sunWeight)?1.f-std::clamp(sunWeight,0.f,1.f):0.f;
    for(auto& layer:frame.layer){
        layer.p[1]*=1.f+(std::max(layer.p[2],0.f)-1.f)*layer.flag[0]*night;
        layer.p[1]*=m.airDensity;
        layer.p[3]/=m.heightScale;
        layer.p[6]/=m.heightScale;
        if(layer.flag[1]>0){layer.p[5]*=m.heightScale;layer.p[7]*=m.heightScale;}
    }
}

// The source-independent rows. `ground` is the regional fog field's ground level
// at the camera, or 0 without a field. `shadowGain` is 0 when shafts are off.
inline void base(const NorthlightForever::Frame& frame,float farZ,float sourceWeight,float rain,float ground,float shadowGain,bool noise,float (&bank)[38][4]){
    NorthlightForever::constants(frame,bank,std::clamp(farZ,128.f,4000.f),sourceWeight);
    NorthlightForever::rainAmbient(bank,rain);
    bank[0][3]=ground;
    for(unsigned layer=0;layer<3;++layer)bank[9][layer]*=shadowGain;
    if(!noise)std::fill_n(bank[34],3,0.f);
}

// D3D11 retains the source separately until its shadow bindings are ready.
inline float directGain(const NorthlightCelestialProfiles::Profile& palette,unsigned body,bool clockOnly,float weight,float underwaterScale,float transmission){
    float gain=weight*underwaterScale*palette.fogGain[body]*palette.glowStrength[body];
    // A clock-only moon has no measured native glow.
    if(body==1&&clockOnly)gain*=.06f;
    return gain*transmission;
}

inline void tintLayers(float (*colors)[4],const float* hue,float mix){
    if(!(mix>0))return;
    const auto luminance=[](const float* rgb){return rgb[0]*.2126f+rgb[1]*.7152f+rgb[2]*.0722f;};
    const float luma=std::max(luminance(hue),.001f);
    for(unsigned layer=0;layer<3;++layer){
        float* color=colors[layer];
        const float scale=luminance(color)/luma;
        for(unsigned channel=0;channel<3;++channel)
            color[channel]+=(hue[channel]*scale-color[channel])*mix;
    }
}

// Regional skies synthesize the solar lobe from the clock. Animated native
// sky artwork is not a measurement of that sun. Use the same weather as the
// disc, before any separately modelled procedural cloud transmission.
inline float skyTransmission(const NorthlightForever::Frame& frame,unsigned body,float measured,float weather){
    return frame.regional&&body==0?weather:measured;
}
inline float anisotropy(const NorthlightForever::Frame& frame,unsigned layer,unsigned body,bool clockOnly){
    return NorthlightForever::fogAnisotropy(frame.layer[layer].p[10],body==0&&(clockOnly||frame.regional));
}

// One light source's rows over a copy of the base bank. `transmission` is the
// caller's product of every factor that dims this source before it reaches the fog.
inline void source(const NorthlightForever::Frame& frame,const NorthlightCelestialProfiles::Profile& palette,unsigned source,bool clockOnly,bool godrays,float sourceWeight,float underwaterScale,float transmission,float (&bank)[38][4]){
    for(unsigned i=0;i<3;++i)
        bank[6][i]=anisotropy(frame,i,source,clockOnly);
    bank[11][3]=godrays?directGain(palette,source,clockOnly,sourceWeight,underwaterScale,transmission):0.f;
    tintLayers(bank+12,palette.glow[source],palette.glowMix[source]);
    // Keep base() shadow contrast intact. Scaling it by transmission too
    // leaks T*(1-T) of the direct beam through a fully occluded cell.
}
}
