#include "d3d11_actor.h"
#include "d3d11_actor_geometry.h"
#include "d3d11_probe_atlas.h"
#include "d3d11_probe_lights.h"
#include "d3d11_prelit.h"
#include "d3d11_receiver_normals.h"
#include "d3d11_names.h"
#include "ShadowQualityFixture.h"

static void testActorPacketRanges(ID3D11Device1 *,ID3D11DeviceContext1 *) {
    // Cross multiple worker boundaries in the middle of a draw, with an
    // empty batch, a degenerate triangle and partial alpha-test coverage.
    ActorPacket packet;
    constexpr unsigned count=4099;
    packet.batches={{0,1},{1,count-2},{count-1,1}};
    for (unsigned i=0;i<count;++i) {
        float x=float(i);
        packet.vertices.push_back({{x,0,0},0x302010});
        packet.vertices.push_back({{x+1,0,0},0x604020});
        packet.vertices.push_back({{x,i==17?0.f:1.f,0},0x906030});
        packet.vertices.push_back({{},0xc08040});
        for (unsigned j=0;j<4;++j) packet.coverage.push_back(i && j!=1?0:65535);
    }
    GeometryJobs disabled(0),jobs(3);
    check(!disabled.acquire(count,ActorPacket::Grain) && !jobs.acquire(12,ActorPacket::Grain),"Small and disabled capture paths");
    auto *pool=jobs.acquire(count,ActorPacket::Grain);
    check(pool && pool->workers(),"Start geometry workers");
    auto serial=packet.decode(nullptr),parallel=packet.decode(pool);
    const auto n=3*(count-2);
    check(serial.triangles.size()==n && parallel.triangles.size()==n &&
          serial.vertices.size()==3*n && parallel.vertices.size()==3*n &&
          serial.materials.size()==2 && parallel.materials.size()==2,"Compacted packet dimensions");
    check(parallel.triangles[n-1].material==1 && parallel.triangles[n-1].v2==3*n-1 &&
          parallel.vertices[0].position.x==1 && parallel.vertices[1].position.x==1.5f &&
          parallel.vertices[0].normal.z==1 && parallel.materials[0].rgba[4]==255 &&
          parallel.materials[1].rgba[12]==0x40,"Packet order, winding and coverage");
    check(!std::memcmp(serial.triangles.data(),parallel.triangles.data(),n*sizeof(NorthlightGI::WorldTriangle)) &&
          !std::memcmp(serial.vertices.data(),parallel.vertices.data(),3*n*sizeof(NorthlightGI::WorldVertex)) &&
          serial.materials[0].rgba==parallel.materials[0].rgba && serial.materials[1].rgba==parallel.materials[1].rgba,
          "Actor geometry and material texels match serial decoding");
}

struct LightingFixture {
    static constexpr UINT size=64;
    ID3D11Device1 *dev;
    ID3D11DeviceContext1 *ctx;
    Texture scene,resolved;
    ComPtr<ID3D11Texture2D> readback;
    ComPtr<ID3D11DepthStencilView> depth;
    float screen[256][4]{},world[256][4]{};
    LightingFixture(ID3D11Device1 *d,ID3D11DeviceContext1 *c,UINT width=size,UINT height=size,UINT samples=1):dev(d),ctx(c) {
        const auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
        check(scene.create(d,width,height,format,format,{samples,0},true) &&
              (samples==1 || resolved.create(d,width,height,format,format,{1,0},false)),"Lighting target");
        D3D11_TEXTURE2D_DESC desc; scene.texture->GetDesc(&desc);
        desc.SampleDesc={1,0};
        desc.BindFlags=0; desc.Usage=D3D11_USAGE_STAGING; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(SUCCEEDED(d->CreateTexture2D(&desc,nullptr,&readback)),"Lighting readback");
        desc.BindFlags=D3D11_BIND_DEPTH_STENCIL; desc.Usage=D3D11_USAGE_DEFAULT; desc.CPUAccessFlags=0; desc.Format=DXGI_FORMAT_D32_FLOAT;
        desc.SampleDesc={samples,0};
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
        if (resolved.texture) ctx->ResolveSubresource(resolved.texture.Get(),0,scene.texture.Get(),0,DXGI_FORMAT_R8G8B8A8_UNORM);
        ctx->CopyResource(readback.Get(),resolved.texture?resolved.texture.Get():scene.texture.Get());
        D3D11_MAPPED_SUBRESOURCE read;
        check(SUCCEEDED(ctx->Map(readback.Get(),0,D3D11_MAP_READ,0,&read)),"Lighting pixel map");
        auto *p=static_cast<const BYTE*>(read.pData)+read.RowPitch*y+4*x;
        std::array<int,3> rgb={p[0],p[1],p[2]}; int alpha=p[3];
        ctx->Unmap(readback.Get(),0); check(alpha==153,"Lighting changed scene alpha");
        return rgb;
    }
};

static void testWorldNames(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,UINT samples) {
    LightingFixture f(dev,ctx,64,64,samples);WorldNames names;check(names.init(dev),"World name programs");
    const char shader[]=R"(
    struct V {float4 p:SV_Position;float4 color:COLOR0;float4 c1:COLOR1;float4 uv:TEXCOORD0;};
    V VS(uint i:SV_VertexID) {V v;v.uv=float4((i<<1)&2,i&2,0,0);v.p=float4(v.uv.xy*float2(2,-2)+float2(-1,1),.5,1);
        v.color=v.c1=1;return v;}
    Texture2D<float4> art:register(t0);SamplerState filter:register(s0);
    float4 PS(V v):SV_Target {clip(art.Sample(filter,v.uv.xy).a-.1);return float4(0,1,0,1);}
    )";
    ComPtr<ID3DBlob> vc,pc;
    check(SUCCEEDED(D3DCompile(shader,sizeof shader,nullptr,nullptr,nullptr,"VS","vs_5_0",0,0,&vc,nullptr)) &&
          SUCCEEDED(D3DCompile(shader,sizeof shader,nullptr,nullptr,nullptr,"PS","ps_5_0",0,0,&pc,nullptr)),"World name fixture shaders");
    ComPtr<ID3D11VertexShader> vs;ComPtr<ID3D11PixelShader> ps;
    check(SUCCEEDED(dev->CreateVertexShader(vc->GetBufferPointer(),vc->GetBufferSize(),nullptr,&vs)) &&
          SUCCEEDED(dev->CreatePixelShader(pc->GetBufferPointer(),pc->GetBufferSize(),nullptr,&ps)),"World name fixture pipeline");
    Texture glyph;check(glyph.create(dev,2,1,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},false),"Font texture");
    const unsigned art[]={0,~0u};ctx->UpdateSubresource(glyph.texture.Get(),0,nullptr,art,sizeof art,0);
    D3D11_BLEND_DESC bs{};auto &rt=bs.RenderTarget[0];rt.BlendEnable=TRUE;rt.SrcBlend=D3D11_BLEND_SRC_ALPHA;
    rt.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;rt.SrcBlendAlpha=rt.DestBlendAlpha=D3D11_BLEND_ONE;
    rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;rt.RenderTargetWriteMask=7;
    ComPtr<ID3D11BlendState> blend;check(SUCCEEDED(dev->CreateBlendState(&bs,&blend)),"Font blending");
    const float perspective[]={0,0,-1,12},ortho[]={0,0,0,1};
    const float black[]={0,0,0,.6f};const DrawCall draw{3,1,0,0,0,false};
    auto sample=[&](bool diagnostic,bool covered,bool erase) {
        ctx->ClearState();names.labels.frame();names.debug=diagnostic;
        D3D11_VIEWPORT vp{0,0,64,64,0,1};ctx->RSSetViewports(1,&vp);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->PSSetShaderResources(0,1,glyph.srv.GetAddressOf());ctx->PSSetSamplers(0,1,renderer.point.GetAddressOf());
        ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get());ctx->OMSetBlendState(blend.Get(),nullptr,5);
        ctx->ClearRenderTargetView(f.scene.rtv.Get(),black);ctx->ClearDepthStencilView(f.depth.Get(),D3D11_CLEAR_DEPTH,1,0);
        check(WorldNames::matches(ctx,perspective,f.scene.rtv.Get(),f.depth.Get(),64,64) &&
              !WorldNames::matches(ctx,ortho,f.scene.rtv.Get(),f.depth.Get(),64,64),"World font perspective and HUD exclusion");
        names.capture(dev,ctx,draw,f.scene.rtv.Get(),f.depth.Get());
        draw.submitNative(ctx);
        if (erase) {
            D3D11_DEPTH_STENCIL_DESC depth{};depth.DepthEnable=TRUE;depth.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
            depth.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;ComPtr<ID3D11DepthStencilState> equal;
            check(SUCCEEDED(dev->CreateDepthStencilState(&depth,&equal)),"Equal depth font owner");
            ctx->OMSetDepthStencilState(equal.Get(),0);ctx->OMSetBlendState(nullptr,nullptr,~0u);
            names.labels.observe(dev,ctx,draw,f.scene.rtv.Get(),f.depth.Get(),false,true);
        }
        check(names.snapshot(dev,ctx,f.scene.rtv.Get(),f.depth.Get()),"Snapshot pre-effect world names");
        ctx->ClearRenderTargetView(f.scene.rtv.Get(),black);
        if (covered) ctx->ClearDepthStencilView(f.depth.Get(),D3D11_CLEAR_DEPTH,.25f,0);
        names.finish(dev,ctx,renderer,f.scene.rtv.Get(),f.depth.Get(),true);
        const auto transparent=f.pixel(16,32);
        check(transparent[0]==0 && transparent[1]==0 && transparent[2]==0,"Font transparency remains available to world effects");
        return f.pixel(48,32);
    };
    const auto normal=sample(false,false,false),debug=sample(true,false,false),hidden=sample(true,true,false),retired=sample(true,false,true);
    const float expected=samples==1?255.f:127.5f;
    printf("Protected world names at %ux MSAA: native green %d, debug RGB %d/%d/%d, occluded %d, equal-depth replacement %d\n",
        samples,normal[1],debug[0],debug[1],debug[2],hidden[0],retired[0]);
    check(normal[0]==0 && std::abs(normal[1]-expected)<2 && normal[2]==0 && std::abs(debug[0]-expected*.5f)<2 &&
          debug[0]==debug[1] && debug[1]==debug[2] && hidden==std::array<int,3>{} && retired==hidden,
          "Depth-tested font mask, sample coverage, magenta diagnostic and occluder ownership");
    ctx->ClearState();
}

