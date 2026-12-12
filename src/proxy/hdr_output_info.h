#pragma once
#include <windows.h>
#include <cwchar>
#include <string>

namespace NorthlightHdr {
struct OutputInfo {
    HMONITOR monitor=nullptr;bool available=false,hdr=false;
    float minimum=0,maximum=0,fullFrame=0;
    wchar_t device[32]{};
    std::string profile,name;

    // A current DXGI factory and matching output identify the same target.
    // Only the stable profile and name can be borrowed. Color space and
    // luminance must come from this sample even on a stationary display.
    bool reuseIdentity(const OutputInfo& prior,bool force,bool stale){
        if(force||stale||!available||!prior.available||!monitor||monitor!=prior.monitor||
           !device[0]||std::wcsncmp(device,prior.device,32)||prior.profile.empty())return false;
        profile=prior.profile;
        name=prior.name;
        return true;
    }
};
}
