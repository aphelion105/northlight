#pragma once
#include "hdr_quad.h"
#include "hdr_compiled_shaders.h"
#include "saved_state.h"
#include <cstdint>

namespace NorthlightHdr {
// The game still owns its original back buffers. Render the encoded world at
// higher precision, then decode it once at the normal world/UI boundary.
// A client read can request an 8-bit view without collapsing the scene.
class SceneTarget {
    static constexpr auto Format=D3DFMT_A16B16G16R16F;
    IDirect3DTexture9* image=nullptr;
    IDirect3DSurface9* resolved=nullptr;
    IDirect3DSurface9* samples=nullptr;
    IDirect3DPixelShader9* copy=nullptr;
    unsigned width=0,height=0,sampleCount=0;
    template<class T> static void release(T*& value){if(value)value->Release();value=nullptr;}
    static bool supported(IDirect3DDevice9* device){
        D3DCAPS9 caps{};
        D3DDEVICE_CREATION_PARAMETERS creation{};
        D3DDISPLAYMODE display{};
        if(FAILED(device->GetDeviceCaps(&caps))||!(caps.PrimitiveMiscCaps&D3DPMISCCAPS_MRTINDEPENDENTBITDEPTHS)||
           FAILED(device->GetCreationParameters(&creation))||FAILED(device->GetDisplayMode(0,&display)))return false;
        IDirect3D9* api=nullptr;
        if(FAILED(device->GetDirect3D(&api))||!api)return false;
        constexpr DWORD blendable=0x00080000; // D3DUSAGE_QUERY_POSTPIXELSHADERBLENDING
        const bool ok=SUCCEEDED(api->CheckDeviceFormat(creation.AdapterOrdinal,creation.DeviceType,display.Format,
            D3DUSAGE_RENDERTARGET|blendable,D3DRTYPE_TEXTURE,Format));
        api->Release();
        return ok;
    }
public:
    SceneTarget()=default;
    SceneTarget(const SceneTarget&)=delete;
    SceneTarget& operator=(const SceneTarget&)=delete;
    ~SceneTarget(){reset();}
    void reset(){
        release(copy);release(samples);release(resolved);release(image);
        width=height=sampleCount=0;
    }
    IDirect3DSurface9* surface()const{return samples?samples:resolved;}
    std::uint64_t payloadBytes()const{return std::uint64_t(width)*height*8*(1+sampleCount);}
    bool create(IDirect3DDevice9* device,IDirect3DSurface9* logical,const D3DPRESENT_PARAMETERS& params){
        reset();
        D3DSURFACE_DESC desc{};
        if(!logical||params.SwapEffect!=D3DSWAPEFFECT_DISCARD||
           FAILED(logical->GetDesc(&desc))||!desc.Width||!desc.Height||
           (desc.Format!=D3DFMT_X8R8G8B8&&desc.Format!=D3DFMT_A8R8G8B8)||!supported(device))return false;
        width=desc.Width;height=desc.Height;
        HRESULT hr=device->CreateTexture(width,height,1,D3DUSAGE_RENDERTARGET,Format,D3DPOOL_DEFAULT,&image,nullptr);
        if(SUCCEEDED(hr))hr=image->GetSurfaceLevel(0,&resolved);
        if(SUCCEEDED(hr)&&desc.MultiSampleType!=D3DMULTISAMPLE_NONE){
            sampleCount=unsigned(desc.MultiSampleType);
            hr=device->CreateRenderTarget(width,height,Format,desc.MultiSampleType,desc.MultiSampleQuality,FALSE,&samples,nullptr);
        }
        if(SUCCEEDED(hr))hr=device->CreatePixelShader(reinterpret_cast<const DWORD*>(kHdrCopy),&copy);
        if(FAILED(hr))reset();
        return SUCCEEDED(hr);
    }
    HRESULT mirror(IDirect3DDevice9* device,IDirect3DSurface9* logical,NorthlightStateBlockPool* pool)const{
        SavedState saved(device,pool);if(!saved.ok)return E_FAIL;
        HRESULT hr=samples?device->StretchRect(samples,nullptr,resolved,nullptr,D3DTEXF_NONE):S_OK;
        if(SUCCEEDED(hr))hr=quadState(device,logical,width,height,1);
        if(SUCCEEDED(hr))hr=device->SetPixelShader(copy);
        if(SUCCEEDED(hr))hr=device->SetTexture(0,image);
        if(SUCCEEDED(hr))hr=drawQuad(device,width,height);
        return saved.restore()?hr:E_FAIL;
    }
};
}