static void testShadowQuality(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    Texture solar,result;
    check(solar.create(dev,1024,1024,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},false) &&
          result.create(dev,64,1,DXGI_FORMAT_R32G32B32A32_FLOAT,DXGI_FORMAT_R32G32B32A32_FLOAT,{1,0},true),
          "Shadow quality edge targets");
    D3D11_TEXTURE2D_DESC cubeDesc{256,256,1,6,DXGI_FORMAT_R32_FLOAT,{1,0},D3D11_USAGE_DEFAULT,D3D11_BIND_SHADER_RESOURCE,0,D3D11_RESOURCE_MISC_TEXTURECUBE};
    ComPtr<ID3D11Texture2D> cube;ComPtr<ID3D11ShaderResourceView> cubeView;
    D3D11_SHADER_RESOURCE_VIEW_DESC view{};view.Format=cubeDesc.Format;view.ViewDimension=D3D11_SRV_DIMENSION_TEXTURECUBEARRAY;
    view.TextureCubeArray.MipLevels=view.TextureCubeArray.NumCubes=1;
    check(SUCCEEDED(dev->CreateTexture2D(&cubeDesc,nullptr,&cube)) && SUCCEEDED(dev->CreateShaderResourceView(cube.Get(),&view,&cubeView)),
          "Shadow quality lamp cube");
    D3D11_TEXTURE2D_DESC desc{};result.texture->GetDesc(&desc);
    desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    ComPtr<ID3D11PixelShader> edge;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)) &&
          SUCCEEDED(dev->CreatePixelShader(bytes_ShadowQualityFixture,sizeof bytes_ShadowQualityFixture,nullptr,&edge)),
          "Shadow quality filter readback");
    float rows[256][4]{};rows[2][1]=48;rows[2][2]=256;rows[2][3]=1.f/1024;rows[35][0]=1.f/1280;
    const auto render=[&](bool soft,float softness,float contact,float strength,float separation) {
        std::vector<float> depths(1024*1024,1),pointDepths(256*256,1);
        for (int y=0;y<1024;++y) std::fill_n(depths.begin()+y*1024,512,.5f-separation/1280);
        const float blocker=10-separation;
        const float projected=30.f/29.9f*(1.f-.1f/blocker);
        for (int y=0;y<256;++y) std::fill_n(pointDepths.begin()+y*256,128,projected);
        ctx->ClearState();ctx->UpdateSubresource(solar.texture.Get(),0,nullptr,depths.data(),4096,0);
        ctx->UpdateSubresource(cube.Get(),5,nullptr,pointDepths.data(),1024,0);
        rows[115][0]=strength;rows[115][1]=softness;rows[115][2]=contact;rows[115][3]=soft?2.f:1.f;
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,rows,0,0);
        ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        ctx->PSSetSamplers(11,1,renderer.point.GetAddressOf());ctx->PSSetShaderResources(32,1,solar.srv.GetAddressOf());
        ctx->PSSetShaderResources(18,1,cubeView.GetAddressOf());ctx->OMSetRenderTargets(1,result.rtv.GetAddressOf(),nullptr);
        ctx->VSSetShader(renderer.vs.Get(),nullptr,0);ctx->PSSetShader(edge.Get(),nullptr,0);
        D3D11_VIEWPORT vp{0,0,64,1,0,1};ctx->RSSetViewports(1,&vp);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->Draw(3,0);ctx->OMSetRenderTargets(0,nullptr,nullptr);ctx->CopyResource(staging.Get(),result.texture.Get());
        D3D11_MAPPED_SUBRESOURCE read{};check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Read shadow filter edge");
        const auto *pixels=static_cast<const float *>(read.pData);std::array<int,3> counts{};
        for (unsigned x=0;x<64;++x) for (unsigned c=0;c<3;++c) counts[c]+=pixels[4*x+c]>.01f && pixels[4*x+c]<.99f;
        ctx->Unmap(staging.Get(),0);return counts;
    };
    auto contact=render(false,1,1,1,8),soft=render(true,1,1,1,8),close=render(true,1,1,1,.1f);
    auto small=render(false,1,.5f,1,8),wide=render(false,1,2.5f,1,8),zero=render(true,0,1,2,8);
    printf("Shadow quality edge widths, solar/lamp: PCF %d/%d, PCSS %d/%d, contact %d/%d, directional radius %.1f..%.1f: %d..%d, double strength %d\n",
           contact[0],contact[1],soft[0],soft[1],close[0],close[1],.5,2.5,small[0],wide[0],zero[2]);
    check(soft[0]>contact[0] && soft[1]>contact[1] && close==contact && wide[0]>small[0] &&
          zero[0]==contact[0] && zero[2]<zero[0],"Directional softness/strength/radius and blocker-dependent PCSS under a point light");
    ctx->ClearState();
}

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
    auto capture=[&](ID3D11ShaderResourceView *samples,const CelestialFogLighting *lights=nullptr,const char *mapName=nullptr) {
        f.clear();
        check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,
                              nullptr,nullptr,nullptr,map.Get(),nullptr,nullptr,nullptr,nullptr,samples,nullptr,nullptr,nullptr,lights,mapName) &&
              renderer.fogRendered,"Authored fullscreen fog render");
        return f.pixel(32,32);
    };
    const auto uniform=capture(nullptr),empty=capture(noiseView.Get());
    printf("Authored volumetric fog: uniform RGB %d/%d/%d, zero density noise RGB %d/%d/%d\n",
           uniform[0],uniform[1],uniform[2],empty[0],empty[1],empty[2]);
    check(uniform[0]<96 && uniform[1]<96 && uniform[2]>175 &&
          std::all_of(empty.begin(),empty.end(),[](int c){return std::abs(c-128)<=1;}),
          "Authored fog scattering, transmittance and volume-noise routing");

    CelestialFogLighting lights;
    lights.count=1;lights.froxels=true;
    const auto atlas=capture(nullptr,&lights);
    check(renderer.froxelFogRendered && !renderer.froxelFogReused,"Authored fog creates a new froxel atlas");
    const auto reused=capture(nullptr,&lights);
    check(renderer.froxelFogReused && reused==atlas,"Steady inputs reuse an identical integrated froxel atlas");
    ctx->ClearDepthStencilView(f.depth.Get(),D3D11_CLEAR_DEPTH,.94f,0);
    const auto foreground=capture(nullptr,&lights);
    check(renderer.froxelFogReused && foreground[0]>atlas[0]+30,"Receiver depth resolves without invalidating the medium atlas");
    f.world[15][0]=1;
    capture(nullptr,&lights);
    check(renderer.froxelFogRendered && !renderer.froxelFogReused,"Camera movement invalidates settled froxels");
    const auto noisy=capture(noiseView.Get(),&lights);
    check(renderer.froxelFogRendered && !renderer.froxelFogReused && noisy==empty,"Noisy froxels use both injection samples");
    f.world[21][0]=1;
    capture(nullptr,&lights);
    check(!renderer.froxelFogRendered,"Regional fog falls back to the direct march with the froxel option enabled");
    std::printf("Authored fog froxels: direct RGB %d/%d/%d, atlas %d/%d/%d, nearer receiver red %d\n",
                uniform[0],uniform[1],uniform[2],atlas[0],atlas[1],atlas[2],foreground[0]);
    for (unsigned c=0;c<3;++c) check(std::abs(uniform[c]-atlas[c])<=3,"Authored froxel coefficients match the direct uniform medium");

    f.world[21][0]=2;
    f.world[6][0]=f.world[15][0]=0;
    ctx->ClearDepthStencilView(f.depth.Get(),D3D11_CLEAR_DEPTH,(100.f-10.f/12.f)/99.9f,0);
    f.world[120][0]=3; f.world[121][0]=.5f;
    const D3D11_TEXTURE2D_DESC pointDesc{1,1,1,1,DXGI_FORMAT_R16G16B16A16_FLOAT,{1,0},D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ,0};
    ComPtr<ID3D11Texture2D> point;
    check(SUCCEEDED(dev->CreateTexture2D(&pointDesc,nullptr,&point)),"Froxel motion staging pixel");
    const auto measure=[&](const char *scene) {
        capture(nullptr,&lights,scene);
        const D3D11_BOX center{16,16,0,17,17,1};
        ctx->CopySubresourceRegion(point.Get(),0,0,0,0,renderer.targets.fog.texture.Get(),0,&center);
        D3D11_MAPPED_SUBRESOURCE read{};
        check(SUCCEEDED(ctx->Map(point.Get(),0,D3D11_MAP_READ,0,&read)),"Froxel motion readback");
        const float blue=DirectX::PackedVector::XMConvertHalfToFloat(static_cast<const uint16_t *>(read.pData)[2]);
        ctx->Unmap(point.Get(),0);
        return blue;
    };
    const auto prior=measure("FroxelFixture");
    check(!renderer.froxelFogReprojected,"A cold volume has no coefficient history");
    f.world[6][2]=f.world[15][2]=12.75f;
    f.world[116][0]*=.6f;
    const auto moving=measure("FroxelFixture");
    check(renderer.froxelFogReprojected && !renderer.froxelFogReused,"A moving camera reprojects volume coefficients before integration");
    const auto settled=measure("FroxelFixture");
    check(!renderer.froxelFogReprojected && !renderer.froxelFogReused,"A settled volume updates exactly before caching");
    const auto settledReuse=measure("FroxelFixture");
    check(renderer.froxelFogReused && settledReuse==settled,"The settled cache discards any history lag");
    const auto newMap=measure("OtherMap");
    check(!renderer.froxelFogReprojected && !renderer.froxelFogReused && newMap==settled,"A map change rejects prior volume coefficients");
    std::printf("Froxel motion scatter blue: prior %.5f, reprojected %.5f, settled %.5f\n",prior,moving,settled);
    check(moving>settled+.001f && moving<=prior,"Froxel reprojection blends the moving volume within the current coefficient neighborhood");
}

static void testContactShadows(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,UINT samples) {
    LightingFixture f(dev,ctx,64,64,samples);
    Texture clearMap,room;
    const auto fmt=DXGI_FORMAT_R32_FLOAT,mask=PrelitReceivers::format;
    check(clearMap.create(dev,1024,1024,fmt,fmt,{1,0},true) &&
          room.create(dev,64,64,mask,mask,{samples,0},true),"Contact shadow targets");
    const float white[]={1,1,1,1};
    ctx->ClearRenderTargetView(clearMap.rtv.Get(),white);
    ctx->ClearRenderTargetView(room.rtv.Get(),white);
    ActorLighting actor;
    for (auto &map:actor.celestialSurface) map=clearMap.srv.Get();
    f.world[2][1]=NorthlightShadowCascades::NearRadius;f.world[2][2]=256;f.world[2][3]=1.f/1024;
    f.world[20][2]=1;f.world[24][0]=.0512f/1280;f.world[35][0]=1.f/1280;
    f.world[17][0]=f.world[17][2]=.6f;f.world[17][3]=1;
    std::fill_n(f.world[18],3,.4f);
    // Opposite light directions put only the red sun behind the raised strip.
    for (unsigned body=0;body<2;++body) {
        const NorthlightGI::Vec3 light{body?-.8f:.8f,0,.6f};
        f.world[206+body][0]=light.x;f.world[206+body][2]=light.z;
        f.world[224+body][2*body]=.6f;
        NorthlightWorldMath::shadowMatrix({0,0,10},light,f.world[2][1],f.world[208+8*body]);
        NorthlightWorldMath::shadowMatrix({0,0,10},light,f.world[2][2],f.world[212+8*body]);
    }
    std::copy_n(f.world[206],3,f.world[16]);
    std::memcpy(f.world[7],f.world[208],8*16);
    const auto depth=[](float z){return (100.f-10.f/z)/99.9f;};
    const auto sample=[&](bool dual,bool baked,bool enabled,float stripZ) {
        ctx->ClearState();f.clear();
        ctx->ClearDepthStencilView(f.depth.Get(),D3D11_CLEAR_DEPTH,depth(2),0);
        // ScreenVS at z=0 writes the viewport's minimum depth. Draw only the strip.
        // Start after x=34, the last neighbour for the receiver normal at x=33.
        const D3D11_VIEWPORT strip={35,0,4,64,depth(stripZ),1};
        ctx->RSSetViewports(1,&strip);
        ctx->OMSetRenderTargets(0,nullptr,f.depth.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
        ctx->Draw(3,0);
        ctx->ClearState();
        f.world[205][0]=dual?1.f:0.f;f.world[205][1]=enabled?1.f:0.f;
        f.world[195][0]=baked?float(samples):0;
        check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,
              clearMap.srv.Get(),clearMap.srv.Get(),nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&actor,
              baked?room.srv.Get():nullptr),"Contact shadow render");
        return f.pixel(32,32);
    };
    for (bool dual:{false,true}) for (bool baked:{false,true}) {
        const auto plain=sample(dual,baked,false,1.83f),contact=sample(dual,baked,true,1.83f);
        const auto distant=sample(dual,baked,true,1.f),restored=sample(dual,baked,false,1.83f);
        printf("Contact shadows %ux dual %d baked %d: off %d/%d, on %d/%d, distant %d/%d\n",
               samples,dual,baked,plain[0],plain[2],contact[0],contact[2],distant[0],distant[2]);
        check(contact[0]+3<plain[0] && (!dual || contact[2]==plain[2]) && plain==distant && plain==restored,
              "Contact shadows darken only a nearby blocker along each light and toggle off cleanly");
    }
}

