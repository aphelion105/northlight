#include "d3d11_sky_emission.h"
#include "d3d11_glare.h"
#include "d3d11_menu_lighting.h"

static void testMenuLighting(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,UINT samples) {
    LightingFixture f(dev,ctx,64,64,samples);
    MenuLighting lighting;
    check(lighting.init(dev,true,true,true) && lighting.shadows && lighting.sky && lighting.neutralField,
          "Menu shadow and atmosphere resources");
    MenuFrame backdrop;
    backdrop.color=f.scene.rtv; backdrop.depth=f.depth; backdrop.camera={64,64,1,1,.1f,100,0,1};
    backdrop.mood=NorthlightMenu::Mood::Snow; backdrop.key="ui_dwarf";
    backdrop.projection();
    const auto snow=NorthlightMenu::backdropMatch(0x0358a587a900d792ull,827611204u,8,4);
    check(snow.kind==NorthlightMenu::Texture::Snow && snow.mood==NorthlightMenu::Mood::Snow &&
          NorthlightMenu::backdropMatch(0x0358a587a900d792ull,827611204u,4,8).kind==NorthlightMenu::Texture::Other,
          "Menu mood and ownership require the entire stock texture fingerprint");
    const char shader[]=R"(
        struct Model {float4 p:SV_Position;float4 c[2]:COLOR0;float4 uv[8]:TEXCOORD0;
            float4 fog:FOG0;float4 clip0:SV_ClipDistance0;float2 clip1:SV_ClipDistance1;};
        Model ModelVS(uint i:SV_VertexID) {
            float2 corners[6]={float2(-3,-3),float2(3,3),float2(-3,3),float2(-3,-3),float2(3,-3),float2(3,3)};
            float2 v=corners[i]; Model o=(Model)0; o.p=float4(v,9.99,10);o.uv[0].x=v.x;
            o.clip0=1;o.clip1=1;return o;
        }
        float4 CasterPS(Model v):SV_Target {clip(v.uv[0].x);return 1;}
        float DepthPS(float4 p:SV_Position):SV_Depth {clip(32-p.x);return .9997;}
    )";
    auto compile=[&](const char *entry,const char *target) {
        ComPtr<ID3DBlob> code;
        check(SUCCEEDED(D3DCompile(shader,sizeof shader,nullptr,nullptr,nullptr,entry,target,0,0,&code,nullptr)),
              "Menu fixture shader bytecode");
        return code;
    };
    auto pixel=[&](const char *entry) {
        auto code=compile(entry,"ps_5_0"); ComPtr<ID3D11PixelShader> ps;
        check(SUCCEEDED(dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps)),"Menu fixture pixel shader");
        return ps;
    };
    const auto depthOnly=pixel("DepthPS");
    D3D11_VIEWPORT viewport{0,0,64,64,0,1}; ctx->ClearState(); f.clear();
    ctx->ClearDepthStencilView(f.depth.Get(),D3D11_CLEAR_DEPTH,1,0);
    ctx->RSSetViewports(1,&viewport); ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(renderer.vs.Get(),nullptr,0); ctx->PSSetShader(depthOnly.Get(),nullptr,0);
    ctx->OMSetRenderTargets(0,nullptr,f.depth.Get()); ctx->Draw(3,0);
    check(!lighting.seedSky(ctx,renderer,backdrop),"Menu sky rejects a different bound target");
    ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get());
    check(lighting.seedSky(ctx,renderer,backdrop),"Menu sky pass");
    ComPtr<ID3D11PixelShader> restored;
    ctx->PSGetShader(&restored,nullptr,nullptr);
    check(restored==depthOnly,"Menu sky restores the native shader");
    ctx->OMSetRenderTargets(0,nullptr,nullptr);
    const auto covered=f.pixel(16,32),sky=f.pixel(48,32);
    printf("Menu sky MSAA x%u: covered %d/%d/%d, clear %d/%d/%d\n",
           samples,covered[0],covered[1],covered[2],sky[0],sky[1],sky[2]);
    const bool nativeColor=std::all_of(covered.begin(),covered.end(),[](int c){return std::abs(c-128)<=1;});
    check(nativeColor && sky[2]>sky[0]+30,"Menu sky fills only clear depth and preserves alpha");
    const auto fog=lighting.prepare(ctx,renderer,backdrop,false,0);
    check(fog.authored && fog.field && !fog.nearMap &&
          renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,backdrop.world,nullptr,nullptr,
                           nullptr,nullptr,nullptr,fog.field) && renderer.fogRendered,"Menu authored fog draws with no terrain atlas");
    const auto fogged=f.pixel(16,32);
    check(fogged!=covered,"Menu authored fog changes the covered surface");

    // Keep an overhead light and a planar receiver so the moving shadow's alpha cutout can be sampled directly.
    ctx->ClearState(); f.clear();
    ctx->ClearDepthStencilView(f.depth.Get(),D3D11_CLEAR_DEPTH,(100.f-10.f/12.f)/99.9f,0);
    std::memcpy(backdrop.world,f.world,sizeof backdrop.world);
    backdrop.mood=NorthlightMenu::Mood::Unknown; backdrop.lit=true; backdrop.light.lightDirection[2]=1;
    std::fill_n(backdrop.light.direct,3,1.f); std::fill_n(backdrop.light.ambient,3,.2f);
    auto vsCode=compile("ModelVS","vs_5_0"); ComPtr<ID3D11VertexShader> vs;
    check(SUCCEEDED(dev->CreateVertexShader(vsCode->GetBufferPointer(),vsCode->GetBufferSize(),nullptr,&vs)),"Menu caster native vertex shader");
    const auto caster=pixel("CasterPS");
    ctx->RSSetViewports(1,&viewport); ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs.Get(),nullptr,0); ctx->PSSetShader(caster.Get(),nullptr,0);
    ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get());
    check(lighting.capture(ctx,backdrop,{6,1,0,0,0,false},true),"Menu native opaque/cutout caster replay");
    const auto shadows=lighting.prepare(ctx,renderer,backdrop,true,1);
    check(shadows.nearMap && shadows.farMap && !shadows.field &&
          renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,backdrop.world,nullptr,nullptr,
                           shadows.nearMap,shadows.farMap),"Menu directional shadow receiver draw");
    ctx->OMSetRenderTargets(0,nullptr,nullptr);
    const int cutout=f.pixel(28,32)[0],shadowed=f.pixel(36,32)[0];
    printf("Menu atmosphere MSAA x%u: sky %d/%d/%d, fogged %d/%d/%d, shadow cutout %d vs. opaque %d\n",
           samples,sky[0],sky[1],sky[2],fogged[0],fogged[1],fogged[2],cutout,shadowed);
    check(cutout>shadowed+12,"Menu directional shadow preserves native alpha cutout");
    check(!lighting.prepare(ctx,renderer,backdrop,false,1).nearMap,"Menu shadow expires when no caster was admitted");
    ctx->ClearState();
}

