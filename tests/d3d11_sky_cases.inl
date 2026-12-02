#include "d3d11_sky_emission.h"
#include "d3d11_glare.h"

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
    bind();sky.observe(dev,ctx,renderer,{3,1,0,0,0,false},2,~0u,"fixture",style,projection,inverse);sky.finish(ctx,eye);
    check(sky.flashes.outputCount==1 && NorthlightLocalLights::valid(sky.flashes.output[0]) &&
        (sky.flashes.output[0].flags&NorthlightLocalLights::Flash),"Native angular lightning source and shared cloud-layer placement");
    auto lamp=sky.flashes.output[0];
    LightingFixture receiver(dev,ctx);std::fill_n(receiver.world[18],3,.2f);receiver.world[52][0]=receiver.world[52][1]=1;
    LampConstants lamps;std::copy_n(lamp.position,3,lamps.position[0]);lamps.position[0][3]=lamp.attenuationEnd;
    std::copy_n(lamp.diffuse,3,lamps.colour[0]);lamps.colour[0][3]=NorthlightLocalLightSelection::transport(lamp);
    receiver.clear();check(renderer.render(dev,ctx,receiver.scene.rtv.Get(),receiver.depth.Get(),receiver.screen,receiver.world,
        nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&lamps),"Lightning receiver illumination");
    const int flashed=receiver.pixel(32,32)[1];
    sky.nextFrame();sky.begin(ctx,"fixture");sky.finish(ctx,eye);check(!sky.flashes.outputCount,"Retired lightning has no light tail");
    receiver.world[52][0]=0;receiver.clear();check(renderer.render(dev,ctx,receiver.scene.rtv.Get(),receiver.depth.Get(),receiver.screen,receiver.world),"Retired lightning receiver");
    const int retired=receiver.pixel(32,32)[1];check(flashed>retired+15,"Captured native lightning illuminates world geometry");
    sky.nextFrame();sky.nextUpdate=0;bind();
    const auto family=NorthlightAuroraNative::AssetFamilies[3];std::vector<unsigned> batches;
    for(unsigned i=0;i<family.count;++i) {
        const unsigned batch=NorthlightAuroraNative::AssetFamilyBatches[family.offset+i];batches.push_back(batch);
        sky.observe(dev,ctx,renderer,{3,1,0,0,0,false},1,batch,"fixture",style,projection,inverse);
    }
    check(AngularSky::assetFamily(batches)==3,"Complete native aurora family admission");
    batches.pop_back();check(AngularSky::assetFamily(batches)<0,"Partial aurora family rejection");
    sky.finish(ctx,eye);auto &group=sky.groups.back();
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
    sky.nextFrame();sky.begin(ctx,"another map");sky.finish(ctx,eye);
    check(!sky.published && !sky.flashes.outputCount && sky.groups.empty(),"Angular sky map lifetime");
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
    for (UINT samples:{1u,4u}) {
        constexpr auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
        Texture color,resolve;
        check(color.create(dev,8,8,fmt,fmt,{samples,0},true) && resolve.create(dev,8,8,fmt,fmt,{1,0},false),"Emitter targets");
        D3D11_TEXTURE2D_DESC stagingDesc{}; resolve.texture->GetDesc(&stagingDesc);
        stagingDesc.BindFlags=0; stagingDesc.Usage=D3D11_USAGE_STAGING; stagingDesc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging; check(SUCCEEDED(dev->CreateTexture2D(&stagingDesc,nullptr,&staging)),"Emitter staging");
        auto capture=[&](float gain,bool hdr,unsigned family=1) {
            ctx->ClearState(); const float background[]={.125f,.125f,.125f,.6f}; ctx->ClearRenderTargetView(color.rtv.Get(),background);
            ctx->VSSetShader(renderer.vs.Get(),nullptr,0); ctx->PSSetShader(native.Get(),nullptr,0);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            D3D11_VIEWPORT vp{0,0,8,8,0,1}; ctx->RSSetViewports(1,&vp);
            ctx->OMSetRenderTargets(1,color.rtv.GetAddressOf(),nullptr); ctx->OMSetBlendState(blend.Get(),nullptr,5);
            NorthlightAurora::Style style; style.enabled=true; style.gain=gain; style.intensity=1;
            const DrawCall triangle{3,1,0,0,0,false};
            const bool transformed=emitter.render(dev,ctx,renderer,triangle,style,hdr,family);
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
        check(std::abs(baseline-expected)<.002f && twilight>baseline+.03f && hdr>baseline+.03f && lightning==hdr,
              "Sky emission native baseline, twilight, lightning and HDR response");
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
}
