#pragma once

#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <utility>

namespace NorthlightHdr {

// Windows SDK d3d9on12.h is absent from the MinGW headers.
struct On12Override {
    BOOL enable;
    IUnknown* device;
    IUnknown* queues[2];
    UINT queueCount,nodeMask;
};
using Create9On12=IDirect3D9*(WINAPI*)(UINT,On12Override*,UINT);
inline constexpr GUID On12Iid={0xe7fda234,0xb589,0x4049,{0x94,0x0d,0x88,0x78,0x97,0x75,0x31,0xc8}};
struct On12Device : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetD3D12Device(REFIID,void**)=0;
    virtual HRESULT STDMETHODCALLTYPE UnwrapUnderlyingResource(IDirect3DResource9*,ID3D12CommandQueue*,REFIID,void**)=0;
    virtual HRESULT STDMETHODCALLTYPE ReturnUnderlyingResource(IDirect3DResource9*,UINT,UINT64*,ID3D12Fence**)=0;
};

// Keep SDR startup independent of the optional Windows presentation libraries.
class OutputLibrary {
    HMODULE handle=nullptr;
public:
    OutputLibrary()=default;
    OutputLibrary(const OutputLibrary&)=delete;
    OutputLibrary& operator=(const OutputLibrary&)=delete;
    ~OutputLibrary(){if(handle)FreeLibrary(handle);}
    template<class T> T lookup(const wchar_t* dll,const char* name){
        if(!handle)handle=LoadLibraryExW(dll,nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        return handle?reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(handle,name))):nullptr;
    }
};

enum class NativeColorSpace { Sdr, ScRgb, Hdr10 };

struct NativeOutputQueue {
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    Microsoft::WRL::ComPtr<ID3D12Fence> fence;
    UINT64 sequence=0;
};

class NativeOutputChain {
    OutputLibrary dxgi,d3d11; // Outlive the COM interfaces they supply.
    Microsoft::WRL::ComPtr<IDirect3DDevice9> device;
    Microsoft::WRL::ComPtr<IDirect3DSurface9> renderTarget,readback;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    Microsoft::WRL::ComPtr<IDXGISwapChain3> chain;
    static constexpr UINT BufferCount=2;
    struct CopyFrame {
        Microsoft::WRL::ComPtr<ID3D12Resource> back;
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
        UINT64 done=0;
    };
    Microsoft::WRL::ComPtr<On12Device> on12;
    Microsoft::WRL::ComPtr<IDirect3DTexture9> renderTexture;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> commands;
    NativeOutputQueue* gpu=nullptr;
    CopyFrame copies[BufferCount];
    HANDLE fenceEvent=nullptr;
    HWND window=nullptr;
    HWND outputWindow=nullptr;
    LONG outputWidth=0,outputHeight=0;
    UINT interval=1;
    bool sdr=false,lockableOutput=false;
    bool returnedToD3d9=false;

    HRESULT wait(UINT64 value,bool immediate=false){
        if(!value)return S_OK;
        const UINT64 complete=gpu->fence->GetCompletedValue();
        if(complete==UINT64_MAX)return DXGI_ERROR_DEVICE_REMOVED;
        if(complete>=value)return S_OK;
        if(immediate)return DXGI_ERROR_WAS_STILL_DRAWING;
        const HRESULT hr=gpu->fence->SetEventOnCompletion(value,fenceEvent);
        if(FAILED(hr))return hr;
        return WaitForSingleObject(fenceEvent,INFINITE)==WAIT_OBJECT_0?S_OK:E_FAIL;
    }

