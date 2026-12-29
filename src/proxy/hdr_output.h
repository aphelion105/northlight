#pragma once
#include <windows.h>
#include <dxgi1_6.h>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <vector>
#include <cstdint>
#include <sstream>
#include <wrl/client.h>
#include "hdr_presentation.h"
#include "hdr_output_info.h"
#include "hdr_compiled_shaders.h"
#include "hdr_quad.h"
#include "saved_state.h"
#if defined(_WIN64) || defined(NORTHLIGHT_X86_D3D9ON12)
#include <optional>
#include "hdr_output_native.h"
#endif

namespace NorthlightHdr {
inline std::string outputUtf8(const wchar_t* value){int n=WideCharToMultiByte(CP_UTF8,0,value,-1,nullptr,0,nullptr,nullptr);if(n<=1)return "";std::string out(n,0);WideCharToMultiByte(CP_UTF8,0,value,-1,out.data(),n,nullptr,nullptr);out.pop_back();return out;}
inline void outputIdentity(OutputInfo& output){
    UINT32 pathsCount=0,modesCount=0;std::wstring identity;
    if(GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,&pathsCount,&modesCount)==ERROR_SUCCESS){
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathsCount);std::vector<DISPLAYCONFIG_MODE_INFO> modes(modesCount);
        if(QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&pathsCount,paths.data(),&modesCount,modes.data(),nullptr)==ERROR_SUCCESS)for(unsigned i=0;i<pathsCount;++i){
            const auto& path=paths[i];DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};source.header={DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME,sizeof source,path.sourceInfo.adapterId,path.sourceInfo.id};
            if(DisplayConfigGetDeviceInfo(&source.header)!=ERROR_SUCCESS||std::wcscmp(source.viewGdiDeviceName,output.device))continue;
            DISPLAYCONFIG_TARGET_DEVICE_NAME target{};target.header={DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME,sizeof target,path.targetInfo.adapterId,path.targetInfo.id};
            if(DisplayConfigGetDeviceInfo(&target.header)==ERROR_SUCCESS){identity=target.monitorDevicePath;output.name=outputUtf8(target.monitorFriendlyDeviceName);}break;
        }
    }
    // No transient GDI ordinal is persisted when a stable target identity is unavailable.
    if(!identity.empty()){std::uint64_t hash=14695981039346656037ull;for(wchar_t c:identity){hash^=std::towlower(c);hash*=1099511628211ull;}std::ostringstream out;out<<std::hex<<hash;output.profile=out.str();}
    if(output.name.empty())output.name=outputUtf8(output.device);
}

// Windows output state is independent of Vulkan surface-format support: a
// driver can expose scRGB while Windows is currently presenting SDR.
class OutputMonitor {
    HMODULE module=nullptr;IDXGIFactory1* factory=nullptr;
    HMONITOR candidate=nullptr;ULONGLONG candidateSince=0,lastCheck=0;
    using CreateFactory=HRESULT(WINAPI*)(REFIID,void**);
public:
    OutputInfo info;
    unsigned identityQueries=0,identityReuses=0;
    OutputMonitor()=default;OutputMonitor(const OutputMonitor&)=delete;
    OutputMonitor& operator=(const OutputMonitor&)=delete;
    ~OutputMonitor(){if(factory)factory->Release();if(module)FreeLibrary(module);}
    bool sample(HWND window,bool force=false){
        const auto now=GetTickCount64();const auto selected=MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST);
        if(selected!=candidate){candidate=selected;candidateSince=now;}
        const bool stale=factory&&!factory->IsCurrent();
        const bool moved=selected!=info.monitor&&now-candidateSince>=100;
        if(!force&&!stale&&!moved&&lastCheck&&now-lastCheck<250)return false;
        if(!force&&!stale&&selected!=info.monitor&&now-candidateSince<100&&info.monitor)return false;
        lastCheck=now;
        if(stale){factory->Release();factory=nullptr;}
        if(!factory){
            if(!module)module=LoadLibraryExW(L"dxgi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
            auto create=module?reinterpret_cast<CreateFactory>(reinterpret_cast<void*>(GetProcAddress(module,"CreateDXGIFactory1"))):nullptr;
            if(create)create(__uuidof(IDXGIFactory1),reinterpret_cast<void**>(&factory));
        }
        OutputInfo next;next.monitor=selected;
        if(factory)for(UINT ai=0;!next.available;++ai){
            IDXGIAdapter1* adapter=nullptr;if(factory->EnumAdapters1(ai,&adapter)!=S_OK)break;
            for(UINT oi=0;!next.available;++oi){
                IDXGIOutput* output=nullptr;if(adapter->EnumOutputs(oi,&output)!=S_OK)break;
                DXGI_OUTPUT_DESC desc{};
                if(SUCCEEDED(output->GetDesc(&desc))&&desc.AttachedToDesktop&&desc.Monitor==selected){
                    IDXGIOutput6* advanced=nullptr;DXGI_OUTPUT_DESC1 color{};
                    if(SUCCEEDED(output->QueryInterface(__uuidof(IDXGIOutput6),reinterpret_cast<void**>(&advanced)))){
                        if(SUCCEEDED(advanced->GetDesc1(&color))){
                            next.available=true;next.hdr=color.ColorSpace==DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
                            next.minimum=std::isfinite(color.MinLuminance)?color.MinLuminance:0;
                            next.maximum=std::isfinite(color.MaxLuminance)?color.MaxLuminance:0;
                            next.fullFrame=std::isfinite(color.MaxFullFrameLuminance)?color.MaxFullFrameLuminance:0;
                            std::wmemcpy(next.device,color.DeviceName,32);
                        }
                        advanced->Release();
                    }
                }
                output->Release();
            }
            adapter->Release();
        }
        if(next.available){
            if(next.reuseIdentity(info,force,stale))++identityReuses;
            else {outputIdentity(next);++identityQueries;}
        }
        const bool changed=next.monitor!=info.monitor||next.profile!=info.profile||next.available!=info.available||next.hdr!=info.hdr||
            next.minimum!=info.minimum||next.maximum!=info.maximum||next.fullFrame!=info.fullFrame;
        info=next;return changed;
    }
};

