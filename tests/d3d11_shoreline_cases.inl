#include "d3d11_shoreline.h"

static void testShoreline(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,UINT samples) {
    Shoreline pass;
    check(pass.init(dev),"Shoreline programs");
    const auto rgb=DXGI_FORMAT_R8G8B8A8_UNORM,scalar=DXGI_FORMAT_R32_FLOAT,field=DXGI_FORMAT_R32G32B32A32_FLOAT;
    Texture terrain,liquid,opaque,scene,bed,shore,color;
    for (auto *depth:{&terrain,&liquid,&opaque})
        check(depth->create(dev,1,1,scalar,scalar,{samples,0},true),"Shoreline sample depths");
    check(color.create(dev,1,1,rgb,rgb,{samples,0},true) && scene.create(dev,1,1,rgb,rgb,{1,0},true) &&
          bed.create(dev,1,1,field,field,{1,0},true) && shore.create(dev,4,4,field,field,{1,0},false),
          "Shoreline targets");

    // Read each MSAA sample into its own pixel. A resolve would hide a swap
    // between a visible patch of sand and a foreground model.
    LightingFixture output(dev,ctx,samples,1);
    ComPtr<ID3D11PixelShader> hide,unpack;
    {
        constexpr char shader[]=R"(
            Texture2DMS<float4,4> source : register(t0);
            float4 Hide() : SV_Target { return 1; }
            float4 Read(float4 p : SV_Position) : SV_Target { return source.Load(int2(0,0),int(p.x)); }
        )";
        auto compile=[&](const char *entry,ID3D11PixelShader **ps) {
            ComPtr<ID3DBlob> code;
            check(SUCCEEDED(D3DCompile(shader,sizeof shader-1,nullptr,nullptr,nullptr,entry,"ps_5_0",0,0,&code,nullptr)) &&
                  SUCCEEDED(dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,ps)),
                  "Shoreline sample fixture shaders");
        };
        compile("Hide",&hide);
        if (samples>1) compile("Read",&unpack);
    }

    // Aim down through the origin. At this point the first wave crests
    // near t=.27 and recedes through the second half of the 4 s cycle.
    float c[256][4]{};
    c[0][2]=c[0][3]=c[1][0]=c[1][1]=1;
    c[2][0]=c[2][1]=256;c[3][0]=c[3][2]=c[3][3]=1;c[3][1]=-1;
    c[4][0]=c[5][1]=1;c[6][2]=-1;c[7][2]=4;c[8][3]=1;
    c[9][1]=1;c[11][2]=1;c[13][0]=c[13][1]=c[13][2]=1;
    c[15][0]=80;c[15][1]=100;c[15][2]=c[15][3]=1;
    c[21][1]=c[21][2]=1;c[21][3]=100;c[23][3]=1;c[33][1]=1;c[45][3]=-1;
    c[26][0]=c[26][1]=-1.2f;c[26][2]=1.f/2.4f;c[27][0]=1.f/16;c[27][1]=.15f;
    ID3D11ShaderResourceView *inputs[29]{};
    inputs[2]=scene.srv.Get();inputs[7]=bed.srv.Get();inputs[8]=shore.srv.Get();
    ID3D11SamplerState *samplers[16];
    std::fill_n(samplers,16,renderer.point.Get());
    samplers[2]=samplers[7]=samplers[8]=renderer.linear.Get();
    const float sand[]={192.f/255,128.f/255,48.f/255,.6f},water[]={20.f/255,80.f/255,190.f/255,.6f};
    const D3D11_VIEWPORT vp{0,0,1,1,0,1},strip{0,0,float(samples),1,0,1};
    enum class Case { Visible, Invalid, BadCorner, NoTerrain, Occluded, Partial, Missing, BlockedLiquid, Fog };
    auto draw=[&](float height,float seconds,Case mode=Case::Visible,ID3D11ShaderResourceView *worldDepth=nullptr) {
        ctx->ClearState();
        const bool wet=height<0;
        const float raw=1.f-1.f/(4-height);
        const float visible[]={raw,0,0,0},mask[]={mode==Case::NoTerrain?1.f:mode==Case::Occluded?raw+.001f:raw,0,0,0};
        const float level[]={mode==Case::BlockedLiquid?raw+.001f:wet?.75f:1.f,0,0,0},ground[]={height,1,0,1};
        ctx->ClearRenderTargetView(terrain.rtv.Get(),mask);
        ctx->ClearRenderTargetView(opaque.rtv.Get(),visible);
        ctx->ClearRenderTargetView(liquid.rtv.Get(),level);
        ctx->ClearRenderTargetView(scene.rtv.Get(),sand);
        if (mode==Case::Fog) {
            // The game fogs land before drawing water. Refraction still needs the unfogged sand.
            Targets host;
            LiquidTargets batch;
            batch.format=rgb;batch.samples={samples,0};batch.before=scene;
            auto &original=samples>1?host.originalSamples:host.preFogWater;
            check(original.create(dev,1,1,rgb,rgb,{samples,0},true) &&
                  (samples==1 || host.processed.create(dev,1,1,rgb,rgb,{1,0},true)),"Shoreline host fog targets");
            const float fog[]={.25f,.75f,.75f,.6f};
            ctx->ClearRenderTargetView(original.rtv.Get(),sand);
            ctx->ClearRenderTargetView(scene.rtv.Get(),fog);
            auto *refraction=batch.refractionSource(ctx,host,true);
            ComPtr<ID3D11Resource> source;
            check(refraction!=nullptr,"Host fog refraction source");
            refraction->GetResource(&source);
            ctx->CopySubresourceRegion(output.scene.texture.Get(),0,0,0,0,source.Get(),0,nullptr);
            check(output.pixel(0,0)==std::array<int,3>{192,128,48},"Refraction retained the unfogged scene");
        }
        ctx->ClearRenderTargetView(color.rtv.Get(),wet?water:sand);
        ctx->ClearRenderTargetView(bed.rtv.Get(),ground);
        float cells[4][4][4]{};
        for (auto &row:cells) for (auto &cell:row) cell[2]=mode==Case::Invalid?-1.f:wet?0.f:.6f;
        if (mode==Case::BadCorner) cells[1][1][2]=-1; // the interpolated distance is still positive
        ctx->UpdateSubresource(shore.texture.Get(),0,nullptr,cells,sizeof cells[0],0);
        ctx->RSSetViewports(1,&vp);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
        if (mode==Case::Partial) {
            ctx->OMSetRenderTargets(1,terrain.rtv.GetAddressOf(),nullptr);
            ctx->OMSetBlendState(nullptr,nullptr,0xb); // leave sample 2 visible
            ctx->PSSetShader(hide.Get(),nullptr,0);ctx->Draw(3,0);
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ctx->OMSetBlendState(nullptr,nullptr,~0u);
        }
        c[9][0]=seconds;
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
        ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        ctx->PSSetSamplers(0,16,samplers);
        auto *land=worldDepth?pass.terrainDepth.srv.Get():terrain.srv.Get();
        auto *surface=liquid.srv.Get(),*depth=worldDepth?worldDepth:opaque.srv.Get();
        if (mode==Case::Missing) {
            Shoreline unready;
            unready.draw(ctx,color.rtv.Get(),land,surface,depth,inputs,samples>1);
            for (auto **slot:{&land,&surface,&depth,&inputs[2],&inputs[7],&inputs[8]}) {
                auto *saved=*slot;
                *slot=nullptr;
                pass.draw(ctx,color.rtv.Get(),land,surface,depth,inputs,samples>1);
                *slot=saved;
            }
            ComPtr<ID3D11RenderTargetView> bound;
            ctx->OMGetRenderTargets(1,&bound,nullptr);
            check(!bound,"Missing shoreline inputs must not bind a target");
        } else pass.draw(ctx,color.rtv.Get(),land,surface,depth,inputs,samples>1);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        if (samples>1) {
            ctx->RSSetViewports(1,&strip);
            ctx->OMSetRenderTargets(1,output.scene.rtv.GetAddressOf(),nullptr);
            ctx->OMSetBlendState(nullptr,nullptr,~0u);
            ctx->PSSetShaderResources(0,1,color.srv.GetAddressOf());
            ctx->PSSetShader(unpack.Get(),nullptr,0);ctx->Draw(3,0);
        } else ctx->CopyResource(output.scene.texture.Get(),color.texture.Get());
        ctx->ClearState();
        // LightingFixture::pixel checks the original alpha on every read.
        return output.pixel(mode==Case::Partial?2:0,0);
    };
    constexpr float dry=.02f,wet=-.02f,crest=.27f,trough=2.f,drained=3.25f;
    const std::array<int,3> bare={192,128,48},covered={20,80,190};
    const auto sheet=draw(dry,crest),early=draw(dry,trough),late=draw(dry,drained),ebb=draw(wet,trough);
    std::printf("Shoreline %ux: dry crest %d/%d/%d, draining red %d to %d, ebb %d/%d/%d\n",
                samples,sheet[0],sheet[1],sheet[2],early[0],late[0],ebb[0],ebb[1],ebb[2]);
    check(sheet[0]+25<bare[0] && sheet[2]>early[2]+8,"Dry shoreline receives the shallow crest tint");
    check(early[0]+4<late[0] && late[0]<bare[0],"Exposed sand drains over time");
    check(draw(wet,crest)==covered && ebb[0]>100 && ebb[2]<80,"The trough exposes shallow sand under water");
    c[88][0]=c[88][1]=1; // Zero visibility.
    const auto fogged=draw(wet,trough,Case::Fog);
    c[88][0]=0;
    std::printf("Shoreline %ux: fogged ebb %d/%d/%d\n",samples,fogged[0],fogged[1],fogged[2]);
    check(fogged[0]<65 && fogged[1]>130 && std::abs(fogged[1]-fogged[2])<=1,
          "The retreating wave reveals the fogged sand");

    // One river cell in a blended light region. Move from water to a 50% blend to full slime.
    Texture regions,nearest;
    check(regions.create(dev,1,1,field,field,{1,0},true) && nearest.create(dev,1,1,scalar,scalar,{1,0},true),
          "Regional shore inputs");
    const float river[]={5,5,0,0},plane[]={.75f,0,0,0};
    ctx->ClearRenderTargetView(regions.rtv.Get(),river);
    ctx->ClearRenderTargetView(nearest.rtv.Get(),plane);
    inputs[0]=nearest.srv.Get();inputs[28]=regions.srv.Get();
    c[146][0]=.5f;c[146][1]=1;
    c[97][0]=c[97][1]=c[97][2]=.1f;
    check(draw(wet,trough)==ebb && draw(dry,crest)==sheet,"Ordinary regional water keeps its waves");
    c[97][1]=.35f;
    const auto mixedWet=draw(wet,trough),mixedDry=draw(dry,crest);
    c[96][3]=1;c[98][3]=10;c[130][0]=c[130][2]=.05f;c[130][1]=.5f;c[130][3]=1;
    const auto slimeWet=draw(wet,trough),slimeDry=draw(dry,crest);
    std::printf("Shoreline %ux: water, mixed and slime ebb red %d/%d/%d, crest red %d/%d/%d\n",
                samples,ebb[0],mixedWet[0],slimeWet[0],sheet[0],mixedDry[0],slimeDry[0]);
    check(slimeWet==covered && slimeDry==bare,"Full regional slime suppresses retreat and runup");
    for (unsigned i=0;i<3;++i)
        check(std::abs(2*mixedWet[i]-covered[i]-ebb[i])<=2 && std::abs(2*mixedDry[i]-bare[i]-sheet[i])<=2,
              "Mixed regional slime attenuates shoreline colour and opacity together");
    Texture bank;
    check(bank.create(dev,2,1,field,field,{1,0},false),"River beside an unmapped bank");
    const float boundary[]={5,5,5,5,5,5,0,0};
    ctx->UpdateSubresource(bank.texture.Get(),0,nullptr,boundary,sizeof boundary,0);
    inputs[28]=bank.srv.Get();
    check(draw(dry,crest)==bare && draw(wet,trough)==ebb,"Only dry runup borrows the adjacent river style");
    c[146][1]=0;
    check(draw(dry,crest)==sheet,"Inactive regional lighting ignores a previously bound river");
    c[96][3]=0;
    inputs[0]=inputs[28]=nullptr;
    check(draw(1.f,crest)==bare && draw(-1.f,trough)==covered,"High land and deep water stay unchanged");
    check(draw(dry,crest,Case::BadCorner)==bare,"Invalid field corners block dry runup");
    check(draw(dry,crest,Case::BlockedLiquid)==bare,"Occluded liquid is not dry sand");
    c[9][1]=0;
    check(draw(dry,crest)==bare && draw(wet,trough)==covered,"Zero wave strength disables both shoreline halves");
    c[9][1]=1;
    c[255][3]=1;
    check(draw(dry,crest)==bare && draw(wet,trough)==ebb,"A later liquid batch can expose wet sand without redrawing dry sand");
    c[255][3]=0;
    for (auto mode:{Case::Invalid,Case::NoTerrain,Case::Occluded,Case::Missing})
        check(draw(dry,crest,mode)==bare && draw(wet,trough,mode)==covered,"Shoreline requires visible terrain and a valid field");
    if (samples>1) for (bool submerged:{false,true}) {
        const auto active=draw(submerged?wet:dry,submerged?trough:crest,Case::Partial);
        check(active==(submerged?ebb:sheet),"The visible shoreline sample keeps its full contribution");
        for (auto i:{0u,1u,3u}) check(output.pixel(i,0)==(submerged?covered:bare),"Occluded shoreline samples changed");
    }

    // Replay the actual landscape draw before its native submission. A model
    // just .01 yard nearer than the sand must still stop the later overlay.
    D3D11_DEPTH_STENCIL_DESC ds{};
    ds.DepthEnable=TRUE;ds.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;ds.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
    ComPtr<ID3D11DepthStencilState> state;
    check(SUCCEEDED(dev->CreateDepthStencilState(&ds,&state)),"Shoreline native depth state");
    const DrawCall triangle{3,1,0,0,0,false};
    float world[34][4]{};
    world[33][0]=world[33][1]=1;
    for (auto format:{DXGI_FORMAT_D24_UNORM_S8_UINT,DXGI_FORMAT_D32_FLOAT}) {
        Texture native;
        DXGI_FORMAT storage,view;
        D3D11_DEPTH_STENCIL_VIEW_DESC desc{};
        desc.Format=format;
        desc.ViewDimension=samples>1?D3D11_DSV_DIMENSION_TEXTURE2DMS:D3D11_DSV_DIMENSION_TEXTURE2D;
        ComPtr<ID3D11DepthStencilView> depth;
        check(Targets::depthFormats(format,storage,view) && native.create(dev,1,1,storage,view,{samples,0},false,true) &&
              SUCCEEDED(dev->CreateDepthStencilView(native.texture.Get(),&desc,&depth)),"Native shoreline depth");
        auto bind=[&](float height) {
            // ScreenVS writes clip z=0. The viewport places this plane at the requested depth.
            auto plane=vp;
            plane.MinDepth=1.f-1.f/(4-height);
            ctx->RSSetViewports(1,&plane);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
            ctx->PSSetShader(hide.Get(),nullptr,0);
            ctx->OMSetRenderTargets(1,color.rtv.GetAddressOf(),depth.Get());
            ctx->OMSetDepthStencilState(state.Get(),37);
        };
        auto record=[&] { pass.record(dev,ctx,triangle,color.rtv.Get(),depth.Get(),world); };
        // Same views in both frames. A stale near terrain sample from the
        // first frame would occlude the second frame's lower wet terrain.
        for (float height:{dry,wet}) {
            pass.frame();
            check(!pass.matches(color.rtv.Get(),depth.Get()) && !pass.captured && !pass.dryDrawn && pass.seconds<0,
                  "Frame boundary retires depth identity and shoreline batch state");
            ctx->ClearDepthStencilView(depth.Get(),D3D11_CLEAR_DEPTH,1,0);
            bind(height);
            ctx->OMSetBlendState(pass.over.Get(),nullptr,~0u);
            record();
            check(!pass.matches(color.rtv.Get(),depth.Get()),"Blended geometry cannot start a terrain capture");
            ctx->OMSetBlendState(nullptr,nullptr,~0u);
            record();
            check(pass.matches(color.rtv.Get(),depth.Get()) && !pass.matches(output.scene.rtv.Get(),depth.Get()) &&
                  !pass.matches(color.rtv.Get(),output.depth.Get()),"Shoreline capture belongs to the exact target pair");
            ComPtr<ID3D11RenderTargetView> restoredColor;
            ComPtr<ID3D11DepthStencilView> restoredDepth;
            ComPtr<ID3D11DepthStencilState> restoredState;
            ComPtr<ID3D11PixelShader> restoredPixel;
            UINT ref=0;
            ctx->OMGetRenderTargets(1,&restoredColor,&restoredDepth);
            ctx->OMGetDepthStencilState(&restoredState,&ref);
            ctx->PSGetShader(&restoredPixel,nullptr,nullptr);
            check(restoredColor==color.rtv && restoredDepth==depth && restoredState==state && ref==37 && restoredPixel==hide,
                  "Depth-only replay restores colour, depth, stencil reference and pixel shader");
            const auto background=height<0?covered:bare;
            auto shade=[&] { return draw(height,height<0?trough:crest,Case::Visible,native.srv.Get()); };
            check(shade()==background,"Terrain capture must not write native depth");
            bind(height);triangle.submitNative(ctx);
            check(shade()!=background,"Replayed terrain matches the independently submitted native depth");
            bind(height+.01f);triangle.submitNative(ctx);
            check(shade()==background,"A nearer opaque model protects the captured shoreline");
            pass.captured=pass.dryDrawn=true;
            pass.seconds=crest;
        }
        pass.frame();
    }

    // The rain pass shades resolved depth even under MSAA. The ordinary
    // terrain has its own grid at s7 and must work without the fine bed at s6.
    if (samples==1) {
        Texture rainBed;
        check(rainBed.create(dev,1,1,field,field,{1,0},true),"Separate puddle ground");
        D3D11_BLEND_DESC blend{};
        blend.RenderTarget[0].RenderTargetWriteMask=7;
        ComPtr<ID3D11BlendState> preserveAlpha;
        check(SUCCEEDED(dev->CreateBlendState(&blend,&preserveAlpha)),"Puddle RGB write mask");
        const float raw[]={1.f-1.f/(4-dry),0,0,0},cell[]={dry,1,0,0};
        ctx->ClearRenderTargetView(scene.rtv.Get(),sand);
        ctx->ClearRenderTargetView(opaque.rtv.Get(),raw);
        ctx->ClearRenderTargetView(rainBed.rtv.Get(),cell);
        inputs[0]=inputs[1]=opaque.srv.Get();inputs[6]=bed.srv.Get();inputs[7]=rainBed.srv.Get();
        samplers[6]=samplers[9]=renderer.linear.Get();
        c[9][0]=crest;c[16][0]=c[17][1]=c[19][3]=1;c[18][2]=-1;c[19][2]=4;
        c[42][0]=c[42][1]=c[42][2]=1;
        c[43][0]=c[43][1]=-32;c[43][2]=1.f/64;c[43][3]=GroundMap::kCellSize;
        auto rain=[&](bool known,bool valid,float origin=-1.2f) {
            c[26][0]=origin;
            const float fine[]={dry,known?1.f:0.f,0,0};
            ctx->ClearRenderTargetView(bed.rtv.Get(),fine);
            float cells[4][4][4]{};
            for (auto &row:cells) for (auto &texel:row) texel[2]=valid?.6f:-1.f;
            ctx->UpdateSubresource(shore.texture.Get(),0,nullptr,cells,sizeof cells[0],0);
            ctx->ClearRenderTargetView(output.scene.rtv.Get(),water);
            ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
            ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
            ctx->PSSetSamplers(0,16,samplers);
            ctx->RSSetViewports(1,&vp);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
            ctx->OMSetRenderTargets(1,output.scene.rtv.GetAddressOf(),nullptr);
            ctx->OMSetBlendState(preserveAlpha.Get(),nullptr,~0u);
            pass.puddles.bind(ctx,inputs);ctx->Draw(3,0);
            ctx->ClearState();
            return output.pixel(0,0);
        };
        const auto damp=rain(true,false);
        check(damp!=bare && damp!=covered && rain(true,true)==bare,"Only active dry swash excludes rain puddles");
        check(rain(false,true)==damp && rain(true,true,4.f)==damp,"Missing or off-grid fine terrain preserves inland puddles");
        inputs[28]=bank.srv.Get();
        c[146][1]=1;
        const auto mixedRain=rain(true,true);
        for (unsigned i=0;i<3;++i)
            check(std::abs(2*mixedRain[i]-damp[i]-bare[i])<=2,"Mixed slime preserves its share of rain");
        c[96][3]=1;
        check(rain(true,true)==damp,"Slime suppresses swash without removing rain from its bank");
    }
}
