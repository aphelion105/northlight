#pragma once
#include "settings_service.h"

namespace NorthlightSettings {
inline HdrStatus vulkanHdrStatus(const std::array<float,NorthlightHdrSettingsContract::Count>& values,
                                 float displayPeak,bool active,bool pq){
    namespace H=NorthlightHdrSettingsContract;
    HdrStatus status;
    status.active=active;
    if(!active){status.reason="Vulkan is presenting SDR";return status;}
    const auto output=H::outputNits(values,displayPeak);
    status.colorSpace=pq?"HDR10 (Rec.2020 / PQ)":"scRGB (linear Rec.709)";
    status.detectedPeak=displayPeak;
    status.effectivePeak=output.peak;
    status.peakSource=values[H::PeakMode]<.5f?"Manual":output.measured?"Windows calibration / display metadata":"Fallback";
    status.paperWhite=output.paperWhite;
    status.uiWhite=output.uiWhite;
    return status;
}
}
