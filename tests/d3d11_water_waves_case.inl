#include "d3d11_water_waves.h"

static void testWaterWaveMoments(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    constexpr UINT n=32;
    constexpr auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
    Texture normals,slopes,water,opaque;
    for (auto *texture:{&normals,&slopes})
        check(texture->create(dev,n,n,fmt,fmt,{1,0},true),"Wave detail texture");
    for (auto *texture:{&water,&opaque})
        check(texture->create(dev,n,n,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},false),"Wave detail depth");
    std::vector<float> depths(n*n,.975f);
    ctx->UpdateSubresource(water.texture.Get(),0,nullptr,depths.data(),n*4,0);
    std::fill(depths.begin(),depths.end(),.99f);ctx->UpdateSubresource(opaque.texture.Get(),0,nullptr,depths.data(),n*4,0);
    WaterWaves waves;WaterProgram ordinary;
    ctx->VSSetShader(renderer.vs.Get(),nullptr,0);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    check(waves.prepare(dev,ctx) && waves.fine.shader && ordinary.init(dev,bytes_TideglassDetail),"Water wave material variants");
    float c[256][4]{};
    c[0][2]=c[0][3]=n;c[1][0]=c[1][1]=1.f/n;
    c[2][0]=c[2][1]=c[3][0]=c[3][2]=c[3][3]=1;c[3][1]=-1;
    c[4][0]=c[5][1]=1;c[6][2]=-1;c[7][2]=40;c[8][3]=1;
    c[9][0]=12;c[9][1]=.9f;c[9][3]=.7f;c[15][0]=100;c[15][1]=120;c[15][2]=c[15][3]=1;
    c[21][3]=128;c[22][3]=8;c[23][1]=1;c[27][0]=c[27][1]=1;c[28][3]=32;c[89][1]=.8f;
    c[45][0]=2;c[45][3]=-1;c[47][1]=.85f;c[47][3]=1;
    ID3D11SamplerState *samplers[16];std::fill_n(samplers,16,renderer.point.Get());ctx->PSSetSamplers(0,16,samplers);
    ID3D11ShaderResourceView *src[29]={water.srv.Get(),opaque.srv.Get()};
    const D3D11_VIEWPORT vp{0,0,float(n),float(n),0,1};ctx->RSSetViewports(1,&vp);
    D3D11_TEXTURE2D_DESC desc;normals.texture->GetDesc(&desc);
    desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Wave detail staging");
    const auto pixel=[&](Texture &t,UINT x,UINT y) {
        ctx->CopyResource(staging.Get(),t.texture.Get());D3D11_MAPPED_SUBRESOURCE read{};
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Wave detail readback");
        const auto *row=reinterpret_cast<const uint16_t*>(static_cast<const BYTE*>(read.pData)+y*read.RowPitch);
        std::array<float,4> sample{};
        for (unsigned i=0;i<4;++i) sample[i]=DirectX::PackedVector::XMConvertHalfToFloat(row[x*4+i]);
        ctx->Unmap(staging.Get(),0);return sample;
    };
    const auto draw=[&](unsigned samples) {
        c[47][2]=samples?12.f:0.f;c[89][0]=samples*.5f;
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        waves.drawDetail(ctx,normals.rtv.Get(),slopes.rtv.Get(),src,ordinary,samples!=0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    };
    draw(0);check(pixel(normals,8,16)[3]==1 && pixel(slopes,8,16)[3]==1,"Ordinary wet pixels carry coverage");
    float prior=0;
    for (unsigned samples:{16u,32u,64u}) {
        draw(samples);
        auto normal=pixel(normals,8,16),slope=pixel(slopes,8,16);
        const float xx=normal[3],yy=slope[2],xy=slope[3];
        std::printf("Water wave moments %u samples: variance %.6f/%.6f, covariance %.6f\n",samples,xx,yy,xy);
        check(xx>0 && xx<1 && yy>0 && yy<1 && std::abs(xy)<=std::sqrt(xx*yy)+.001f && xx!=prior,
              "Wet pixel must contain finite measured slope moments at the requested sample count");
        prior=xx;
    }
    for (UINT y=0;y<n;++y) for (UINT x=0;x<n;++x) depths[y*n+x]=x<n/2?.9f:.99f;
    ctx->UpdateSubresource(opaque.texture.Get(),0,nullptr,depths.data(),n*4,0);
    const std::array<float,4> clear{};
    for (unsigned samples:{0u,16u}) {
        draw(samples);
        check(pixel(normals,8,16)==clear && pixel(slopes,8,16)==clear && pixel(normals,24,16)[3]>0,
              "Retire cleared wet detail and slope texels behind the moving foreground");
    }
    ctx->ClearState();
}
