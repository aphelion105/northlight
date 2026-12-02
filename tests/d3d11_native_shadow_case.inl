static void testNativeBlobShadow(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &contact) {
    Texture world;
    check(world.create(dev,4,4,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},true),"Blob shadow target");
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=desc.Height=4;desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;desc.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    ComPtr<ID3D11Texture2D> depth,staging,source;
    ComPtr<ID3D11DepthStencilView> dsv;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&depth)) &&
          SUCCEEDED(dev->CreateDepthStencilView(depth.Get(),nullptr,&dsv)),"Blob shadow depth target");
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Blob shadow readback target");
    desc.Width=desc.Height=32;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;desc.Usage=D3D11_USAGE_IMMUTABLE;desc.CPUAccessFlags=0;
    std::array<uint32_t,32*32> pixels;pixels.fill(0xff808080u);
    D3D11_SUBRESOURCE_DATA data{pixels.data(),32*4,0};
    ComPtr<ID3D11ShaderResourceView> view;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,&data,&source)) &&
          SUCCEEDED(dev->CreateShaderResourceView(source.Get(),nullptr,&view)),"Blob shadow source texture");
    NativeBlobShadow::upload(source.Get(),desc.Format,32,32,pixels.data(),32*4);

    D3D11_DEPTH_STENCIL_DESC ds{};ds.DepthEnable=TRUE;ds.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
    ComPtr<ID3D11DepthStencilState> state;
    check(SUCCEEDED(dev->CreateDepthStencilState(&ds,&state)),"Blob shadow read-only depth state");
    D3D11_BLEND_DESC bs{}; auto &rt=bs.RenderTarget[0];
    rt.BlendEnable=TRUE;rt.SrcBlend=D3D11_BLEND_DEST_COLOR;rt.DestBlend=D3D11_BLEND_ZERO;rt.BlendOp=D3D11_BLEND_OP_ADD;
    rt.SrcBlendAlpha=D3D11_BLEND_ONE;rt.DestBlendAlpha=D3D11_BLEND_ZERO;rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
    rt.RenderTargetWriteMask=7;
    ComPtr<ID3D11BlendState> blend;
    check(SUCCEEDED(dev->CreateBlendState(&bs,&blend)),"Blob shadow modulate state");
    constexpr char psSource[]="Texture2D<float4> decal; float4 main(): SV_Target { return decal.Load(int3(15,15,0)); }";
    ComPtr<ID3DBlob> code;ComPtr<ID3D11PixelShader> ps;
    check(SUCCEEDED(D3DCompile(psSource,sizeof psSource,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&code,nullptr)) &&
        SUCCEEDED(dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps)),"Blob shadow fixture shader");
    const uint16_t indices[]={0,1,2}; D3D11_SUBRESOURCE_DATA id{indices,0,0};
    D3D11_BUFFER_DESC ib{};ib.ByteWidth=sizeof indices;ib.BindFlags=D3D11_BIND_INDEX_BUFFER;ib.Usage=D3D11_USAGE_IMMUTABLE;
    ComPtr<ID3D11Buffer> buffer;
    check(SUCCEEDED(dev->CreateBuffer(&ib,&id,&buffer)),"Blob shadow fixture indices");
    const D3D11_VIEWPORT viewport{0,0,4,4,0,1};ctx->RSSetViewports(1,&viewport);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->IASetIndexBuffer(buffer.Get(),DXGI_FORMAT_R16_UINT,0);ctx->VSSetShader(contact.vs.Get(),nullptr,0);
    ctx->PSSetShader(ps.Get(),nullptr,0);ctx->PSSetShaderResources(0,1,view.GetAddressOf());
    ctx->OMSetDepthStencilState(state.Get(),0);ctx->OMSetBlendState(blend.Get(),nullptr,~0u);
    ctx->OMSetRenderTargets(1,world.rtv.GetAddressOf(),dsv.Get());
    ctx->ClearDepthStencilView(dsv.Get(),D3D11_CLEAR_DEPTH,1,0);

    NativeBlobShadow blob;
    const DrawCall draw{3,1,0,0,0,true};
    check(!blob.draw(dev,ctx,draw,world.rtv.Get(),dsv.Get(),true),"Unrecognized blob texture remains native");
    const bool witnessed=true;
    source->SetPrivateData(NativeBlobShadow::identity,sizeof witnessed,&witnessed);
    auto sample=[&](bool enabled,unsigned strength,bool detailed,bool claimed) {
        const float neutral[]={.8f,.8f,.8f,.6f};ctx->ClearRenderTargetView(world.rtv.Get(),neutral);
        blob.configure(enabled,strength);
        const bool consumed=blob.draw(dev,ctx,draw,world.rtv.Get(),dsv.Get(),detailed);
        check(consumed==claimed,"Blob shadow draw admission");
        if (!consumed) draw.submit(ctx);
        ComPtr<ID3D11ShaderResourceView> restored;ctx->PSGetShaderResources(0,1,&restored);
        check(restored==view,"Blob shadow shader resource restored");
        ctx->CopyResource(staging.Get(),world.texture.Get());
        D3D11_MAPPED_SUBRESOURCE read{};check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Blob shadow readback");
        const auto *rgba=static_cast<const uint8_t *>(read.pData);
        const unsigned color=rgba[0],alpha=rgba[3];ctx->Unmap(staging.Get(),0);
        check(alpha==153,"Blob shadow preserves world alpha");
        return color;
    };
    const auto original=sample(true,100,true,false),faint=sample(true,50,true,true),hidden=sample(false,50,true,true);
    check(original==102 && faint>=165 && faint<=167 && hidden==204 && sample(true,50,false,false)==original,
          "Blob shadow weighted strength, toggle and detailed-shadow scope");
    NativeBlobShadow::invalidate(source.Get());
    blob.configure(false,50);
    check(!blob.draw(dev,ctx,draw,world.rtv.Get(),dsv.Get(),true),"Changed blob storage requires identity again");
    std::printf("Native ground shadow readback: original %u, half strength %u, disabled %u\n",original,faint,hidden);
}
