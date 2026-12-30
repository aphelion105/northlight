// Only the two production transfer/presentation methods depend on these stubs.
#include <cassert>
#include <cstdio>
#include <initializer_list>

using HRESULT=int;
using DWORD=unsigned;
using UINT=unsigned;
using HWND=void*;
struct RGNDATA {};
struct RECT { int left,top,right,bottom; };
struct D3DSURFACE_DESC { UINT Width=1,Height=1,Format=1; };
struct D3DLOCKED_RECT { int Pitch; void* pBits; };
constexpr HRESULT S_OK=0,D3DERR_WASSTILLDRAWING=-1,D3DERR_INVALIDCALL=-2,D3DERR_NOTAVAILABLE=-3;
constexpr HRESULT DXGI_ERROR_WAS_STILL_DRAWING=-4,E_FAIL=-5;
constexpr DWORD D3DLOCK_READONLY=1,D3DLOCK_DONOTWAIT=2,D3DPRESENT_DONOTWAIT=4,DXGI_PRESENT_DO_NOT_WAIT=8;
constexpr int D3DPOOL_SYSTEMMEM=0,D3DBACKBUFFER_TYPE_MONO=0,D3DTEXF_NONE=0;
constexpr int SWP_NOACTIVATE=1,SWP_NOZORDER=2,SWP_SHOWWINDOW=4,SWP_ASYNCWINDOWPOS=8;
bool FAILED(HRESULT hr){return hr<0;}
bool SUCCEEDED(HRESULT hr){return hr>=0;}
bool GetClientRect(HWND,RECT*){return false;}
bool SetWindowPos(HWND,HWND,int,int,int,int,int){return false;}
int GetLastError(){return E_FAIL;}
#define HRESULT_FROM_WIN32(x) (x)
#define IID_PPV_ARGS(x) (x)

namespace Microsoft::WRL {
template<class T> struct ComPtr {
    T* pointer=nullptr;
    T* Get()const{return pointer;}
    T** operator&(){return &pointer;}
    explicit operator bool()const{return pointer!=nullptr;}
};
}

struct IDirect3DSurface9 {
    int value=0,locks=0,unlocks=0;
    DWORD flags=0;
    HRESULT lockResult=S_OK;
    HRESULT GetDesc(D3DSURFACE_DESC* desc){*desc={};return S_OK;}
    HRESULT LockRect(D3DLOCKED_RECT* out,const RECT*,DWORD mode){
        ++locks;flags=mode;
        if(SUCCEEDED(lockResult))*out={sizeof(value),&value};
        return lockResult;
    }
    HRESULT UnlockRect(){++unlocks;return S_OK;}
};
struct ID3D11Texture2D { int value=0; };
struct Driver {
    IDirect3DSurface9 target,staging,sdrBack;
    ID3D11Texture2D back;
    int buffers=0,copies=0,allocations=0,readbacks=0,updates=0,presents=0,gpuCalls=0;
    DWORD dxgiFlags=0;
    bool gpuImmediate=false;
    HRESULT readbackResult=S_OK,presentResult=S_OK;
    HRESULT GetBuffer(UINT,ID3D11Texture2D** out){++buffers;*out=&back;return S_OK;}
    HRESULT GetBackBuffer(UINT,UINT,int,IDirect3DSurface9** out){*out=&sdrBack;return S_OK;}
    HRESULT StretchRect(IDirect3DSurface9* src,const RECT*,IDirect3DSurface9* dst,const RECT*,int){
        ++copies;dst->value=src->value;return S_OK;
    }
    HRESULT CreateOffscreenPlainSurface(UINT,UINT,UINT,int,IDirect3DSurface9** out,void*){
        ++allocations;*out=&staging;return S_OK;
    }
    HRESULT GetRenderTargetData(IDirect3DSurface9* src,IDirect3DSurface9* dst){
        ++readbacks;
        if(SUCCEEDED(readbackResult))dst->value=src->value;
        return readbackResult;
    }
    void UpdateSubresource(ID3D11Texture2D* dst,UINT,void*,const void* pixels,UINT pitch,UINT){
        assert(pitch==sizeof(int));++updates;dst->value=*static_cast<const int*>(pixels);
    }
    HRESULT Present(UINT,DWORD flags){++presents;dxgiFlags=flags;return presentResult;}
};
struct Output {
    Driver driver;
    Driver *device=&driver,*chain=&driver,*context=&driver;
    Microsoft::WRL::ComPtr<IDirect3DSurface9> renderTarget{&driver.target},readback;
    bool sdr=false,on12=false,lockableOutput=false;
    HWND window=nullptr,outputWindow=nullptr;
    int outputWidth=0,outputHeight=0,interval=1;
    HRESULT transferGpu(bool immediate){++driver.gpuCalls;driver.gpuImmediate=immediate;return S_OK;}
#include "hdr_native_methods.inc"
    HRESULT frame(DWORD flags){return present(nullptr,nullptr,nullptr,nullptr,flags);}
};

