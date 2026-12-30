#pragma once
#include <string_view>

// The native overlay and ReShade store the same numeric values in the INI.
// A null label leaves ordinary toggles and sliders in the host's hands.
namespace NorthlightSettings {
inline const char* qualityModeLabel(std::string_view key,int value) {
    if (key=="ShadowProvider") return value?"Northlight":"Game";
    if (key=="AutoNormalFilter") return value?"Filtered":"Legacy";
    if (key=="AutoHeightPolarity") return value==0?"Automatic":value==1?"Raise bright areas":"Raise dark areas";
    if (key=="AutoBumpTerrain" || key=="AutoBumpWalls" || key=="AutoBumpGrass" || key=="AutoBumpModels")
        return value==0?"Off":value==1?"Normal maps":value==2?"Normal maps + POM":"Displacement + normals";
    return nullptr;
}
inline const char* hdrColorSpaceLabel(bool pq) {
    return pq?"HDR10 (Rec. 2020, PQ)":"scRGB (linear Rec. 709)";
}
}
