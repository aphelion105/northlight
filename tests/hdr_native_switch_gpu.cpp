#include <windows.h>
#include <d3d9.h>
#include <cassert>
#include <cstdio>
#include "hdr_output_native.h"

using Microsoft::WRL::ComPtr;
using Space=NorthlightHdr::NativeColorSpace;

int main(){
    std::setvbuf(stdout,nullptr,_IONBF,0);
    const HWND window=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"Northlight HDR transition test",WS_POPUP|WS_VISIBLE,
        20,20,280,160,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    assert(window);
    const HMODULE module=LoadLibraryExW(L"d3d9.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    assert(module);
    const auto create=reinterpret_cast<NorthlightHdr::Create9On12>(GetProcAddress(module,"Direct3DCreate9On12"));
    assert(create);
    NorthlightHdr::On12Override on12={TRUE};
    ComPtr<IDirect3D9> api;
    api.Attach(create(D3D_SDK_VERSION,&on12,1));
    assert(api);
    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed=TRUE;pp.BackBufferWidth=280;pp.BackBufferHeight=160;
    pp.BackBufferFormat=D3DFMT_X8R8G8B8;pp.BackBufferCount=2;
    pp.SwapEffect=D3DSWAPEFFECT_DISCARD;pp.hDeviceWindow=window;
    pp.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
    ComPtr<IDirect3DDevice9> device;
    assert(SUCCEEDED(api->CreateDevice(0,D3DDEVTYPE_HAL,window,
        D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_PUREDEVICE|D3DCREATE_FPU_PRESERVE,&pp,&device)));

    NorthlightHdr::NativeOutputQueue queue;
    for(unsigned cycle=0;cycle<15;++cycle){
        for(const auto color:{Space::Hdr10,Space::Sdr,Space::ScRgb,Space::Sdr}){
            NorthlightHdr::NativeOutputChain chain;
            ComPtr<IDirect3DSurface9> target;
            assert(chain.create(device.Get(),pp,color==Space::Sdr?nullptr:target.GetAddressOf(),color,queue)==S_OK);
            assert(chain.gpuTransfer());
            for(unsigned frame=0;frame<16;++frame){
                if(target)assert(SUCCEEDED(device->ColorFill(target.Get(),nullptr,0xffff0000)));
                else assert(SUCCEEDED(device->Clear(0,nullptr,D3DCLEAR_TARGET,0xff00ff00,1,0)));
                assert(SUCCEEDED(chain.present(nullptr,nullptr,window,nullptr,0)));
                MSG msg;
                while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE))DispatchMessageW(&msg);
            }
        }
        std::printf("Cycle %u: HDR10, SDR, scRGB, SDR\n",cycle+1);
    }
    queue={};
    device.Reset();
    DestroyWindow(window);
    std::puts("PASS: native HDR and SDR presentation and device shutdown");
}
