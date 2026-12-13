#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include "../settings/hdr_settings_contract.h"
#include "hdr_units.h"
#include "wide_bloom_layout.h"

// Shared by the D3D9 proxies, D3D11 and source-linked Vulkan. The hosts own
// the clock, world observations, target lifetimes and draw submission.
namespace NorthlightHdrPipeline {
using Values=std::array<float,NorthlightHdrSettingsContract::Count>;
constexpr unsigned MeterSide=64,ReduceSide=8;

struct Controls {
    bool requested=false;
    float paperWhite,uiWhite,maxNits,contrast,exposure;
    bool autoExposure,autoPeak,wideBloom,hdr10;
    float bloom,legacyExpansion,minEV,maxEV,lightT90,darkT90;

    Controls(){apply(NorthlightHdrSettingsContract::defaults());requested=false;}
    explicit Controls(const Values& values){apply(values);}
    void apply(const Values& values){
        using namespace NorthlightHdrSettingsContract;
        requested=values[Enabled]>.5f;paperWhite=values[PaperWhite];uiWhite=values[UIWhite];maxNits=values[MaxNits];
        contrast=values[Contrast];exposure=values[Exposure];autoExposure=values[ExposureMode]>.5f;
        autoPeak=values[PeakMode]>.5f;bloom=values[BloomStrength];wideBloom=values[WideBloom]>.5f;
        legacyExpansion=values[LegacyExpansion];minEV=values[AutoMinEV];maxEV=values[AutoMaxEV];
        lightT90=values[LightAdaptation];darkT90=values[DarkAdaptation];hdr10=values[ColorSpace]>.5f;
    }
    bool meterWorld(bool validWorld)const{return autoExposure&&validWorld;}
};

// A view is borrowed for one draw. Keep the last accepted camera by value.
// Backends without an observed world (menus, diagnostics) pass an empty view.
struct View {
    const char* map=nullptr;
    float x=0,y=0,z=0,reference=ReferenceGrey;
    bool valid()const{return map&&*map&&std::isfinite(x)&&std::isfinite(y)&&std::isfinite(z);}
};
struct CameraHistory {
    std::string map;
    float x=0,y=0,z=0;
    bool cut(const View& view)const{
        const float dx=view.x-x,dy=view.y-y,dz=view.z-z;
        return !view.valid()||map!=view.map||dx*dx+dy*dy+dz*dz>40.f*40.f;
    }
    void accept(const View& view){
        if(!view.valid()){map.clear();return;}
        if(map!=view.map)map=view.map;
        x=view.x;y=view.y;z=view.z;
    }
};

// c2 for the encoded legacy highlight meter or the linear exposure meter.
// Each reduction reads an 8x8 footprint, ending at a single statistics texel.
inline void meterRow(float (&row)[4],bool encoded,unsigned sourceSide=0){
    row[0]=row[1]=sourceSide?1.f/sourceSide:0;
    row[2]=encoded?1.f:0.f;row[3]=0;
}

// c3 and c4 of HdrAdapt. A cut or invalid history snaps to the target EV.
inline void adaptation(const Controls& controls,float seconds,float reference,bool historyReady,bool cut,
                       float (&timing)[4],float (&limits)[4]){
    const bool reset=!historyReady||cut;
    timing[0]=!reset&&std::isfinite(seconds)?std::clamp(seconds,0.f,60.f):0.f;
    timing[1]=controls.lightT90;timing[2]=controls.darkT90;
    timing[3]=std::isfinite(reference)&&reference>0?reference:ReferenceGrey;
    limits[0]=controls.minEV;limits[1]=controls.maxEV;limits[2]=reset?1.f:0.f;limits[3]=0;
}

// c0 and c1 are also used by the legacy HdrWorld conversion.
inline void grade(float paperWhite,float peakNits,float contrast,float exposure,float (*rows)[4]){
    const float peak=std::max(scRgb(peakNits),1.f);
    const float white=std::min(scRgb(paperWhite),peak);
    rows[0][0]=rows[0][1]=rows[0][2]=white;rows[0][3]=peak;
    rows[1][0]=contrast;rows[1][1]=std::exp2(exposure);
    rows[1][2]=rows[1][3]=0;
}

// c0..c2 of HdrWorldLinear. Display detection is already resolved by
// outputNits. Keep its scRGB scale, EV gain and highlight shoulder together.
inline void presentation(const Controls& controls,const NorthlightHdrSettingsContract::OutputNits& output,
                         bool metered,bool bloomReady,NorthlightBloom::Layout halo,float (*rows)[4]){
    grade(output.paperWhite,output.peak,controls.contrast,controls.exposure,rows);
    const float span=rows[0][3]-rows[0][0];
    rows[1][2]=metered?1.f:0.f;rows[1][3]=bloomReady?controls.bloom:0.f;
    rows[2][0]=span>.000001f?-1.44269504089f/span:0.f;rows[2][1]=span;
    halo.presentation(rows[2]);
}
}