static void testMenuPointShadow(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,UINT samples) {
    LightingFixture f(dev,ctx,64,64,samples);
    MenuLighting lighting;
    const bool directional=samples==1;
    check(lighting.init(dev,directional,false,false,true) && lighting.point,"Menu point resources");
    MenuFrame backdrop;
    backdrop.color=f.scene.rtv; backdrop.depth=f.depth; backdrop.camera={64,64,1,1,.1f,100,0,1};
    backdrop.key="Menu:ui_dwarf"; backdrop.light.lightDirection[2]=1; backdrop.lit=true;
    std::memcpy(backdrop.world,f.world,sizeof backdrop.world);
    struct Rows { float c[32][4]{}; } rows;
    rows.c[17][0]=.4f; rows.c[21][2]=2; rows.c[25][0]=1;
    rows.c[18][1]=.3f; rows.c[22][2]=2; rows.c[25][1]=1;
    D3D11_BUFFER_DESC cb{}; cb.ByteWidth=sizeof rows; cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SUBRESOURCE_DATA data{&rows,0,0}; ComPtr<ID3D11Buffer> native;
    check(SUCCEEDED(dev->CreateBuffer(&cb,&data,&native)),"Menu native point bank");
    const char shader[]=R"(
        cbuffer Native : register(b0) {float4 bank[32];}
        struct Model {float4 p:SV_Position;float4 c[2]:COLOR0;float4 uv[8]:TEXCOORD0;
            float4 fog:FOG0;float4 clip0:SV_ClipDistance0;float2 clip1:SV_ClipDistance1;};
        Model CasterVS(uint i:SV_VertexID) {
            float2 corners[6]={float2(-3,-3),float2(3,3),float2(-3,3),float2(-3,-3),float2(3,-3),float2(3,3)};
            float2 v=corners[i]; Model o=(Model)0; o.p=float4(v,9.99,10);o.uv[0].x=v.x;
            o.clip0=1;o.clip1=1;return o;
        }
        Model ReceiverVS(uint i:SV_VertexID) {
            float2 uv=float2((i<<1)&2,i&2); Model o=(Model)0;
            o.p=float4((uv*float2(2,-2)+float2(-1,1))*12,(100.-10./12.)/99.9*12,12);
            o.c[0]=float4(.4+bank[17].x,.4+bank[18].y,.4,.6);o.clip0=1;o.clip1=1;return o;
        }
        float4 CasterPS(Model o):SV_Target {clip(o.uv[0].x);return 1;}
        float4 ReceiverPS(Model o):SV_Target {return o.c[0];}
        float4 OverwritePS(Model o):SV_Target {clip(o.p.y-32);return o.c[0];}
    )";
    auto compile=[&](const char *entry,const char *target) {
        ComPtr<ID3DBlob> code;
        check(SUCCEEDED(D3DCompile(shader,sizeof shader,nullptr,nullptr,nullptr,entry,target,0,0,&code,nullptr)),
              "Menu point fixture shaders");
        return code;
    };
    ctx->ClearState(); f.clear(); ctx->ClearDepthStencilView(f.depth.Get(),D3D11_CLEAR_DEPTH,1,0);
    D3D11_VIEWPORT viewport{0,0,64,64,0,1}; ctx->RSSetViewports(1,&viewport);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get());
    ctx->VSSetConstantBuffers(0,1,native.GetAddressOf());
    for (bool receiver:{false,true}) {
        auto vsCode=compile(receiver?"ReceiverVS":"CasterVS","vs_5_0"); ComPtr<ID3D11VertexShader> vs;
        auto psCode=compile(receiver?"ReceiverPS":"CasterPS","ps_5_0"); ComPtr<ID3D11PixelShader> ps;
        check(SUCCEEDED(dev->CreateVertexShader(vsCode->GetBufferPointer(),vsCode->GetBufferSize(),nullptr,&vs)) &&
              SUCCEEDED(dev->CreatePixelShader(psCode->GetBufferPointer(),psCode->GetBufferSize(),nullptr,&ps)),"Menu point fixture pipeline");
        ctx->VSSetShader(vs.Get(),nullptr,0); ctx->PSSetShader(ps.Get(),nullptr,0);
        const DrawCall draw{receiver?3u:6u,1,0,0,0,false};
        check(lighting.capture(dev,ctx,backdrop,draw,!receiver,native.Get(),rows,2,32),"Menu point replay and bank delta");
        if (receiver) draw.submitNative(ctx);
        ComPtr<ID3D11Buffer> restored; ctx->VSGetConstantBuffers(0,1,&restored);
        check(restored==native,"Menu point replay never changes the ordinary native RGB bank");
    }
    auto overwriteCode=compile("OverwritePS","ps_5_0"); ComPtr<ID3D11PixelShader> overwriteShader;
    check(SUCCEEDED(dev->CreatePixelShader(overwriteCode->GetBufferPointer(),overwriteCode->GetBufferSize(),nullptr,&overwriteShader)),
          "Menu point overwrite fixture shader");
    D3D11_DEPTH_STENCIL_DESC depth{};
    depth.DepthEnable=TRUE; depth.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL; depth.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
    ComPtr<ID3D11DepthStencilState> overwriteDepth;
    check(SUCCEEDED(dev->CreateDepthStencilState(&depth,&overwriteDepth)),"Menu point overwrite depth state");
    ctx->PSSetShader(overwriteShader.Get(),nullptr,0); ctx->OMSetDepthStencilState(overwriteDepth.Get(),0);
    const DrawCall overwrite{3,1,0,0,0,false};
    lighting.unprovenReceiver(dev,ctx,backdrop,overwrite,true);
    ComPtr<ID3D11DepthStencilState> restoredDepth; ctx->OMGetDepthStencilState(&restoredDepth,nullptr);
    check(lighting.point->erasedDraws==1 && !lighting.point->rejection && restoredDepth==overwriteDepth,
          "A safe later menu draw erases only its native cutout coverage and restores the depth state");
    overwrite.submitNative(ctx);
    ctx->OMSetRenderTargets(0,nullptr,nullptr);
    const auto unmodified=f.pixel(36,32);
    auto resolved=lighting.prepare(ctx,renderer,backdrop,true,directional?1.f:0.f);
    check(bool(resolved.nearMap)==directional && bool(resolved.farMap)==directional,"Independent menu shadow maps");
    renderer.menuPointSamples=0; renderer.menuPointPending=false;
    check(resolved.lamps && resolved.actor.menuPoint && resolved.actor.cubes && lighting.casters.cubeCount==2 &&
          renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,backdrop.world,nullptr,nullptr,
              resolved.nearMap,resolved.farMap,nullptr,nullptr,resolved.lamps,nullptr,resolved.pointCompare,nullptr,nullptr,&resolved.actor),
          "Menu point shadow receiver composite");
    const auto lit=f.pixel(28,28),shadow=f.pixel(36,28),overwritten=f.pixel(36,36);
    UINT64 visible=0;
    check(renderer.menuPointQuery && ctx->GetData(renderer.menuPointQuery.Get(),&visible,sizeof visible,0)==S_OK && visible,
          "Menu point witness only counts pixels with actual native-light shadow contribution");
    printf("Menu native point MSAA x%u: original %d/%d/%d, lit %d/%d/%d, blocked %d/%d/%d, later draw %d/%d/%d, witness %llu\n",
           samples,unmodified[0],unmodified[1],unmodified[2],lit[0],lit[1],lit[2],shadow[0],shadow[1],shadow[2],
           overwritten[0],overwritten[1],overwritten[2],static_cast<unsigned long long>(visible));
    check(lit==unmodified && overwritten==unmodified && shadow[0]+35<lit[0] && shadow[1]+35<lit[1] && shadow[2]==unmodified[2],
          "Menu point shadows preserve the lit cutout and the later same-depth writer");
    ctx->OMSetRenderTargets(1,backdrop.color.GetAddressOf(),backdrop.depth.Get());
    lighting.unprovenReceiver(dev,ctx,backdrop,overwrite,false);
    check(lighting.point->rejection && !lighting.prepare(ctx,renderer,backdrop,true,1).lamps,
          "An unproved later writer discards private point shadow samples");
    ctx->ClearState();
}

