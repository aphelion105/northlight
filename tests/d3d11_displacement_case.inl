static void testDisplacement(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    ctx->ClearState();
    constexpr UINT side=96;
    const char source[]=R"(
        struct V {float4 p:SV_Position;float4 colors[2]:COLOR0;float4 uv[8]:TEXCOORD0;float4 fog:FOG0;
                  float4 clip0:SV_ClipDistance0;float2 clip1:SV_ClipDistance1;};
        V vertex(uint id:SV_VertexID) {
            V v=(V)0;float2 corner=id==0?float2(-.9,.9):id==1?float2(.9,.9):float2(-.9,-.9);
            v.p=float4(corner*4,3,4);v.colors[1]=float4(0,0,0,.25);
            v.uv[1]=float4(0,0,0,corner.x*.5+.5);v.clip0=1;v.clip1=1;return v;
        }
        float4 pixel(V v):SV_Target {
            clip(v.uv[1].w-.2);return float4(v.p.z,v.uv[1].w,v.colors[1].w,.5);
        })";
    ComPtr<ID3DBlob> vcode,pcode;
    check(SUCCEEDED(D3DCompile(source,sizeof source,nullptr,nullptr,nullptr,"vertex","vs_5_0",0,0,&vcode,nullptr)) &&
          SUCCEEDED(D3DCompile(source,sizeof source,nullptr,nullptr,nullptr,"pixel","ps_5_0",0,0,&pcode,nullptr)),"Material fixture shader compilation");
    const bool compatible=materialVertexSignature(vcode->GetBufferPointer(),vcode->GetBufferSize());
    ComPtr<ID3D11VertexShader> vs; ComPtr<ID3D11PixelShader> ps;
    check(compatible && SUCCEEDED(dev->CreateVertexShader(vcode->GetBufferPointer(),vcode->GetBufferSize(),nullptr,&vs)) &&
          SUCCEEDED(dev->CreatePixelShader(pcode->GetBufferPointer(),pcode->GetBufferSize(),nullptr,&ps)),"Material game vertex and pixel linkage");
    vs->SetPrivateData(materialVertexLayout,sizeof compatible,&compatible);
    Displacement tess; check(tess.init(dev),"Material tessellation stages");
    MaterialLayout layout{2,1,3,{0,3,0}};
    Texture out,low,high,mask;
    auto fmt=DXGI_FORMAT_R32G32B32A32_FLOAT;
    check(out.create(dev,side,side,fmt,fmt,{1,0},true) && low.create(dev,1,1,fmt,fmt,{1,0},false) &&
          high.create(dev,2,1,fmt,fmt,{1,0},false) && mask.create(dev,1,1,fmt,fmt,{1,0},false),"Material fixture textures");
    const float flat[4]={0,0,.5f,1},hill[8]={0,0,1,1,0,0,0,1},useSecond[4]={1,0,0,1},clear[4]={};
    ctx->UpdateSubresource(low.texture.Get(),0,nullptr,flat,sizeof flat,0);
    ctx->UpdateSubresource(high.texture.Get(),0,nullptr,hill,sizeof hill,0);
    ctx->UpdateSubresource(mask.texture.Get(),0,nullptr,useSecond,sizeof useSecond,0);
    float c[10][4]{};
    c[0][0]=c[0][1]=1;c[2][0]=c[2][1]=1.f/side;c[6][0]=c[6][1]=1;
    c[7][0]=1;c[7][1]=12;c[7][2]=5;c[8][1]=3;c[9][0]=2;c[9][1]=1;c[9][3]=1;
    D3D11_BUFFER_DESC desc{};desc.ByteWidth=sizeof c;desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    ComPtr<ID3D11Buffer> cb;D3D11_SUBRESOURCE_DATA constants{c,0,0};
    check(SUCCEEDED(dev->CreateBuffer(&desc,&constants,&cb)),"Material geometry constants");
    D3D11_VIEWPORT vp{0,0,float(side),float(side),0,1};
    ctx->RSSetViewports(1,&vp);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->OMSetRenderTargets(1,out.rtv.GetAddressOf(),nullptr);ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(ps.Get(),nullptr,0);
    ID3D11SamplerState *samplers[3]={renderer.point.Get(),renderer.point.Get(),renderer.point.Get()};
    ctx->PSSetSamplers(0,3,samplers);ctx->PSSetShaderResources(2,1,mask.srv.GetAddressOf());
    ID3D11ShaderResourceView *maps[5]={low.srv.Get(),high.srv.Get()};
    DrawCall draw{3,1,0,0,0,false};
    D3D11_TEXTURE2D_DESC readDesc{};out.texture->GetDesc(&readDesc);readDesc.Usage=D3D11_USAGE_STAGING;
    readDesc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;readDesc.BindFlags=0;
    ComPtr<ID3D11Texture2D> staging;check(SUCCEEDED(dev->CreateTexture2D(&readDesc,nullptr,&staging)),"Material readback");
    for (unsigned pass=0;pass<4;++pass) {
        ctx->ClearRenderTargetView(out.rtv.Get(),clear);
        if (!pass) draw.submit(ctx);
        else {
            if (pass==2) ctx->UpdateSubresource(mask.texture.Get(),0,nullptr,clear,sizeof clear,0);
            if (pass==3) {
                c[7][3]=1;c[2][0]=1.f/3840;c[2][1]=1.f/2160;
                ctx->UpdateSubresource(cb.Get(),0,nullptr,c,0,0);
                ctx->UpdateSubresource(mask.texture.Get(),0,nullptr,useSecond,sizeof useSecond,0);
            }
            check(tess.draw(ctx,draw,cb.Get(),maps,layout),"Displaced draw admission");
        }
        ctx->CopyResource(staging.Get(),out.texture.Get());
        D3D11_MAPPED_SUBRESOURCE data{};check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&data)),"Material fixture image");
        unsigned raised=0,lowered=0,coverage=0,errors=0;
        for (unsigned y=0;y<side;++y) for (unsigned x=0;x<side;++x) {
            auto *p=reinterpret_cast<const float*>(static_cast<const BYTE*>(data.pData)+data.RowPitch*y)+4*x;
            if (p[3]==0) continue;
            ++coverage;errors+=p[3]!=.5f || std::abs(p[2]-.25f)>1e-5f || p[1]<.2f;
            raised+=p[0]<.745f;lowered+=p[0]>.755f;
        }
        ctx->Unmap(staging.Get(),0);
        printf("Material displacement pass %u: %u covered, %u raised, %u recessed, %u alpha or varying errors\n",
               pass,coverage,raised,lowered,errors);
        check(coverage>1600 && !errors && ((pass==1 || pass==3)?(raised>20 && lowered>20):(!raised && !lowered)),"Blended material height, packed UV and vegetation coverage");
    }
    D3D11_PRIMITIVE_TOPOLOGY topology;ctx->IAGetPrimitiveTopology(&topology);
    ComPtr<ID3D11DomainShader> ds;ComPtr<ID3D11HullShader> hs;
    ctx->DSGetShader(&ds,nullptr,nullptr);ctx->HSGetShader(&hs,nullptr,nullptr);
    check(!ds && !hs && topology==D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST,"Material tessellation state restoration");
    ctx->ClearState();
}
#include "d3d11_materials.h"