    HRESULT createGpu(IDirect3DDevice9* source,const D3DSURFACE_DESC& desc,D3DFORMAT format,
                      NativeOutputQueue& shared){
        Microsoft::WRL::ComPtr<ID3D12Device> device12;
        HRESULT hr=on12->GetD3D12Device(IID_PPV_ARGS(&device12));
        if(FAILED(hr))return hr;
        // D3D9On12 can hold interop waits across changes in the output format.
        if(!shared.queue){
            D3D12_COMMAND_QUEUE_DESC queueDesc{};
            if(FAILED(hr=device12->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&shared.queue))))return hr;
        }
        if(!shared.fence&&FAILED(hr=device12->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&shared.fence))))return hr;
        gpu=&shared;
        fenceEvent=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if(!fenceEvent)return HRESULT_FROM_WIN32(GetLastError());
        for(auto& copy:copies){
            if(FAILED(hr=device12->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&copy.allocator))))return hr;
        }
        if(FAILED(hr=device12->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,copies[0].allocator.Get(),
            nullptr,IID_PPV_ARGS(&commands)))||FAILED(hr=commands->Close()))return hr;
        if(FAILED(hr=source->CreateTexture(desc.Width,desc.Height,1,D3DUSAGE_RENDERTARGET,
            format,D3DPOOL_DEFAULT,&renderTexture,nullptr)))return hr;
        return renderTexture->GetSurfaceLevel(0,&renderTarget);
    }

    HRESULT transferGpu(bool immediate){
        auto& copy=copies[chain->GetCurrentBackBufferIndex()];
        HRESULT hr=wait(copy.done,immediate);
        if(FAILED(hr)||FAILED(hr=copy.allocator->Reset())||
           FAILED(hr=commands->Reset(copy.allocator.Get(),nullptr)))return hr;

        Microsoft::WRL::ComPtr<ID3D12Resource> input;
        hr=on12->UnwrapUnderlyingResource(renderTexture.Get(),gpu->queue.Get(),IID_PPV_ARGS(&input));
        if(FAILED(hr)){commands->Close();return hr;}

        D3D12_RESOURCE_BARRIER barriers[2]{};
        auto transition=[](D3D12_RESOURCE_BARRIER& barrier,ID3D12Resource* resource,D3D12_RESOURCE_STATES copyState){
            barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COMMON,copyState};
        };
        transition(barriers[0],input.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(barriers[1],copy.back.Get(),D3D12_RESOURCE_STATE_COPY_DEST);
        commands->ResourceBarrier(2,barriers);
        commands->CopyResource(copy.back.Get(),input.Get());
        for(auto& barrier:barriers)std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
        commands->ResourceBarrier(2,barriers);
        hr=commands->Close();
        if(SUCCEEDED(hr)){
            ID3D12CommandList* lists[]={commands.Get()};
            gpu->queue->ExecuteCommandLists(1,lists);
            hr=gpu->queue->Signal(gpu->fence.Get(),gpu->sequence+1);
            if(SUCCEEDED(hr))copy.done=++gpu->sequence;
        }
        ID3D12Fence* complete=gpu->fence.Get();
        const HRESULT returned=SUCCEEDED(hr)
            ?on12->ReturnUnderlyingResource(renderTexture.Get(),1,&copy.done,&complete)
            :on12->ReturnUnderlyingResource(renderTexture.Get(),0,nullptr,nullptr);
        returnedToD3d9=SUCCEEDED(returned);
        return FAILED(hr)?hr:returned;
    }