static void testDualSurface(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,UINT samples) {
    LightingFixture f(dev,ctx,64,64,samples);
    const auto fmt=DXGI_FORMAT_R32_FLOAT;
    Texture maps[4],protectedMask;
    ActorLighting actor;
    for (unsigned i=0;i<4;++i) {
        check(maps[i].create(dev,1024,1024,fmt,fmt,{1,0},true),"Separate celestial cascade");
        actor.celestialSurface[i]=maps[i].srv.Get();
    }
    const auto maskFormat=PrelitReceivers::format;
    check(protectedMask.create(dev,64,64,maskFormat,maskFormat,{samples,0},true),"Protected dual surface mask");
    const float white[]={1,1,1,1};ctx->ClearRenderTargetView(protectedMask.rtv.Get(),white);
    f.world[205][0]=1;f.world[206][2]=1;f.world[207][0]=.6f;f.world[207][2]=.8f;
    f.world[224][0]=.4f;f.world[225][2]=.5f;
    f.world[16][2]=1;f.world[17][0]=f.world[17][2]=.4f;f.world[17][3]=1;
    std::fill_n(f.world[18],3,.5f);
    f.world[2][1]=NorthlightShadowCascades::NearRadius;f.world[2][2]=256;f.world[2][3]=1.f/1024;
    f.world[20][2]=1;f.world[24][0]=.0512f/1280;f.world[35][0]=1.f/1280;
    const NorthlightGI::Vec3 origin{0,0,12},sun{0,0,1},moon{.6f,0,.8f};
    for (unsigned body=0;body<2;++body) {
        NorthlightWorldMath::shadowMatrix(origin,body?moon:sun,f.world[2][1],f.world[208+8*body]);
        NorthlightWorldMath::shadowMatrix(origin,body?moon:sun,f.world[2][2],f.world[212+8*body]);
    }
    const auto sample=[&](unsigned blocked,bool prelit=false) {
        for (unsigned i=0;i<4;++i) {
            const float value=(blocked&(1u<<i))?0.f:1.f,clear[]={value,value,value,value};
            ctx->ClearRenderTargetView(maps[i].rtv.Get(),clear);
        }
        f.clear();f.world[195][0]=prelit?float(samples):0;
        check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,
              nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&actor,prelit?protectedMask.srv.Get():nullptr),
              "Dual celestial surface render without fog");
        return f.pixel(32,32);
    };
    const auto exposed=sample(0),solarNear=sample(1),lunarNear=sample(4);
    Texture previous;
    check(previous.create(dev,16,16,fmt,fmt,{1,0},true),"Previous static shadow epoch");
    const float blocked[4]{};ctx->ClearRenderTargetView(previous.rtv.Get(),blocked);
    actor.historyMaps[1][0]=actor.historyMaps[1][1]=previous.srv.Get();
    std::memcpy(f.world[236],f.world[208],8*16);
    std::copy_n(f.world[206],3,f.world[244]);
    f.world[244][3]=f.world[245][0]=1;const auto initial=sample(0);
    f.world[244][3]=f.world[245][0]=.5f;const auto half=sample(0);
    // Current actor geometry still blocks at the old sun position as it fades.
    actor.historyMaps[1][2]=previous.srv.Get();f.world[245][1]=1;const auto moving=sample(0);
    f.world[244][3]=f.world[245][0]=f.world[245][1]=0;
    printf("Static solar step at %ux: initial/half/final red %d/%d/%d, current actor %d, lunar blue %d\n",
        samples,initial[0],half[0],exposed[0],moving[0],half[2]);
    check(initial==solarNear && half[0]>initial[0]+5 && exposed[0]>half[0]+5 && moving==solarNear && half[2]==exposed[2],
          "Static sun depth fades while current actor occlusion and independent moon lighting are preserved");
    f.world[205][0]=0;std::memcpy(f.world[7],f.world[208],8*16);
    std::memcpy(f.world[226],f.world[208],8*16);std::copy_n(f.world[206],3,f.world[234]);
    actor.historyMaps[0][0]=actor.historyMaps[0][1]=previous.srv.Get();
    const auto primary=[&](float weight,bool baked) {
        f.clear();f.world[234][3]=f.world[235][0]=weight;f.world[195][0]=baked?float(samples):0;
        check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,
              maps[0].srv.Get(),maps[1].srv.Get(),nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&actor,
              baked?protectedMask.srv.Get():nullptr),"Primary shadow step");
        return f.pixel(32,32)[0];
    };
    for (bool baked:{false,true}) {
        const auto begin=primary(1,baked),mid=primary(.5f,baked),end=primary(0,baked);
        check(begin+4<mid && mid+4<end,"Both ordinary and baked primary receivers blend static shadow epochs");
        f.world[59][2]=.5f;const auto rainy=primary(1,baked);f.world[59][2]=0;
        printf("Rain shadow at %ux on %s surface: dry %d, rainy %d, exposed %d\n",samples,baked?"baked":"ordinary",begin,rainy,end);
        check(baked?rainy==begin:rainy>begin+4 && rainy<end-4,"Rain softens direct primary shadows on ordinary surfaces");
    }
    f.world[205][0]=1;
    f.world[59][2]=.5f;const auto softened=sample(1);f.world[59][2]=0;
    printf("Twilight rain shadow at %ux: dry red %d, rainy red %d, lunar blue %d\n",samples,solarNear[0],softened[0],softened[2]);
    check(softened[0]>solarNear[0]+4 && softened[0]<exposed[0]-4 && softened[2]==exposed[2],
          "Rain softens a blocked twilight source independently");
    f.world[211][0]=f.world[219][0]=2; // The same receiver now lies beyond each near cascade.
    const auto solarFar=sample(2),lunarFar=sample(8),baked=sample(5|10,true),bakedOpen=sample(0,true);
    printf("Dual surface at %ux MSAA: neutral %d/%d, solar near/far red %d/%d, lunar near/far blue %d/%d, baked blocked/exposed %d/%d\n",
           samples,exposed[0],exposed[2],solarNear[0],solarFar[0],lunarNear[2],lunarFar[2],baked[0],bakedOpen[0]);
    const auto neutral=[](int channel){return std::abs(channel-128)<=1;};
    check(neutral(exposed[0]) && neutral(exposed[2]) && solarNear==solarFar && lunarNear==lunarFar &&
          solarNear[0]<exposed[0]-15 && neutral(solarNear[2]) && lunarNear[2]<exposed[2]-15 && neutral(lunarNear[0]) &&
          neutral(baked[0]) && neutral(baked[2]) && bakedOpen[0]>baked[0]+15 && bakedOpen[2]>baked[2]+15,
          "Solar and lunar shadow maps replace native direct once and add only proved daylight to baked surfaces");
    Texture fineDepth[2],tiles[2],visibility[2]; float fineRows[2][5][4]{};
    for (unsigned body=0;body<2;++body) {
        check(fineDepth[body].create(dev,1024,1024,fmt,fmt,{1,0},true) &&
              tiles[body].create(dev,64,64,fmt,fmt,{1,0},true) &&
              visibility[body].create(dev,32,32,DXGI_FORMAT_R16_FLOAT,DXGI_FORMAT_R16_FLOAT,{1,0},true),
              "Per-source twilight penumbra resources");
        NorthlightWorldMath::shadowMatrix({0,0,0},body?moon:sun,NorthlightActorShadowMap::Radius,fineRows[body][0]);
        fineRows[body][4][0]=1;fineRows[body][4][1]=1.f/NorthlightActorShadowMap::Size;
        fineRows[body][4][2]=NorthlightActorShadowMap::Radius;
        actor.celestialFine[body]={&visibility[body],fineDepth[body].srv.Get(),tiles[body].srv.Get(),fineRows[body]};
        f.world[206+body][3]=1;
    }
    const auto fineSample=[&](unsigned occluded) {
        for (unsigned body=0;body<2;++body) {
            const float depth=(occluded&(1u<<body))?.48f:1.f,clear[]={depth,depth,depth,depth};
            ctx->ClearRenderTargetView(fineDepth[body].rtv.Get(),clear);
            ctx->ClearRenderTargetView(tiles[body].rtv.Get(),clear);
        }
        return sample(0);
    };
    const auto fineSun=fineSample(1),fineMoon=fineSample(2),fineOpen=fineSample(0);
    printf("Twilight actor penumbrae at %ux MSAA: sun red/blue %d/%d, moon red/blue %d/%d, open %d/%d\n",
           samples,fineSun[0],fineSun[2],fineMoon[0],fineMoon[2],fineOpen[0],fineOpen[2]);
    check(fineSun==solarNear && fineMoon==lunarNear && fineOpen==exposed,
          "Independent fine actor visibility attenuates only its source at twilight");
}

static void testDualCelestialFog(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,UINT samples) {
    LightingFixture f(dev,ctx,64,64,samples);
    f.world[15][2]=12;
    f.world[31][0]=f.world[31][1]=-256;f.world[31][2]=1.f/(64*8);
    f.world[17][3]=1;
    f.world[24][0]=1.f/1280;f.world[2][3]=1.f/16;
    f.world[21][0]=2;f.world[21][3]=128;
    const UINT n=64;
    const std::vector<std::array<float,4>> field(n*n,{0,.1f,0,32});
    const D3D11_TEXTURE2D_DESC fieldDesc{n,n,1,1,DXGI_FORMAT_R32G32B32A32_FLOAT,{1,0},D3D11_USAGE_IMMUTABLE,D3D11_BIND_SHADER_RESOURCE,0,0};
    const D3D11_SUBRESOURCE_DATA fieldData{field.data(),n*16,0};
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> map;
    check(SUCCEEDED(dev->CreateTexture2D(&fieldDesc,&fieldData,&texture)) &&
          SUCCEEDED(dev->CreateShaderResourceView(texture.Get(),nullptr,&map)),"Dual celestial fog field");
    Texture shadow;
    check(shadow.create(dev,16,16,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true),"Directional fog shadow map");
    const float blocked[4]{};ctx->ClearRenderTargetView(shadow.rtv.Get(),blocked);

    NorthlightForever::Frame authored;
    auto &layer=authored.layer[0];
    layer.flag[0]=layer.flag[3]=1;layer.p[1]=7.f;layer.p[9]=12.f;
    std::fill_n(layer.color[0],3,1.f);
    std::fill_n(layer.color[1],3,.2f);std::fill_n(layer.color[2],3,.2f);
    float fogRows[38][4];NorthlightForever::constants(authored,fogRows,128,0);
    std::memcpy(f.world[116],fogRows,sizeof fogRows);
    f.world[22][0]=f.world[22][1]=f.world[22][2]=1;
    f.world[32][0]=f.world[32][1]=.02f;f.world[32][2]=f.world[32][3]=64;
    f.world[58][1]=1;f.world[59][3]=.13f;
    for (unsigned c=0;c<3;++c) f.world[18][c]=.2f;
    const auto sample=[&](const CelestialFogLighting &lights) {
        f.clear();
        check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,
              nullptr,nullptr,nullptr,map.Get(),nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&lights),
              "Composite separate solar and lunar fog sources");
        return std::array{f.pixel(12,32),f.pixel(52,32)};
    };
    CelestialFogLighting lights;
    lights.count=2;
    auto &sun=lights.source[0];auto &moon=lights.source[1];
    sun.direction[0]=-.6f;sun.direction[2]=-.8f;
    moon.direction[0]=.6f;moon.direction[2]=-.8f;moon.direction[3]=1;
    sun.color[0]=moon.color[2]=1;
    sun.tint[0]=moon.tint[2]=1;sun.tintMix=moon.tintMix=1;
    sun.gain=moon.gain=1;sun.cap=moon.cap=1;
    sun.anisotropy[0]=moon.anisotropy[0]=.7f;
    sun.authoredGain=moon.authoredGain=.004f;

    Texture openStatic;
    check(openStatic.create(dev,16,16,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true),"Open static fog shadow map");
    const float unblocked[]={1,1,1,1};ctx->ClearRenderTargetView(openStatic.rtv.Get(),unblocked);
    CelestialFogLighting actorLights=lights;
    Texture casterDepth[2],casterTiles[2];
    for (unsigned body=0;body<2;++body) {
        auto &source=actorLights.source[body];
        source.farMap=openStatic.srv.Get();source.shadowRevision=1;
        source.matrix[3][2]=.5f;source.matrix[3][3]=1;
        for (auto *depthTexture:{&casterDepth[body],&casterTiles[body]}) {
            const UINT size=depthTexture==&casterDepth[body]?1024:64;
            check(depthTexture->create(dev,size,size,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},false),
                  "Per-celestial fog caster depth");
            std::vector<float> silhouette(size*size,1.f);
            for (UINT y=0;y<size;++y) std::fill_n(silhouette.data()+y*size+body*size/2,size/2,0.f);
            ctx->UpdateSubresource(depthTexture->texture.Get(),0,nullptr,silhouette.data(),size*sizeof(float),0);
        }
        source.actorDepth=casterDepth[body].srv.Get();source.actorTiles=casterTiles[body].srv.Get();
        source.actorMatrix[0][0]=source.actorMatrix[1][1]=source.actorMatrix[2][2]=.015f;
        source.actorMatrix[3][0]=body?.5f:-.5f;
        source.actorMatrix[3][2]=.5f;source.actorMatrix[3][3]=1;
        source.actorTexel=1.f/1024;source.actorRadius=40;source.actorDraws=body+1;
    }
    const auto actorShadows=[&](const char *name,bool froxels) {
        actorLights.froxels=froxels;
        auto open=actorLights;
        for (auto &source:open.source) source.actorDepth=source.actorTiles=nullptr;
        const auto submit=[&](const CelestialFogLighting &sources,unsigned sunDraws,unsigned moonDraws) {
            const auto pixels=sample(sources);
            check(renderer.fogActorDraws[0]==sunDraws && renderer.fogActorDraws[1]==moonDraws,
                  "Fog actor draws are attributed to the submitted source");
            return pixels;
        };
        const auto unshadowed=submit(open,0,0);
        auto solar=actorLights,lunar=actorLights,moved=actorLights;
        solar.source[1].actorDepth=solar.source[1].actorTiles=nullptr;
        lunar.source[0].actorDepth=lunar.source[0].actorTiles=nullptr;
        const auto sunShadow=submit(solar,1,0),moonShadow=submit(lunar,0,2),both=submit(actorLights,1,2);
        moved.source[0].actorMatrix[3][0]=.5f;
        moved.source[1].actorMatrix[3][0]=-.5f;
        const auto clearAgain=submit(moved,1,2);
        const int red=unshadowed[0][0],blue=unshadowed[1][2];
        std::printf("%s actor fog shadow at %ux MSAA red/blue: open %d/%d, sun %d/%d, moon %d/%d, both %d/%d, moved %d/%d\n",
                    name,samples,red,blue,sunShadow[0][0],sunShadow[1][2],moonShadow[0][0],moonShadow[1][2],
                    both[0][0],both[1][2],clearAgain[0][0],clearAgain[1][2]);
        check(renderer.froxelFogRendered==froxels && renderer.dualFogRendered &&
              sunShadow[0][0]<red-2 && std::abs(sunShadow[1][2]-blue)<=1 &&
              moonShadow[1][2]<blue-2 && std::abs(moonShadow[0][0]-red)<=1 &&
              std::abs(both[0][0]-sunShadow[0][0])<=1 && std::abs(both[1][2]-moonShadow[1][2])<=1 &&
              clearAgain==unshadowed,"Each source samples its own actor map and projection in volumetric fog");
        auto transition=open;
        auto &changing=transition.source[1];
        changing.previousFar=shadow.srv.Get();
        for (unsigned row=0;row<4;++row) changing.previousTransform[row][row]=1;
        changing.previousWeight=1;const auto previous=submit(transition,0,0);
        changing.previousWeight=.5f;const auto halfway=submit(transition,0,0);
        check(!renderer.froxelFogReused && !renderer.froxelFogReprojected &&
              previous[1][2]<halfway[1][2] && halfway[1][2]<unshadowed[1][2] &&
              std::abs(previous[0][0]-unshadowed[0][0])<=1,
              "Changing lunar static shadows fade in the volume independently of the sun and froxel history");
        changing.previousTransform[3][0]=3;
        check(submit(transition,0,0)==unshadowed,"Outside historical shadow coverage the fog uses current visibility");
        changing.previousTransform[3][0]=0;changing.previousFar=openStatic.srv.Get();
        changing.actorDepth=lunar.source[1].actorDepth;changing.actorTiles=lunar.source[1].actorTiles;
        check(submit(transition,0,2)==moonShadow,"Current actors still occlude fog while static shadow history fades");
        printf("%s fog shadow transition at %ux MSAA blue previous/mid/current %d/%d/%d\n",
               name,samples,previous[1][2],halfway[1][2],unshadowed[1][2]);
    };
    for (bool imported:{true,false}) {
        f.world[21][0]=imported?2.f:1.f;
        auto ambient=lights;ambient.count=1;ambient.source[0]={};
        const auto unlit=sample(ambient);
        auto onlySun=lights;onlySun.count=1;
        const auto solar=sample(onlySun);
        auto onlyMoon=onlySun;onlyMoon.source[0]=moon;
        const auto lunar=sample(onlyMoon);
        const auto together=sample(lights);
        check(renderer.dualFogRendered,"Both fog sources submitted in the same frame");
        auto occluded=lights;
        occluded.source[1].farMap=shadow.srv.Get();
        occluded.source[1].matrix[3][2]=.5f;
        occluded.source[1].matrix[3][3]=1.f;
        const auto held=sample(occluded);
        printf("%s dual fog: sun %d/%d, moon %d/%d, combined %d/%d, shadowed moon %d\n",
               imported?"Authored":"Regional",solar[0][0],solar[1][0],lunar[0][2],lunar[1][2],
               together[0][0],together[1][2],held[1][2]);
        for (unsigned x=0;x<2;++x) for (unsigned c=0;c<3;++c)
            check(std::abs(together[x][c]-(solar[x][c]+lunar[x][c]-unlit[x][c]))<=2,
                  "Two directional lobes add while the medium attenuates the scene once");
        check(solar[0][0]>solar[1][0]+2 && lunar[1][2]>lunar[0][2]+2 &&
              std::abs(held[0][0]-together[0][0])<=1 && held[1][2]<together[1][2]-2,
              "Each fog lobe uses its own direction and shadow map");
        actorShadows(imported?"Authored direct":"Regional direct",false);
        if (imported) {
            lights.froxels=occluded.froxels=true;
            const auto joined=sample(lights),onlyOneVisible=sample(occluded);
            check(renderer.froxelFogRendered && renderer.dualFogRendered && joined[0][0]>joined[1][0]+2 &&
                  joined[1][2]>joined[0][2]+2 && std::abs(joined[0][0]-onlyOneVisible[0][0])<=1 &&
                  joined[1][2]>onlyOneVisible[1][2]+2,"Froxel source injection adds separate directions and shadows");
            actorShadows("Authored froxel",true);
            lights.froxels=false;
        }
    }

    const std::vector<std::array<float,4>> rooftops(n*n,{24,0,0,1.15625f});
    const D3D11_SUBRESOURCE_DATA rooftopData{rooftops.data(),n*16,0};
    texture.Reset();map.Reset();
    check(SUCCEEDED(dev->CreateTexture2D(&fieldDesc,&rooftopData,&texture)) &&
          SUCCEEDED(dev->CreateShaderResourceView(texture.Get(),nullptr,&map)),"City rooftop field");
    Texture floor;
    check(floor.create(dev,64,64,DXGI_FORMAT_R32G32B32A32_FLOAT,DXGI_FORMAT_R32G32B32A32_FLOAT,{1,0},true),"City lower-floor proof");
    ctx->ClearRenderTargetView(floor.rtv.Get(),blocked);
    const float clear[]={1,1,1,1};ctx->ClearRenderTargetView(shadow.rtv.Get(),clear);
    CelestialFogLighting city;
    city.count=1;city.source[0]=moon;
    auto &lunar=city.source[0];
    f.world[15][2]=20;
    lunar.direction[0]=lunar.direction[3]=0;lunar.direction[2]=1;
    lunar.gain=16.f;
    lunar.farMap=shadow.srv.Get();lunar.matrix[3][2]=.5f;lunar.matrix[3][3]=1;
    const auto sunUnderRoof=sample(city);
    lunar.direction[3]=1;
    const auto noProof=sample(city);
    city.moonFloor=floor.srv.Get();
    const auto direct=sample(city);
    check(renderer.moonFloorRendered,"A current lunar map admits the city lower floor");
    ctx->ClearRenderTargetView(shadow.rtv.Get(),blocked);
    const auto occluded=sample(city);
    lunar.farMap=nullptr;
    const auto stale=sample(city);
    check(!renderer.moonFloorRendered,"Unavailable lunar shadows fall back to ordinary fog");
    printf("Regional MoonFloor blue: roof %d, open lower floor %d, blocked %d, unavailable shadow %d\n",
           noProof[0][2],direct[0][2],occluded[0][2],stale[0][2]);
    check(direct[0][2]>noProof[0][2]+2 && direct[0][0]==noProof[0][0] && sunUnderRoof==noProof &&
          occluded==noProof && stale==noProof,"MoonFloor adds only visible lunar light beneath a verified city roof");
}