class OutputChain {
    IDirect3DSwapChain9* chain=nullptr;
#if defined(_WIN64) || defined(NORTHLIGHT_X86_D3D9ON12)
    NativeOutputQueue nativeQueue;
    std::optional<NativeOutputChain> native;
#endif
    Microsoft::WRL::ComPtr<IDirect3DTexture9> linearOutput;
    Microsoft::WRL::ComPtr<IDirect3DSurface9> pqTarget;
    Microsoft::WRL::ComPtr<IDirect3DPixelShader9> pqShader;
    D3DSURFACE_DESC pqDesc{};
    IDirect3DDevice9* pqDevice=nullptr;

    HRESULT createTarget(IDirect3DDevice9* calls,const Presentation& state,IDirect3DSurface9** back,
                         IDirect3DDevice9* backend,bool hdr10){
#if defined(_WIN64) || defined(NORTHLIGHT_X86_D3D9ON12)
        if(state.nativeOutput)
            return native.emplace().create(backend?backend:calls,state.logical,back,
                hdr10?NativeColorSpace::Hdr10:NativeColorSpace::ScRgb,nativeQueue);
#endif
        auto physical=state.logical;
        physical.BackBufferFormat=hdr10?D3DFMT_A2B10G10R10:D3DFMT_A16B16G16R16F;
        physical.EnableAutoDepthStencil=FALSE;
        // Only the original game back buffer participates in CPU locks.
        physical.Flags&=~D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
        HRESULT hr=calls->CreateAdditionalSwapChain(&physical,&chain);
        Microsoft::WRL::ComPtr<SwapExtension> ext;
        if(SUCCEEDED(hr))hr=chain->QueryInterface(SwapIid,reinterpret_cast<void**>(ext.GetAddressOf()));
        if(FAILED(hr))return hr;
        if(!state.formatsPrepared)ext->UnlockAdditionalFormats();
        const unsigned encoding=hdr10?Hdr10Pq:ScRgb;
        if(!ext->CheckColorSpaceSupport(encoding))return D3DERR_NOTAVAILABLE;
        hr=ext->SetColorSpace(encoding);
        return FAILED(hr)?hr:chain->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,back);
    }

    HRESULT createHdr10(IDirect3DDevice9* calls,const Presentation& state,IDirect3DSurface9** back,
                        IDirect3DDevice9* backend){
        HRESULT hr=createTarget(calls,state,pqTarget.GetAddressOf(),backend,true);
        if(SUCCEEDED(hr))hr=pqTarget->GetDesc(&pqDesc);
        if(SUCCEEDED(hr))hr=calls->CreateTexture(pqDesc.Width,pqDesc.Height,1,D3DUSAGE_RENDERTARGET,
                                                D3DFMT_A16B16G16R16F,D3DPOOL_DEFAULT,&linearOutput,nullptr);
        if(SUCCEEDED(hr))hr=calls->CreatePixelShader(reinterpret_cast<const DWORD*>(kHdr10Output),&pqShader);
        if(SUCCEEDED(hr))pqDevice=calls;
        return FAILED(hr)?hr:linearOutput->GetSurfaceLevel(0,back);
    }

    HRESULT encodeHdr10(NorthlightStateBlockPool* pool){
        auto* calls=pqDevice;
        SavedState saved(calls,pool);
        if(!saved.ok)return E_FAIL;
        HRESULT hr=calls->BeginScene();
        if(FAILED(hr))return hr;
        hr=quadState(calls,pqTarget.Get(),pqDesc.Width,pqDesc.Height);
        if(SUCCEEDED(hr))hr=calls->SetPixelShader(pqShader.Get());
        if(SUCCEEDED(hr))hr=calls->SetTexture(0,linearOutput.Get());
        if(SUCCEEDED(hr))hr=drawQuad(calls,pqDesc.Width,pqDesc.Height);
        const HRESULT end=calls->EndScene();
        return FAILED(hr)?hr:end;
    }
