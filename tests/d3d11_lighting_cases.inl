#include "d3d11_actor.h"
#include "d3d11_actor_geometry.h"
#include "d3d11_probe_atlas.h"

struct LightingFixture {
    static constexpr UINT size=64;
    ID3D11Device1 *dev;
    ID3D11DeviceContext1 *ctx;
    Texture scene;
    ComPtr<ID3D11Texture2D> readback;
    ComPtr<ID3D11DepthStencilView> depth;
    float screen[256][4]{},world[256][4]{};
    LightingFixture(ID3D11Device1 *d,ID3D11DeviceContext1 *c,UINT width=size,UINT height=size):dev(d),ctx(c) {
        check(scene.create(d,width,height,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},true),"Lighting target");
        D3D11_TEXTURE2D_DESC desc; scene.texture->GetDesc(&desc);
        desc.BindFlags=0; desc.Usage=D3D11_USAGE_STAGING; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(SUCCEEDED(d->CreateTexture2D(&desc,nullptr,&readback)),"Lighting readback");
        desc.BindFlags=D3D11_BIND_DEPTH_STENCIL; desc.Usage=D3D11_USAGE_DEFAULT; desc.CPUAccessFlags=0; desc.Format=DXGI_FORMAT_D32_FLOAT;
        ComPtr<ID3D11Texture2D> resource;
        check(SUCCEEDED(d->CreateTexture2D(&desc,nullptr,&resource)) && SUCCEEDED(d->CreateDepthStencilView(resource.Get(),nullptr,&depth)),"Lighting depth");
        NorthlightEffectRegisters::Screen camera{width,height,1,1,.1f,100,0,1};
        const float view[]={1,0,0,0, 0,1,0,0, 0,0,-1,0, 0,0,12,1};
        NorthlightEffectRegisters::cameraRows(camera,view,world);
        NorthlightEffectRegisters::contactRows(camera,0,0,0,screen);
        ctx->ClearDepthStencilView(depth.Get(),D3D11_CLEAR_DEPTH,(100.f-10.f/12.f)/99.9f,0);
    }
    void clear() {
        const float gray[]={.5f,.5f,.5f,.6f};
        ctx->ClearRenderTargetView(scene.rtv.Get(),gray);
    }
    std::array<int,3> pixel(unsigned x,unsigned y) {
        ctx->CopyResource(readback.Get(),scene.texture.Get());
        D3D11_MAPPED_SUBRESOURCE read;
        check(SUCCEEDED(ctx->Map(readback.Get(),0,D3D11_MAP_READ,0,&read)),"Lighting pixel map");
        auto *p=static_cast<const BYTE*>(read.pData)+read.RowPitch*y+4*x;
        std::array<int,3> rgb={p[0],p[1],p[2]}; int alpha=p[3];
        ctx->Unmap(readback.Get(),0); check(alpha==153,"Lighting changed scene alpha");
        return rgb;
    }
};

static void testAuthoredFog(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    LightingFixture f(dev,ctx);
    f.world[15][2]=12;
    f.world[21][0]=2; f.world[27][0]=1;
    f.world[31][0]=f.world[31][1]=-256;
    f.world[31][2]=1.f/(64*8);
    constexpr UINT n=64;
    std::vector<std::array<float,4>> field(n*n,{0,0,0,1});
    D3D11_TEXTURE2D_DESC fieldDesc{n,n,1,1,DXGI_FORMAT_R32G32B32A32_FLOAT,{1,0},D3D11_USAGE_IMMUTABLE,D3D11_BIND_SHADER_RESOURCE,0,0};
    D3D11_SUBRESOURCE_DATA fieldData{field.data(),n*16,0};
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> map;
    check(SUCCEEDED(dev->CreateTexture2D(&fieldDesc,&fieldData,&texture)) &&
          SUCCEEDED(dev->CreateShaderResourceView(texture.Get(),nullptr,&map)),"Authored fog height field");
    BYTE zero=0;
    D3D11_TEXTURE3D_DESC noiseDesc{1,1,1,1,DXGI_FORMAT_R8_UNORM,D3D11_USAGE_IMMUTABLE,D3D11_BIND_SHADER_RESOURCE,0,0};
    D3D11_SUBRESOURCE_DATA noiseData{&zero,1,1};
    ComPtr<ID3D11Texture3D> noise;
    ComPtr<ID3D11ShaderResourceView> noiseView;
    check(SUCCEEDED(dev->CreateTexture3D(&noiseDesc,&noiseData,&noise)) &&
          SUCCEEDED(dev->CreateShaderResourceView(noise.Get(),nullptr,&noiseView)),"Authored fog noise field");
    NorthlightForever::Frame authored;
    authored.valid=true;
    auto &layer=authored.layer[0];
    layer.flag[2]=layer.flag[3]=1;
    layer.p[1]=20; layer.p[5]=20; layer.p[7]=-20;
    layer.color[1][2]=layer.color[3][2]=.85f;
    float fogRows[38][4];
    NorthlightForever::constants(authored,fogRows,128,0);
    std::memcpy(f.world[116],fogRows,sizeof fogRows);
    auto capture=[&](ID3D11ShaderResourceView *samples) {
        f.clear();
        check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,
                              nullptr,nullptr,nullptr,map.Get(),nullptr,nullptr,nullptr,nullptr,samples) &&
              renderer.fogRendered,"Authored fullscreen fog render");
        return f.pixel(32,32);
    };
    const auto uniform=capture(nullptr),empty=capture(noiseView.Get());
    printf("Authored volumetric fog: uniform RGB %d/%d/%d, zero density noise RGB %d/%d/%d\n",
           uniform[0],uniform[1],uniform[2],empty[0],empty[1],empty[2]);
    check(uniform[0]<96 && uniform[1]<96 && uniform[2]>175 &&
          std::all_of(empty.begin(),empty.end(),[](int c){return std::abs(c-128)<=1;}),
          "Authored fog scattering, transmittance and volume-noise routing");
}

