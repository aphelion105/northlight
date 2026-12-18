#pragma once

// The caller owns the current-frame distance target and its sampler. A grid
// can be reused only for the same depth convention as the lighting pass.
namespace NorthlightComposite {
enum class Fog { Missing, InComposite, Separate };
struct DistancePasses { bool main,room; };

inline constexpr DistancePasses distancePasses(bool currentGrid,bool hdr,bool probeView,
        bool mainAllowed,bool dry,Fog fog,bool local){
    const bool usable=currentGrid&&!hdr&&!probeView;
    // The separate-fog shader keeps the runtime local-light gate. The fused
    // room shader removes both gates, so it needs both real inputs.
    return {usable&&mainAllowed,usable&&dry&&
        (fog==Fog::Separate||(fog==Fog::InComposite&&local))};
}
}