int main(){
    constexpr auto now=D3DPRESENT_DONOTWAIT;
    for(bool sdr:{false,true}){
        Output out;
        out.sdr=sdr;
        auto& d=out.driver;
        RECT rect{};
        assert(out.present(&rect,nullptr,nullptr,nullptr,now)==D3DERR_INVALIDCALL);
        d.sdrBack.value=d.target.value=11;
        assert(out.frame(now)==DXGI_ERROR_WAS_STILL_DRAWING);
        assert(!d.buffers&&!d.copies&&!d.allocations&&!d.readbacks&&!d.staging.locks&&!d.updates&&!d.presents);
        d.sdrBack.value=d.target.value=22;
        assert(out.frame(0)==S_OK);
        assert(d.copies==int(sdr)&&d.allocations==1&&d.readbacks==1&&d.staging.unlocks==1);
        assert(d.updates==1&&d.presents==1&&d.back.value==22&&d.dxgiFlags==0);
        d.sdrBack.value=d.target.value=33;
        assert(out.frame(now)==DXGI_ERROR_WAS_STILL_DRAWING);
        assert(d.copies==int(sdr)&&d.readbacks==1&&d.updates==1&&d.presents==1);
        d.readbackResult=E_FAIL;
        assert(out.frame(0)==E_FAIL&&d.presents==1&&d.back.value==22);
        d.readbackResult=S_OK;
        assert(out.frame(0)==S_OK&&d.back.value==33&&d.allocations==1);
    }
    for(auto error:{D3DERR_WASSTILLDRAWING,D3DERR_INVALIDCALL,D3DERR_NOTAVAILABLE,E_FAIL}){
        Output out;
        auto& d=out.driver;
        out.lockableOutput=true;
        d.target.lockResult=error;
        assert(out.frame(now)==(error==E_FAIL?E_FAIL:DXGI_ERROR_WAS_STILL_DRAWING));
        assert(out.lockableOutput&&d.target.flags==(D3DLOCK_READONLY|D3DLOCK_DONOTWAIT));
        assert(!d.target.unlocks&&!d.allocations&&!d.readbacks&&!d.updates&&!d.presents);
        d.target.lockResult=S_OK;d.target.value=42;
        assert(out.frame(now)==S_OK&&d.dxgiFlags==DXGI_PRESENT_DO_NOT_WAIT);
        assert(d.target.unlocks==1&&d.back.value==42);
        d.target.lockResult=D3DERR_INVALIDCALL;d.target.value=77;
        assert(out.frame(0)==S_OK&&!out.lockableOutput&&d.back.value==77&&d.readbacks==1);
        assert(out.frame(now)==DXGI_ERROR_WAS_STILL_DRAWING&&d.readbacks==1&&d.presents==2);
    }
    {
        Output out;
        out.sdr=out.lockableOutput=true;
        auto& d=out.driver;
        for(auto error:{D3DERR_WASSTILLDRAWING,D3DERR_INVALIDCALL,D3DERR_NOTAVAILABLE,D3DERR_WASSTILLDRAWING}){
            ++d.sdrBack.value;
            d.target.lockResult=error;
            assert(out.frame(now)==DXGI_ERROR_WAS_STILL_DRAWING);
            assert(out.lockableOutput&&d.target.flags==(D3DLOCK_READONLY|D3DLOCK_DONOTWAIT));
            assert(!d.target.unlocks&&!d.allocations&&!d.readbacks&&!d.updates&&!d.presents);
        }
        d.sdrBack.value=99;d.target.lockResult=S_OK;
        assert(out.frame(0)==S_OK&&d.target.flags==D3DLOCK_READONLY);
        assert(d.back.value==99&&d.target.unlocks==1&&d.updates==1&&d.presents==1&&!d.dxgiFlags&&!d.readbacks);
    }
    // The transfer entry point is public. Staging is blocking even if the
    // surface has already been allocated by an earlier normal present.
    for(bool warm:{false,true}){
        Output out;
        auto& d=out.driver;
        if(warm){d.target.value=11;assert(out.transferCpu(false)==S_OK);}
        d.target.value=22;
        const auto hr=out.transferCpu(true);
        if(hr!=DXGI_ERROR_WAS_STILL_DRAWING){
            std::fprintf(stderr,"Immediate CPU transfer status=%d readbacks=%d updates=%d\n",hr,d.readbacks,d.updates);
            return 1;
        }
        assert(d.buffers==int(warm)&&d.allocations==int(warm)&&d.readbacks==int(warm));
        assert(d.staging.locks==int(warm)&&d.updates==int(warm)&&d.back.value==(warm?11:0));
        d.target.value=33;
        assert(out.transferCpu(false)==S_OK&&d.back.value==33&&d.allocations==1&&!d.presents);
    }
    Output gpu;
    gpu.on12=true;gpu.driver.presentResult=DXGI_ERROR_WAS_STILL_DRAWING;
    assert(gpu.frame(now)==DXGI_ERROR_WAS_STILL_DRAWING);
    assert(gpu.driver.gpuCalls==1&&gpu.driver.gpuImmediate&&gpu.driver.dxgiFlags==DXGI_PRESENT_DO_NOT_WAIT);
    assert(!gpu.driver.readbacks&&!gpu.driver.updates);
    std::puts("Native CPU output respects nonblocking presentation and recovers on blocking retries.");
}