static void testPrelitReceivers(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,UINT samples) {
    LightingFixture f(dev,ctx,64,64,samples);
    PrelitReceivers owners;
    check(owners.init(dev),"Private prelit ownership mask");
    check(receiverKind(0xe6ce0df14ac1c9e7ull)==ReceiverKind::BakedWmo &&
          receiverKind(0x07c12fac03ee6bb9ull)==ReceiverKind::Ordinary,"Known baked WMO versus unproved MapObj shader");
    if (samples==1) {
        const char vertex[]=R"(
            cbuffer Rows:register(b0) {float4 c[30];}
            struct Output {float4 pos:SV_Position;float4 uv:TEXCOORD0;float4 color:COLOR0;float4 extra:COLOR1;};
            Output Room(float4 p:POSITION) {
                float3 light=saturate(mad(saturate(dot(-c[12].xyz,p.xyz)),c[11].xyz,c[10].xyz));
                Output o={p,p,float4(saturate(c[28].xyz*light+c[29].xyz),1),float4(0,0,0,0)};return o;
            }
            Output Glow(float4 p:POSITION) {Output o={p,p,saturate(c[28]+c[29]),float4(0,0,0,0)};return o;}
            Output Secondary(float4 p:POSITION) {Output o={p,p,p,saturate(c[28]+c[29])};return o;}
        )";
        auto inputs=[&](const char *entry) {
            ComPtr<ID3DBlob> code;
            check(SUCCEEDED(D3DCompile(vertex,sizeof vertex,nullptr,nullptr,nullptr,entry,"vs_5_0",0,0,&code,nullptr)),
                  "Native lighting vertex inputs");
            NativeLighting::ReceiverInputs reads;
            NativeLighting::slots(code->GetBufferPointer(),code->GetBufferSize(),&reads);
            return reads;
        };
        check(inputs("Room").wmoSun && inputs("Glow").emissive && !inputs("Secondary").emissive,
              "Translated room sunlight and constant-only COLOR0 emission");
        const auto reversed=NativeLighting::receiverInputs(
            "dp3_sat r3.z, -cb0[12].xyzx, r2.xyzx\nmad_sat r5.xyz, r3.zzzz, cb0[10].xyzx, cb0[11].xyzx\n"
            "mad r0.xyz, cb0[28].xyzx, r5.xyzx, cb0[29].xyzx",nullptr,0);
        check(reversed.modelSun && !reversed.wmoSun,"Reversed M2 bank cannot claim a WMO");
    }
    const char shaders[]=R"(
        struct PSOut {float4 rgb:SV_Target;float depth:SV_Depth;};
        PSOut Baked(float4 p:SV_Position) {clip(48-p.x);PSOut o={float4(.5,.5,.5,.6),.99};return o;}
        PSOut Coplanar(float4 p:SV_Position) {clip(min(p.x-24,48-p.x));PSOut o={float4(.5,.5,.5,.6),.99};return o;}
        PSOut Hidden(float4 p:SV_Position) {clip(24-p.x);PSOut o={float4(1,1,1,.6),.995};return o;}
    )";
    D3D11_DEPTH_STENCIL_DESC depth{};
    depth.DepthEnable=TRUE;depth.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;depth.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
    ComPtr<ID3D11DepthStencilState> state;
    check(SUCCEEDED(dev->CreateDepthStencilState(&depth,&state)),"Prelit fixture depth state");
    f.clear();ctx->ClearDepthStencilView(f.depth.Get(),D3D11_CLEAR_DEPTH,.99f,0);
    D3D11_VIEWPORT vp{0,0,float(f.size),float(f.size),0,1};ctx->RSSetViewports(1,&vp);
    ctx->VSSetShader(renderer.vs.Get(),nullptr,0);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get());ctx->OMSetDepthStencilState(state.Get(),0);
    const DrawCall draw{3,1,0,0,0,false};
    ComPtr<ID3D11PixelShader> layer;
    for (const char *entry:{"Baked","Coplanar","Hidden"}) {
        ComPtr<ID3DBlob> blob;ComPtr<ID3D11PixelShader> shader;
        check(SUCCEEDED(D3DCompile(shaders,sizeof shaders,nullptr,nullptr,nullptr,entry,"ps_5_0",0,0,&blob,nullptr)) &&
              PrelitReceivers::replayable(blob->GetBufferPointer(),blob->GetBufferSize()) &&
              SUCCEEDED(dev->CreatePixelShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&shader)),"Native coverage replay shader");
        ctx->PSSetShader(shader.Get(),nullptr,0);
        if (entry[0]=='B') layer=shader;
        owners.observe(dev,ctx,draw,f.scene.rtv.Get(),f.depth.Get(),entry[0]=='B',true);
        draw.submit(ctx);
    }
    auto *mask=owners.view(f.scene.rtv.Get(),f.depth.Get());
    check(mask && owners.marked==1,"Baked receiver owns a private label");
    ctx->OMSetRenderTargets(0,nullptr,nullptr);
    f.world[195][0]=float(samples);f.world[19][0]=.25f;
    std::fill_n(f.world[18],3,.5f);
    check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,nullptr,nullptr,nullptr,
          nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,mask),"Prelit receiver composite");
    const auto baked=f.pixel(8,32),coplanar=f.pixel(32,32),uncovered=f.pixel(56,32);
    UINT64 visible=0;
    check(renderer.prelitQuery && ctx->GetData(renderer.prelitQuery.Get(),&visible,sizeof visible,0)==S_OK,
          "Protected receiver visibility query");
    renderer.prelitPending=false;
    printf("Authored receiver coverage at %ux MSAA: %llu pixels, protected RGB %d/%d/%d, overwritten and ordinary red %d/%d\n",
           samples,static_cast<unsigned long long>(visible),baked[0],baked[1],baked[2],coplanar[0],uncovered[0]);
    const auto unchanged=[](int c){return std::abs(c-128)<=1;};
    check(visible==24*f.size && std::all_of(baked.begin(),baked.end(),unchanged) && coplanar[0]>baked[0]+15 &&
          uncovered[0]>baked[0]+15 && unchanged(coplanar[1]) && unchanged(uncovered[1]),
          "Only surviving baked pixels retain their RGB under the night ambient floor");
    Texture shadow;
    check(shadow.create(dev,1024,1024,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true),"Prelit daylight cascade");
    f.world[19][0]=0;f.world[16][2]=1;f.world[17][0]=.4f;f.world[17][3]=1;
    f.world[2][1]=NorthlightShadowCascades::NearRadius;f.world[2][2]=256;f.world[2][3]=1.f/1024;
    f.world[24][0]=.0512f/1280;f.world[35][0]=1.f/1280;
    NorthlightWorldMath::shadowMatrix({0,0,12},{0,0,1},NorthlightShadowCascades::NearRadius,f.world[7]);
    NorthlightWorldMath::shadowMatrix({0,0,12},{0,0,1},256,f.world[11]);
    auto daylight=[&](float value) {
        const float clear[]={value,value,value,value};ctx->ClearRenderTargetView(shadow.rtv.Get(),clear);
        f.clear();
        check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,
              shadow.srv.Get(),shadow.srv.Get(),nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,mask),
              "Baked daylight composite");
        return f.pixel(8,32);
    };
    const auto lit=daylight(1),blocked=daylight(0);
    const float originalX=f.world[14][0];
    f.world[14][0]=2;
    const auto outside=daylight(1);
    f.world[14][0]=originalX;
    printf("Authored daylight at %ux MSAA: lit %d, blocked %d, outside coverage %d\n",samples,lit[0],blocked[0],outside[0]);
    check(lit[0]>blocked[0]+10 && unchanged(blocked[0]) && unchanged(outside[0]) && unchanged(lit[1]),
          "Baked surface adds daylight only when a live cascade proves exposure");
    owners.frame();check(!owners.view(f.scene.rtv.Get(),f.depth.Get()),"Receiver labels expire at the frame boundary");
    ctx->ClearState();ctx->RSSetViewports(1,&vp);
    ctx->VSSetShader(renderer.vs.Get(),nullptr,0);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->PSSetShader(layer.Get(),nullptr,0);
    ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get());ctx->OMSetDepthStencilState(state.Get(),0);
    auto replay=[&](D3D11_BLEND source,D3D11_BLEND dest,ReceiverKind kind) {
        D3D11_BLEND_DESC bs{};auto &rt=bs.RenderTarget[0];rt.BlendEnable=source!=D3D11_BLEND_ONE;
        rt.SrcBlend=source;rt.DestBlend=dest;rt.SrcBlendAlpha=rt.DestBlendAlpha=D3D11_BLEND_ONE;
        rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;rt.RenderTargetWriteMask=7;
        ComPtr<ID3D11BlendState> blend;
        check(SUCCEEDED(dev->CreateBlendState(&bs,&blend)),"Room layer blend state");
        ctx->OMSetBlendState(blend.Get(),nullptr,~0u);
        owners.observe(dev,ctx,draw,f.scene.rtv.Get(),f.depth.Get(),true,true,
                       NorthlightUnlitReceiver::RoomSharedTint,false,kind);
    };
    replay(D3D11_BLEND_SRC_ALPHA,D3D11_BLEND_INV_SRC_ALPHA,ReceiverKind::LitWmo);
    replay(D3D11_BLEND_SRC_ALPHA,D3D11_BLEND_ZERO,ReceiverKind::PosedRoom);
    check(!owners.marked,"Transparent WMO and blended models do not own opaque room pixels");
    replay(D3D11_BLEND_SRC_ALPHA,D3D11_BLEND_ZERO,ReceiverKind::LitWmo);
    replay(D3D11_BLEND_INV_SRC_ALPHA,D3D11_BLEND_ONE,ReceiverKind::LitWmo);
    check(owners.marked==2,"Depth-writing WMO base and complement passes preserve room coverage");
    replay(D3D11_BLEND_ONE,D3D11_BLEND_ZERO,ReceiverKind::Emissive);
    check(owners.marked==3 && owners.rigidActive,"Self-lit pixels carry a signed replay");
    ctx->ClearState();f.clear();f.world[195][2]=1;
    check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,
          shadow.srv.Get(),shadow.srv.Get(),nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,
          owners.view(f.scene.rtv.Get(),f.depth.Get()),owners.rigidMask.srv.Get()),"Self-lit composite");
    check(unchanged(f.pixel(8,32)[0]),"Emissive layer survives a daylit coplanar overwrite without relighting");
    ctx->ClearState();
}

