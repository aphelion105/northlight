#pragma once
#include "d3d11_contact.h"

namespace nl11 {
// FXC keeps the SM3 sampler register but can independently assign the SM5 texture register.
struct WaterProgram {
    ComPtr<ID3D11PixelShader> shader;
    int materials[16]{};
    template<size_t N> bool init(ID3D11Device *device,const BYTE (&bytes)[N]) {
        std::fill_n(materials,16,-1);
        const char *names[]={"sDepth","sOpaqueDepth","sSceneBefore","sSceneWithWater","sWaterLevel","sRememberedSky",
            "sRipples","sSeabed","sShore","sRingMap","sSurfaceDetail","sSurfaceSlopes","sReflection","sReflectionHit",
            "sUnderwaterScene","sUnderwaterThickness","sBoatPaths","sNativeLiquid","sPreviousSky","sLavaCells","sLavaNoise",
            "sLavaFoam","sLavaRand","sLavaFlow","sLavaHalo","sBakeInput","sBakeTable","sPreviousLevel","regionalLiquidCells"};
        ComPtr<ID3D11ShaderReflection> reflection;
        if (FAILED(D3DReflect(bytes,N,IID_PPV_ARGS(&reflection)))) return false;
        D3D11_SHADER_DESC desc{}; reflection->GetDesc(&desc);
        for (UINT i=0;i<desc.BoundResources;++i) {
            D3D11_SHADER_INPUT_BIND_DESC binding{}; reflection->GetResourceBindingDesc(i,&binding);
            if (binding.Type!=D3D_SIT_TEXTURE) continue;
            // Caustic receivers and sample-frequency shoreline passes use explicit Load slots.
            if (binding.BindPoint>=30 && binding.BindPoint<=35) continue;
            if (binding.BindPoint>=16) return false;
            if (!strcmp(binding.Name,"sBounceNear")) materials[binding.BindPoint]=3;
            if (!strcmp(binding.Name,"sBounceFar")) materials[binding.BindPoint]=4;
            if (!strcmp(binding.Name,"sLavaScene")) materials[binding.BindPoint]=2;
            if (!strcmp(binding.Name,"sFarGround")) materials[binding.BindPoint]=25;
            if (!strcmp(binding.Name,"sUpdatedSky")) materials[binding.BindPoint]=18;
            if (!strcmp(binding.Name,"sNoiseLattice")) materials[binding.BindPoint]=14;
            if (!strcmp(binding.Name,"sFoamPoints")) materials[binding.BindPoint]=15;
            if (!strcmp(binding.Name,"sUnderwaterFoam")) materials[binding.BindPoint]=10;
            if (!strcmp(binding.Name,"sUnderwaterScenery")) materials[binding.BindPoint]=12;
            if (!strcmp(binding.Name,"sUnderwaterSceneryDepth")) materials[binding.BindPoint]=13;
            const char *fill[]={"sColour","sHit","sCoarserColour","sCoarserHit"};
            for (int j=0;j<int(std::size(fill));++j) if (!strcmp(binding.Name,fill[j])) materials[binding.BindPoint]=j;
            for (int j=0;j<int(std::size(names));++j) if (!strcmp(binding.Name,names[j])) materials[binding.BindPoint]=j;
        }
        return SUCCEEDED(device->CreatePixelShader(bytes,N,nullptr,&shader));
    }
    void bind(ID3D11DeviceContext *ctx,ID3D11ShaderResourceView *const *inputs) const {
        ID3D11ShaderResourceView *views[16]{};
        for (int i=0;i<16;++i) if (materials[i]>=0) views[i]=inputs[materials[i]];
        ctx->PSSetShaderResources(0,16,views);
        ctx->PSSetShader(shader.Get(),nullptr,0);
    }
};
}