static void testActorLighting(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    LightingFixture f(dev,ctx);
    ActorCasters casters;
    check(casters.init(dev) && casters.pointProject && casters.fineProject,"Animated caster initialization");
    // A quad two yards above the receiver; the native pixel shader discards its left half.
    const char fixture[]=R"(
    cbuffer Pose { float4 offset; };
    struct Output { float4 p:SV_Position; float4 c[2]:COLOR0; float4 uv[8]:TEXCOORD0;
                    float4 fog:FOG0; float4 clip0:SV_ClipDistance0; float2 clip1:SV_ClipDistance1; };
    Output VS(uint i:SV_VertexID) {
        float2 vertices[6]={float2(-3,-3),float2(3,3),float2(-3,3),float2(-3,-3),float2(3,-3),float2(3,3)};
        float2 v=vertices[i]; Output o=(Output)0; o.p=float4(v+offset.xy,9.99,10);
        o.clip0=1; o.clip1=1; o.uv[0].x=v.x; return o;
    }
    float4 PS(Output v):SV_Target {clip(v.uv[0].x); return 1;}
    )";
    ComPtr<ID3DBlob> vsCode,psCode,errors;
    HRESULT hr=D3DCompile(fixture,sizeof fixture,nullptr,nullptr,nullptr,"VS","vs_5_0",0,0,&vsCode,&errors);
    if (FAILED(hr) && errors) fprintf(stderr,"%s",static_cast<const char*>(errors->GetBufferPointer()));
    check(SUCCEEDED(hr) && SUCCEEDED(D3DCompile(fixture,sizeof fixture,nullptr,nullptr,nullptr,"PS","ps_5_0",0,0,&psCode,nullptr)),"Animated fixture shaders");
    ComPtr<ID3D11VertexShader> vs; ComPtr<ID3D11PixelShader> ps;
    check(SUCCEEDED(dev->CreateVertexShader(vsCode->GetBufferPointer(),vsCode->GetBufferSize(),nullptr,&vs)) &&
          SUCCEEDED(dev->CreatePixelShader(psCode->GetBufferPointer(),psCode->GetBufferSize(),nullptr,&ps)),"Animated fixture programs");
    ComPtr<ID3D11Buffer> pose;
    D3D11_BUFFER_DESC cb{}; cb.ByteWidth=16; cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    check(SUCCEEDED(dev->CreateBuffer(&cb,nullptr,&pose)),"Animated fixture pose");
    Texture clearMap;
    check(clearMap.create(dev,1024,1024,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true),"Empty static cascade");
    const float white[]={1,1,1,1};
    ctx->ClearRenderTargetView(clearMap.rtv.Get(),white);
    NorthlightLocalLights::Light lamp{}; lamp.position[2]=10; lamp.attenuationEnd=30;
    NorthlightPointShadow::Picks picks; picks.count=1;
    D3D11_SAMPLER_DESC sampler{}; sampler.Filter=D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP; sampler.ComparisonFunc=D3D11_COMPARISON_LESS_EQUAL;
    ComPtr<ID3D11SamplerState> compare;
    check(SUCCEEDED(dev->CreateSamplerState(&sampler,&compare)),"Actor cube sampler");
    const float sun[]={0,0,1};
    using NorthlightWorldMath::shadowMatrix;
    shadowMatrix({0,0,12},{0,0,1},NorthlightShadowCascades::NearRadius,f.world[7]);
    shadowMatrix({0,0,12},{0,0,1},256,f.world[11]);
    f.world[2][1]=NorthlightShadowCascades::NearRadius; f.world[2][2]=256; f.world[2][3]=1.f/1024;
    f.world[16][2]=1; f.world[20][2]=1; f.world[24][0]=.0512f/1280; f.world[35][0]=1.f/1280;
    std::fill_n(f.world[18],3,.2f);
    LampConstants lamps;
    lamps.position[0][2]=10; lamps.position[0][3]=30; std::fill_n(lamps.colour[0],3,.4f); lamps.colour[0][3]=1.f/30;
    auto draw=[&](float shift,bool local) {
        ctx->ClearState(); f.clear();
        D3D11_VIEWPORT vp{0,0,64,64,0,1}; ctx->RSSetViewports(1,&vp);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs.Get(),nullptr,0); ctx->PSSetShader(ps.Get(),nullptr,0);
        float offset[]={shift,0,0,0}; ctx->UpdateSubresource(pose.Get(),0,nullptr,offset,0,0);
        ctx->VSSetConstantBuffers(0,1,pose.GetAddressOf());
        ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get());
        check(casters.capture(ctx,f.scene.rtv.Get(),f.depth.Get(),{6,1,0,0,0,false},f.world,"fixture",sun,&lamp,picks,true),"Animated draw capture");
        check(casters.cubeCount==1 && casters.fineActive,"Fine map and complete cube");
        ComPtr<ID3D11DepthStencilView> restored; ctx->OMGetRenderTargets(0,nullptr,&restored);
        check(restored==f.depth,"Animated capture state restoration");
        auto *nearMap=casters.combine(ctx,renderer.vs.Get(),clearMap.srv.Get());
        ctx->ClearState();
        ActorLighting actors{casters.fineMap.view.Get(),casters.tiles.srv.Get(),casters.cubes.Get(),local?nullptr:&casters.visibility};
        casters.bindPoints(&lamp,picks,lamps.actorCube);
        f.world[72][0]=f.world[17][3]=local?0.f:1.f; std::fill_n(f.world[17],3,local?0.f:1.f);
        f.world[52][0]=f.world[52][1]=local?1.f:0.f;
        check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,
            nearMap,clearMap.srv.Get(),nullptr,nullptr,local?&lamps:nullptr,nullptr,compare.Get(),nullptr,nullptr,&actors),"Animated receiver pass");
        return std::array<int,2>{f.pixel(28,32)[0],f.pixel(36,32)[0]};
    };
    for (bool local:{false,true}) {
        auto still=draw(0,local),moved=draw(5,local);
        printf("Animated %s shadow: cutout %d, opaque %d, previous pose %d\n",local?"point":"directional",still[0],still[1],moved[1]);
        check(still[0]>still[1]+12 && moved[1]>still[1]+12,"Animated shadow must follow pose and preserve alpha cutout");
    }
    ActorGeometry geometry;
    check(geometry.init(dev),"Actor stream-output initialization");
    Texture red; check(red.create(dev,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},false),"Actor reflectance texture");
    uint32_t rgba=0xff0000ff; ctx->UpdateSubresource(red.texture.Get(),0,nullptr,&rgba,4,0);
    auto posedMesh=[&](float shift,ULONGLONG now,const NorthlightGI::BVH *old) {
        ctx->ClearState(); geometry.startFrame(ctx,"fixture",now);
        D3D11_VIEWPORT vp{0,0,64,64,0,1}; ctx->RSSetViewports(1,&vp);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        const float offset[]={shift,0,0,0}; ctx->UpdateSubresource(pose.Get(),0,nullptr,offset,0,0);
        ctx->VSSetShader(vs.Get(),nullptr,0); ctx->VSSetConstantBuffers(0,1,pose.GetAddressOf());
        ctx->PSSetShader(ps.Get(),nullptr,0); ctx->PSSetShaderResources(0,1,red.srv.GetAddressOf());
        ctx->PSSetSamplers(0,1,renderer.point.GetAddressOf());
        ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get());
        check(geometry.capture(ctx,f.scene.rtv.Get(),f.depth.Get(),{6,1,0,0,0,false},f.world,0,true),"Capture posed probe geometry");
        geometry.finish(ctx); ctx->Flush();
        for (unsigned i=0;i<1000;++i) {
            geometry.startFrame(ctx,"fixture",now);
            auto mesh=geometry.sceneFor("fixture");
            if (mesh && mesh.get()!=old) return mesh;
            Sleep(1);
        }
        throw std::runtime_error("Timed out waiting for posed probe geometry");
    };
    auto first=posedMesh(0,1000,nullptr);
    auto hit=first->trace({2,-.3f,5},{0,0,-1});
    check(hit.hit && hit.albedo.x>.8f && hit.albedo.y<.01f &&
          !first->occluded({-2,-.3f,5},{0,0,-1}),"Native cutouts and base reflectance in moving BVH");
    auto second=posedMesh(8,1300,first.get());
    check(!second->occluded({2,-.3f,5},{0,0,-1}) && second->occluded({10,-.3f,5},{0,0,-1}) &&
          !geometry.sceneFor("another map"),"Moving BVH pose and map lifetime");
    using namespace NorthlightGI;
    BVH staticScene; Lighting source;
    WorldScene floor;
    floor.materials.emplace_back().albedo={.08f,.8f,.08f};
    floor.vertices.push_back({{-64,-64,-2},{0,0,1},0,0}); floor.vertices.push_back({{64,-64,-2},{0,0,1},0,0});
    floor.vertices.push_back({{64,64,-2},{0,0,1},0,0}); floor.vertices.push_back({{-64,64,-2},{0,0,1},0,0});
    floor.triangles.push_back({0,1,2,0}); floor.triangles.push_back({0,2,3,0});
    std::string error; check(staticScene.build(std::move(floor),error),"Static green bounce receiver");
    source.skyRadiance={.2f,.2f,.2f}; source.sunDirection={0,0,1}; source.sunIrradiance={12,12,12}; source.maxBounces=2;
    auto prepared=prepareLighting(source);
    StaticPathRecord paths;
    auto solve=[&](const BVH &mesh) {
        return evaluateIrradiance(solveProbeMoving(staticScene,{2,-.3f,3},prepared,256,1,mesh,paths,1),{0,0,-1});
    };
    auto close=solve(*first),away=solve(*second);
    printf("Moving probe geometry: %zu triangles, red/green irradiance %.3f/%.3f beside actor, %.3f/%.3f after move\n",
           first->triangleCount(),close.x,close.y,away.x,away.y);
    check(close.x>away.x+.15f && close.y<away.y-.05f,"Actor bounce and occlusion follow the captured pose");
    LightingFixture resized(dev,ctx,81,53);
    D3D11_VIEWPORT changed{0,0,81,53,0,1}; ctx->RSSetViewports(1,&changed);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs.Get(),nullptr,0); ctx->PSSetShader(ps.Get(),nullptr,0);
    ctx->VSSetConstantBuffers(0,1,pose.GetAddressOf());
    ctx->OMSetRenderTargets(1,resized.scene.rtv.GetAddressOf(),resized.depth.Get());
    check(casters.capture(ctx,resized.scene.rtv.Get(),resized.depth.Get(),{6,1,0,0,0,false},resized.world,
                          "new map",sun,nullptr,{},true),"Animated caster resize");
    D3D11_TEXTURE2D_DESC actual; casters.visibility.texture->GetDesc(&actual);
    check(casters.fineActive && actual.Width==40 && actual.Height==26 && !casters.cubeCount,"Resize and stale cube invalidation");
    ctx->ClearState();
}