static void testReceiverNormals(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,UINT samples) {
    LightingFixture f(dev,ctx,64,64,samples);
    ReceiverNormals normals;
    const char shaders[]=R"(
        struct Vertex {float4 position:SV_Position;float3 normal:NLRECEIVERNORMAL0;};
        Vertex NativeVS(uint id:SV_VertexID) {Vertex v={float4(id==1?3:-1,id==2?-3:1,.9926593,1),float3(0,0,-1)};return v;}
        struct MRT {float4 scene:SV_Target0;float4 normal:SV_Target1;};
        MRT Native(Vertex v) {clip(32-v.position.x);MRT o={float4(.5,.5,.5,.6),float4(v.normal,1-v.position.z)};return o;}
        MRT Material(Vertex v) {clip(v.position.x-32);MRT o={float4(.5,.5,.5,.6),float4(.82,0,0,v.position.z-1)};return o;}
        struct FloorOut {float4 scene:SV_Target0;float4 normal:SV_Target1;float depth:SV_Depth;};
        FloorOut Floor(Vertex v) {
            // A floor at view y=-3 under a camera looking along +z. The
            // left half carries an old ray/z normal, the right a ray*z one.
            float y=1-v.position.y/32;
            clip(-y-.04);
            float depth=(100+10*y/3)/99.9;
            float3 n=v.position.x<32?normalize(float3(0,-1,2*y)):float3(0,1,0);
            FloorOut o={float4(.5,.5,.5,.6),float4(1.15*n,depth-1),depth};
            return o;
        }
        struct DepthOut {float4 scene:SV_Target0;float depth:SV_Depth;};
        DepthOut Cover(Vertex v) {clip(min(v.position.x-16,24-v.position.x));DepthOut o={float4(.5,.5,.5,.6),.975};return o;}
    )";
    auto compile=[&](const char *entry,const char *profile) {
        ComPtr<ID3DBlob> code;
        check(SUCCEEDED(D3DCompile(shaders,sizeof shaders,nullptr,nullptr,nullptr,entry,profile,0,0,&code,nullptr)),"Receiver normal fixture shader");
        return code;
    };
    auto vsCode=compile("NativeVS","vs_5_0");
    ComPtr<ID3D11VertexShader> vs;
    check(SUCCEEDED(dev->CreateVertexShader(vsCode->GetBufferPointer(),vsCode->GetBufferSize(),nullptr,&vs)),"Receiver normal fixture vertex");
    ctx->ClearState();f.clear();ctx->ClearDepthStencilView(f.depth.Get(),D3D11_CLEAR_DEPTH,1,0);
    const D3D11_VIEWPORT viewport{0,0,64,64,0,1};ctx->RSSetViewports(1,&viewport);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get());
    const D3D11_DEPTH_STENCIL_DESC depth{TRUE,D3D11_DEPTH_WRITE_MASK_ALL,D3D11_COMPARISON_LESS_EQUAL};
    ComPtr<ID3D11DepthStencilState> state;check(SUCCEEDED(dev->CreateDepthStencilState(&depth,&state)),"Receiver normal draw depth");
    ctx->OMSetDepthStencilState(state.Get(),0);
    D3D11_BLEND_DESC blend{};blend.IndependentBlendEnable=TRUE;blend.RenderTarget[0].RenderTargetWriteMask=15;
    ComPtr<ID3D11BlendState> originalBlend;
    check(SUCCEEDED(dev->CreateBlendState(&blend,&originalBlend)),"Native independent receiver blend state");
    ctx->OMSetBlendState(originalBlend.Get(),nullptr,~0u);
    DrawCall draw{3,1,0,0,0,false};
    for (const char *entry:{"Native","Material","Cover"}) {
        auto code=compile(entry,"ps_5_0");ComPtr<ID3D11PixelShader> ps;
        check(SUCCEEDED(dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps)),"Receiver normal fixture pixel");
        ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(ps.Get(),nullptr,0);
        draw.materialNormal=entry[0]=='M';
        if (entry[0]=='C') draw.submitNative(ctx);
        else check(normals.draw(dev,ctx,draw,f.scene.rtv.Get(),f.depth.Get(),f.world,vs.Get(),ps.Get()),"Receiver normal coverage MRT");
    }
    ActorLighting actor;
    actor.receiverNormals=normals.view(f.scene.rtv.Get(),f.depth.Get());
    check(actor.receiverNormals!=nullptr,"Same-frame receiver normals");
    ComPtr<ID3D11BlendState> restoredBlend;ctx->OMGetBlendState(&restoredBlend,nullptr,nullptr);
    check(restoredBlend==originalBlend,"Receiver MRT restores native independent blend state");
    f.world[196][0]=float(samples);f.world[196][2]=1;f.world[52][0]=f.world[52][1]=1;
    std::fill_n(f.world[18],3,.35f);
    LampConstants lamps;
    lamps.position[0][2]=7;lamps.position[0][3]=30;
    lamps.colour[0][1]=.9f;lamps.colour[0][3]=1.f/30;
    renderer.normalWitnessFrame=0;
    check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,
                          &lamps,nullptr,nullptr,nullptr,nullptr,&actor),"Receiver normals affect local lighting");
    const auto native=f.pixel(8,32),material=f.pixel(48,32);
    UINT64 matching[2]{};
    for (unsigned kind=0;kind<2;++kind) {
        check(renderer.normalQuery[kind] && ctx->GetData(renderer.normalQuery[kind].Get(),matching+kind,sizeof(matching[0]),0)==S_OK,
              "Receiver normal visibility query");
        renderer.normalPending[kind]=false;
    }
    printf("Receiver normals at %ux MSAA: native %llu / green %d, material %llu / green %d\n",
           samples,static_cast<unsigned long long>(matching[0]),native[1],static_cast<unsigned long long>(matching[1]),material[1]);
    check(matching[0]==24*64 && matching[1]==32*64 && native[1]>material[1]+15,
          "Captured native and material normals change lamp angle while overwritten depth rejects previous captures");
    ctx->ClearState();
    auto floorCode=compile("Floor","ps_5_0");
    ComPtr<ID3D11PixelShader> floorPS;
    check(SUCCEEDED(dev->CreatePixelShader(floorCode->GetBufferPointer(),floorCode->GetBufferSize(),nullptr,&floorPS)),"Floor normal fixture");
    f.clear();ctx->ClearDepthStencilView(f.depth.Get(),D3D11_CLEAR_DEPTH,1,0);
    ctx->RSSetViewports(1,&viewport);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11RenderTargetView *targets[]={f.scene.rtv.Get(),normals.target.rtv.Get()};
    ctx->OMSetRenderTargets(2,targets,f.depth.Get());
    ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(floorPS.Get(),nullptr,0);
    ctx->Draw(3,0);
    ctx->ClearState();
    lamps.position[0][2]=6;
    check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,
                          &lamps,nullptr,nullptr,nullptr,nullptr,&actor),"Overhead lamp on a receding floor");
    const auto legacy=f.pixel(28,48),current=f.pixel(35,48);
    check(current[1]>150 && std::abs(legacy[1]-current[1])<=3,
          "A lamp above the floor lights both legacy and depth-derived material normals");
    ctx->ClearState();
}

static void testMaterialSpecular(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,UINT samples) {
    LightingFixture f(dev,ctx,64,64,samples);
    ctx->ClearState();
    Texture material;
    const auto format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    check(material.create(dev,64,64,format,format,{samples,0},true),"Material glint receiver");
    ActorLighting actor;actor.receiverNormals=material.srv.Get();
    const float depth=(100.f-10.f/12.f)/99.9f;
    f.world[15][2]=12;f.world[196][0]=float(samples);f.world[196][2]=1;
    f.world[201][3]=40;
    const auto capture=[&](float scale,UINT x=32,const LampConstants *lamps=nullptr) {
        const float packed[]={0,0,-scale,depth-1};
        ctx->ClearRenderTargetView(material.rtv.Get(),packed);f.clear();
        check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,nullptr,nullptr,nullptr,
              nullptr,lamps,nullptr,nullptr,nullptr,nullptr,&actor),"Material glint composite");
        return f.pixel(x,32);
    };
    const auto base=capture(.82f);
    f.world[199][2]=1;f.world[199][3]=1;f.world[201][0]=1;
    const auto terrain=capture(.82f),shadow=capture(.77f),ordinary=capture(1);
    const auto dry=capture(1.15f);
    f.world[203][0]=1;
    const auto wet=capture(1.15f);
    f.world[203][2]=1;
    const auto snow=capture(.82f);
    f.world[199][3]=0;f.world[200][0]=1;f.world[200][3]=8;f.world[202][2]=1;f.world[202][3]=128;
    const auto moon=capture(.82f,55),wall=capture(1.15f,55);
    f.world[200][3]=0;f.world[52][0]=f.world[52][1]=1;f.world[203][3]=.8f;f.world[204][3]=1;
    std::fill_n(f.world[18],3,.5f);
    LampConstants lamp;lamp.position[0][2]=7;lamp.position[0][3]=30;
    lamp.colour[0][1]=.5f;lamp.colour[0][3]=1.f/30;
    const auto diffuse=capture(1.15f,32,&lamp);
    f.world[204][0]=1;
    const auto local=capture(1.15f,32,&lamp);
    printf("Material glints at %ux MSAA: terrain %d, self-shadow %d, dry stone %d, wet stone %d, snow %d, moon terrain/wall %d/%d, lamp diffuse/glint %d/%d\n",
           samples,terrain[0],shadow[0],dry[0],wet[0],snow[0],moon[2],wall[2],diffuse[1],local[1]);
    check(terrain[0]>base[0]+30 && std::abs(shadow[0]-base[0])<=1 && ordinary==base && wet[0]>dry[0]+10 &&
          snow[0]<terrain[0]-10 && moon[2]>wall[2]+2 && wall==base && local[1]>diffuse[1]+10,
          "Material receiver type, self-shadow, wetness, snow, terrain-only moon lobe and selected lamp reflection");
    ctx->ClearState();
}

