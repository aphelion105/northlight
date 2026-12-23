#pragma once
// Query once per device. Only the single-level, non-shared 2048-square
// render target seen on x86 is eligible. Keep CPU-visible formats intact.
#if defined(_WIN32) && !defined(_WIN64)
struct NorthlightLegacyTarget {
    bool promote=false;
    void configure(IDirect3D9* api,IDirect3DDevice9* device){
        D3DDEVICE_CREATION_PARAMETERS cp{};
        D3DDISPLAYMODE mode{};
        if(!api||!device||FAILED(device->GetCreationParameters(&cp))||
           FAILED(api->GetAdapterDisplayMode(cp.AdapterOrdinal,&mode)))return;
        auto support=[&](D3DFORMAT format){
            return api->CheckDeviceFormat(cp.AdapterOrdinal,cp.DeviceType,mode.Format,
                D3DUSAGE_RENDERTARGET,D3DRTYPE_TEXTURE,format);
        };
        promote=support(D3DFMT_A4R4G4B4)==D3DERR_NOTAVAILABLE&&support(D3DFMT_A8R8G8B8)==D3D_OK;
    }
    bool matches(UINT w,UINT h,UINT levels,DWORD usage,D3DFORMAT format,D3DPOOL pool,HANDLE* shared)const{
        return promote&&format==D3DFMT_A4R4G4B4&&w==2048&&h==2048&&levels==1&&
            usage==D3DUSAGE_RENDERTARGET&&pool==D3DPOOL_DEFAULT&&!shared;
    }
};
#endif