public:
    ~NativeOutputChain(){
        if(outputWindow)ShowWindowAsync(outputWindow,SW_HIDE);
        if(fenceEvent){
            // The transfer fence precedes Present. Drain the queue through
            // the last Present before releasing the swap chain and its HWND.
            if(SUCCEEDED(gpu->queue->Signal(gpu->fence.Get(),gpu->sequence+1)))++gpu->sequence;
            if(SUCCEEDED(wait(gpu->sequence))&&returnedToD3d9){
                // ReturnUnderlyingResource defers synchronization until the next D3D9
                // use. A synchronous readback retires it before D3D9 destroys this texture.
                D3DSURFACE_DESC desc{};
                if(SUCCEEDED(renderTarget->GetDesc(&desc))&&SUCCEEDED(device->CreateOffscreenPlainSurface(
                    desc.Width,desc.Height,desc.Format,D3DPOOL_SYSTEMMEM,&readback,nullptr)))
                    device->GetRenderTargetData(renderTarget.Get(),readback.Get());
            }
            CloseHandle(fenceEvent);
        }
        // Release the translated resource while its external queue and fences
        // are still alive. D3D9On12 can retire deferred interop waits here.
        renderTarget.Reset();
        renderTexture.Reset();
        for(auto& copy:copies)copy.back.Reset();
        chain.Reset();
        if(outputWindow&&!DestroyWindow(outputWindow))PostMessageW(outputWindow,WM_CLOSE,0,0);
    }
    bool gpuTransfer()const{return on12!=nullptr;}
    bool isSdr()const{return sdr;}
    const char* transferName()const{
        if(gpuTransfer())return "D3D9On12 GPU";
        return lockableOutput?"D3D9 CPU readback (direct lock)":"D3D9 CPU readback (staging)";
    }

    HRESULT create(IDirect3DDevice9* source,const D3DPRESENT_PARAMETERS& pp,IDirect3DSurface9** back,
                   NativeColorSpace color,NativeOutputQueue& shared){
        using Microsoft::WRL::ComPtr;
        sdr=color==NativeColorSpace::Sdr;
        const bool hdr10=color==NativeColorSpace::Hdr10;
        ComPtr<IDXGIFactory4> factory;
        const auto createFactory=dxgi.lookup<decltype(&CreateDXGIFactory1)>(L"dxgi.dll","CreateDXGIFactory1");
        if(!createFactory)return E_NOINTERFACE;
        HRESULT hr=createFactory(IID_PPV_ARGS(&factory));
        if(FAILED(hr))return hr;

        ComPtr<IDirect3DSurface9> logicalBack;
        D3DSURFACE_DESC desc{};
        if(FAILED(hr=source->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&logicalBack))||
           FAILED(hr=logicalBack->GetDesc(&desc)))return hr;
        source->QueryInterface(On12Iid,reinterpret_cast<void**>(on12.GetAddressOf()));
        const D3DFORMAT format=sdr?D3DFMT_A8R8G8B8:hdr10?D3DFMT_A2B10G10R10:D3DFMT_A16B16G16R16F;
        ComPtr<ID3D11Device> device11;
        IUnknown* swapOwner=nullptr;
        if(on12){
            if(FAILED(hr=createGpu(source,desc,format,shared)))return hr;
            swapOwner=gpu->queue.Get();
        }else{
            // Older systems can still present classic D3D9 through system memory.
            const auto createDevice=d3d11.lookup<decltype(&D3D11CreateDevice)>(L"d3d11.dll","D3D11CreateDevice");
            if(!createDevice)return E_NOINTERFACE;
            // This surface receives the final output pass only. A lockable
            // target can expose its pixels without a second D3D9 surface copy.
            lockableOutput=SUCCEEDED(source->CreateRenderTarget(desc.Width,desc.Height,format,
                D3DMULTISAMPLE_NONE,0,TRUE,&renderTarget,nullptr));
            if(!lockableOutput&&FAILED(hr=source->CreateRenderTarget(desc.Width,desc.Height,format,
                D3DMULTISAMPLE_NONE,0,FALSE,&renderTarget,nullptr)))return hr;
            if(FAILED(hr=createDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,
                nullptr,0,D3D11_SDK_VERSION,&device11,nullptr,&context)))return hr;
            swapOwner=device11.Get();
        }
        device=source;

        DXGI_SWAP_CHAIN_DESC1 swap{};
        swap.Width=desc.Width;swap.Height=desc.Height;
        swap.Format=sdr?DXGI_FORMAT_B8G8R8A8_UNORM:hdr10?DXGI_FORMAT_R10G10B10A2_UNORM:DXGI_FORMAT_R16G16B16A16_FLOAT;
        swap.SampleDesc.Count=1;swap.BufferCount=BufferCount;
        swap.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        swap.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
        swap.AlphaMode=DXGI_ALPHA_MODE_IGNORE;
        window=pp.hDeviceWindow;
        interval=pp.PresentationInterval==D3DPRESENT_INTERVAL_IMMEDIATE?0:1;
        // A flip chain on the game's HWND can leave its last frame in front of
        // successful D3D9 Presents after the HDR chain is released.
        outputWindow=CreateWindowExW(WS_EX_NOPARENTNOTIFY|WS_EX_TRANSPARENT,L"STATIC",nullptr,
            WS_CHILD|WS_DISABLED,0,0,0,0,window,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!outputWindow)return HRESULT_FROM_WIN32(GetLastError());
        ComPtr<IDXGISwapChain1> base;
        if(FAILED(hr=factory->CreateSwapChainForHwnd(swapOwner,outputWindow,&swap,nullptr,nullptr,&base))||
           FAILED(hr=base.As(&chain)))return hr;
        if(on12){
            for(UINT i=0;i<BufferCount;++i){
                if(FAILED(hr=chain->GetBuffer(i,IID_PPV_ARGS(&copies[i].back))))return hr;
            }
        }
        factory->MakeWindowAssociation(window,DXGI_MWA_NO_ALT_ENTER|DXGI_MWA_NO_WINDOW_CHANGES);
        const auto colorSpace=sdr?DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709:
            hdr10?DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
        UINT supported=0;
        if(FAILED(hr=chain->CheckColorSpaceSupport(colorSpace,&supported)))return hr;
        if(!(supported&DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT))return D3DERR_NOTAVAILABLE;
        if(FAILED(hr=chain->SetColorSpace1(colorSpace)))return hr;
        return back?renderTarget.CopyTo(back):S_OK;
    }

    HRESULT transferCpu(bool immediate){
        if(immediate&&!lockableOutput)return DXGI_ERROR_WAS_STILL_DRAWING;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> back;
        HRESULT hr=chain->GetBuffer(0,IID_PPV_ARGS(&back));
        if(FAILED(hr))return hr;
        auto* source=renderTarget.Get();
        D3DLOCKED_RECT pixels{};
        if(lockableOutput){
            const DWORD flags=D3DLOCK_READONLY|(immediate?D3DLOCK_DONOTWAIT:0);
            hr=source->LockRect(&pixels,nullptr,flags);
            if(hr==D3DERR_WASSTILLDRAWING)return DXGI_ERROR_WAS_STILL_DRAWING;
            if(FAILED(hr)&&hr!=D3DERR_INVALIDCALL&&hr!=D3DERR_NOTAVAILABLE)return hr;
            // A driver may reject only the optional DONOTWAIT flag. Leave
            // normal locks available and never fall back to a blocking copy.
            if(FAILED(hr)&&immediate)return DXGI_ERROR_WAS_STILL_DRAWING;
            if(FAILED(hr))lockableOutput=false;
        }
        if(!lockableOutput){
            if(!readback){
                D3DSURFACE_DESC desc{};
                if(FAILED(hr=source->GetDesc(&desc))||FAILED(hr=device->CreateOffscreenPlainSurface(
                    desc.Width,desc.Height,desc.Format,D3DPOOL_SYSTEMMEM,&readback,nullptr)))return hr;
            }
            if(FAILED(hr=device->GetRenderTargetData(source,readback.Get())))return hr;
            source=readback.Get();
            if(FAILED(hr=source->LockRect(&pixels,nullptr,D3DLOCK_READONLY)))return hr;
        }
        context->UpdateSubresource(back.Get(),0,nullptr,pixels.pBits,UINT(pixels.Pitch),0);
        return source->UnlockRect();
    }

    HRESULT present(const RECT* source,const RECT* destination,HWND overrideWindow,const RGNDATA*,DWORD flags){
        if(source||destination||(overrideWindow&&overrideWindow!=window))return D3DERR_INVALIDCALL;
        const bool immediate=(flags&D3DPRESENT_DONOTWAIT)!=0;
        // GetRenderTargetData has no nonblocking mode. Reject this transfer
        // before copying SDR or touching a flip-chain buffer.
        if(immediate&&!on12&&!lockableOutput)return DXGI_ERROR_WAS_STILL_DRAWING;
        if(sdr){
            Microsoft::WRL::ComPtr<IDirect3DSurface9> back;
            HRESULT hr=device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&back);
            if(SUCCEEDED(hr))hr=device->StretchRect(back.Get(),nullptr,renderTarget.Get(),nullptr,D3DTEXF_NONE);
            if(FAILED(hr))return hr;
        }
        const HRESULT hr=on12?transferGpu(immediate):transferCpu(immediate);
        if(FAILED(hr))return hr;
        RECT area{};
        if(GetClientRect(window,&area)&&area.right>0&&area.bottom>0&&
           (area.right!=outputWidth||area.bottom!=outputHeight)){
            if(!SetWindowPos(outputWindow,nullptr,0,0,area.right,area.bottom,
                SWP_NOACTIVATE|SWP_NOZORDER|SWP_SHOWWINDOW|SWP_ASYNCWINDOWPOS))return HRESULT_FROM_WIN32(GetLastError());
            outputWidth=area.right;outputHeight=area.bottom;
        }
        return chain->Present(interval,immediate?DXGI_PRESENT_DO_NOT_WAIT:0);
    }
};
}
