#include "d3d11_water_contacts.h"
#include "d3d11_water_wakes.h"
#include "tideglass_x64_inputs.h"

static std::vector<float> contactField(ID3D11Device *d,ID3D11DeviceContext *ctx,const Texture &texture,UINT channels) {
    D3D11_TEXTURE2D_DESC desc{};texture.texture->GetDesc(&desc);
    desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> copy;check(SUCCEEDED(d->CreateTexture2D(&desc,nullptr,&copy)),"Water simulation staging");
    ctx->CopyResource(copy.Get(),texture.texture.Get());
    D3D11_MAPPED_SUBRESOURCE read{};check(SUCCEEDED(ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&read)),"Water simulation pixels");
    std::vector<float> result(desc.Width*desc.Height*channels);
    for (UINT y=0;y<desc.Height;++y) {
        const auto *row=static_cast<const BYTE*>(read.pData)+y*read.RowPitch;
        auto *out=result.data()+y*desc.Width*channels;
        if (desc.Format==DXGI_FORMAT_R32G32B32A32_FLOAT) std::memcpy(out,row,desc.Width*channels*sizeof(float));
        else for (UINT x=0;x<desc.Width*channels;++x) out[x]=DirectX::PackedVector::XMConvertHalfToFloat(reinterpret_cast<const uint16_t*>(row)[x]);
    }
    ctx->Unmap(copy.Get(),0);return result;
}
static void testWaterInteractions(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    constexpr UINT n=129;
    Config cfg;
    check(Water::regionalSlimeSpeed(cfg,1497)==.75f*cfg.slimeRippleSpeed &&
          Water::regionalSlimeSpeed(cfg,392)==cfg.slimeRippleSpeed,"Undercity viscosity slows regional slime waves");
    WaterContacts field;
    WaterSplashes drops;
    check(field.init(dev) && drops.init(dev),"Water interaction shaders");
    Texture water,opaque;
    for (auto *t:{&water,&opaque}) check(t->create(dev,n,n,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},false),"Liquid depth image");
    std::vector<float> depths(n*n,.75f);
    ctx->UpdateSubresource(water.texture.Get(),0,nullptr,depths.data(),n*4,0);
    float c[256][4]{};
    c[0][2]=c[0][3]=n;c[1][0]=c[1][1]=1.f/n;c[2][0]=c[2][1]=c[3][0]=c[3][2]=c[3][3]=1;c[3][1]=-1;
    c[4][0]=c[5][1]=c[16][0]=c[17][1]=1;c[6][2]=c[18][2]=-1;c[7][2]=c[19][2]=4;c[8][3]=1;
    auto fill=[&](float centre) {
        for (UINT y=0;y<n;++y) for (UINT x=0;x<n;++x)
            depths[y*n+x]=std::abs(float(x)-centre)<10 && std::abs(float(y)-64)<10?.749f:.96f;
        ctx->UpdateSubresource(opaque.texture.Get(),0,nullptr,depths.data(),n*4,0);
    };
    auto screen=[&]{
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
    };
    ID3D11ShaderResourceView *inputs[28]={water.srv.Get(),opaque.srv.Get()};
    auto simulate=[&](UINT medium,int tick) {
        screen();check(field.update(dev,ctx,renderer,c,inputs,medium,10+tick*.034,1.6f,medium==1?.6f:2.8f,0),"Water simulation pass");
    };
    auto at=[&](const auto &pixels,float x,int channel) {
        int i=int((x-c[26][0])/WaterContacts::cell),j=int(-c[26][1]/WaterContacts::cell);
        return pixels[(j*WaterContacts::side+i)*4+channel];
    };
    ctx->ClearState();fill(64);
    for (UINT medium=0;medium<3;++medium) {
        fill(64);simulate(medium,0);simulate(medium,1);
        auto &f=field.fields[medium];
        auto still=contactField(dev,ctx,f.state[f.read],4);
        fill(96);simulate(medium,2);simulate(medium,3);
        auto moved=contactField(dev,ctx,f.state[f.read],4);
        const int foam=medium==2?0:2;
        printf("Liquid contact %u: prior %.3f, moved %.3f, dry %.3f, previous mark %.3f\n",medium,at(still,0,foam),at(moved,2,foam),at(moved,-5,foam),at(moved,0,3));
        check(at(still,0,foam)>.1f && at(still,2,foam)<.02f && at(moved,2,foam)>.1f && at(moved,-5,foam)<.01f &&
              at(moved,0,3)<.02f,"Water, slime and lava respond at the moving waterline");
        if (medium!=2) check(std::abs(at(moved,2,0))>.01f,"Displaced waterline launches a surface wave");
    }
    struct V {float p[3];unsigned color;float times[2];};
    V vertices[6]{};
    for (int i=0;i<6;++i) {vertices[i].p[0]=i<3?0.f:4.f;vertices[i].p[2]=i<3?0.f:3.f;vertices[i].times[1]=.25f;}
    D3D11_BUFFER_DESC vb{};vb.ByteWidth=sizeof vertices;vb.BindFlags=D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA seed{vertices,0,0};ComPtr<ID3D11Buffer> packet;
    check(SUCCEEDED(dev->CreateBuffer(&vb,&seed,&packet)),"Native splash packet vertices");
    UINT stride=sizeof(V),offset=0;ctx->IASetVertexBuffers(0,1,packet.GetAddressOf(),&stride,&offset);
    withFalsePredicate(dev,ctx,[&]{
        check(!drops.capture(dev,ctx,0,6,.1f,12) && drops.packets.empty(),"A skipped splash cannot publish an empty packet");
    });
    check(drops.capture(dev,ctx,0,6,.1f,12),"Native packet draw copy");
    withFalsePredicate(dev,ctx,[&]{
        const float later=.1f+.01f*NorthlightTideglass::RainClockRate;
        check(!drops.capture(dev,ctx,0,6,later,12.01) && drops.packets.front().seen==12,
              "A skipped splash cannot renew a packet");
    });
    std::memset(vertices,0,sizeof vertices);ctx->UpdateSubresource(packet.Get(),0,nullptr,vertices,0,0);
    check(drops.draw(dev,ctx,renderer,c,12.5,1,nullptr,inputs[4]),"Native splash ring map");
    auto rings=contactField(dev,ctx,drops.rings,2);
    int wet=0,high=0;
    for (int y=0;y<1024;++y) for (int x=0;x<1024;++x) {
        if (std::abs(rings[2*(y*1024+x)])>.05f) {if (x>550) ++high; else ++wet;}
    }
    printf("Native splash packet: %d ring pixels after stock lifetime, %d pixels above liquid\n",wet,high);
    check(wet>20 && !high && !drops.draw(dev,ctx,renderer,c,14,1,nullptr,inputs[4]),"Native splash height, position and expiration");

    using namespace NorthlightTideglassX64;
    Wakes wakes;Inputs boats;WaterFrameValues frame{};
    boats.shipCount=1;boats.ships[0].identity=1;boats.ships[0].speed=6;
    for (unsigned i=0;i<=24;++i) {
        frame.boatCount=0;boats.ships[0].position[0]=-160+8.f*i;wakes.sample(boats,1000+i*1000,frame);
    }
    check(frame.boatCount==1 && frame.boats[0].trailCount<=kWaterBoatTrailPoints && frame.boats[0].trailCount>12,"Ship path across repeated frames");
    Texture path,result;
    const auto rgba=DXGI_FORMAT_R32G32B32A32_FLOAT,half4=DXGI_FORMAT_R16G16B16A16_FLOAT;
    check(path.create(dev,kWaterBoatTrailPoints,kWaterMaxBoats,rgba,rgba,{1,0},false) && result.create(dev,n,n,half4,half4,{1,0},true),"Ship path targets");
    uploadBoatPaths(ctx,path,frame,c);inputs[16]=path.srv.Get();
    c[7][2]=c[19][2]=48;std::fill(depths.begin(),depths.end(),1.f-1.f/48);ctx->UpdateSubresource(water.texture.Get(),0,nullptr,depths.data(),n*4,0);
    std::fill(depths.begin(),depths.end(),1.f-1.f/55);ctx->UpdateSubresource(opaque.texture.Get(),0,nullptr,depths.data(),n*4,0);
    c[26][3]=0;c[31][2]=0;c[44][3]=0;c[27][3]=1;c[9][0]=10;
    inputs[4]=inputs[6]=nullptr;
    WaterProgram detail;check(detail.init(dev,bytes_TideglassDetail),"Wake shader");
    D3D11_VIEWPORT vp{0,0,float(n),float(n),0,1};ctx->RSSetViewports(1,&vp);screen();
    ID3D11SamplerState *samplers[16];std::fill_n(samplers,16,renderer.point.Get());ctx->PSSetSamplers(0,16,samplers);
    auto wakePixels=[&] {
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        ctx->OMSetRenderTargets(1,result.rtv.GetAddressOf(),nullptr);detail.bind(ctx,inputs);ctx->Draw(3,0);ctx->OMSetRenderTargets(0,nullptr,nullptr);
        auto pixels=contactField(dev,ctx,result,4);unsigned count=0;
        for (size_t i=0;i<pixels.size();i+=4) if (std::abs(pixels[i])+std::abs(pixels[i+1])>.001f) ++count;
        return count;
    };
    const auto sailed=wakePixels();c[38][2]=0;const auto empty=wakePixels();
    printf("Ship path: %d trail points, %u wake pixels, %u without a ship\n",frame.boats[0].trailCount,sailed,empty);
    check(sailed>80 && !empty,"Tracked transport path reaches the stock surface shader");ctx->ClearState();
}