static void testAngularSky(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    AngularSky sky;check(sky.init(dev),"Angular sky initialization");
    const char fixture[]=R"(
        struct V {float4 p:SV_Position;float4 c[2]:COLOR0;float4 uv[8]:TEXCOORD0;
            float4 fog:FOG0;float4 clip0:SV_ClipDistance0;float2 clip1:SV_ClipDistance1;};
        V VS(uint id:SV_VertexID) {float2 corners[3]={float2(-2,-2),float2(0,2),float2(2,-2)};
            V o=(V)0;o.p=float4(corners[id],.5,1);o.c[0]=float4(.25,.5,.1,.5);o.clip0=1;o.clip1=1;return o;}
        float4 PS(V v):SV_Target {return v.c[0];}
    )";
    ComPtr<ID3DBlob> vsCode,psCode;ComPtr<ID3D11VertexShader> vs;ComPtr<ID3D11PixelShader> ps;
    check(SUCCEEDED(D3DCompile(fixture,sizeof fixture,nullptr,nullptr,nullptr,"VS","vs_5_0",0,0,&vsCode,nullptr)) &&
        SUCCEEDED(D3DCompile(fixture,sizeof fixture,nullptr,nullptr,nullptr,"PS","ps_5_0",0,0,&psCode,nullptr)) &&
        SUCCEEDED(dev->CreateVertexShader(vsCode->GetBufferPointer(),vsCode->GetBufferSize(),nullptr,&vs)) &&
        SUCCEEDED(dev->CreatePixelShader(psCode->GetBufferPointer(),psCode->GetBufferSize(),nullptr,&ps)),"Angular native shader fixture");
    D3D11_BUFFER_DESC vb{};vb.ByteWidth=16;vb.BindFlags=D3D11_BIND_VERTEX_BUFFER;ComPtr<ID3D11Buffer> identity;
    check(SUCCEEDED(dev->CreateBuffer(&vb,nullptr,&identity)),"Angular source identity");
    D3D11_BLEND_DESC blend{};auto &rt=blend.RenderTarget[0];rt.BlendEnable=TRUE;rt.RenderTargetWriteMask=7;
    rt.SrcBlend=D3D11_BLEND_SRC_ALPHA;rt.DestBlend=D3D11_BLEND_ONE;rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
    rt.SrcBlendAlpha=D3D11_BLEND_ZERO;rt.DestBlendAlpha=D3D11_BLEND_ONE;ComPtr<ID3D11BlendState> additive;
    check(SUCCEEDED(dev->CreateBlendState(&blend,&additive)),"Angular additive fixture");
    const float projection[]={1,1,1},inverse[]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},eye[]={0,0,12};
    NorthlightAurora::Style style;style.enabled=true;style.intensity=1;
    auto bind=[&] {
        ctx->ClearState();UINT stride=16,offset=0;ctx->IASetVertexBuffers(0,1,identity.GetAddressOf(),&stride,&offset);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->OMSetBlendState(additive.Get(),nullptr,~0u);D3D11_VIEWPORT viewport{0,0,16,16,0,1};ctx->RSSetViewports(1,&viewport);
    };
