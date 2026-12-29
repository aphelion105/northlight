// C interface layouts let this offline test implement just the D3D9 calls it exercises.
#define CINTERFACE
#include <d3d9.h>

namespace {
IDirect3DDevice9Vtbl calls{};
IDirect3DDevice9 device{&calls};
IDirect3DTexture9Vtbl textureCalls{};
IDirect3DTexture9 texture{&textureCalls};
IDirect3DSurface9Vtbl surfaceCalls{};
IDirect3DSurface9 depth{&surfaceCalls}, target{&surfaceCalls};
IDirect3DPixelShader9Vtbl shaderCalls{};
IDirect3DPixelShader9 shader{&shaderCalls};
IDirect3DStateBlock9Vtbl stateCalls{};
IDirect3DStateBlock9 state{&stateCalls};
IDirect3DVertexBuffer9Vtbl vertexCalls{};
IDirect3DVertexBuffer9 vertices{&vertexCalls};
IDirect3DIndexBuffer9Vtbl indexCalls{};
IDirect3DIndexBuffer9 indices{&indexCalls};
unsigned char scratch[256]{};
IDirect3DSurface9* depthBinding=&depth;
bool safeCopy=false;
}

unsigned textureBinds=0, cullWrites=0, materialWrites=0, emissionWrites=0;
unsigned targetBinds=0, clears=0;
IDirect3DVertexBuffer9* RecordingVertices() {return &vertices;}
IDirect3DTexture9* RecordingTexture() {return &texture;}
bool DetachedDepthForCopy() {return safeCopy && depthBinding==&depth;}

IDirect3DDevice9* RecordingDevice()
{
    const auto ok=[](auto...)->HRESULT{return S_OK;};
    const auto release=[](auto*)->ULONG{return 1;};
    surfaceCalls.Release=release;
    shaderCalls.Release=release;
    textureCalls.Release=release;
    stateCalls.Release=release;
    stateCalls.Apply=ok;
    calls.CreateStateBlock=[](IDirect3DDevice9*,D3DSTATEBLOCKTYPE,IDirect3DStateBlock9** out)->HRESULT{
        *out=&state;return S_OK;
    };
    vertexCalls.Release=release;
    indexCalls.Release=release;
    const auto lock=[](auto*,UINT,UINT bytes,void** out,DWORD)->HRESULT{
        if(bytes>sizeof scratch)return E_FAIL;
        *out=scratch;return S_OK;
    };
    vertexCalls.Lock=lock;
    vertexCalls.Unlock=ok;
    indexCalls.Lock=lock;
    indexCalls.Unlock=ok;
    calls.CreateVertexBuffer=[](IDirect3DDevice9*,UINT,DWORD,DWORD,D3DPOOL,IDirect3DVertexBuffer9** out,HANDLE*)->HRESULT{
        *out=&vertices;return S_OK;
    };
    calls.CreateIndexBuffer=[](IDirect3DDevice9*,UINT,DWORD,D3DFORMAT,D3DPOOL,IDirect3DIndexBuffer9** out,HANDLE*)->HRESULT{
        *out=&indices;return S_OK;
    };
    textureCalls.GetLevelCount=[](IDirect3DTexture9*)->DWORD{return 1;};
    textureCalls.GetLevelDesc=[](IDirect3DTexture9*,UINT,D3DSURFACE_DESC* desc)->HRESULT{
        desc->Width=desc->Height=32;desc->Format=D3DFMT_A8R8G8B8;return S_OK;
    };
    textureCalls.GetSurfaceLevel=[](IDirect3DTexture9*,UINT,IDirect3DSurface9** out)->HRESULT{
        *out=&target;return S_OK;
    };
    calls.CreateTexture=[](IDirect3DDevice9*,UINT,UINT,UINT,DWORD,D3DFORMAT,D3DPOOL,IDirect3DTexture9** out,HANDLE*)->HRESULT{
        *out=&texture;return S_OK;
    };
    calls.DrawPrimitive=ok;
    calls.Clear=[](IDirect3DDevice9*,DWORD,const D3DRECT*,DWORD,D3DCOLOR,float,DWORD)->HRESULT{
        ++clears;return S_OK;
    };
    calls.GetRenderTarget=ok;
    calls.SetRenderTarget=[](IDirect3DDevice9*,DWORD slot,IDirect3DSurface9* rt)->HRESULT{
        if(!slot && rt==&target)safeCopy=!depthBinding;
        if(!slot && rt)++targetBinds;
        return S_OK;
    };
    calls.GetDepthStencilSurface=[](IDirect3DDevice9*,IDirect3DSurface9** out)->HRESULT{
        *out=depthBinding;return S_OK;
    };
    calls.SetDepthStencilSurface=[](IDirect3DDevice9*,IDirect3DSurface9* surface)->HRESULT{
        depthBinding=surface;return S_OK;
    };
    calls.GetDeviceCaps=[](IDirect3DDevice9*,D3DCAPS9* caps)->HRESULT{
        caps->VertexShaderVersion=D3DVS_VERSION(3,0);caps->PixelShaderVersion=D3DPS_VERSION(3,0);
        caps->MaxPixelShader30InstructionSlots=caps->MaxVertexShader30InstructionSlots=4096;
        return S_OK;
    };
    calls.CreatePixelShader=[](IDirect3DDevice9*,const DWORD*,IDirect3DPixelShader9** out)->HRESULT{
        *out=&shader;return S_OK;
    };
    calls.GetViewport=[](IDirect3DDevice9*,D3DVIEWPORT9* out)->HRESULT{
        *out={0,0,320,240,0,1};return S_OK;
    };
    calls.SetTexture=[](IDirect3DDevice9*,DWORD,IDirect3DBaseTexture9*)->HRESULT{++textureBinds;return S_OK;};
    calls.SetPixelShaderConstantF=[](IDirect3DDevice9*,UINT reg,const float*,UINT)->HRESULT{
        if(reg==2)++materialWrites;
        if(reg==10)++emissionWrites;
        return S_OK;
    };
    calls.SetRenderState=[](IDirect3DDevice9*,D3DRENDERSTATETYPE state,DWORD)->HRESULT{
        if(state==D3DRS_CULLMODE)++cullWrites;
        return S_OK;
    };
    calls.SetViewport=ok;
    calls.GetScissorRect=ok;
    calls.SetScissorRect=ok;
    calls.SetSamplerState=ok;
    calls.CreateVertexShader=ok;
    calls.CreateVertexDeclaration=ok;
    calls.SetVertexDeclaration=ok;
    calls.SetVertexShader=ok;
    calls.GetPixelShader=ok;
    calls.SetPixelShader=ok;
    calls.SetVertexShaderConstantF=ok;
    calls.SetStreamSource=ok;
    calls.SetIndices=ok;
    calls.DrawIndexedPrimitive=ok;
    return &device;
}