static void testMaterialHeightProfile(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    constexpr UINT width=16,height=8;
    constexpr auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
    using Pixel=std::array<BYTE,4>;
    using Image=std::array<Pixel,width*height>;
    Image painted;
    for (unsigned y=0;y<height;++y) for (unsigned x=0;x<width;++x)
        painted[y*width+x]=x>=4 && x<8?Pixel{204,95,20,255}:Pixel{40,40,40,255};
    Texture diffuse;
    check(diffuse.create(dev,width,height,format,format,{1,0},false),"Material height input");
    ctx->UpdateSubresource(diffuse.texture.Get(),0,nullptr,painted.data(),width*sizeof(Pixel),0);
    D3D11_TEXTURE2D_DESC desc{};
    diffuse.texture->GetDesc(&desc);
    desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Material height readback");
    Materials materials;
    check(materials.initNormals(dev),"Material height shaders");
    const auto sample=[&](unsigned polarity,unsigned details,unsigned balance,bool filter) {
        materials.maps.clear();
        materials.generated=0;
        materials.heightPolarity=polarity;materials.heightDetails=details;
        materials.heightBalance=balance;materials.normalFilter=filter;
        auto *normal=materials.normal(dev,ctx,renderer,diffuse.srv.Get(),false);
        check(normal,"Generate material height and normals");
        ComPtr<ID3D11Resource> result;normal->GetResource(&result);
        ctx->CopySubresourceRegion(staging.Get(),0,0,0,0,result.Get(),0,nullptr);
        D3D11_MAPPED_SUBRESOURCE read{};
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Map material profile result");
        Image image;
        for (unsigned y=0;y<height;++y)
            std::memcpy(image.data()+y*width,static_cast<const BYTE*>(read.pData)+y*read.RowPitch,width*sizeof(Pixel));
        ctx->Unmap(staging.Get(),0);
        return image;
    };
    const auto raised=sample(1,0,50,true),recessed=sample(2,0,50,true);
    const auto balanced=sample(1,0,75,true),unfiltered=sample(1,0,50,false);
    const auto detailBase=sample(0,0,50,true),accented=sample(0,100,50,true);
    check(raised[3][0]<120 && recessed[3][0]>135 && raised[5][2]>recessed[5][2],"Material height polarity flips slope and relief");
    check(balanced[12][2]>raised[12][2]+25 && accented[5][2]>detailBase[5][2]+8 && raised!=unfiltered,
          "Material height balance, sampled colour details and normal filtering are independent");
    printf("Material height controls: slope %u/%u, base/balanced %u/%u, plain/detailed %u/%u\n",
           raised[3][0],recessed[3][0],raised[12][2],balanced[12][2],detailBase[5][2],accented[5][2]);
}
