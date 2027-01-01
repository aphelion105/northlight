#include "d3d11_quest_markers.h"
#include "QuestFixtureVertex.h"
#include "QuestFixtureNative.h"
#include "QuestFixtureTransfer.h"

static void testQuestMarkers(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,UINT samples) {
    const DrawCall sharedBatch{1152,1,0,0,0,true};
    SkyEmission::Identity sharedArt{};
    sharedArt.hash=0xbfa1e52918342cb1ull;sharedArt.w=sharedArt.h=32;sharedArt.format=0x31545844;
    const auto exact=[&](uint64_t mesh){return std::any_of(std::begin(QuestMarkers::proofs),std::end(QuestMarkers::proofs),
        [&](const QuestMarkers::Proof &p){return QuestMarkers::matches(p,{mesh,48,0,1},sharedBatch,sharedArt);});};
    check(exact(0x944cbca928367c78ull) && !exact(0x944cbca928367c79ull),"A shared quest texture requires its exact mesh and index range");

    LightingFixture f(dev,ctx,64,64,samples);
    QuestMarkers markers;
    SpellFog fog;
    PrelitReceivers owners;
    fog.hasQuest=true;
    check(markers.init(dev) && fog.init(dev) && owners.init(dev),"Quest-marker native shader and coverage");
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    check(SUCCEEDED(dev->CreateVertexShader(bytes_QuestFixtureVertex,sizeof bytes_QuestFixtureVertex,nullptr,&vs)) &&
          SUCCEEDED(dev->CreatePixelShader(bytes_QuestFixtureNative,sizeof bytes_QuestFixtureNative,nullptr,&ps)),"Quest native fixture shaders");
    SpellFog::Variant variant;
    variant.code.assign(std::begin(bytes_QuestFixtureTransfer),std::end(bytes_QuestFixtureTransfer));
    const D3D11_VIEWPORT viewport{0,0,64,64,0,1};
    const DrawCall draw{3,1,0,0,0,false};
    const auto bind=[&] {
        ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get());
        ctx->RSSetViewports(1,&viewport);
        ctx->VSSetShader(vs.Get(),nullptr,0);
        ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    };
    auto depth=[&](float value){ctx->ClearDepthStencilView(f.depth.Get(),D3D11_CLEAR_DEPTH,value,0);};
    auto measure=[&](int transfer) {
        ctx->ClearState();f.clear();depth(.999f);bind();
        {
            SpellFog::Binding save;
            if (transfer) ctx->GSSetShader(markers.neutralFog.Get(),nullptr,0);
            if (transfer<0) check(fog.bind(dev,ctx,variant,transfer,save),"Apply marker color transfer");
            draw.submitNative(ctx);
        }
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        return f.pixel(16,32);
    };
    const auto fogged=measure(0),native=measure(1),gray=measure(-2),glow=measure(-3);
    std::printf("Quest marker transfer at %ux MSAA: fogged red %d, neutral %d, gray %d, glow %d\n",
                samples,fogged[0],native[0],gray[0],glow[0]);
    check(std::abs(fogged[0]-4)<=1 && std::abs(native[0]-31)<=1 && std::abs(gray[0]-155)<=1 && std::abs(glow[0]-122)<=1,
          "Quest-marker fog neutral, gray-body curve and gray-glow gain preserve native alpha");

    ctx->ClearState();f.clear();depth(.999f);bind();
    {
        SpellFog::Binding label;
        check(fog.bind(dev,ctx,variant,-4,label),"Label native non-discarded quest samples");
        owners.observe(dev,ctx,draw,f.scene.rtv.Get(),f.depth.Get(),false,true,false,true);
    }
    ctx->GSSetShader(markers.neutralFog.Get(),nullptr,0);
    draw.submitNative(ctx);
    // At equal depth an ordinary later draw owns this part of the footprint.
    D3D11_DEPTH_STENCIL_DESC z{};
    z.DepthEnable=TRUE;z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;z.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
    ComPtr<ID3D11DepthStencilState> equality;
    check(SUCCEEDED(dev->CreateDepthStencilState(&z,&equality)),"Quest coverage overwrite depth");
    D3D11_RASTERIZER_DESC rs{};rs.FillMode=D3D11_FILL_SOLID;rs.CullMode=D3D11_CULL_NONE;rs.DepthClipEnable=TRUE;rs.ScissorEnable=TRUE;
    rs.MultisampleEnable=samples>1;
    ComPtr<ID3D11RasterizerState> raster;
    check(SUCCEEDED(dev->CreateRasterizerState(&rs,&raster)),"Quest coverage overwrite scissor");
    const D3D11_RECT rect{24,0,48,64};
    ctx->RSSetState(raster.Get());ctx->RSSetScissorRects(1,&rect);ctx->OMSetDepthStencilState(equality.Get(),0);
    ctx->GSSetShader(nullptr,nullptr,0);
    owners.observe(dev,ctx,draw,f.scene.rtv.Get(),f.depth.Get(),false,true);
    draw.submitNative(ctx);
    ctx->OMSetRenderTargets(0,nullptr,nullptr);

    f.world[195][0]=float(samples);f.world[195][3]=float(owners.questActive);
    const unsigned gradeColor=0xff6060bfu;
    const D3D11_TEXTURE3D_DESC gradeDesc{1,1,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_USAGE_IMMUTABLE,D3D11_BIND_SHADER_RESOURCE,0,0};
    const D3D11_SUBRESOURCE_DATA gradeData{&gradeColor,4,4};
    ComPtr<ID3D11Texture3D> grade;
    ComPtr<ID3D11ShaderResourceView> lut[3];
    const float gradeWeight[]={1.f,0.f,0.f,0.f};
    check(SUCCEEDED(dev->CreateTexture3D(&gradeDesc,&gradeData,&grade)) &&
          SUCCEEDED(dev->CreateShaderResourceView(grade.Get(),nullptr,&lut[0])),"Quest-marker grade control");
    auto *mask=owners.view(f.scene.rtv.Get(),f.depth.Get());
    const auto originalCutout=f.pixel(4,32);
    check(mask && renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,lut,gradeWeight,nullptr,nullptr,nullptr,
          nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,mask),"Quest-marker world composite");
    const auto protectedPixel=f.pixel(16,32),overdraw=f.pixel(32,32),cutout=f.pixel(4,32);
    UINT64 visible=0;
    check(renderer.questQuery && ctx->GetData(renderer.questQuery.Get(),&visible,sizeof visible,0)==S_OK,
          "Quest-marker visible-sample query");
    renderer.questPending=false;
    std::printf("Quest markers at %ux MSAA: protected red %d, overdraw red %d, cutout red %d, protected samples %llu\n",
                samples,protectedPixel[0],overdraw[0],cutout[0],static_cast<unsigned long long>(visible));
    check(visible==16*64*samples && protectedPixel==native && std::abs(overdraw[0]-191)<=1 && std::abs(cutout[0]-191)<=1,
          "Quest pixels retain native samples after composition, while cutout and equal-depth overwrite get world lighting");
    check(renderer.targets.originalSamples.srv.Get()!=nullptr,"Retain native samples for quest markers at every sample count");
    ctx->CopyResource(f.scene.texture.Get(),renderer.targets.originalSamples.texture.Get());
    check(f.pixel(16,32)==native && f.pixel(4,32)==originalCutout,"Original opaque scene survives the mutable grade snapshot");

    Texture field;
    constexpr auto fmt=DXGI_FORMAT_R32G32B32A32_FLOAT;
    check(field.create(dev,1,1,fmt,fmt,{1,0},true),"Quest and refraction field");
    const float ground[]={0,.1f,0,32};ctx->ClearRenderTargetView(field.rtv.Get(),ground);
    f.world[15][2]=12;f.world[27][0]=1;
    f.world[31][0]=f.world[31][1]=-256;f.world[31][2]=1.f/(64*8);
    f.world[21][0]=1;f.world[21][3]=128;f.world[52][0]=1;f.world[58][0]=.5f;f.world[58][1]=1;
    renderer.waterFogRequested=true;
    check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,lut,gradeWeight,nullptr,nullptr,nullptr,
          field.srv.Get(),nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,mask) && renderer.waterFogScene,
          "Water and quest restoration both receive the native scene");
    check(f.pixel(16,32)==native && f.pixel(4,32)==cutout,"Quest restoration preserves the marker with water fog active");
    check(renderer.questPending && ctx->GetData(renderer.questQuery.Get(),&visible,sizeof visible,0)==S_OK &&
          visible==16*64*samples,"Refraction leaves quest coverage unchanged");
    renderer.questPending=false;
    ctx->CopyResource(f.scene.texture.Get(),renderer.targets.originalSamples.texture.Get());
    check(f.pixel(16,32)==native && f.pixel(4,32)==originalCutout,"Refraction keeps the ungraded opaque scene");
    ctx->ClearState();
}