public:
    OutputChain()=default;OutputChain(const OutputChain&)=delete;
    OutputChain& operator=(const OutputChain&)=delete;
    ~OutputChain(){shutdown();}
    void shutdown(){
        reset();
#if defined(_WIN64) || defined(NORTHLIGHT_X86_D3D9ON12)
        nativeQueue={};
#endif
    }
    void reset(){linearOutput.Reset();pqTarget.Reset();pqShader.Reset();pqDevice=nullptr;if(chain){chain->Release();chain=nullptr;}
#if defined(_WIN64) || defined(NORTHLIGHT_X86_D3D9ON12)
        native.reset();
#endif
    }
    bool exists()const{
#if defined(_WIN64) || defined(NORTHLIGHT_X86_D3D9ON12)
        if(native)return true;
#endif
        return chain!=nullptr;
    }
    IDirect3DSwapChain9* get()const{return chain;}
    bool hdr10()const{return pqShader!=nullptr;}
    HRESULT createNativeSdr(IDirect3DDevice9* backend,const D3DPRESENT_PARAMETERS& logical){
#if defined(_WIN64) || defined(NORTHLIGHT_X86_D3D9ON12)
        const HRESULT hr=native.emplace().create(backend,logical,nullptr,NativeColorSpace::Sdr,nativeQueue);
        if(FAILED(hr))native.reset();
        return hr;
#else
        return D3DERR_NOTAVAILABLE;
#endif
    }
    bool nativeSdr()const{
#if defined(_WIN64) || defined(NORTHLIGHT_X86_D3D9ON12)
        return native&&native->isSdr();
#else
        return false;
#endif
    }
    const char* nativeTransfer()const{
#if defined(_WIN64) || defined(NORTHLIGHT_X86_D3D9ON12)
        if(native)return native->transferName();
#endif
        return "unavailable";
    }
    HRESULT create(IDirect3DDevice9* calls,Presentation& state,IDirect3DSurface9** back,IDirect3DDevice9* backend=nullptr){
        *back=nullptr;reset();state.active=false;
        state.reason=state.ineligible();if(state.reason)return state.lastStatus=S_FALSE;
        if(state.settings.hdr10){
            const HRESULT status=createHdr10(calls,state,back,backend);
            if(SUCCEEDED(status)){state.active=true;state.reason="active";return state.lastStatus=S_OK;}
            reset();
        }
        const HRESULT hr=createTarget(calls,state,back,backend,false);
        if(FAILED(hr)){
            reset();state.reason=state.nativeOutput?"native-scRGB-create-failed":"hdr-additional-swapchain-failed";
            state.lastStatus=hr;return S_FALSE;
        }
        state.active=true;state.reason=state.settings.hdr10?"HDR10 unavailable. Using scRGB.":"active";
        return state.lastStatus=S_OK;
    }
    HRESULT present(const RECT* source,const RECT* destination,HWND window,const RGNDATA* dirty,
                    DWORD flags=0,NorthlightStateBlockPool* pool=nullptr){
        if(hdr10()){
            const HRESULT hr=encodeHdr10(pool);
            if(FAILED(hr))return hr;
        }
#if defined(_WIN64) || defined(NORTHLIGHT_X86_D3D9ON12)
        if(native)return native->present(source,destination,window,dirty,flags);
#endif
        return chain?chain->Present(source,destination,window,dirty,flags):D3DERR_INVALIDCALL;
    }
};
}
