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
    for (unsigned pass=0;pass<3;++pass) {
        ctx->ClearRenderTargetView(out.rtv.Get(),clear);
        if (!pass) draw.submit(ctx);
        else {
            if (pass==2) ctx->UpdateSubresource(mask.texture.Get(),0,nullptr,clear,sizeof clear,0);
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
        check(coverage>1600 && !errors && (pass==1?(raised>20 && lowered>20):(!raised && !lowered)),"Blended material height, packed UV and vegetation coverage");
    }
    D3D11_PRIMITIVE_TOPOLOGY topology;ctx->IAGetPrimitiveTopology(&topology);
    ComPtr<ID3D11DomainShader> ds;ComPtr<ID3D11HullShader> hs;
    ctx->DSGetShader(&ds,nullptr,nullptr);ctx->HSGetShader(&hs,nullptr,nullptr);
    check(!ds && !hs && topology==D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST,"Material tessellation state restoration");
    ctx->ClearState();
}