static void testProbeLighting(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    LightingFixture f(dev,ctx);
    ProbeTextures atlas;
    ProbeTextures::Layers banks;
    for (auto &layer:banks) layer.resize(8);
    auto fill=[&](unsigned level,NorthlightGI::Vec3 colour) {
        for (unsigned i=0;i<8;++i) {
            auto &slot=banks[level][i]; slot.occupied=slot.probe.valid=true;
            slot.key={int(i&1),int((i>>1)&1),int(i>>2)};
            slot.probe.sh[0]=colour;
            for (auto &m:slot.probe.moments) { m.mean=64; m.meanSquare=4096; }
        }
    };
    f.world[19][3]=8; f.world[20][0]=2; f.world[20][1]=f.world[20][3]=f.world[83][3]=1;
    std::fill_n(f.world[18],3,.35f);
    auto sample=[&](float time) {
        f.clear(); f.world[24][3]=time;
        check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,nullptr,nullptr,atlas.maps),"Probe receiver pass");
        return f.pixel(35,29);
    };
    fill(1,{3,0,0}); check(atlas.upload(dev,"fixture",2,banks,1),"Coarse probe publication");
    auto coarse=sample(1.5f);
    fill(0,{0,0,3}); check(atlas.upload(dev,"fixture",2,banks,2),"First near probe publication");
    auto born=sample(2),activating=sample(2.225f),nearColour=sample(2.5f);
    fill(0,{0,3,0}); check(atlas.upload(dev,"fixture",2,banks,3),"Replacement probe publication");
    auto previous=sample(3),blending=sample(3.15f),current=sample(3.4f);
    printf("Probe transitions: coarse red %d, near blue %d, halfway green/blue %d/%d, settled green %d\n",
        coarse[0],nearColour[2],blending[1],blending[2],current[1]);
    check(coarse==born && coarse[0]>coarse[2]+30 && activating[0]>nearColour[0]+10 && activating[2]>born[2]+10 &&
          nearColour[2]>nearColour[0]+30 && previous==nearColour && blending[1]>previous[1]+10 && blending[2]>current[2]+10 &&
          current[1]>current[2]+30,"Coarse fallback, activation fade and same-key temporal interpolation");
}