#include "d3d11_sky_targets.inl"
    bind();sky.observe(dev,ctx,renderer,{3,1,0,0,0,false},2,~0u,"fixture",style,projection,inverse);
    sky.finish(ctx,eye,renderer.state.Get());
    check(!sky.groups.empty() && bool(sky.groups.front().staging)!=bool(sky.reduction.shader),
          "Flash uses compact readback or a full CPU fallback without duplicate copies");
    check(sky.flashes.outputCount==1 && NorthlightLocalLights::valid(sky.flashes.output[0]) &&
        (sky.flashes.output[0].flags&NorthlightLocalLights::Flash),"Native angular lightning source and shared cloud-layer placement");
    auto lamp=sky.flashes.output[0];
    LightingFixture receiver(dev,ctx);std::fill_n(receiver.world[18],3,.2f);receiver.world[52][0]=receiver.world[52][1]=1;
    LampConstants lamps;std::copy_n(lamp.position,3,lamps.position[0]);lamps.position[0][3]=lamp.attenuationEnd;
    std::copy_n(lamp.diffuse,3,lamps.colour[0]);lamps.colour[0][3]=NorthlightLocalLightSelection::transport(lamp);
    receiver.clear();check(renderer.render(dev,ctx,receiver.scene.rtv.Get(),receiver.depth.Get(),receiver.screen,receiver.world,
        nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&lamps),"Lightning receiver illumination");
    const int flashed=receiver.pixel(32,32)[1];
    // The region can still be loading when the sky draw arrives. Only a
    // matching region at the world boundary may consume this frame's bolt.
    const auto observeBolt=[&](unsigned limit) {
        sky.nextFrame();sky.begin(ctx,"fixture");bind();
        if(AngularSky::wantsProjection(2,limit))
            sky.observe(dev,ctx,renderer,{3,1,0,0,0,false},2,~0u,"fixture",style,projection,inverse);
        return sky.groups.front().captured!=0;
    };
    bool copied=false,fallback=false,retained=false;
    for(bool compact:{true,false}) {
        check(observeBolt(1),"Capture before lamp region readiness");
        sky.groups.front().staging.Reset();
        // A sentinel in the real staging buffer catches a reduction whose
        // output was discarded only after a synchronous readback.
        auto &gpu=sky.reduction;
        if(compact && gpu.shader) {
            std::array<FlashReduction::Peak,FlashReduction::Limit*FlashReduction::Faces> sentinel{};
            sentinel[0].r=~0u;
            ctx->UpdateSubresource(gpu.results.Get(),0,nullptr,sentinel.data(),0,0);
            ctx->CopyResource(gpu.staging.Get(),gpu.results.Get());
        }
        sky.finish(ctx,eye,compact?renderer.state.Get():nullptr,false);
        retained|=sky.flashes.hasLights() || sky.flashes.immediateCount!=0;
        fallback|=bool(sky.groups.front().staging);
        if(compact && gpu.shader) {
            D3D11_MAPPED_SUBRESOURCE read{};
            check(SUCCEEDED(ctx->Map(gpu.staging.Get(),0,D3D11_MAP_READ,0,&read)),"Inspect flash staging sentinel");
            copied|=static_cast<const FlashReduction::Peak*>(read.pData)->r!=~0u;
            ctx->Unmap(gpu.staging.Get(),0);
        }
    }
    const bool disabled=observeBolt(0);
    sky.finish(ctx,eye,renderer.state.Get(),false);
    std::printf("Flash demand disabledCapture=%d compactCopy=%d fallback=%d retained=%d\n",
                int(disabled),int(copied),int(fallback),int(retained));
    check(!disabled && !copied && !fallback && !retained,"Skip unused flash capture and readback without retaining a light");
    check(observeBolt(1),"Lamp region can become ready after the sky draw");
    sky.finish(ctx,eye,renderer.state.Get(),true);
    check(sky.flashes.outputCount==1,"Same-frame lighting resumes with the current region");
    sky.nextFrame();sky.begin(ctx,"fixture");sky.finish(ctx,eye);check(!sky.flashes.outputCount,"Retired lightning has no light tail");
    receiver.world[52][0]=0;receiver.clear();check(renderer.render(dev,ctx,receiver.scene.rtv.Get(),receiver.depth.Get(),receiver.screen,receiver.world),"Retired lightning receiver");
    const int retired=receiver.pixel(32,32)[1];check(flashed>retired+15,"Captured native lightning illuminates world geometry");
    sky.nextFrame();sky.nextUpdate=0;bind();
    check(AngularSky::wantsProjection(1,0) && !AngularSky::wantsProjection(SkyEmission::Stars,1),
          "Aurora capture remains independent of local lights");
    const auto family=NorthlightAuroraNative::AssetFamilies[3];std::vector<unsigned> batches;
    for(unsigned i=0;i<family.count;++i) {
        const unsigned batch=NorthlightAuroraNative::AssetFamilyBatches[family.offset+i];batches.push_back(batch);
        sky.observe(dev,ctx,renderer,{3,1,0,0,0,false},1,batch,"fixture",style,projection,inverse);
    }
    check(AngularSky::assetFamily(batches)==3,"Complete native aurora family admission");
    batches.pop_back();check(AngularSky::assetFamily(batches)<0,"Partial aurora family rejection");
    sky.finish(ctx,eye,renderer.state.Get(),false);auto &group=sky.groups.back();
    check(group.captured && group.complete && sky.read(ctx,group,true),"Complete native angular aurora readback");
    group.pending=false;sky.nextFrame();sky.begin(ctx,"fixture");group.used=true;group.batches.clear();
    for(unsigned i=0;i<family.count;++i)group.batches.push_back(NorthlightAuroraNative::AssetFamilyBatches[family.offset+i]);
    sky.finish(ctx,eye);check(sky.published && NorthlightAuroraSource::valid(*sky.published),"World-oriented aurora publication");
    using namespace NorthlightGI;BVH empty;Lighting light;light.sunIrradiance={};light.skyRadiance={};light.aurora=sky.published;
    const auto lit=evaluateIrradiance(solveProbe(empty,{0,0,0},light,256,1),{0,0,1});
    ProbeResponse response;AngularSkyResponse transport;
    solveProbeResponse(empty,{0,0,0},prepareLighting(light),256,1,response,&transport);
    auto brighter=std::make_shared<NorthlightAuroraSource::Snapshot>(*sky.published);
    for(auto &sector:brighter->radiance)for(auto &c:sector)c*=2;
    light.aurora=brighter;
    const auto relit=evaluateIrradiance(relightProbe(response,prepareLighting(light),&transport),{0,0,1});
    check(std::abs(relit.y-2*lit.y)<.001f,"Native aurora animation relights cached angular transport");
    light.aurora=sky.published;
    WorldScene roof;roof.materials.push_back({});roof.materials[0].albedo={};
    roof.vertices={{{-100,-100,1},{0,0,-1},0,0},{{100,-100,1},{0,0,-1},0,0},{{100,100,1},{0,0,-1},0,0},{{-100,100,1},{0,0,-1},0,0}};
    roof.triangles={{0,2,1,0},{0,3,2,0}};BVH closed;std::string error;check(closed.build(std::move(roof),error),"Aurora shelter geometry");
    const auto dark=evaluateIrradiance(solveProbe(closed,{0,0,0},light,256,1),{0,0,1});
    std::printf("Angular native sky: aurora irradiance %.3f, sheltered %.3f, lightning receiver %d, retired %d\n",lit.y,dark.y,flashed,retired);
    check(lit.y>.05f && dark.y<lit.y*.2f,"Captured native aurora reaches GI probes with geometry occlusion");
    // A loader transition can replace the decoded scene before Present.
    const auto selection=sky.selection;
    sky.begin(ctx,"another map");
    check(sky.selection==selection+1 && sky.groups.empty() && !sky.published,
          "Same-frame map change retained an angular publication");
    sky.begin(ctx,"fixture");
    check(sky.selection==selection+2 && !sky.published && !sky.flashes.outputCount,
          "Returning to the first map revived its angular state");
    check(observeBolt(1),"New scene can project lightning before Present");
    sky.begin(ctx,"another map");sky.finish(ctx,eye);
    check(!sky.published && !sky.flashes.outputCount && sky.groups.empty(),"Angular sky map lifetime");

    // The client can reuse one vertex stream for different authored sets.
    // Advance the observation clock explicitly so no sleep or GPU load is needed.
    AngularSky ages;
    check(ages.init(dev),"Aurora source lifetime setup");
    const auto observeFamily=[&](unsigned id,ULONGLONG tick,bool refresh,bool rejectLast=false) {
        ages.nextFrame();ages.nextUpdate=refresh?0:~0ull;
        ages.begin(ctx,"fixture");ages.now=tick;bind();
        const auto asset=NorthlightAuroraNative::AssetFamilies[id];
        for(unsigned i=0;i<asset.count;++i) {
            if(rejectLast && i+1==asset.count)ctx->OMSetBlendState(nullptr,nullptr,~0u);
            const auto batch=NorthlightAuroraNative::AssetFamilyBatches[asset.offset+i];
            ages.observe(dev,ctx,renderer,{3,1,0,0,0,false},1,batch,"fixture",style,projection,inverse);
        }
        ages.finish(ctx,eye);
    };
    const auto completeAt=[&](ULONGLONG tick) {
        auto &slot=ages.groups.back();
        ages.now=tick;
        check(slot.pending && ages.read(ctx,slot,true),"Aurora delayed readback");
        slot.pending=false;
    };
    observeFamily(3,10000,true);
    completeAt(11499);
    observeFamily(3,11499,false);
    check(bool(ages.published),"Aurora valid just before source expiry");
    observeFamily(3,11500,false);
    const bool expired=!ages.published;

    observeFamily(3,12000,true);
    completeAt(12001);
    observeFamily(1,12002,false);
    const bool changed=!ages.published;
    observeFamily(1,12250,true);
    completeAt(12251);
    observeFamily(1,12252,false);
    check(bool(ages.published),"New aurora family recovers on the same vertex binding");
    observeFamily(1,12253,false,true);
    check(!ages.published,"An ineligible blend cannot reuse cached aurora between captures");

    observeFamily(3,12500,true,true);
    const bool partial=!ages.groups.back().pending && !ages.published;
    std::printf("Aurora capture guards expired=%d changed=%d partial=%d\n",int(expired),int(changed),int(partial));
    check(expired && changed && partial,"Aurora requires fresh, matching and completely captured batches");
}

