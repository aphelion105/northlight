static void testLavaBeforeWater(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &) {
    constexpr auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
    LiquidTargets liquid;liquid.w=liquid.h=4;liquid.format=fmt;liquid.samples={4,0};
    Texture colour,opaque,resolved;
    check(colour.create(dev,4,4,fmt,fmt,{4,0},true) && opaque.create(dev,4,4,fmt,fmt,{4,0},false) &&
          resolved.create(dev,4,4,fmt,fmt,{1,0},false),"MSAA mixed liquid images");
    const float ground[]={0,1,0,1},magma[]={1,0,0,1};
    ctx->ClearRenderTargetView(colour.rtv.Get(),ground);ctx->CopyResource(opaque.texture.Get(),colour.texture.Get());
    ctx->ClearRenderTargetView(colour.rtv.Get(),magma);
    check(liquid.captureHaloSamples(dev,ctx,colour.rtv.Get()),"Capture lava halo without consuming the pre-fog scene");
    ctx->ResolveSubresource(resolved.texture.Get(),0,liquid.haloSamples.texture.Get(),0,fmt);
    const auto hotspot=contactField(dev,ctx,resolved,4);
    ctx->ResolveSubresource(resolved.texture.Get(),0,opaque.texture.Get(),0,fmt);
    const auto riverbed=contactField(dev,ctx,resolved,4);
    check(hotspot[0]==1 && hotspot[1]==0 && riverbed[0]==0 && riverbed[1]==1,"A later water batch still refracts the opaque world after a lava halo");
}

static void testShoreReflection(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    Texture mirror,output,liquid,opaque;
    const auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
    check(mirror.create(dev,2,1,fmt,fmt,{1,0},false) && output.create(dev,4,1,fmt,fmt,{1,0},true),"Reduced mirror fixture");
    for (auto *texture:{&liquid,&opaque}) check(texture->create(dev,4,1,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},false),"Shore edge depth");
    const uint16_t red[]={0x3c00,0,0,0x3c00,0,0,0,0};ctx->UpdateSubresource(mirror.texture.Get(),0,nullptr,red,sizeof red,0);
    const float water[]={.5f,.5f,.5f,.5f};ctx->UpdateSubresource(liquid.texture.Get(),0,nullptr,water,sizeof water,0);
    float depth[]={.9f,.9f,.9f,.4f};
    float c[256][4]{};c[0][2]=4;c[0][3]=1;c[1][0]=.25f;c[1][1]=1;
    c[3][0]=1.01f;c[3][1]=-1;c[3][2]=c[3][3]=1;c[46][0]=2;c[46][1]=1;
    ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
    ctx->VSSetShader(renderer.vs.Get(),nullptr,0);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11SamplerState *samplers[16];std::fill_n(samplers,16,renderer.point.Get());ctx->PSSetSamplers(0,16,samplers);
    D3D11_VIEWPORT vp{0,0,4,1,0,1};ctx->RSSetViewports(1,&vp);
    WaterProgram shader;check(shader.init(dev,bytes_WaterMirrorShore),"Water reflection shoreline shader");
    ID3D11ShaderResourceView *src[29]={liquid.srv.Get(),opaque.srv.Get()};src[12]=mirror.srv.Get();
    const auto draw=[&] {
        ctx->UpdateSubresource(opaque.texture.Get(),0,nullptr,depth,sizeof depth,0);
        ctx->OMSetRenderTargets(1,output.rtv.GetAddressOf(),nullptr);shader.bind(ctx,src);ctx->Draw(3,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);return contactField(dev,ctx,output,4);
    };
    const auto shore=draw();depth[3]=.9f;const auto open=draw();
    printf("Reduced shoreline reflection: bank %.2f, empty water %.2f, dry %.2f\n",shore[11],open[11],shore[15]);
    check(shore[8]==1 && shore[11]==1 && open[11]==.25f && shore[15]==0,"Dry shore samples carry zero weight; true sky remains in coverage");
    ctx->ClearState();
}

