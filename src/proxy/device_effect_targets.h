#pragma once
#include <memory>
#include <utility>

// Effect-owned GPU allocations, shared by the scene copy, AO and the HDR input.
// The Device brackets their lifetime with releaseResources and Reset.
struct NorthlightDeviceEffectTargets {
    struct ReleaseSceneResource {
        template<class T> void operator()(T* resource)const{resource->Release();}
    };
    // Member destruction releases the surface before its parent texture.
    std::unique_ptr<IDirect3DTexture9,ReleaseSceneResource> scene;
    std::unique_ptr<IDirect3DSurface9,ReleaseSceneResource> sceneSurface;
    IDirect3DTexture9 *depthTex = nullptr, *ao = nullptr, *aoRaw = nullptr;
    IDirect3DSurface9 *aoSurface = nullptr, *aoRawSurface = nullptr;
    IDirect3DPixelShader9 *aoPS = nullptr, *aoBlurPS = nullptr, *aoBlurNoWaterPS = nullptr, *aoContactBloomPS = nullptr, *aoOnlyPS = nullptr, *contactBloomPS = nullptr, *compositePS = nullptr;
    bool aoBlurNoWaterRefused=false;
    IDirect3DPixelShader9* compositeNeutralPS=nullptr;
    bool compositeNeutralRefused=false;
    UINT width = 0, height = 0;
    D3DFORMAT sceneFormat = D3DFMT_UNKNOWN, depthSnapshotFormat = D3DFMT_UNKNOWN;
    bool df24Refused = false; // the device refused a DF24 depth snapshot: INTZ for the session
};