static void testSkyEmission(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    const SkyEmission::Identity icecrown{0,0xd6ed76479860b6a7ull,0x35545844u,32,16};
    const SkyEmission::Identity authored{0,0x5f9b4767929f6573ull,0x35545844u,32,16};
    const SkyEmission::Identity missing{0,0xc07782b19c579525ull,21,8,8};
    const unsigned nativeBatch=SkyEmission::auroraBatch(icecrown,authored,12066,168);
    check(nativeBatch!=~0u && SkyEmission::auroraBatch(icecrown,missing,12066,168)==nativeBatch,
          "Icecrown native missing-texture binding preserves the authored aurora batch");
    auto other=missing; ++other.hash;
    check(SkyEmission::auroraBatch(icecrown,other,12066,168)==~0u &&
          SkyEmission::auroraBatch(icecrown,missing,12066,165)==~0u,
          "Unexpected secondary texture and partial aurora geometry are rejected");
    SkyEmission emitter;
    check(emitter.init(dev,{}),"Sky emission initialization");
    const char fixture[]=
        "struct V{float2 uv:TEXCOORD0;float4 position:SV_Position;};"
        "float4 main(V v):SV_Target{clip(v.position.x-4);return float4(.25,.5,.1,.5);}";
    ComPtr<ID3DBlob> code; ComPtr<ID3D11PixelShader> native;
    check(SUCCEEDED(D3DCompile(fixture,sizeof fixture,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&code,nullptr)) &&
          SUCCEEDED(dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&native)),"Native emitter fixture");
    D3D11_BLEND_DESC desc{}; auto &rt=desc.RenderTarget[0];
    rt.BlendEnable=TRUE; rt.SrcBlend=D3D11_BLEND_SRC_ALPHA; rt.DestBlend=D3D11_BLEND_ONE;
    rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD; rt.SrcBlendAlpha=D3D11_BLEND_ZERO; rt.DestBlendAlpha=D3D11_BLEND_ONE;
    rt.RenderTargetWriteMask=7;
    ComPtr<ID3D11BlendState> blend; check(SUCCEEDED(dev->CreateBlendState(&desc,&blend)),"Native emission blend");
    const char starFixture[]=
        "struct V{float2 uv:TEXCOORD0;float4 position:SV_Position;};"
        "float4 main(V v):SV_Target{clip(v.position.x-4);return float4(.25,1,.1,.5);}";
    ComPtr<ID3D11PixelShader> star;
    code.Reset();
    check(SUCCEEDED(D3DCompile(starFixture,sizeof starFixture,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&code,nullptr)) &&
          SUCCEEDED(dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&star)),"Star fixture");
    rt.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
    ComPtr<ID3D11BlendState> over; check(SUCCEEDED(dev->CreateBlendState(&desc,&over)),"Fading star blend");
    for (UINT samples:{1u,4u}) {
        constexpr auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
        Texture color,resolve;
        check(color.create(dev,8,8,fmt,fmt,{samples,0},true) && resolve.create(dev,8,8,fmt,fmt,{1,0},false),"Emitter targets");
        D3D11_TEXTURE2D_DESC stagingDesc{}; resolve.texture->GetDesc(&stagingDesc);
        stagingDesc.BindFlags=0; stagingDesc.Usage=D3D11_USAGE_STAGING; stagingDesc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging; check(SUCCEEDED(dev->CreateTexture2D(&stagingDesc,nullptr,&staging)),"Emitter staging");
        auto capture=[&](float gain,bool hdr,unsigned family=1,unsigned draws=1,float ev=0.f) {
            ctx->ClearState(); const float background[]={.125f,.125f,.125f,.6f}; ctx->ClearRenderTargetView(color.rtv.Get(),background);
            ctx->VSSetShader(renderer.vs.Get(),nullptr,0); ctx->PSSetShader(native.Get(),nullptr,0);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            D3D11_VIEWPORT vp{0,0,8,8,0,1}; ctx->RSSetViewports(1,&vp);
            ctx->OMSetRenderTargets(1,color.rtv.GetAddressOf(),nullptr); ctx->OMSetBlendState(blend.Get(),nullptr,5);
            NorthlightAurora::Style style; style.enabled=true; style.gain=gain; style.intensity=1;
            const DrawCall triangle{3,1,0,0,0,false};
            const bool transformed=emitter.render(dev,ctx,renderer,triangle,style,hdr,family,ev);
            for(unsigned n=1;n<draws;++n)
                check(emitter.render(dev,ctx,renderer,triangle,style,hdr,family,ev),"Overlapping aurora draw");
            check(transformed==((family==1 && gain>0) || hdr),"Native sky emission transfer gate");
            if (!transformed) triangle.submit(ctx);
            ComPtr<ID3D11PixelShader> restored; ComPtr<ID3D11BlendState> restoredBlend; UINT mask=0;
            ctx->PSGetShader(&restored,nullptr,nullptr); ctx->OMGetBlendState(&restoredBlend,nullptr,&mask);
            check(restored==native && restoredBlend==blend && mask==5,"Native sky emission state restoration");
            ctx->ClearState();
            if (samples>1) ctx->ResolveSubresource(resolve.texture.Get(),0,color.texture.Get(),0,fmt);
            else ctx->CopyResource(resolve.texture.Get(),color.texture.Get());
            ctx->CopyResource(staging.Get(),resolve.texture.Get()); D3D11_MAPPED_SUBRESOURCE read{};
            check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Emitter readback");
            auto *left=static_cast<const uint16_t*>(read.pData)+2*4;
            auto *right=static_cast<const uint16_t*>(read.pData)+6*4;
            const float green=DirectX::PackedVector::XMConvertHalfToFloat(right[1]);
            check(DirectX::PackedVector::XMConvertHalfToFloat(left[1])==.125f &&
                  std::abs(DirectX::PackedVector::XMConvertHalfToFloat(right[3])-.6f)<.001f,"Emitter alpha test and scene alpha");
            ctx->Unmap(staging.Get(),0); return green;
        };
        const float baseline=capture(0,false),twilight=capture(1,false),hdr=capture(0,true),lightning=capture(0,true,2);
        const float expected=.125f+.5f*.5f*(samples==4?.5f:1.f);
        std::printf("Sky emission %ux MSAA: native %.4f, twilight %.4f, HDR %.4f\n",samples,baseline,twilight,hdr);
        const float coverage=samples==4?.5f:1.f;
        const float expectedFlash=.125f+.5f*coverage*NorthlightColor::encode(.5f);
        check(std::abs(baseline-expected)<.002f && twilight>baseline+.03f && hdr>baseline &&
              std::abs(lightning-expectedFlash)<.002f,"Native sky, twilight and independent lightning response");
        // Four half-alpha draws equal a pair of full contributions. Compare
        // their resolved sum against the native sky plus linear excess.
        for(float ev:{0.f,1.f}){
            const float pair=capture(0,true,1,4,ev);
            const float linear=1.f+2.f*(.5f*std::exp2(ev)-NorthlightColor::decode(.5f));
            check(std::abs(pair-(.125f+coverage*NorthlightColor::encode(linear)))<.004f,
                  "Additive aurora HDR headroom and legacy expansion");
        }
        // Both actual material blend modes use the native half-alpha fade.
        native.Swap(star);
        const float hot=NorthlightColor::encode(3.f);
        check(std::abs(capture(0,true,SkyEmission::Stars)-(.125f+.5f*coverage*hot))<.003f,
              "Additive star keeps one half-alpha factor");
        blend.Swap(over);
        check(std::abs(capture(0,true,SkyEmission::Stars)-(.125f+.5f*coverage*(hot-.125f)))<.003f,
              "Fading star keeps one half-alpha factor and attenuates the background");
        check(std::abs(capture(0,false,SkyEmission::Stars)-(.125f+.5f*coverage*(1.f-.125f)))<.003f,
              "Fading SDR star keeps its native colour");
        blend.Swap(over);native.Swap(star);
    }
}