static void testUnderwaterSurface(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    constexpr UINT n=32;
    constexpr auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
    UnderwaterSurface underside;underside.init(dev);
    check(underside.foam.shader && underside.shared.shader && underside.waterMirror.shader && underside.slimeMirror.shader &&
          underside.prepare(dev,n,n,100),"Create shared water and slime underside shaders");
    // The true camera is two yards below the surface with its view pointing up.
    // A green object five yards below the surface is visible only in its mirror.
    NorthlightGI::WorldScene room;
    NorthlightGI::WorldMaterial material;material.albedo={0,1,0};room.materials.push_back(material);
    for (const auto &xy:std::array<std::array<float,2>,4>{{{-32,-32},{32,-32},{-32,32},{32,32}}})
        room.vertices.push_back({{xy[0],xy[1],-5},{0,0,1},0,0});
    room.triangles.push_back({0,1,2,0});room.triangles.push_back({1,3,2,0});
    auto bvh=std::make_shared<NorthlightGI::BVH>();std::string error;
    check(bvh->build(std::move(room),error),"Build submerged reflector");
    const auto mesh=WaterMirrorScene::pack(bvh);
    ComPtr<ID3D11ShaderResourceView> b[5];ID3D11ShaderResourceView *scene[5]{};
    check(WaterMirrorScene::upload(dev,mesh.nodes,b[0]) && WaterMirrorScene::upload(dev,mesh.triangles,b[1]) &&
          WaterMirrorScene::upload(dev,mesh.vertices,b[2]) && WaterMirrorScene::upload(dev,mesh.materials,b[3]) &&
          WaterMirrorScene::upload(dev,mesh.texels,b[4]),"Upload underwater reflector");
    for (unsigned i=0;i<5;++i) scene[i]=b[i].Get();
    Texture opaque,foam,shaded,level,background;
    for (auto *texture:{&foam,&shaded,&level,&background}) check(texture->create(dev,n,n,fmt,fmt,{1,0},true),"Underwater fixture colour");
    check(opaque.create(dev,n,n,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},false),"Underwater fixture depth");
    std::vector<float> depths(n*n,.99f);
    for (unsigned y=0;y<n;++y) for (unsigned x=0;x<n/4;++x) depths[y*n+x]=.25f;
    ctx->UpdateSubresource(opaque.texture.Get(),0,nullptr,depths.data(),4*n,0);
    const float plane[]={0,1,0,0},black[4]{};ctx->ClearRenderTargetView(level.rtv.Get(),plane);ctx->ClearRenderTargetView(background.rtv.Get(),black);
    ID3D11ShaderResourceView *src[29]={nullptr,opaque.srv.Get(),background.srv.Get(),background.srv.Get(),level.srv.Get()};
    float c[256][4]{};
    c[0][2]=c[0][3]=n;c[1][0]=c[1][1]=1.f/n;c[2][0]=c[2][1]=.7f;
    c[3][0]=c[3][2]=c[3][3]=1;c[3][1]=-1;
    c[4][0]=c[5][1]=c[6][2]=c[16][0]=c[17][1]=c[18][2]=1;c[7][2]=-2;c[19][2]=2;c[8][3]=1;
    c[9][0]=12;c[9][1]=.5f;c[9][2]=1;c[9][3]=.7f;
    std::fill_n(c[13],3,1.f);std::fill_n(c[24],3,1.f);
    c[15][0]=100;c[15][1]=120;c[15][2]=c[15][3]=1;c[21][3]=100;c[22][3]=10;
    c[23][0]=100;c[23][1]=8;c[23][3]=1;c[25][0]=c[25][1]=1;c[27][0]=c[27][1]=1;c[28][3]=20;
    c[29][2]=1;c[33][3]=1;c[47][1]=.85f;c[47][3]=1;c[65][0]=1;c[65][2]=c[65][3]=n;
    c[66][0]=1.01f;c[66][1]=-1;c[66][3]=.5f;c[67][0]=1;c[100][0]=float(mesh.nodes.size());c[100][1]=96;
    const auto upload=[&]{ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());};
    upload();ctx->VSSetShader(renderer.vs.Get(),nullptr,0);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11SamplerState *samplers[16];std::fill_n(samplers,16,renderer.point.Get());ctx->PSSetSamplers(0,16,samplers);
    ctx->PSSetShaderResources(20,5,scene);UINT64 samples=0;underside.drawMirror(ctx,src,samples);
    auto reflection=contactField(dev,ctx,underside.colour,4);
    const size_t center=4*(n/2*n+n/2);
    check(reflection[center+1]>.95f && reflection[center]<.01f && reflection[center+3]==1,"Off-camera green geometry in underwater mirror");
    ctx->OMSetRenderTargets(1,foam.rtv.GetAddressOf(),nullptr);underside.foam.bind(ctx,src);ctx->Draw(3,0);
    ctx->OMSetRenderTargets(0,nullptr,nullptr);const auto foamData=contactField(dev,ctx,foam,4);
    unsigned foamy=0,foreground=0;
    for (unsigned i=0;i<n*n;++i) if (foamData[4*i+2]>.001f) {++foamy;if (i%n<n/4) ++foreground;}
    check(foamy && !foreground,"Underwater foam admitted only behind a visible water crossing");
    src[0]=opaque.srv.Get();src[10]=foam.srv.Get();
    for (bool slime:{false,true}) {
        WaterProgram &shader=slime?underside.slimeMirror:underside.waterMirror;
        auto draw=[&](bool enabled) {
            c[29][3]=float(slime);c[65][0]=float(enabled);upload();ctx->OMSetRenderTargets(1,shaded.rtv.GetAddressOf(),nullptr);
            shader.bind(ctx,src);ctx->Draw(3,0);ctx->OMSetRenderTargets(0,nullptr,nullptr);
            return contactField(dev,ctx,shaded,4);
        };
        auto off=draw(false),on=draw(true);unsigned green=0,dry=0;
        for (unsigned i=0;i<n*n;++i) {
            const float delta=on[i*4+1]-off[i*4+1];green+=delta>.02f;
            if (i%n<n/4 && std::abs(delta)>.001f) ++dry;
        }
        std::printf("Underwater %s: %u reflected green pixels, %u changed foreground pixels, %u foam pixels\n",slime?"slime":"water",green,dry,foamy);
        check(green && !dry,"Submerged reflector contributes only to the liquid underside");
    }
    UnderwaterAir air;
    const float skyColour[]={.125f,.25f,.75f,1},clearSky=1;
    Texture sky;check(sky.create(dev,n,n,fmt,fmt,{1,0},true),"Above-water sky colour");
    ctx->ClearRenderTargetView(sky.rtv.Get(),skyColour);
    ctx->ClearState();
    ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());ctx->PSSetSamplers(0,16,samplers);
    ctx->VSSetShader(renderer.vs.Get(),nullptr,0);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    std::fill(depths.begin(),depths.end(),clearSky);ctx->UpdateSubresource(opaque.texture.Get(),0,nullptr,depths.data(),4*n,0);
    src[5]=nullptr;src[18]=nullptr;src[0]=opaque.srv.Get();src[2]=background.srv.Get();src[4]=nullptr;
    c[3][0]=1.01f;c[6][2]=1;c[7][2]=2;c[11][0]=1;
    NorthlightWeather::State weather{};
    air.remember(dev,ctx,renderer.constants.Get(),c,src,sky.srv.Get(),100,weather,1000);
    check(air.capturedAt==1000 && src[2]==background.srv.Get(),"Keep the finished sky and restore the refraction source");
    const auto pixels=contactField(dev,ctx,air.observation,4);
    unsigned seen=0;
    for (unsigned i=0;i<16;++i) if (pixels[4*i+3]>0) {
        ++seen;check(std::abs(pixels[4*i+2]-.75f)<.001f,"Remember finished sky colour in directly observed rows");
    }
    check(seen && seen<16,"Keep missing sky directions transparent");
    c[6][2]=-1;air.remember(dev,ctx,renderer.constants.Get(),c,src,background.srv.Get(),100,weather,2000);
    check(air.capturedAt==1000,"Looking down to dive preserves the last sight of the sky");
    c[6][2]=1;c[7][2]=-2;
    const float immediate=air.weight(c[7],c[11],weather,2000),later=air.weight(c[7],c[11],weather,91000);
    weather.kind=NorthlightWeather::Kind::Rain;
    check(immediate==1 && std::abs(later-.5f)<.001f && air.weight(c[7],c[11],weather,2000)==0,
          "Underwater sky fades during a long swim and retires on a weather change");
    c[29][3]=0;c[65][0]=0;
    src[4]=level.srv.Get();src[5]=air.observation.srv.Get();
    const auto window=[&](float weight) {
        c[67][3]=weight;upload();
        const D3D11_VIEWPORT vp{0,0,float(n),float(n),0,1};ctx->RSSetViewports(1,&vp);
        ctx->OMSetRenderTargets(1,shaded.rtv.GetAddressOf(),nullptr);underside.shared.bind(ctx,src);ctx->Draw(3,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);return contactField(dev,ctx,shaded,4);
    };
    const auto off=window(0),on=window(immediate);unsigned changed=0;
    for (unsigned i=0;i<n*n;++i) changed+=on[i*4+2]>off[i*4+2]+.01f;
    std::printf("Sky after diving: %u observed directions, %u changed window pixels, %.2f weight after 90 seconds\n",seen,changed,later);
    check(changed>0,"Seen sky colours the refracted window from below");
    ctx->ClearState();
}
