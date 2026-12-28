#pragma once
#include <dxgi1_6.h>
#include <memory>

namespace NorthlightHdrDisplay {
struct Release {
    void operator()(IUnknown* object) const { object->Release(); }
};

// Match the output of the window, including on hybrid and multi-monitor systems.
// The caller chooses how to load DXGI and when to refresh its factory.
inline bool advancedOutput(IDXGIFactory1* factory,HWND window,float& peak){
    if(!factory||!window)return false;
    const HMONITOR monitor=MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST);
    for(UINT a=0;;++a){
        IDXGIAdapter1* adapter=nullptr;
        if(FAILED(factory->EnumAdapters1(a,&adapter)))return false;
        const std::unique_ptr<IDXGIAdapter1,Release> adapterOwner(adapter);
        for(UINT i=0;;++i){
            IDXGIOutput* out=nullptr;
            if(FAILED(adapter->EnumOutputs(i,&out)))break;
            const std::unique_ptr<IDXGIOutput,Release> outputOwner(out);
            IDXGIOutput6* advanced=nullptr;
            if(FAILED(out->QueryInterface(__uuidof(IDXGIOutput6),reinterpret_cast<void**>(&advanced))))continue;
            const std::unique_ptr<IDXGIOutput6,Release> advancedOwner(advanced);
            DXGI_OUTPUT_DESC1 desc{};
            if(SUCCEEDED(advanced->GetDesc1(&desc))&&desc.Monitor==monitor){
                peak=desc.MaxLuminance;
                return desc.ColorSpace==DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
            }
        }
    }
}
}