static void testProbeLights(const NorthlightGI::BVH &floor) {
    using namespace NorthlightLocalLights;
    using namespace NorthlightGI;
    namespace fs=std::filesystem;
    wchar_t output[MAX_PATH]{};
    const auto length=GetEnvironmentVariableW(L"NORTHLIGHT_TEST_OUTPUT_DIR",output,MAX_PATH);
    const auto base=length && length<MAX_PATH?fs::path(output):fs::temp_directory_path();
    const auto root=base/("probe-lights-"+std::to_string(GetCurrentProcessId()));
    const auto file=root/"lights"/"Room.fgl";
    check(fs::create_directories(file.parent_path()),"Probe light fixture folder");
    const Light lamps[]={
        {{0,0,2},{1,1,1},2,20,1,1,Baked|CastShadow},
        {{2,0,2},{1,0,0},2,20,2,2,RequiresNative|CastShadow},
        {{0,1,2},{0,0,1},1,10,3,3,NightOnly|CastShadow},
        {{900,0,2},{0,1,0},1,10,4,3,CastShadow}};
    const uint32_t header[]={2,sizeof(Light),4};
    {
        std::ofstream out(file,std::ios::binary);
        out.write("FGL1",4);out.write(reinterpret_cast<const char *>(header),sizeof header);
        out.write(reinterpret_cast<const char *>(lamps),sizeof lamps);
        check(bool(out),"Probe light fixture write");
    }
    ProbeLights lights(root);
    lights.world("Room",{180,0,0}); // Outside the direct selection, inside the geometry region.
    fs::remove(file);fs::remove(file.parent_path());fs::remove(root);
    auto green=[&](const PreparedLighting &bank) {
        return evaluateIrradiance(solveProbePrepared(floor,{0,0,3},bank,256),{0,0,-1}).y;
    };
    const auto &lit=lights.begin({0,0,1},{},{},2,{});
    check(lit.valid() && lit.values().points.size()==1 &&
          std::abs(lit.values().points[0].irradiance.x-3.14159265f)<.00001f,
          "The probe catalogue excludes native-only lamps, night windows and distant sources");
    const auto bounce=green(lit);
    check(bounce>.01f && green(lights.relight({}))==bounce && green(lights.current())==bounce,
          "The same lamp lights static, relit and moving probe inputs");
    lights.captured({{{1,2,3},{.25f,0,0},1,6}});
    check(lights.begin({0,0,1},{},{},2,{}).values().points.at(0).irradiance.x==.25f,
          "Captured scenes use their own point bank");
    lights.world("Missing",{0,0,0});
    const auto &dark=lights.begin({0,0,1},{},{},2,{});
    check(dark.valid() && dark.values().points.empty() && green(dark)==0,
          "Missing world lights preserve a valid sky solve without the previous scene's lamps");
}

template<class Work>
static void withFalsePredicate(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Work work) {
    D3D11_QUERY_DESC desc{D3D11_QUERY_OCCLUSION_PREDICATE,0};
    ComPtr<ID3D11Predicate> predicate,current;
    check(SUCCEEDED(dev->CreatePredicate(&desc,&predicate)),"Readback predicate");
    ctx->Begin(predicate.Get()); ctx->End(predicate.Get());
    ctx->SetPredication(predicate.Get(),FALSE);
    work();
    BOOL value=TRUE;
    ctx->GetPredication(&current,&value);
    ctx->SetPredication(nullptr,FALSE);
    check(current==predicate && value==FALSE,"Readback restores the native predicate");
}

// Keep the real event and staging resources. Delay each map once even on
// drivers that normally make both immediately available after the event.
struct ActorReadbackProbe {
    ID3D11DeviceContext1 *ctx;
    HRESULT eventResult=S_OK;
    unsigned attempts=0,mapped=0,unmapped=0,completed=0;
    HRESULT GetData(ID3D11Query *event,void *data,UINT size,UINT flags) {
        check(flags==D3D11_ASYNC_GETDATA_DONOTFLUSH,"Actor readback cannot force a flush");
        if (eventResult==S_FALSE) return S_FALSE;
        const auto hr=ctx->GetData(event,data,size,flags);
        if (hr!=S_OK) return hr;
        ++completed;
        return eventResult;
    }
    HRESULT Map(ID3D11Resource *resource,UINT sub,D3D11_MAP mode,UINT flags,D3D11_MAPPED_SUBRESOURCE *out) {
        check(mode==D3D11_MAP_READ && flags==D3D11_MAP_FLAG_DO_NOT_WAIT,"Actor maps remain nonblocking");
        D3D11_RESOURCE_DIMENSION kind;
        resource->GetType(&kind);
        const unsigned bit=kind==D3D11_RESOURCE_DIMENSION_BUFFER?1:2;
        if (!(attempts&bit)) {attempts|=bit;return DXGI_ERROR_WAS_STILL_DRAWING;}
        const auto hr=ctx->Map(resource,sub,mode,flags,out);
        if (hr==S_OK) ++mapped;
        return hr;
    }
    void Unmap(ID3D11Resource *resource,UINT sub) {++unmapped;ctx->Unmap(resource,sub);}
};

