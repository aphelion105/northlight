#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include "../sky/moon_cloud_field.h"

namespace nl11 {
using Microsoft::WRL::ComPtr;
struct CloudLayer {
    ComPtr<ID3D11ShaderResourceView> atlas;
    float coverage=0;
    bool artwork=false,forever=false;

    bool init(ID3D11Device *d) {
        using namespace NorthlightMoonClouds;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=desc.Height=Size; desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R8_UNORM; desc.BindFlags=D3D11_BIND_SHADER_RESOURCE; desc.Usage=D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA data{NorthlightMoonClouds::atlas().data(),Size,0};
        ComPtr<ID3D11Texture2D> texture;
        return SUCCEEDED(d->CreateTexture2D(&desc,&data,&texture)) &&
               SUCCEEDED(d->CreateShaderResourceView(texture.Get(),nullptr,&atlas));
    }
};
}