static void testNativeGlare(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    PlanetGlare glare; check(glare.init(dev),"Native glare initialization");
    const char anchorSource[]=
        "struct V{float4 position:SV_Position;float4 color:COLOR0;float4 second:COLOR1;float4 uv:TEXCOORD0;};"
        "V main(uint id:SV_VertexID){V v;float2 uv=float2(id&1,(id>>1)&1);uv.y*=.5;"
        "v.position=float4((uv*float2(2,-2)+float2(-1,1))*.08,.999,1);"
        "v.color=1;v.second=0;v.uv=float4(uv,0,1);return v;}";
    ComPtr<ID3DBlob> code; ComPtr<ID3D11VertexShader> anchorVS;
    check(SUCCEEDED(D3DCompile(anchorSource,sizeof anchorSource,nullptr,nullptr,nullptr,"main","vs_5_0",0,0,&code,nullptr)) &&
          SUCCEEDED(dev->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&anchorVS)),"Native planet fixture");
    constexpr auto fmt=DXGI_FORMAT_R8G8B8A8_UNORM;
    constexpr UINT w=128,h=80;
    Texture color; check(color.create(dev,w,h,fmt,fmt,{1,0},true),"Glare image");
    D3D11_TEXTURE2D_DESC desc{}; color.texture->GetDesc(&desc);
    auto z=desc; z.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;
    check(renderer.targets.prepare(dev,desc,fmt,z),"Glare depth");
    std::vector<uint32_t> depth(w*h,0xffffff);
    ctx->UpdateSubresource(renderer.targets.depth.texture.Get(),0,nullptr,depth.data(),w*4,0);
    ctx->ClearState(); ctx->OMSetRenderTargets(1,color.rtv.GetAddressOf(),nullptr);
    ctx->VSSetShader(anchorVS.Get(),nullptr,0); ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    D3D11_VIEWPORT viewport{0,0,float(w),float(h),1,1}; ctx->RSSetViewports(1,&viewport);
    glare.anchor(ctx,{4,1,0,0,0,false},0);
    check(glare.captured==1,"Native clipped planet anchor capture");
    glare.beginFrame();
    withFalsePredicate(dev,ctx,[&]{glare.anchor(ctx,{4,1,0,0,0,false},0);});
    check(!glare.captured && !glare.skyTarget,"A skipped planet cannot reuse the previous glare anchor");
    glare.anchor(ctx,{4,1,0,0,0,false},0);
    check(glare.captured==1,"Unconditional glare capture after a skipped planet");
    D3D11_BUFFER_DESC buffer{}; glare.anchors[0]->GetDesc(&buffer);
    buffer.BindFlags=0; buffer.Usage=D3D11_USAGE_STAGING; buffer.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Buffer> anchorRead; check(SUCCEEDED(dev->CreateBuffer(&buffer,nullptr,&anchorRead)),"Anchor readback");
    ctx->CopyResource(anchorRead.Get(),glare.anchors[0].Get()); D3D11_MAPPED_SUBRESOURCE read{};
    check(SUCCEEDED(ctx->Map(anchorRead.Get(),0,D3D11_MAP_READ,0,&read)),"Anchor map");
    auto *anchor=static_cast<const float*>(read.pData);
    const bool centered=std::abs(anchor[0])<.0001f && std::abs(anchor[1])<.0001f &&
        std::abs(anchor[4]-.08f)<.0001f && std::abs(anchor[9]+.08f)<.0001f && anchor[12]==1;
    ctx->Unmap(anchorRead.Get(),0); check(centered,"Horizon-clipped planet UV extrapolation and native colour linkage");
    const char stormSource[]="struct V{float2 uv:TEXCOORD0;float4 position:SV_Position;};"
        "float4 main(V v):SV_Target{clip(v.position.x-64);return float4(0,0,0,.75);}";
    ComPtr<ID3D11PixelShader> storm;
    check(SUCCEEDED(D3DCompile(stormSource,sizeof stormSource,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&code,nullptr)) &&
          SUCCEEDED(dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&storm)),"Storm fixture");
    D3D11_BLEND_DESC bs{}; auto &rt=bs.RenderTarget[0]; rt.BlendEnable=TRUE; rt.RenderTargetWriteMask=7;
    rt.SrcBlend=D3D11_BLEND_SRC_ALPHA;rt.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
    rt.SrcBlendAlpha=D3D11_BLEND_ZERO;rt.DestBlendAlpha=D3D11_BLEND_ONE;rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
    ComPtr<ID3D11BlendState> blend; check(SUCCEEDED(dev->CreateBlendState(&bs,&blend)),"Native storm blend");
    ctx->VSSetShader(renderer.vs.Get(),nullptr,0); ctx->PSSetShader(storm.Get(),nullptr,0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ctx->OMSetBlendState(blend.Get(),nullptr,~0u);
    glare.skyLayer(dev,ctx,{3,1,0,0,0,false}); check(glare.layered && glare.valid,"Native storm transmission capture");
    const float background[]={.125f,.125f,.125f,.6f}; ctx->ClearRenderTargetView(color.rtv.Get(),background);
    const float tint[2][3]={{1,1,1},{1,1,1}},strength[2]={1,0};
    check(glare.render(ctx,renderer,color.rtv.Get(),tint,strength,nullptr,false),"Late glare draw"); ctx->ClearState();
    desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging; check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Glare staging");
    ctx->CopyResource(staging.Get(),color.texture.Get()); check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Glare readback");
    const auto *row=static_cast<const BYTE*>(read.pData)+h/2*read.RowPitch;
    const UINT clear=row[4*(w/2-7)],cloud=row[4*(w/2+6)]; bool alpha=true;
    for (UINT y=0;y<h;++y) for (UINT x=0;x<w;++x) alpha&=static_cast<const BYTE*>(read.pData)[y*read.RowPitch+4*x+3]==153;
    ctx->Unmap(staging.Get(),0);
    std::printf("Native glare: clear sky %u, storm transmission %u\n",clear,cloud);
    check(clear>cloud+10 && cloud>32 && alpha,"Glare transmission, visible energy and scene alpha");
    // Cover the source, leaving the measured sky pixel to its left untouched.
    auto solarPixel=[&](unsigned columns){
        std::fill(depth.begin(),depth.end(),0xffffff);
        for(unsigned y=0;y<h;++y)for(unsigned x=w/2-5;x<w/2-5+columns;++x)
            depth[y*w+x]=0xffe000; // beyond the normal world depth range
        ctx->UpdateSubresource(renderer.targets.depth.texture.Get(),0,nullptr,depth.data(),w*4,0);
        ctx->ClearRenderTargetView(color.rtv.Get(),background);
        check(glare.render(ctx,renderer,color.rtv.Get(),tint,strength,nullptr,false),"Solar coverage draw");
        ctx->ClearState();ctx->CopyResource(staging.Get(),color.texture.Get());
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Solar coverage readback");
        const unsigned value=static_cast<const BYTE*>(read.pData)[h/2*read.RowPitch+4*(w/2-7)];
        ctx->Unmap(staging.Get(),0);return value;
    };
    const unsigned half=solarPixel(5),hidden=solarPixel(10),restored=solarPixel(0);
    check(hidden==32 && half>hidden && half<clear && restored==clear,"Solar glare follows partial and full disc coverage without history");
    std::printf("Solar glare open %u, partial %u, blocked %u, reopened %u\n",clear,half,hidden,restored);
}