static void testActorLighting(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    LightingFixture f(dev,ctx);
    ActorCasters casters;
    check(casters.init(dev) && casters.pointProject && casters.fineProject,"Animated caster initialization");
    D3D11_RASTERIZER_DESC plain{},nearState{},fineState{};
    casters.raster->GetDesc(&plain); casters.nearRaster->GetDesc(&nearState); casters.fineRaster->GetDesc(&fineState);
    check(!plain.SlopeScaledDepthBias && nearState.SlopeScaledDepthBias==2.5f && fineState.SlopeScaledDepthBias==6.f &&
          nearState.CullMode==D3D11_CULL_NONE && fineState.CullMode==D3D11_CULL_NONE,"Directional actor slope and open seams");
    // A quad two yards above the receiver; the native pixel shader discards its left half.
    const char fixture[]=R"(
    cbuffer Pose { float4 offset; };
    struct Output { float4 p:SV_Position; float4 c[2]:COLOR0; float4 uv[8]:TEXCOORD0;
                    float4 fog:FOG0; float4 clip0:SV_ClipDistance0; float2 clip1:SV_ClipDistance1; };
    Output VS(uint i:SV_VertexID) {
        float2 vertices[6]={float2(-3,-3),float2(3,3),float2(-3,3),float2(-3,-3),float2(3,-3),float2(3,3)};
        float2 v=vertices[i]; Output o=(Output)0; o.p=float4(v+offset.xy,9.99,10);
        o.clip0=1; o.clip1=1; o.uv[0].x=v.x;
        if (offset.w<0) {
            o.c[0].a=v.x/6+.5;
            o.clip0.z=v.y+1; o.clip1.x=2-v.y;
        }
        if (offset.w>0) { o.uv[0].xy=v/6+.5; o.c[0].a=1; o.c[1].x=offset.z; }
        return o;
    }
    float4 PS(Output v):SV_Target {clip(v.uv[0].x); return 1;}
    cbuffer Extra:register(b1) { float4 test; };
    float4 AlphaPS(Output v):SV_Target {if (test.x>.5) clip(v.c[0].a-test.y); return v.c[0];}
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
    CelestialFogLighting fog;
    fog.count=2;fog.source[0].gain=fog.source[1].gain=1;
    std::copy_n(sun,3,fog.source[0].direction);
    fog.source[1].direction[0]=.8f;fog.source[1].direction[2]=.6f;fog.source[1].direction[3]=1;
    const UINT mapSize=NorthlightActorShadowMap::Size;
    const D3D11_TEXTURE2D_DESC fogDesc{mapSize,mapSize,1,1,DXGI_FORMAT_R32_TYPELESS,{1,0},
        D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ,0};
    ComPtr<ID3D11Texture2D> fogReadback;
    check(SUCCEEDED(dev->CreateTexture2D(&fogDesc,nullptr,&fogReadback)),"Actor fog shadow depth readback");
    {
        Texture blades;
        check(blades.create(dev,2,1,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},false),
              "Grass blade texture");
        const unsigned alpha[]={0x00ffffff,0xffffffff};
        ctx->UpdateSubresource(blades.texture.Get(),0,nullptr,alpha,sizeof alpha,0);
        ComPtr<ID3D11Buffer> threshold;
        check(SUCCEEDED(dev->CreateBuffer(&cb,nullptr,&threshold)),"Grass alpha test");
        D3D11_BLEND_DESC bs{}; auto &target=bs.RenderTarget[0]; target.BlendEnable=TRUE;
        target.SrcBlend=D3D11_BLEND_SRC_ALPHA;target.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
        target.SrcBlendAlpha=target.DestBlendAlpha=D3D11_BLEND_ONE;
        target.BlendOp=target.BlendOpAlpha=D3D11_BLEND_OP_ADD; target.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        ComPtr<ID3D11BlendState> straight,additive;
        check(SUCCEEDED(dev->CreateBlendState(&bs,&straight)),"Grass straight-alpha state");
        target.DestBlend=D3D11_BLEND_ONE;
        check(SUCCEEDED(dev->CreateBlendState(&bs,&additive)),"Grass additive rejection state");
        target.BlendEnable=FALSE;target.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALPHA;
        ComPtr<ID3D11BlendState> depthOnly;
        check(SUCCEEDED(dev->CreateBlendState(&bs,&depthOnly)),"Faded actor prepass state");
        ctx->ClearState();
        D3D11_VIEWPORT vp{0,0,64,64,0,1};ctx->RSSetViewports(1,&vp);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get());
        const auto actorEligible=[&](ID3D11BlendState *blend) {
            ctx->OMSetBlendState(blend,nullptr,~0u);
            ActorDrawState actor{ctx,f.scene.rtv.Get(),f.depth.Get(),f.world};
            const auto rt=actorBlend(ctx);
            check(actor.eligible()==NorthlightActorDraw::opaqueColor(rt.BlendEnable,rt.RenderTargetWriteMask),
                  "Depth-writing actor material and caster admission agree");
            return actor.eligible();
        };
        check(!actorEligible(depthOnly.Get()) && !actorEligible(straight.Get()) && actorEligible(nullptr),
              "Faded actor prepass and colour pass must leave the opaque receiver intact");
        D3D11_TEXTURE2D_DESC cubeDesc=fogDesc;
        cubeDesc.Width=cubeDesc.Height=ActorCasters::CubeSize;cubeDesc.Format=DXGI_FORMAT_R16_TYPELESS;
        ComPtr<ID3D11Texture2D> cubeRead;
        check(SUCCEEDED(dev->CreateTexture2D(&cubeDesc,nullptr,&cubeRead)),"Grass point cube readback");
        auto coverage=[&](ID3D11BlendState *blend,float enabled,float cutoff,float fade) {
            ctx->ClearState();
            D3D11_VIEWPORT viewport{0,0,64,64,0,1};ctx->RSSetViewports(1,&viewport);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            const float vertex[]={0,0,fade,1},pixel[]={enabled,cutoff,0,0};
            ctx->UpdateSubresource(pose.Get(),0,nullptr,vertex,0,0);ctx->UpdateSubresource(threshold.Get(),0,nullptr,pixel,0,0);
            ctx->VSSetShader(vs.Get(),nullptr,0);ctx->VSSetConstantBuffers(0,1,pose.GetAddressOf());
            ctx->PSSetShader(ps.Get(),nullptr,0);ctx->PSSetConstantBuffers(1,1,threshold.GetAddressOf());
            ctx->PSSetShaderResources(0,1,blades.srv.GetAddressOf());ctx->PSSetSamplers(0,1,renderer.point.GetAddressOf());
            ctx->OMSetBlendState(blend,nullptr,~0u);ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get());
            const bool captured=casters.capture(ctx,f.scene.rtv.Get(),f.depth.Get(),{6,1,0,0,0,false},f.world,"fixture",
                sun,&lamp,picks,true,nullptr,nullptr,true);
            if (!captured) return std::array<int,2>{-1,-1};
            ComPtr<ID3D11PixelShader> restored;ctx->PSGetShader(&restored,nullptr,nullptr);
            ComPtr<ID3D11BlendState> restoredBlend;ctx->OMGetBlendState(&restoredBlend,nullptr,nullptr);
            check(restored==ps && restoredBlend.Get()==blend,"Grass replay restores native pixel and blend state");
            ComPtr<ID3D11Resource> fine,cube;casters.fineMap.view->GetResource(&fine);casters.cubes->GetResource(&cube);
            ctx->CopyResource(fogReadback.Get(),fine.Get());
            ctx->CopySubresourceRegion(cubeRead.Get(),0,0,0,0,cube.Get(),5,nullptr);
            std::array<int,2> counts{};
            for (int face=0;face<2;++face) {
                auto *image=face?cubeRead.Get():fogReadback.Get();
                const UINT extent=face?cubeDesc.Width:mapSize;
                D3D11_MAPPED_SUBRESOURCE read{};
                check(SUCCEEDED(ctx->Map(image,0,D3D11_MAP_READ,0,&read)),"Read grass shadow coverage");
                for (UINT y=0;y<extent;++y) {
                    auto *row=static_cast<const unsigned char *>(read.pData)+read.RowPitch*y;
                    for (UINT x=0;x<extent;++x)
                        counts[face]+=face?reinterpret_cast<const uint16_t *>(row)[x]<65535:reinterpret_cast<const float *>(row)[x]<1;
                }
                ctx->Unmap(image,0);
            }
            return counts;
        };
        auto clipped=coverage(nullptr,1,.4f,.5f),faded=coverage(nullptr,1,.6f,.5f);
        auto stippled=coverage(straight.Get(),0,0,.5f),solid=coverage(straight.Get(),0,0,1);
        auto hidden=coverage(nullptr,0,0,1),rejected=coverage(additive.Get(),0,0,1);
        const unsigned opaque[]={~0u,~0u};
        ctx->UpdateSubresource(blades.texture.Get(),0,nullptr,opaque,sizeof opaque,0);
        auto full=coverage(straight.Get(),1,.4f,.5f);
        printf("Grass depth texels, directional/cube: full %d/%d, cutout %d/%d, half fade %d/%d, above cutoff %d/%d\n",
               full[0],full[1],clipped[0],clipped[1],stippled[0],stippled[1],faded[0],faded[1]);
        for (int face=0;face<2;++face)
            check(clipped[face]>0 && full[face]>clipped[face]*1.8f && solid[face]==clipped[face] && faded[face]==0 &&
                  stippled[face]>.35f*clipped[face] && stippled[face]<.65f*clipped[face] &&
                  !hidden[face] && rejected[face]==-1,"Grass alpha, distance fade and blend admission on directional and point maps");
    }
    {
        // A 35th light crosses both the 8- and 32-light view boundaries.
        // Compare every texel on all six faces, plus both directional maps.
        constexpr unsigned lightCount=35;
        NorthlightLocalLights::Light many[lightCount]{};
        NorthlightPointShadow::Picks selected; selected.count=lightCount;
        for (unsigned i=0;i<lightCount;++i) {
            many[i]=lamp; selected.index[i]=int(i);
            many[i].position[0]=float(int(i%5)-2)*4.5f;
            many[i].position[1]=float(int(i/5)-3)*3;
        }
        check(casters.alphaDepth && casters.alphaFine && casters.alphaPoint && casters.alphaProject &&
              !vertexAlphaShader(0),"Available alpha-only programs and unknown shader fallback");
        ComPtr<ID3DBlob> code;
        ComPtr<ID3D11PixelShader> alpha;
        ComPtr<ID3D11Buffer> threshold;
        check(SUCCEEDED(D3DCompile(fixture,sizeof fixture,nullptr,nullptr,nullptr,"AlphaPS","ps_5_0",0,0,&code,nullptr)) &&
              SUCCEEDED(dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&alpha)) &&
              SUCCEEDED(dev->CreateBuffer(&cb,nullptr,&threshold)),"Reference alpha-only depth program");
        auto depthImages=[&](bool compact,bool enabled,const StaticShadow::Snapshot *scene=nullptr,UINT count=6,
                             ActorCasters *local=nullptr,uint32_t tick=0) {
            auto &target=local?*local:casters;
            ctx->ClearState();
            D3D11_VIEWPORT vp{0,0,64,64,0,1}; ctx->RSSetViewports(1,&vp);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            const float vertex[]={0,0,0,-1},pixel[]={float(enabled),.4f,0,0};
            ctx->UpdateSubresource(pose.Get(),0,nullptr,vertex,0,0);
            ctx->UpdateSubresource(threshold.Get(),0,nullptr,pixel,0,0);
            ctx->VSSetShader(vs.Get(),nullptr,0);ctx->VSSetConstantBuffers(0,1,pose.GetAddressOf());
            ctx->PSSetShader(alpha.Get(),nullptr,0);ctx->PSSetConstantBuffers(1,1,threshold.GetAddressOf());
            ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get());
            alpha->SetPrivateData(actorVertexAlpha,sizeof compact,&compact);
            ActorDrawState state{ctx,f.scene.rtv.Get(),f.depth.Get(),f.world};
            unsigned calls=0;
            DrawCall call{count,1,0,0,0,false};
            call.observer=&calls;
            call.observe=[](void *p,ID3D11DeviceContext *,const DrawCall &) { ++*static_cast<unsigned *>(p); };
            {
                ActorCasters::Batch batch(state);
                if (tick) target.begin(ctx,f.world,"fixture",sun,many,selected,f.world[6],nullptr,nullptr,scene,tick);
                const unsigned expected=tick==116?(compact?1u:2u):(compact?2u:5u);
                check(target.capture(batch,call,"fixture",sun,many,selected,!tick,nullptr,nullptr,scene) && batch.alphaBound==compact &&
                      target.cubeCount==lightCount && calls==expected+(local?0u:2u),"Full and compact shadow draw counts");
            }
            ComPtr<ID3D11PixelShader> restored;ctx->PSGetShader(&restored,nullptr,nullptr);
            check(restored==alpha,"Shadow pass restores the original material");
            std::vector<uint8_t> bytes;
            auto append=[&](ID3D11ShaderResourceView *view,unsigned slices,unsigned stride) {
                ComPtr<ID3D11Resource> resource;view->GetResource(&resource);
                ComPtr<ID3D11Texture2D> texture,readback;
                check(SUCCEEDED(resource.As(&texture)),"Shadow texture");
                D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);
                desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.BindFlags=desc.MiscFlags=0;desc.Usage=D3D11_USAGE_STAGING;
                check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&readback)),"Depth image readback");
                ctx->CopyResource(readback.Get(),texture.Get());
                bytes.reserve(bytes.size()+size_t(desc.Width)*desc.Height*stride*slices);
                for (unsigned face=0;face<slices;++face) {
                    D3D11_MAPPED_SUBRESOURCE m{};
                    check(SUCCEEDED(ctx->Map(readback.Get(),face,D3D11_MAP_READ,0,&m)),"Shadow face readback");
                    for (unsigned y=0;y<desc.Height;++y) {
                        auto *row=static_cast<uint8_t*>(m.pData)+y*m.RowPitch;
                        bytes.insert(bytes.end(),row,row+desc.Width*stride);
                    }
                    ctx->Unmap(readback.Get(),face);
                }
            };
            append(target.cubes.Get(),6*lightCount,2);
            const auto cubeBytes=bytes.size();
            check(std::count(bytes.begin(),bytes.end(),uint8_t(255))<cubeBytes,"Nonempty point shadows");
            if (!local) {
                append(target.nearMap.view.Get(),1,4);append(target.fineMap.view.Get(),1,4);
            }
            return bytes;
        };
        auto full=depthImages(false,false);
        check(depthImages(true,false)==full,"Exact full-alpha directional and point depth");
        auto clipped=depthImages(false,true);
        check(full!=clipped && depthImages(true,true)==clipped,"Exact clipped directional and point depth");
        printf("Vertex alpha matches both cascades and %u point faces with and without alpha testing\n",lightCount*6);
        // The triangles share a diagonal and the same bounds. The fixture
        // indexes by SV_VertexID from zero, so a three-vertex reference
        // draws just the first triangle (frame). The second is glass.
        constexpr unsigned owner=17;
        // Put a held emitter just above one corner of the posed mesh.
        const auto lampBefore=many[owner];
        auto &held=many[owner];
        held.position[0]=held.position[1]=held.position[2]=3;
        held.flags|=NorthlightLocalLights::Attached;
        const auto ordinary=depthImages(false,false);
        casters.attachedShadowInner=200;
        const auto gap=depthImages(false,false);
        constexpr size_t faceBytes=6*ActorCasters::CubeSize*ActorCasters::CubeSize*sizeof(uint16_t);
        check(gap!=ordinary && depthImages(true,false)==gap &&
              std::equal(gap.begin(),gap.begin()+owner*faceBytes,ordinary.begin()) &&
              std::equal(gap.begin()+(owner+1)*faceBytes,gap.end(),ordinary.begin()+(owner+1)*faceBytes),
              "Held light gap affects only its own faces in both actor paths");
        ActorCasters local;
        check(local.init(dev,true,true,false) && !local.nearMap.view && !local.fineMap.view,"Point-only actor maps");
        local.attachedShadowInner=200;
        const auto localDepth=depthImages(true,false,nullptr,6,&local);
        check(localDepth.size()==faceBytes*lightCount && std::equal(localDepth.begin(),localDepth.end(),gap.begin()),
              "Identical actor shadow cubes without directional shadows");
        casters.attachedShadowInner=0;
        held=lampBefore;
        // Update non-contiguous slices across both shader group boundaries.
        // On the second frame only refreshed faces should have alpha holes.
        local.attachedShadowInner=0;
        local.pointBudgetMs=3;
        for (unsigned i=0;i<24;++i) {
            many[i].flags|=NorthlightLocalLights::Attached;
            many[i].sourceId=0xfec0000000000000ull+i;
        }
        for (bool compact:{false,true}) {
            local.batchCubes={};
            depthImages(compact,false,nullptr,6,&local,100);
            const auto sparse=depthImages(compact,true,nullptr,6,&local,116);
            check(local.batchCubes.count==16,"Five held and eleven fixed cube updates");
            for (unsigned i=0;i<lightCount;++i) {
                const auto &reference=(i>=24 || i%5==3)?clipped:full;
                check(std::equal(sparse.begin()+i*faceBytes,sparse.begin()+(i+1)*faceBytes,reference.begin()+i*faceBytes),
                      "Packed actor draw preserves untouched depth and addresses the correct cube");
            }
        }
        for (unsigned i=0;i<24;++i) { many[i].flags=lamp.flags;many[i].sourceId=lamp.sourceId; }
        many[owner].sourceId=41;
        many[owner+1].sourceId=42; // Neighbouring lamp. Other IDs stay unproven.
        StaticShadow::Snapshot scene;
        auto shell=std::make_shared<StaticShadow::Model>();
        shell->positions={{-3,-3,0},{3,3,0},{-3,3,0},{3,-3,0}};
        shell->index16=shell->uploadPrepared=true;
        shell->uploadIndices16={0,1,2,0,3,1};
        shell->batches={{0,3,0,{},{}},{3,3,1,{},{}}};
        scene.models["lantern"]=shell;
        auto &placement=scene.placements.emplace_back();
        placement.modelKey="lantern";placement.translation={0,0,2};
        scene.lampOwners.add(many[owner].sourceId,{0,1});
        scene.lampOwners.seal();
        constexpr size_t cubeBytes=6*ActorCasters::CubeSize*ActorCasters::CubeSize*sizeof(uint16_t);
        const auto frame=depthImages(false,false,nullptr,3);
        const auto start=frame.begin()+owner*cubeBytes;
        const auto target=full.begin()+owner*cubeBytes;
        check(std::count(start,start+cubeBytes,uint8_t(255))<cubeBytes &&
              !std::equal(start,start+cubeBytes,target),"Frame and glass both cast distinct point shadows");
        std::copy_n(start,cubeBytes,target);
        for (bool compact:{false,true})
            check(depthImages(compact,false,&scene)==full,
                  "Only the owning cube loses glass, preserving its frame, other lamps, unknown owners and sunlight");
        ctx->ClearState();
    }
    const auto verifyFog=[&](float shift) {
        auto bound=fog;
        for (auto &source:bound.source) casters.bindFog(source,sun,1);
        const auto &solar=bound.source[0],&lunar=bound.source[1];
        check(solar.actorDepth==casters.fineMap.view.Get() && !casters.fogCasters[0].active &&
              lunar.actorDepth && lunar.actorDepth!=solar.actorDepth && solar.actorDraws==1 && lunar.actorDraws==1 &&
              std::abs(lunar.actorMatrix[0][2]+.8f*NorthlightWorldMath::InverseShadowDepth)<1e-6f,
              "Fog casters reuse a matching surface map and project the other light independently");
        for (const auto &source:bound.source) {
            ComPtr<ID3D11Resource> depth;
            source.actorDepth->GetResource(&depth);
            ctx->CopyResource(fogReadback.Get(),depth.Get());
            D3D11_MAPPED_SUBRESOURCE read{};
            check(SUCCEEDED(ctx->Map(fogReadback.Get(),0,D3D11_MAP_READ,0,&read)),"Read replayed actor fog depth");
            const auto &m=source.actorMatrix;
            constexpr float casterHeight=2;
            const auto texel=[&](float x) {
                const float clipX=x*m[0][0]+casterHeight*m[2][0]+m[3][0],clipY=x*m[0][1]+casterHeight*m[2][1]+m[3][1];
                if (!(std::abs(clipX)<.99f && std::abs(clipY)<.99f)) return -1.f;
                const auto ix=UINT((clipX+1)*mapSize*.5f+.5f),iy=UINT((1-clipY)*mapSize*.5f+.5f);
                return reinterpret_cast<const float *>(static_cast<const char *>(read.pData)+iy*read.RowPitch)[ix];
            };
            const float occupied=shift+1.5f;
            const float opaque=texel(occupied),cutout=texel(shift-1.5f),previous=texel(1.5f);
            const float expected=occupied*m[0][2]+casterHeight*m[2][2]+m[3][2];
            ctx->Unmap(fogReadback.Get(),0);
            std::printf("Replayed %s fog depth, shift %.0f: opaque %.5f, cutout %.2f, old pose %.5f\n",
                        source.direction[3]>0?"lunar":"solar",shift,opaque,cutout,previous);
            check(std::abs(opaque-expected)<.00015f && cutout==1 && (!shift || previous==1),
                  "Native actor replay preserves the cutout and writes the current depth into each light map");
        }
    };
    auto draw=[&](float shift,bool local) {
        ctx->ClearState(); f.clear();
        D3D11_VIEWPORT vp{0,0,64,64,0,1}; ctx->RSSetViewports(1,&vp);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs.Get(),nullptr,0); ctx->PSSetShader(ps.Get(),nullptr,0);
        float offset[]={shift,0,0,0}; ctx->UpdateSubresource(pose.Get(),0,nullptr,offset,0,0);
        ctx->VSSetConstantBuffers(0,1,pose.GetAddressOf());
        ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get());
        check(casters.capture(ctx,f.scene.rtv.Get(),f.depth.Get(),{6,1,0,0,0,false},f.world,"fixture",sun,&lamp,picks,
              true,f.world[6],local?nullptr:&fog),"Animated draw capture");
        check(f.world[72][0]==1 && !std::memcmp(f.world+68,casters.fineRows,sizeof casters.fineRows),
              "Daytime camera publishes the complete actor projection");
        check(casters.cubeCount==1 && casters.fineActive,"Fine map and complete cube");
        ComPtr<ID3D11DepthStencilView> restored; ctx->OMGetRenderTargets(0,nullptr,&restored);
        check(restored==f.depth,"Animated capture state restoration");
        if (!local) verifyFog(shift);
        auto *nearMap=casters.combine(ctx,renderer.vs.Get(),clearMap.srv.Get());
        ctx->ClearState();
        ActorLighting actors{casters.fineMap.view.Get(),casters.tiles.srv.Get(),casters.cubes.Get(),local?nullptr:&casters.visibility};
        casters.bindPoints(&lamp,picks,lamps.actorCube,lamps.shadowOrigin);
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
    ActorCasters twilight;
    check(twilight.init(dev,true,false),"Alternate directional map initialization");
    Texture red; check(red.create(dev,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},false),"Actor reflectance texture");
    uint32_t rgba=0xff0000ff; ctx->UpdateSubresource(red.texture.Get(),0,nullptr,&rgba,4,0);
    auto submitPose=[&](float shift,ULONGLONG now) {
        ctx->ClearState();
        withFalsePredicate(dev,ctx,[&]{geometry.startFrame(ctx,"fixture",now);});
        D3D11_VIEWPORT vp{0,0,64,64,0,1}; ctx->RSSetViewports(1,&vp);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        const float offset[]={shift,0,0,0}; ctx->UpdateSubresource(pose.Get(),0,nullptr,offset,0,0);
        ctx->VSSetShader(vs.Get(),nullptr,0); ctx->VSSetConstantBuffers(0,1,pose.GetAddressOf());
        ctx->PSSetShader(ps.Get(),nullptr,0); ctx->PSSetShaderResources(0,1,red.srv.GetAddressOf());
        ctx->PSSetSamplers(0,1,renderer.point.GetAddressOf());
        ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get());
        const DrawCall call{6,1,0,0,0,false};
        ActorDrawState state{ctx,f.scene.rtv.Get(),f.depth.Get(),f.world};
        withFalsePredicate(dev,ctx,[&]{
            check(!geometry.capture(state,call,0,true),"A predicated actor cannot reserve stream output");
        });
        check(geometry.capture(state,call,0,true) && state.checked && state.accepted,"Capture posed probe geometry");
        ctx->GSSetConstantBuffers(0,1,pose.GetAddressOf());
        const float alternate[]={0,.6f,.8f};
        NorthlightLocalLights::Light lampsForView[]={lamp,lamp,lamp,lamp};
        for (auto &light:lampsForView) {light.position[2]=0;light.attenuationEnd=1;}
        lampsForView[1].position[0]=35; // In caster range, wholly outside the viewport.
        lampsForView[2].position[0]=12; // Intersects the right edge.
        lampsForView[3].position[2]=22; // Behind the eye.
        NorthlightPointShadow::Picks selected;selected.count=4;
        for (unsigned i=0;i<4;++i) selected.index[i]=int(i);
        {
            ActorCasters::Batch batch(state);
            check(casters.capture(batch,call,"fixture",sun,lampsForView,selected,true,f.world[6]),"Primary projection after GI");
            check(casters.cubeCount==2 && casters.capturedLights[1].position[0]==12,"Only disjoint point cubes are culled");
            check(twilight.capture(batch,call,"fixture",alternate,nullptr,{},true,f.world[6],nullptr,nullptr,false),"Second projection shares original state");
            check(!std::memcmp(f.world+68,casters.fineRows,sizeof casters.fineRows),"Twilight preserves primary detail rows");
        }
        ComPtr<ID3D11RenderTargetView> color; ComPtr<ID3D11DepthStencilView> depth;
        ComPtr<ID3D11Buffer> constants; ComPtr<ID3D11GeometryShader> gs;
        D3D11_VIEWPORT after{}; UINT count=1;
        ctx->OMGetRenderTargets(1,&color,&depth); ctx->RSGetViewports(&count,&after);
        ctx->GSGetShader(&gs,nullptr,nullptr); ctx->GSGetConstantBuffers(0,1,&constants);
        check(color==f.scene.rtv && depth==f.depth && pose==constants && !gs && count==1 && !std::memcmp(&after,&vp,sizeof vp),
              "GI and both shadow projections restore the native draw");
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
        ActorDrawState changed{ctx,f.scene.rtv.Get(),f.depth.Get(),f.world};
        check(!changed.eligible(),"Draw proof cannot carry over to another topology");
        withFalsePredicate(dev,ctx,[&]{geometry.finish(ctx);});
        ctx->Flush();
    };
    auto posedMesh=[&](float shift,ULONGLONG now,const NorthlightGI::BVH *old) {
        submitPose(shift,now);
        ActorReadbackProbe probe{ctx};
        for (unsigned i=0;i<1000;++i) {
            geometry.startFrame(&probe,"fixture",now);
            auto mesh=geometry.sceneFor("fixture");
            if (mesh && mesh.get()!=old) {
                check(probe.attempts==3 && probe.mapped>=3 && probe.mapped==probe.unmapped,
                      "Both busy maps retry without losing the batch or leaking a mapping");
                return mesh;
            }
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
    testProbeLights(staticScene);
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
    for (bool change:{true,false}) {
        const ULONGLONG now=change?1600:1900;
        submitPose(4,now);
        ActorReadbackProbe probe{ctx,S_FALSE};
        if (change) geometry.observeMap("Menu:no eligible draws");
        geometry.startFrame(&probe,"fixture",now);
        probe.eventResult=change?S_OK:E_FAIL;
        for (unsigned i=0;i<1000 && !probe.completed;++i) {
            geometry.startFrame(&probe,"fixture",now);
            if (!probe.completed) Sleep(1);
        }
        geometry.startFrame(&probe,"fixture",now);
        check(probe.completed==1 && !probe.attempts && !geometry.sceneFor("fixture"),
              "A previous visit or failed fence retires once without publishing a pose");
        geometry.finish(ctx);
    }
    check(posedMesh(0,2200,nullptr)->triangleCount()==first->triangleCount(),"Capture recovers after a failed fence");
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
    ActorCasters coarse;
    check(coarse.init(dev,false,false) && coarse.capture(ctx,resized.scene.rtv.Get(),resized.depth.Get(),{6,1,0,0,0,false},
          resized.world,"new map",sun,nullptr,{},true,resized.world[6]) && !coarse.fineActive && !resized.world[72][0],
          "Disabling detail clears the primary matrix flag for a non-null camera");
    ctx->ClearState();
}

static void testProbePatches(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx) {
    ProbeTextures full,patched;
    ProbeTextures::Layers banks;
    for(auto& layer:banks)layer.resize(64);
    ProbeTextures::Delta stale;
    for(unsigned step=0;step<7;++step){
        const std::string map=step==6?"new map":"fixture";
        auto& a=banks[0][57];
        a.occupied=a.probe.valid=true;
        if(step==1||step==2)a.probe.sh[1].y=float(step);
        if(step==2)a.probe.moments[4].mean=5;
        if(step==3)for(unsigned j=0;j<7;++j){
            auto& e=banks[1][j*7];e.occupied=e.probe.valid=true;e.key.x=int(j);
            e.probe.sh[2].z=3;e.probe.moments[5].meanSquare=7;
        }
        if(step==5)a.key.y=-23;
        ProbeTextures::Delta delta;
        patched.compare(delta,map,banks);
        if(step==1)stale=delta;
        if(step==5)delta=stale;
        const bool sparse=step>0&&step<5;
        check(delta.matches(patched.serial)==sparse,"Probe patch serial and map");
        auto prior=patched.textures[0];
        const float time=1.f+.1f*step;
        check(full.upload(dev,map,4,banks,time)&&patched.upload(dev,map,4,banks,time,delta),"Probe patch upload");
        check((prior.Get()==patched.textures[0].Get())==sparse,"Probe texture reuse");
        for(unsigned i=0;i<=ProbeTextures::Channels;++i){
            D3D11_TEXTURE2D_DESC desc{};
            full.textures[i]->GetDesc(&desc);
            desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            const size_t width=desc.Width*sizeof(ProbeTextures::Texel);
            std::vector<unsigned char> pixels(width*desc.Height);
            for(auto* atlas:{&full,&patched}){
                ComPtr<ID3D11Texture2D> staging;
                check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Probe staging");
                ctx->CopyResource(staging.Get(),atlas->textures[i].Get());
                D3D11_MAPPED_SUBRESOURCE read{};
                check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Probe readback");
                for(unsigned y=0;y<desc.Height;++y){
                    auto* row=static_cast<unsigned char*>(read.pData)+y*read.RowPitch;
                    if(atlas==&full)std::memcpy(pixels.data()+y*width,row,width);
                    else check(!std::memcmp(pixels.data()+y*width,row,width),"Probe patch differs from full upload");
                }
                ctx->Unmap(staging.Get(),0);
            }
        }
    }
    printf("D3D11 probe patches matched all six textures across seven publications\n");
}

static void testProbeLighting(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    testProbePatches(dev,ctx);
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
    auto sample=[&](float time,ID3D11ShaderResourceView *prelit=nullptr,ID3D11ShaderResourceView *rigid=nullptr) {
        f.clear(); f.world[24][3]=time;
        f.world[195][0]=prelit?1.f:0.f;
        f.world[195][2]=rigid?1.f:0.f;
        check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,nullptr,nullptr,atlas.maps,
              nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,prelit,rigid),"Probe receiver pass");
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
    NorthlightWeather::State rain;
    rain.kind=NorthlightWeather::Kind::Rain;
    rain.blend=rain.intensity=1;
    f.world[18][3]=NorthlightWeatherEffects::derive(rain,1,1).ambientLift();
    const auto rainProbe=sample(3.4f);
    f.world[18][3]=0;
    check(rainProbe[1]>current[1]+4 && sample(3.4f)==current,"Rain lifts resident sky bounce");
    printf("Probe ambient in rain: green %d, dry %d\n",rainProbe[1],current[1]);
    Texture mask;
    const auto format=PrelitReceivers::format;
    check(mask.create(dev,f.size,f.size,format,format,{1,0},true),"Fully authored probe receiver mask");
    const float white[]={1,1,1,1};ctx->ClearRenderTargetView(mask.rtv.Get(),white);
    const auto preserved=sample(3.4f,mask.srv.Get());
    check(std::all_of(preserved.begin(),preserved.end(),[](int c){return std::abs(c-128)<=1;}),
          "Zero prelit GI mix preserves a positively identified baked surface");
    f.world[66][0]=1;
    f.world[66][2]=NorthlightUnlitReceiver::removableFill(20);
    const auto bounced=sample(3.4f,mask.srv.Get());
    fill(0,{0,0,0});fill(1,{0,0,0});check(atlas.upload(dev,"fixture",2,banks,4),"Resident dark room probes");
    const auto occluded=sample(4.5f,mask.srv.Get());
    const auto protectedRoom=sample(4.5f,mask.srv.Get(),mask.srv.Get());
    Texture retained;
    check(retained.create(dev,f.size,f.size,format,format,{1,0},true),"Model retention mask");
    const auto model=[&](const float *bank,bool skinned,bool preserve) {
        const float ambient[]={.196078f,.305882f,.258824f},direct[]={0,.360784f,.478431f};
        const int level=NorthlightUnlitReceiver::modelRoomReceiver(bank,ambient,direct,false,skinned,preserve);
        check(level>=0,"Known interior bank");
        const float keep=level==NorthlightUnlitReceiver::RoomSharedTint?0.f:1.f-NorthlightUnlitReceiver::RoomAmbientShare[level];
        const float value[]={keep,keep,keep,keep};ctx->ClearRenderTargetView(retained.rtv.Get(),value);
        return sample(4.5f,mask.srv.Get(),retained.srv.Get());
    };
    const float barrel[]={112.f/255,107.f/255,121.f/255,0,89.f/255,85.f/255,96.f/255,0};
    const float actor[]={170.f/255,153.f/255,123.f/255,0,96.f/255,87.f/255,70.f/255,0};
    const float mixed[]={.823529f,.745098f,.784313f,0,.376471f,.341177f,.275f,0};
    const auto partial=model(mixed,false,false);
    check(model(barrel,false,true)==occluded && model(actor,true,true)==occluded &&
          model(mixed,true,false)==protectedRoom && model(mixed,false,true)==protectedRoom &&
          partial[1]>occluded[1]+3 && partial[1]<protectedRoom[1]-3,
          "Normalized model fill follows the WMO, mixed banks keep their grade");
    f.world[66][2]=NorthlightUnlitReceiver::removableFill(100);
    check(sample(4.5f,mask.srv.Get())==preserved,"Full room retention preserves occluded fill");
    printf("Authored probe response: baked %d, green bounce %d, dark room %d, protected rigid %d\n",
           preserved[1],bounced[1],occluded[1],protectedRoom[1]);
    check(bounced[1]>preserved[1]+10 && occluded[1]<preserved[1]-10 && occluded[1]>5 && protectedRoom==preserved,
          "Resident GI adds measured bounce, bounds baked ambient occlusion and preserves the rigid room bank");
}
