// One unshadowed source, no competing lamps or local fog. Keep the receiver
// shader unchanged and give it a GPU-produced b1 for the current capture.
static void testDirectFlash(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    constexpr UINT n=FlashReduction::Size,side=LightingFixture::size,frames=6;
    static_assert(n==64 && FlashReduction::Faces==5 && offsetof(LampConstants,colour)==128*16);
    FlashReduction gpu;
    AngularSky::Cube input;
    check(gpu.init(dev) && input.create(dev,n),"Direct flash peak inputs");
    const char shader[]=R"(
        RWStructuredBuffer<uint4> peaks : register(u0);
        RWStructuredBuffer<float4> lamps : register(u1);
        cbuffer World : register(b0) { float4 rows[256]; };
        [numthreads(1,1,1)]
        void main() {
            uint4 winner=0;
            uint best=0,face=0;
            for(uint i=0;i<5;++i) {
                uint4 p=peaks[i];
                uint raw=max(p.x,max(p.y,p.z));
                if(raw>best) {best=raw;winner=p;face=i;}
            }
            lamps[0]=0;lamps[128]=0;
            float peak=min(16.0,f16tof32(best));
            if(peak<.000012)return;
            float3 rgb=min(16.0,f16tof32(winner.xyz));
            float u=((winner.w&63)+.5)/32-1,v=1-((winner.w>>6)+.5)/32;
            float3 d=face==0?float3(1,v,-u):face==1?float3(-1,v,u):face==2?float3(u,1,-v):
                     face==3?float3(u,-1,v):float3(u,v,1);
            d=normalize(d);
            lamps[0]=float4(rows[6].xyz+d*(350/max(d.z,.2)),2000);
            lamps[128]=float4(rgb/peak*(256*peak),-6400);
        }
    )";
    ComPtr<ID3DBlob> code;
    ComPtr<ID3D11ComputeShader> project;
    check(SUCCEEDED(D3DCompile(shader,sizeof shader,nullptr,nullptr,nullptr,"main","cs_5_0",0,0,&code,nullptr)) &&
          SUCCEEDED(dev->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&project)),
          "Direct flash projection shader");
    LampConstants empty{};
    D3D11_BUFFER_DESC b{};
    b.ByteWidth=sizeof empty;b.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
    b.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;b.StructureByteStride=16;
    D3D11_SUBRESOURCE_DATA init{&empty,0,0};
    ComPtr<ID3D11Buffer> packed;
    ComPtr<ID3D11UnorderedAccessView> output;
    D3D11_UNORDERED_ACCESS_VIEW_DESC view{};
    view.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;view.Buffer.NumElements=b.ByteWidth/16;
    check(SUCCEEDED(dev->CreateBuffer(&b,&init,&packed)) &&
          SUCCEEDED(dev->CreateUnorderedAccessView(packed.Get(),&view,&output)),"Direct flash lamp bank");
    const auto level=dev->GetFeatureLevel();
    ComPtr<ID3DDeviceContextState> state;
    check(SUCCEEDED(dev->CreateDeviceContextState(0,&level,1,D3D11_SDK_VERSION,__uuidof(ID3D11Device),nullptr,&state)),
          "Direct flash private state");
    struct Restore {
        ID3D11DeviceContext1 *ctx;
        ComPtr<ID3DDeviceContextState> saved;
        ~Restore(){ctx->ClearState();ctx->SwapDeviceContextState(saved.Get(),nullptr);}
    } restore{ctx,{}};
    ctx->SwapDeviceContextState(state.Get(),&restore.saved);
    ctx->ClearState();
    LightingFixture f(dev,ctx);
    D3D11_TEXTURE2D_DESC desc{};
    f.readback->GetDesc(&desc);desc.ArraySize=frames*2;
    ComPtr<ID3D11Texture2D> captures;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&captures)),"Direct flash image pairs");
    std::fill_n(f.world[18],3,.2f);f.world[52][0]=f.world[52][1]=1;
    auto reference=[&](const LampConstants &lamps) {
        f.clear();
        check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,
              nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&lamps),"Direct flash reference receiver");
    };
    // Prepare the same 1x scene, depth and normals once. The direct path
    // calls Horizon itself so Contact::render cannot overwrite b1 on the CPU.
    reference(empty);
    auto &targets=renderer.targets;
    check(targets.normals.srv.Get()!=nullptr,"Direct flash normals");
    using Pixel=std::array<std::uint16_t,4>;
    std::vector<Pixel> pixels(6*n*n);
    NorthlightParticleLights::Frame flashes;
    NorthlightLocalLightSelection::Tracker selection;
    // Queue every GPU receiver before computing any CPU peaks or reading pixels.
    for(unsigned route=0;route<2;++route)for(unsigned frame=0;frame<frames;++frame) {
        std::fill(pixels.begin(),pixels.end(),Pixel{});
        pixels[5*n*n]={0x7bff,0,0,0}; // Downward face is never a source.
        if(frame==1 || frame==3 || frame==4)pixels[4*n*n+32*n+32]={0,0x2400,0,0};
        if(frame==3 || frame==4) {
            // Same peak on two faces and twice on the first. Reverse the
            // colours to make taking the wrong face or later texel visible.
            pixels[31*n+1]={0x2400,0,0,0};pixels[31*n+2]={0,0,0x2400,0};
            if(frame==4)std::swap(pixels[31*n+1],pixels[31*n+2]);
        }
        if(!route) {
            for(UINT face=0;face<6;++face)
                ctx->UpdateSubresource(input.texture.Get(),face,nullptr,pixels.data()+face*n*n,n*sizeof(Pixel),0);
            ctx->CSSetShader(gpu.shader.Get(),nullptr,0);
            ctx->CSSetShaderResources(0,1,input.view.GetAddressOf());
            ID3D11UnorderedAccessView *uavs[]={gpu.outputs[0].Get(),output.Get()};
            ctx->CSSetUnorderedAccessViews(0,2,uavs,nullptr);
            ctx->Dispatch(FlashReduction::Faces,1,1);
            ctx->CSSetShader(project.Get(),nullptr,0);
            ctx->CSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
            ctx->Dispatch(1,1,1);
            ctx->ClearState();
            ctx->CopyResource(renderer.lamps.Get(),packed.Get());
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
            ID3D11Buffer *buffers[]={renderer.constants.Get(),renderer.lamps.Get()};
            ctx->PSSetConstantBuffers(0,2,buffers);
            ID3D11SamplerState *samplers[D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT];
            std::fill_n(samplers,16,renderer.point.Get());samplers[15]=renderer.linear.Get();
            ctx->PSSetSamplers(0,16,samplers);
            ID3D11ShaderResourceView *maps[]={nullptr,nullptr,targets.normals.srv.Get(),nullptr,nullptr};
            renderer.horizon.draw(ctx,f.scene.rtv.Get(),side,side,targets.scene.srv.Get(),
                                  targets.depth.srv.Get(),nullptr,nullptr,maps);
            ctx->ClearState();
        } else {
            NorthlightAuroraAngular::FlashPeak peak;
            for(UINT face=0;face<6;++face)peak.addFace(face,pixels[face*n*n].data(),n,n*sizeof(Pixel));
            flashes.nextFrame();flashes.observeSky(peak.sample);flashes.projectSky(nullptr,f.world[6]);
            flashes.publish(nullptr,0,{},f.world[6],selection);
            LampConstants lamps{};
            f.world[52][0]=float(flashes.outputCount);
            if(flashes.outputCount) {
                const auto &lamp=flashes.output[0];
                std::copy_n(lamp.position,3,lamps.position[0]);lamps.position[0][3]=lamp.attenuationEnd;
                std::copy_n(lamp.diffuse,3,lamps.colour[0]);lamps.colour[0][3]=NorthlightLocalLightSelection::transport(lamp);
            }
            reference(lamps);
        }
        ctx->CopySubresourceRegion(captures.Get(),route*frames+frame,0,0,0,f.scene.texture.Get(),0,nullptr);
    }
    std::vector<BYTE> actual(side*side*4);
    int worst=0,alpha=0,center[frames][3]{};
    for(UINT frame=0;frame<frames;++frame)for(UINT route=0;route<2;++route) {
        const UINT image=route*frames+frame;
        D3D11_MAPPED_SUBRESOURCE read{};
        check(SUCCEEDED(ctx->Map(captures.Get(),image,D3D11_MAP_READ,0,&read)),"Direct flash image readback");
        for(UINT y=0;y<side;++y) {
            const auto *row=static_cast<const BYTE*>(read.pData)+y*read.RowPitch;
            auto *gpuRow=actual.data()+y*side*4;
            if(!route)std::memcpy(gpuRow,row,side*4);
            else for(UINT x=0;x<side*4;++x) {
                const int error=std::abs(int(gpuRow[x])-int(row[x]));
                if(x%4==3)alpha+=error!=0 || gpuRow[x]!=153;
                else worst=std::max(worst,error);
            }
        }
        ctx->Unmap(captures.Get(),image);
        std::copy_n(actual.data()+4*(side/2*side+side/2),3,center[frame]);
    }
    std::printf("Direct flash %u RGBA pixels, max RGB error %d, alpha mismatches %d\n",frames*side*side,worst,alpha);
    check(worst<=1 && !alpha,"Direct flash receiver matches CPU lamp constants");
    check(center[1][1]>center[0][1]+5 && center[3][0]>center[3][2]+5 && center[4][2]>center[4][0]+5 &&
          std::equal(center[0],center[0]+3,center[2]) && std::equal(center[0],center[0]+3,center[5]),
          "Direct flash same-frame light, first tied source and no tail");
}
