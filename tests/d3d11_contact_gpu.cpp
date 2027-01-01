#include "d3d11_contact.h"
#include "d3d11_appearance.h"
#include "d3d11_heat_pass.h"
#include "d3d11_constant_ring.h"
#include "effect_registers.h"
#include <cstdio>
#include <stdexcept>
#include <vector>
#include <filesystem>
#include <DirectXPackedVector.h>
#include "d3d11_hdr.h"
#include "d3d11_haze.h"
#include "horizon_haze.h"
#include "underwater_fade.h"
#include "d3d11_spell_fog.h"
#include "SpellFogFixture.h"
#include "d3d11_material_cache.h"
#include "d3d11_water_program.h"
#include "d3d11_puddles.h"
#include "d3d11_water_refraction.h"
#include "d3d11_liquid_surface.h"
#include "d3d11_water_mirror.h"
#include "d3d11_water_ground.h"
#include "d3d11_native_lights.h"
#include "d3d11_particle_lights.h"
#include "d3d11_shadows.h"
#include "d3d11_actor.h"
#include "d3d11_displacement.h"
#include "d3d11_weather.h"
#include "d3d11_native_shadows.h"

using namespace nl11;
static void check(bool valid,const char *message) { if (!valid) throw std::runtime_error(message); }
#define NORTHLIGHT_D3D11_PROBE_UPDATES_TEST 1
#include "d3d11_lighting_cases.inl"
#include "d3d11_particle_readback_cases.inl"
#include "d3d11_point_transmission_case.inl"
#include "d3d11_quest_marker_case.inl"
#include "d3d11_water_contact_cases.inl"
#include "d3d11_water_waves_case.inl"
#include "d3d11_shoreline_cases.inl"
#include "d3d11_underwater_surface_case.inl"
#include "d3d11_displacement_case.inl"
#include "d3d11_sky_cases.inl"
#include "d3d11_flash_readback.inl"
#include "d3d11_direct_flash.inl"
#include "d3d11_probe_updates.inl"
#include "d3d11_native_shadow_case.inl"
static void testGradeReuse(ID3D11Device1 *dev,ID3D11DeviceContext1 *) {
    NorthlightCelestialProfiles::Table table;
    Appearance grade({},&table);
    NorthlightCelestialProfiles::Profile profile{};
    profile.toneStrength=.83f;
    for (unsigned i=0;i<3;++i) profile.grade[i].vibrance=float(i+1)*.18f;
    float weights[4]{};
    auto prepare=[&] {
        const auto limit=GetTickCount64()+15000;
        while (!grade.prepare(dev,profile,{.5f,.5f,0.f},weights)) {
            check(GetTickCount64()<limit,"Timed out waiting for a changed grade");
            Sleep(1);
        }
        check(weights[0]==.5f && weights[1]==.5f && weights[2]==0.f,"Clock weights stay independent");
    };
    prepare();
    const auto day=grade.volumes[0],dusk=grade.volumes[1],night=grade.volumes[2];
    check(day && dusk && night && day.Get()!=dusk.Get(),"Distinct grade volumes");
    profile.grade[1]=profile.grade[0];
    prepare();
    check(grade.volumes[0].Get()==day.Get() && grade.volumes[1].Get()==day.Get() && grade.volumes[2].Get()==night.Get(),
          "Equal grade stops share a view and preserve the other stops");
    profile.grade[0].vibrance=.94f;
    prepare();
    check(grade.volumes[0].Get()!=day.Get() && grade.volumes[1].Get()==day.Get() && grade.volumes[2].Get()==night.Get(),
          "Editing one stop preserves both other views");
}

static void testConstantRing(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx) {
    D3D11_BUFFER_DESC small{}; small.BindFlags=D3D11_BIND_CONSTANT_BUFFER; small.ByteWidth=256*16;
    ComPtr<ID3D11Buffer> constants;
    check(SUCCEEDED(dev->CreateBuffer(&small,nullptr,&constants)),"Create model constants");
    Rows bank{},snapshot{};
    bank.c[17][0]=1; bank.c[21][0]=7;
    updateRows(constants.Get(),&bank,0,sizeof bank);
    const float off[4]={};
    updateRows(constants.Get(),off,17*16,16);
    check(constantRows(constants.Get(),0,28,snapshot) && !snapshot.c[17][0] && snapshot.c[21][0]==7,
          "Partial update removes a torch without altering neighbouring rows");
    check(constantRows(constants.Get(),0,16,snapshot) && !snapshot.c[21][0],"A short binding cannot read an older bank");
    D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
    if (FAILED(dev->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS,&options,sizeof options)) ||
        !options.MapNoOverwriteOnDynamicConstantBuffer || !options.ConstantBufferOffsetting) return;
    D3D11_BUFFER_DESC desc{};
    desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER; desc.ByteWidth=128*1024;
    desc.Usage=D3D11_USAGE_DYNAMIC; desc.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
    ComPtr<ID3D11Buffer> buffer,readback;
    check(SUCCEEDED(dev->CreateBuffer(&desc,nullptr,&buffer)),"Create constant ring");
    const auto write=[&](UINT first,unsigned char value,bool discard) {
        D3D11_MAPPED_SUBRESOURCE map{};
        check(SUCCEEDED(ctx->Map(buffer.Get(),0,discard?D3D11_MAP_WRITE_DISCARD:D3D11_MAP_WRITE_NO_OVERWRITE,0,&map)),
              "Map constant ring");
        ConstantRing::map(buffer.Get(),&map.pData,discard);
        std::memset(static_cast<unsigned char *>(map.pData)+first*16,value,512);
        ConstantRing::unmap(buffer.Get());
        ctx->Unmap(buffer.Get(),0);
    };
    write(0,7,true); write(32,9,false); write(240,11,false);
    const auto ring=ConstantRing::find(buffer.Get());
    std::array<unsigned char,512> data{};
    check(ring && ring->read(32,32,data.data(),data.size()) && data.front()==9 && data.back()==9,"Read bound constant slice");
    check(!ring->read(desc.ByteWidth/16,32,data.data(),data.size()),"Reject constant ring overflow");
    desc.Usage=D3D11_USAGE_STAGING; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ; desc.BindFlags=0;
    check(SUCCEEDED(dev->CreateBuffer(&desc,nullptr,&readback)),"Create ring readback");
    ctx->CopyResource(readback.Get(),buffer.Get());
    D3D11_MAPPED_SUBRESOURCE map{};
    check(SUCCEEDED(ctx->Map(readback.Get(),0,D3D11_MAP_READ,0,&map)),"Read back constant ring");
    const auto *pixels=static_cast<const unsigned char *>(map.pData);
    const bool valid=pixels[0]==7 && pixels[511]==7 && pixels[512]==9 && pixels[1023]==9 &&
                     pixels[3840]==11 && pixels[4351]==11;
    ctx->Unmap(readback.Get(),0);
    check(valid,"Preserve independent and cross-page constant slices");
    write(0,13,true);
    check(ring->read(32,32,data.data(),data.size()) && std::all_of(data.begin(),data.end(),[](auto b){return b==0;}),
          "Discard clears the previous torch on a partially reused page");
    write(32,17,false);
    check(ring->read(32,32,data.data(),data.size()) && data.front()==17 && data.back()==17,
          "Current torch constants survive a same-page update");
    check(!ring->read(256,16,data.data(),data.size()),"Discard previous ring generation");
}

static void testCompositeSampleDarkening(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &contact) {
    constexpr auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
    Texture original,processed,composited,decoded;
    check(original.create(dev,2,2,fmt,fmt,{4,0},true) && processed.create(dev,2,2,fmt,fmt,{1,0},true) &&
          composited.create(dev,2,2,fmt,fmt,{4,0},true) && decoded.create(dev,2,2,fmt,fmt,{1,0},true),"MSAA color fixture targets");
    constexpr char code[]=R"(
        Texture2DMS<float4> Samples : register(t0);
        float4 Source(uint i:SV_SampleIndex):SV_Target {return i==0?float4(.2,.2,.2,.25):float4(.6,.6,.6,1);}
        float4 Read(float4 p:SV_Position):SV_Target {
            int2 xy=int2(p.xy);
            float4 a=Samples.Load(xy,0),b=Samples.Load(xy,1),c=Samples.Load(xy,2),d=Samples.Load(xy,3);
            return float4(a.r,a.a,(a.r+b.r+c.r+d.r)*.25,d.a);
        })";
    auto compile=[&](const char *entry) {
        ComPtr<ID3DBlob> bytecode; ComPtr<ID3D11PixelShader> shader;
        check(SUCCEEDED(D3DCompile(code,sizeof code-1,nullptr,nullptr,nullptr,entry,"ps_5_0",0,0,&bytecode,nullptr)) &&
              SUCCEEDED(dev->CreatePixelShader(bytecode->GetBufferPointer(),bytecode->GetBufferSize(),nullptr,&shader)),"MSAA sample fixture shader");
        return shader;
    };
    const auto source=compile("Source"),read=compile("Read");
    ctx->ClearState();
    const D3D11_VIEWPORT viewport{0,0,2,2,0,1}; ctx->RSSetViewports(1,&viewport);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(contact.vs.Get(),nullptr,0);
    ctx->OMSetRenderTargets(1,original.rtv.GetAddressOf(),nullptr); ctx->PSSetShader(source.Get(),nullptr,0); ctx->Draw(3,0);
    const float darker[]={.25f,.25f,.25f,1}; ctx->ClearRenderTargetView(processed.rtv.Get(),darker);
    ctx->OMSetRenderTargets(1,composited.rtv.GetAddressOf(),nullptr);
    ID3D11ShaderResourceView *inputs[]={original.srv.Get(),processed.srv.Get()}; ctx->PSSetShaderResources(1,2,inputs);
    ctx->PSSetShader(contact.msColor.Get(),nullptr,0); ctx->Draw(3,0);
    ctx->OMSetRenderTargets(1,decoded.rtv.GetAddressOf(),nullptr); ctx->PSSetShaderResources(0,1,composited.srv.GetAddressOf());
    ctx->PSSetShader(read.Get(),nullptr,0); ctx->Draw(3,0); ctx->OMSetRenderTargets(0,nullptr,nullptr);
    D3D11_TEXTURE2D_DESC desc{}; decoded.texture->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING; desc.BindFlags=0; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging; check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"MSAA sample readback");
    ctx->CopyResource(staging.Get(),decoded.texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"Map MSAA samples");
    const auto *pixels=static_cast<const uint16_t *>(mapped.pData);
    using DirectX::PackedVector::XMConvertHalfToFloat;
    const float edge=XMConvertHalfToFloat(pixels[0]),alpha=XMConvertHalfToFloat(pixels[1]);
    const float average=XMConvertHalfToFloat(pixels[2]),opaque=XMConvertHalfToFloat(pixels[3]);
    ctx->Unmap(staging.Get(),0);ctx->ClearState();
    printf("4x MSAA dark edge sample %.4f, resolved color %.4f, native alpha %.2f/%.2f\n",edge,average,alpha,opaque);
    check(std::abs(edge-.1f)<.002f && std::abs(average-.25f)<.002f && alpha==.25f && opaque==1,
          "Darkening preserves positive edge coverage, resolved color and individual alpha");
}
static void testContactColorChain(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,UINT samples) {
    Contact contact;
    check(contact.init(dev),"Color chain initialization");
    LightingFixture fixture(dev,ctx,64,64,samples);
    constexpr UINT n=LightingFixture::size;
    constexpr auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
    const UINT rowBytes=n*samples*4;
    constexpr char code[]=R"(
        Texture2DMS<float4> Samples : register(t0);
        float4 Source(float4 p:SV_Position,uint sample:SV_SampleIndex,out float depth:SV_Depth):SV_Target {
            depth=p.x<32 ? .985 : .993;
            return float4(.15 + p.x / 256, .25 + p.y / 256, .1 + sample * .15, .3 + sample * .2);
        }
        float4 Read(float4 p:SV_Position):SV_Target {
            uint x=(uint)p.x;
            return Samples.Load(int2(x / 4,(uint)p.y), x % 4);
        })";
    auto compile=[&](const char *entry) {
        ComPtr<ID3DBlob> bytecode;
        ComPtr<ID3D11PixelShader> shader;
        check(SUCCEEDED(D3DCompile(code,sizeof code-1,nullptr,nullptr,nullptr,entry,"ps_5_0",0,0,&bytecode,nullptr)) &&
              SUCCEEDED(dev->CreatePixelShader(bytecode->GetBufferPointer(),bytecode->GetBufferSize(),nullptr,&shader)),
              "Color chain fixture shader");
        return shader;
    };
    const auto source=compile("Source"),read=compile("Read");

    Texture decoded;
    if (samples>1)
        check(decoded.create(dev,n*samples,n,format,format,{1,0},true),"Color chain sample decode target");
    D3D11_TEXTURE2D_DESC desc{};
    (samples>1?decoded.texture:fixture.scene.texture)->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING;
    desc.BindFlags=0;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Color chain readback");

    D3D11_TEXTURE3D_DESC lutDesc{2,2,2,1,format,D3D11_USAGE_IMMUTABLE,D3D11_BIND_SHADER_RESOURCE,0,0};
    using Color=std::array<uint8_t,4>;
    const Color colors[]={{255,0,0,255},{255,0,255,255},{255,255,0,255},{255,255,255,255},
                          {0,0,0,255},{0,0,255,255},{0,255,0,255},{0,255,255,255}};
    const D3D11_SUBRESOURCE_DATA lutData{colors,2*sizeof(Color),4*sizeof(Color)};
    ComPtr<ID3D11Texture3D> lut;
    ComPtr<ID3D11ShaderResourceView> luts[3];
    check(SUCCEEDED(dev->CreateTexture3D(&lutDesc,&lutData,&lut)) &&
          SUCCEEDED(dev->CreateShaderResourceView(lut.Get(),nullptr,&luts[0])),"Color chain grading LUT");
    luts[1]=luts[2]=luts[0];
    const float weights[]={1,0,0,0};
    NorthlightEffectRegisters::contactRows({n,n,1,1,.1f,100,0,1},.4f,0,2,fixture.screen);
    fixture.world[34][0]=1;
    fixture.world[34][3]=4;
    fixture.world[57][2]=.1f;
    auto draw=[&](ID3D11RenderTargetView *rtv,ID3D11PixelShader *shader,UINT width,ID3D11DepthStencilView *depth=nullptr) {
        D3D11_VIEWPORT viewport{0,0,float(width),float(n),0,1};
        ctx->RSSetViewports(1,&viewport);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(contact.vs.Get(),nullptr,0);
        ctx->OMSetRenderTargets(1,&rtv,depth);
        ctx->PSSetShader(shader,nullptr,0);
        ctx->Draw(3,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    };
    auto render=[&](bool direct,bool world,bool grade,bool witness,unsigned copies) {
        ctx->ClearState();
        ctx->ClearDepthStencilView(fixture.depth.Get(),D3D11_CLEAR_DEPTH,1,0);
        draw(fixture.scene.rtv.Get(),source.Get(),n,fixture.depth.Get());
        fixture.world[195][1]=witness?1.f:0.f;
        contact.reuseMSAAColor=direct;
        check(contact.render(dev,ctx,fixture.scene.rtv.Get(),fixture.depth.Get(),fixture.screen,
                             world?fixture.world:nullptr,grade?luts:nullptr,grade?weights:nullptr),
              "Color chain render");
        check(contact.intermediateColorCopies==copies,"Color chain intermediate copy count");
        auto *output=fixture.scene.texture.Get();
        if (samples>1) {
            ctx->PSSetShaderResources(0,1,fixture.scene.srv.GetAddressOf());
            draw(decoded.rtv.Get(),read.Get(),n*samples);
            output=decoded.texture.Get();
        }
        ctx->ClearState();
        ctx->CopyResource(staging.Get(),output);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"Read color chain samples");
        std::vector<uint8_t> bytes(rowBytes*n);
        auto *pixels=static_cast<const uint8_t *>(mapped.pData);
        for (UINT y=0;y<n;++y)
            std::memcpy(bytes.data()+y*rowBytes,pixels+y*mapped.RowPitch,rowBytes);
        ctx->Unmap(staging.Get(),0);
        return bytes;
    };
    auto compare=[&](bool world,bool grade,bool witness=false) {
        const unsigned before=unsigned(world)+unsigned(grade);
        const unsigned after=samples==1?before:unsigned(witness);
        const auto legacy=render(false,world,grade,witness,before);
        check(legacy==render(true,world,grade,witness,after),"Color chain differs at native sample level");
        return legacy;
    };
    // AO off must preserve every sample without allocating either half-size
    // target. Refuse the new shader and compare against the original clear.
    fixture.screen[1][2]=0;
    fixture.screen[2][0]=NorthlightEffectRegisters::ContactBloom;
    const auto neutral=compare(false,false);
    check(contact.compositeNeutral.shader && contact.compositeNeutral.ambient<0 &&
          !contact.targets.raw.texture && !contact.targets.blurred.texture,"Neutral contact target demand");
    contact.compositeNeutral=Pass{};
    contact.neutralUnavailable=true;
    check(neutral==compare(false,false) && contact.targets.blurred.texture,"Neutral contact fallback parity");
    contact.neutralUnavailable=false;
    fixture.screen[1][2]=.4f;
    fixture.screen[2][0]=0;
    const auto contactOnly=compare(false,false);
    fixture.screen[1][2]=0;
    fixture.screen[2][0]=NorthlightEffectRegisters::ContactBloom;
    check(neutral==compare(false,false),"Neutral contact after a filtered frame");
    fixture.screen[1][2]=.4f;
    fixture.screen[2][0]=0;
    check(contactOnly==compare(false,false),"Re-enabled contact after a neutral frame");
    const auto worldOnly=compare(true,false);
    const auto graded=compare(true,true);
    check(contactOnly!=worldOnly,"World haze must visibly affect the fixture");
    check(graded!=worldOnly,"Grading must visibly affect the fixture");
    compare(false,true);
    if (samples>1) {
        compare(true,true,true);
        check(graded[3]<graded[7] && graded[7]<graded[11] && graded[11]<graded[15],
              "Color chain sample alpha must exercise all four sample values");
    }
    printf("Color chain %ux MSAA: %u native RGBA samples match byte for byte, full-chain copies 2 -> %u\n",
           samples,n*n*samples,samples==1?2:0);
}
static void testLocalLampFog(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &contact) {
    LightingFixture f(dev,ctx);
    Texture field;
    constexpr auto fmt=DXGI_FORMAT_R32G32B32A32_FLOAT;
    check(field.create(dev,1,1,fmt,fmt,{1,0},true),"Lamp fog field");
    const float clear[]={0,0,0,0}; ctx->ClearRenderTargetView(field.rtv.Get(),clear);
    f.world[15][2]=12;
    f.world[21][0]=1; f.world[21][3]=128;
    f.world[52][0]=1;
    f.world[58][0]=.5f; f.world[58][1]=1; f.world[58][2]=.25f; f.world[58][3]=.5f;
    LampConstants lamps;
    lamps.position[0][2]=6; lamps.position[0][3]=3;
    lamps.colour[0][0]=2;
    auto render=[&](float extinction,float distance) {
        lamps.fogExtinction[0]=extinction;
        ctx->ClearDepthStencilView(f.depth.Get(),D3D11_CLEAR_DEPTH,(100.f-10.f/distance)/99.9f,0);
        f.clear();
        check(contact.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,
              nullptr,nullptr,nullptr,field.srv.Get(),&lamps),"World lamp volume composite");
        check(contact.lampFogRendered==(extinction>0),"World lamp volume demand follows extinction");
        return f.pixel(32,32);
    };
    const auto dry=render(0,12),lit=render(.8f,12),blocked=render(.8f,2);
    printf("Local lamp fog red: clear %d, scattered %d, occluded %d\n",dry[0],lit[0],blocked[0]);
    check(lit[0]>dry[0]+25 && lit[1]==dry[1] && lit[2]==dry[2] && blocked==dry,
          "Local fog scatters only the lamp hue and stops at the native receiver depth");
}
static void testHorizonFogComposite(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &contact) {
    LightingFixture f(dev,ctx);
    constexpr UINT n=LightingFixture::size,half=n/2;
    constexpr auto rgba=DXGI_FORMAT_R32G32B32A32_FLOAT,red=DXGI_FORMAT_R32_FLOAT;
    Texture scene,depth,medium;
    check(scene.create(dev,n,n,rgba,rgba,{1,0},true) && depth.create(dev,n,n,red,red,{1,0},false) &&
          medium.create(dev,half,half,rgba,rgba,{1,0},false),"Horizon composite inputs");
    const float color[]={0,0,0,.6f};
    ctx->ClearRenderTargetView(scene.rtv.Get(),color);
    std::vector<float> depths(n*n);
    std::vector<std::array<float,4>> fog(half*half);
    // The thin sky opening at x=40 has no far-depth representative in its four nearest cells.
    for (UINT y=0;y<n;++y) for (UINT x=0;x<n;++x)
        depths[y*n+x]=(x==40 || x>=43)?1.f:.4f;
    for (UINT y=0;y<half;++y) for (UINT x=0;x<half;++x)
        fog[y*half+x]=depths[(2*y+1)*n+2*x+1]==1?std::array<float,4>{0,0,.25f,0}:
                                                    std::array<float,4>{0,.25f,0,0};
    ctx->UpdateSubresource(depth.texture.Get(),0,nullptr,depths.data(),n*sizeof(float),0);
    ctx->UpdateSubresource(medium.texture.Get(),0,nullptr,fog.data(),half*sizeof(fog[0]),0);
    f.world[34][0]=1;f.world[34][3]=4; // red distant haze, behind the opaque scattering layer
    ctx->ClearState();
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(contact.vs.Get(),nullptr,0);
    ctx->PSSetConstantBuffers(0,1,contact.constants.GetAddressOf());
    ID3D11SamplerState *samplers[D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT];
    std::fill_n(samplers,D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT,contact.point.Get());
    ctx->PSSetSamplers(0,D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT,samplers);
    ctx->PSSetShaderResources(16,1,medium.srv.GetAddressOf());
    auto draw=[&](bool localFog) {
        f.world[21][0]=localFog?1.f:0.f;
        ctx->UpdateSubresource(contact.constants.Get(),0,nullptr,f.world,0,0);
        contact.horizon.draw(ctx,f.scene.rtv.Get(),n,n,scene.srv.Get(),depth.srv.Get(),nullptr);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    };
    draw(false);
    const auto bareHaze=f.pixel(43,32);
    draw(true);
    const auto nearPixel=f.pixel(42,32),farPixel=f.pixel(43,32),opening=f.pixel(40,32);
    printf("Horizon composite: clear sky red %d, fogged sky blue %d, foreground green %d, sky opening blue %d\n",
           bareHaze[0],farPixel[2],nearPixel[1],opening[2]);
    check(bareHaze[0]>220 && bareHaze[1]==0 && bareHaze[2]==0 &&
          nearPixel[0]==0 && nearPixel[1]>130 && nearPixel[2]==0 && farPixel[0]==0 && farPixel[1]==0 && farPixel[2]>130 &&
          opening==farPixel,"Haze behind local fog and depth-aware sampling at the skyline");

    RegionalHaze regional;
    NorthlightUnderwater::Fade submersion;
    NorthlightCelestialProfiles::Profile profile;
    profile.fogTint[0][0]=.2f;profile.fogTintStrength[0]=1;
    profile.fogBrightness[2]=.35f;
    NorthlightWmoContext::Lighting sky;
    sky.dayFraction=.65f; std::fill_n(sky.direct,3,1.f);
    auto ground=std::make_unique<NorthlightRegionalFog::Field>();
    ground->originX=ground->originY=-256;
    for (auto &t:ground->texels) t.height=1;
    f.world[25][0]=-.01f;f.world[25][1]=f.world[25][2]=f.world[25][3]=1;
    std::fill_n(f.world[26],3,.4f);
    // A horizontal view across ground at z=0. The shader receives the actual CPU frame constants.
    f.world[4][1]=0;f.world[4][2]=1;f.world[5][1]=1;f.world[5][2]=0;
    auto drawRegional=[&](unsigned time,bool authored=false,bool underwater=false) {
        submersion.update("Kalimdor",true,underwater,time);
        regional.upload(f.world,{},profile,&sky,"Kalimdor",ground.get(),nullptr,authored,true,false,submersion.scale(),time);
        draw(false);
        return f.pixel(43,31);
    };
    f.world[6][2]=0;
    const auto low=drawRegional(1000);
    printf("Regional daylight: RGB %d/%d/%d, edge %.4f, solar lobe %.4f/%.4f\n",
           low[0],low[1],low[2],f.world[64][3],f.world[67][2],f.world[67][3]);
    check(f.world[64][3]==0 && std::hypot(f.world[67][2],f.world[67][3])>.01f &&
          low[0]+10<low[1] && std::abs(low[1]-low[2])<=2,"Regional daylight uses the solar disc and the daylight fog tint");
    f.world[6][2]=60;
    const auto elevated=drawRegional(4000);
    check(f.world[64][3]<-.05f && elevated[1]+5<low[1],"Ground below the camera lowers the visible haze band");
    drawRegional(4250,false,true);drawRegional(4500,false,true);
    check(f.world[67][2]==0 && f.world[67][3]==0,"Submersion fades the directional haze");
    const auto authored=drawRegional(5000,true);
    check(authored==std::array<int,3>{0,0,0},"Authored fog owns its horizon");
    sky.dayFraction=0;
    const auto night=drawRegional(8000);
    check(f.world[67][2]==0 && f.world[67][3]==0 && night[1]+15<elevated[1] && night[0]==night[1],
          "Night applies the night profile and a set sun contributes no directional lobe");
    printf("Regional haze: low green %d, elevated %d, night %d, authored %d\n",low[1],elevated[1],night[1],authored[1]);

    // One surface crosses the near/far viewport seam. The upper sky and
    // foreground must keep their input colour even with the ridge bank set.
    const float gray[]={.5f,.5f,.5f,.6f},fogColor[]={.45f,.45f,.45f};
    const float basis[]={1,0,0,0, 0,0,1,0, 0,1,0,0, 0,0,400,1};
    const float moon[]={-1,0,0};
    NorthlightEffectRegisters::cameraRows({n,n,1,1,.1f,1300,0,.94f},basis,f.world);
    f.world[25][0]=-.002f; f.world[25][1]=1.2f; f.world[25][2]=1; f.world[25][3]=1;
    check(NorthlightHorizonHaze::ridgeRows(f.world+84,f.world,fogColor,fogColor,1,0,1,1,moon,0,moon,1),
          "Distant terrain constants");
    ctx->ClearRenderTargetView(scene.rtv.Get(),gray);
    for (UINT y=0;y<n;++y) for (UINT x=0;x<n;++x)
        depths[y*n+x]=x<12?.4f:x<24?.94f:x<36?1022.f/1024:x<48?1022.6f/1024:1.f;
    ctx->UpdateSubresource(depth.texture.Get(),0,nullptr,depths.data(),n*sizeof(float),0);
    draw(false);
    const auto land=f.pixel(18,32),seam=f.pixel(30,32),ridge=f.pixel(42,32),rim=f.pixel(54,32);
    check(f.pixel(6,32)==f.pixel(54,6) && std::abs(f.pixel(6,32)[0]-128)<=1,
          "Foreground and high stars retain their native colour");
    check(land==seam && land[0]<120 && ridge[0]>land[0]+12 && rim[0]>130,
          "Continuous WDL seam, shaded ridge and narrow horizon glow");
    printf("Ridge red at terrain, seam, mountain and sky rim: %d %d %d %d\n",land[0],seam[0],ridge[0],rim[0]);
    ctx->ClearState();
}

// Magnify the edge of a player caster by eight samples per map texel.
// Run the actual SM5 passes with the same registers as the world renderer.
static void testActorPenumbra(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &contact) {
    constexpr unsigned W=257,N=1024;
    constexpr auto fmt=DXGI_FORMAT_R32_FLOAT,rgba=DXGI_FORMAT_R32G32B32A32_FLOAT;
    Texture depth,normals,actor,tiles,output;
    check(depth.create(dev,2*W,2,fmt,fmt,{1,0},false) && normals.create(dev,1,1,rgba,rgba,{1,0},false) &&
          actor.create(dev,N,N,fmt,fmt,{1,0},false) && tiles.create(dev,1,1,fmt,fmt,{1,0},false) &&
          output.create(dev,W,1,fmt,fmt,{1,0},true),"Actor PCSS fixture textures");
    ctx->ClearState();
    D3D11_TEXTURE2D_DESC desc{};
    output.texture->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Actor PCSS readback");
    float c[256][4]{};
    c[0][0]=.5f/W;c[0][1]=.5f;c[0][2]=.2f;c[0][3]=1000;
    c[1][0]=20.f*N*8/(12*W);c[1][1]=c[1][2]=c[2][0]=1;
    for(unsigned i=0;i<4;++i)c[3+i][i]=1;
    c[16][2]=1;c[24][0]=.00025f;c[33][0]=2*W;c[33][1]=2;c[33][2]=W;c[33][3]=1;
    c[35][0]=1.f/200;c[68][0]=c[69][1]=1.f/12;c[70][2]=1.f/200;c[71][2]=.5f;c[71][3]=1;
    c[72][0]=1;c[72][1]=1.f/N;c[72][2]=12;
    const float normal[]={0,0,1,1};
    std::vector<float> z(4*W,(1000.f-.2f*1000.f/20.f)/(1000.f-.2f)),map(N*N,1.f);
    ctx->UpdateSubresource(depth.texture.Get(),0,nullptr,z.data(),2*W*sizeof(float),0);
    ctx->UpdateSubresource(normals.texture.Get(),0,nullptr,normal,sizeof normal,0);
    using Scanline=std::array<float,W>;
    const auto sample=[&](float blocker,bool soft,float softness,const Pass *variant=nullptr) {
        for(unsigned y=0;y<N;++y)std::fill_n(map.data()+y*N,N/2,blocker);
        ctx->UpdateSubresource(actor.texture.Get(),0,nullptr,map.data(),N*sizeof(float),0);
        ctx->UpdateSubresource(tiles.texture.Get(),0,nullptr,&blocker,sizeof(float),0);
        c[115][0]=c[115][2]=1;c[115][1]=softness;c[115][3]=soft?2.f:1.f;
        ctx->UpdateSubresource(contact.constants.Get(),0,nullptr,c,0,0);
        ctx->PSSetConstantBuffers(0,1,contact.constants.GetAddressOf());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(contact.vs.Get(),nullptr,0);
        ID3D11SamplerState *samplers[16];std::fill_n(samplers,16,contact.point.Get());ctx->PSSetSamplers(0,16,samplers);
        ID3D11ShaderResourceView *maps[]={nullptr,nullptr,normals.srv.Get(),actor.srv.Get(),tiles.srv.Get()};
        const auto &filter=variant?*variant:contact.selectActorFilter(c[115]);
        filter.draw(ctx,output.rtv.Get(),W,1,nullptr,depth.srv.Get(),nullptr,nullptr,maps);
        ctx->ClearState();
        ctx->CopyResource(staging.Get(),output.texture.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"Read actor PCSS edge");
        Scanline pixels{};
        if (desc.Format==DXGI_FORMAT_R16_FLOAT) {
            const auto *half=static_cast<const uint16_t*>(mapped.pData);
            for (unsigned i=0;i<W;++i) pixels[i]=DirectX::PackedVector::XMConvertHalfToFloat(half[i]);
        } else std::memcpy(pixels.data(),mapped.pData,sizeof pixels);
        ctx->Unmap(staging.Get(),0);
        check(pixels.front()==0 && pixels.back()==1,"Actor PCSS retains umbra and fully lit receiver");
        for(unsigned i=1;i<W;++i)check(pixels[i]>=pixels[i-1]-.001f,"Actor PCSS has no halo");
        return pixels;
    };
    check(&contact.selectActorFilter(c[115])==&contact.actorShadow,"An unset shadow bank keeps legacy softness");
    const auto hard=sample(.57f,false,.5f);
    check(&contact.selectActorFilter(c[115])==&contact.actorUniform,"Disabled PCSS uses the uniform filter");
    const auto width=[](const auto &pixels){
        return int(std::count_if(pixels.begin(),pixels.end(),[](float v){return v>.1f && v<.9f;}));
    };
    const int close=width(sample(.598f,true,.5f)),middle=width(sample(.58f,true,.5f)),wide=width(sample(.57f,true,.5f));
    std::printf("SM5 actor PCSS 10-90%% widths in samples: hard %d contact %d middle %d wide %d\n",width(hard),close,middle,wide);
    check(hard==sample(.57f,true,0) && width(hard)==close && close>=6 && close<=8,"Zero softness and contact retain sharp character detail");
    check(&contact.selectActorFilter(c[115])==&contact.actorUniform,"Zero softness skips the wider tile search");
    check(close<middle && middle<wide && wide==width(sample(.51f,true,.5f)),"Actor PCSS widens with separation and stops at the limit");
    check(width(sample(.58f,true,.25f))<middle,"Softness scales the penumbra");

    // Also compare the two shader binaries independently at the runtime visibility precision.
    desc.Format=DXGI_FORMAT_R16_FLOAT;
    check(output.create(dev,W,1,desc.Format,desc.Format,{1,0},true) &&
          SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Actor R16 visibility target");
    const auto uniform=sample(.57f,false,.5f,&contact.actorUniform);
    check(uniform==sample(.57f,true,0,&contact.actorShadow),"Both zero-softness variants agree in R16 visibility");
}

static void testFogActorTileGuard(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &contact) {
    constexpr auto format=DXGI_FORMAT_R32_FLOAT;
    constexpr int fine=1024,tiles=64;
    Texture depth;
    check(depth.create(dev,fine,fine,format,format,{1,0},false),"Fog actor fixture depth");
    std::vector<float> pixels(fine*fine,1);
    for (int y=0;y<fine;y+=47) for (int x=0;x<fine;x+=39)
        pixels[y*fine+x]=float((x*13+y*7)%1024)/1024;
    ctx->ClearState();
    ctx->UpdateSubresource(depth.texture.Get(),0,nullptr,pixels.data(),fine*sizeof(float),0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(contact.vs.Get(),nullptr,0);
    check(contact.buildFogActorTiles(dev,ctx,0,depth.srv.Get()),"Fog actor guard tiles");
    const auto &guard=contact.fogActorTiles[0].guard;
    ctx->ClearState();
    D3D11_TEXTURE2D_DESC desc{};
    guard.texture->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING; desc.BindFlags=0; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Fog actor guard readback");
    ctx->CopyResource(staging.Get(),guard.texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"Read fog actor guard tiles");
    unsigned wrong=0;
    for (int y=0;y<tiles;++y) for (int x=0;x<tiles;++x) {
        float expected=1;
        for (int sy=std::max(0,16*y-8);sy<std::min(fine,16*y+24);++sy)
            for (int sx=std::max(0,16*x-8);sx<std::min(fine,16*x+24);++sx)
                expected=std::min(expected,pixels[sy*fine+sx]);
        const auto *actual=reinterpret_cast<const float *>(static_cast<const char *>(mapped.pData)+mapped.RowPitch*y);
        wrong+=expected!=actual[x];
    }
    ctx->Unmap(staging.Get(),0);
    printf("Fog actor guard: %u incorrect minima in %u tiles\n",wrong,tiles*tiles);
    check(!wrong,"Every fog actor tile conservatively includes its eight-texel guard");
}

static void testFogHistory(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &contact) {
    using DirectX::PackedVector::XMConvertFloatToHalf;
    using DirectX::PackedVector::XMConvertHalfToFloat;
    constexpr auto fogFormat=DXGI_FORMAT_R16G16B16A16_FLOAT,depthFormat=DXGI_FORMAT_R32_FLOAT;
    Texture fog,depth,filtered;
    check(contact.fogTemporal.shader && fog.create(dev,3,3,fogFormat,fogFormat,{1,0},true) &&
          depth.create(dev,7,7,depthFormat,depthFormat,{1,0},true),"Fog history fixture targets");
    D3D11_TEXTURE2D_DESC desc{};
    fog.texture->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING; desc.BindFlags=0; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Fog history readback");
    check(contact.fogSpatial.shader && filtered.create(dev,3,3,fogFormat,fogFormat,{1,0},true),"Fog edge filter target");
    using Pixels=std::array<std::array<uint16_t,4>,9>;
    auto readback=[&](const Texture &image) {
        ctx->CopyResource(staging.Get(),image.texture.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"Read fog pixels");
        Pixels pixels{};
        for (unsigned y=0;y<3;++y)
            std::memcpy(pixels.data()+3*y,static_cast<const char *>(mapped.pData)+mapped.RowPitch*y,3*sizeof pixels[0]);
        ctx->Unmap(staging.Get(),0);
        return pixels;
    };
    float rows[256][4]{};
    constexpr float identity[]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    NorthlightEffectRegisters::cameraRows({7,7,1,1,.1f,100,0,1},identity,rows);
    rows[21][0]=1;
    FogHistory history;
    ctx->ClearState();
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(contact.vs.Get(),nullptr,0);
    ctx->PSSetConstantBuffers(0,1,contact.constants.GetAddressOf());
    ctx->PSSetSamplers(1,1,contact.point.GetAddressOf());
    ctx->PSSetSamplers(9,1,contact.point.GetAddressOf());
    bool comparedFilter=false;
    unsigned historyFrames=0;
    auto draw=[&](const char *scene,float deviceDepth,bool seed,bool reuse,float red,float alpha,bool asymmetric=false) {
        Pixels values;
        constexpr float priorColumns[]={.4f,.6f,.85f};
        for (unsigned i=0;i<9;++i) {
            const float light=seed?(asymmetric?priorColumns[i%3]:.7f):i==4?.3f:.55f;
            std::fill_n(values[i].begin(),3,XMConvertFloatToHalf(light));
            values[i][3]=XMConvertFloatToHalf(seed?.6f:i==4?.8f:.5f);
        }
        ctx->UpdateSubresource(fog.texture.Get(),0,nullptr,values.data(),3*sizeof values[0],0);
        const float clear[]={deviceDepth,0,0,0};
        ctx->ClearRenderTargetView(depth.rtv.Get(),clear);
        const auto &resolved=history.resolve(dev,ctx,contact.fogTemporal,contact.constants.Get(),contact.point.Get(),
                                             contact.linear.Get(),fog,depth.srv.Get(),3,3,rows,scene,false);
        check((&resolved!=&fog)==reuse,"Fog history admission");
        ++historyFrames;
        const auto &prior=history.frames[history.next];
        check(bool(prior.fog.texture)==(historyFrames>1) && bool(prior.distance.texture)==(historyFrames>1),
              "Allocate each fog history slot on its first write");
        history.endFrame();
        const auto historyPixels=readback(resolved);
        const float r=XMConvertHalfToFloat(historyPixels[4][0]),a=XMConvertHalfToFloat(historyPixels[4][3]);
        printf("Fog history RGB %.4f, transmission %.4f\n",r,a);
        check(std::abs(r-red)<.002f && std::abs(a-alpha)<.002f,"Fog history clamps scattering and validates previous receiver depth");
        if (reuse && !comparedFilter) {
            check(readback(fog)==values,"Temporal resolve leaves the raw fog texture intact");
            Texture copied,scratch;
            check(copied.create(dev,3,3,fogFormat,fogFormat,{1,0},false) &&
                  scratch.create(dev,3,3,fogFormat,fogFormat,{1,0},true),"Fog filter comparison targets");
            ctx->CopyResource(copied.texture.Get(),resolved.texture.Get());
            auto blur=[&](const Texture &input) {
                rows[34][0]=2; rows[34][1]=0;
                ctx->UpdateSubresource(contact.constants.Get(),0,nullptr,rows,0,0);
                contact.fogSpatial.draw(ctx,scratch.rtv.Get(),3,3,input.srv.Get(),depth.srv.Get(),nullptr);
                rows[34][0]=0; rows[34][1]=2;
                ctx->UpdateSubresource(contact.constants.Get(),0,nullptr,rows,0,0);
                contact.fogSpatial.draw(ctx,filtered.rtv.Get(),3,3,scratch.srv.Get(),depth.srv.Get(),nullptr);
                ctx->OMSetRenderTargets(0,nullptr,nullptr);
                return readback(filtered);
            };
            const auto withCopy=blur(copied),direct=blur(resolved);
            rows[34][1]=0;
            check(direct==withCopy && direct!=historyPixels && readback(resolved)==historyPixels,
                  "Direct fog filtering matches the copy path and preserves temporal history");
            comparedFilter=true;
            puts("Direct fog filtering matches all 36 FP16 values and preserves history");
        }
    };
    draw("Azeroth",.6f,true,false,.7f,.6f);
    draw("Azeroth",.6f,false,true,.5125f,.63f);
    draw("Azeroth",.82f,false,true,.3f,.8f);
    draw("Azeroth",1,false,true,.3f,.8f);
    draw("Kalimdor",.6f,true,false,.7f,.6f);
    rows[6][0]=80;
    draw("Kalimdor",.6f,false,false,.3f,.8f);
    history.endFrame();
    draw("Kalimdor",.6f,false,false,.3f,.8f);
    constexpr float angle=.35f;
    const float cosYaw=std::cos(angle),sinYaw=std::sin(angle);
    const float yaw[]={cosYaw,0,-sinYaw,0,0,1,0,0,sinYaw,0,cosYaw,0,0,0,0,1};
    std::memcpy(rows[3],yaw,sizeof yaw);
    draw("Northrend",.6f,true,false,.6f,.6f,true);
    std::memcpy(rows[3],identity,sizeof identity);
    const float rayX=-1.f/7;
    const float uv=.5f+.5f*(rayX*cosYaw-sinYaw)/(rayX*sinYaw+cosYaw);
    const float reprojected=.4f+.2f*(3*uv-.5f);
    draw("Northrend",.6f,false,true,.3f+.85f*(reprojected-.3f),.63f);
    uint16_t beam[9][4]{};
    for (unsigned i=0;i<9;++i) beam[i][3]=XMConvertFloatToHalf(1);
    beam[4][0]=XMConvertFloatToHalf(1); beam[4][3]=XMConvertFloatToHalf(.4f);
    ctx->UpdateSubresource(fog.texture.Get(),0,nullptr,beam,3*sizeof beam[0],0);
    rows[34][0]=2;
    ctx->UpdateSubresource(contact.constants.Get(),0,nullptr,rows,0,0);
    for (bool edge:{false,true}) {
        float opaque[7][7];
        for (auto &row:opaque) for (unsigned x=0;x<7;++x) row[x]=edge && x!=3?1.f:.6f;
        ctx->UpdateSubresource(depth.texture.Get(),0,nullptr,opaque,sizeof opaque[0],0);
        contact.fogSpatial.draw(ctx,filtered.rtv.Get(),3,3,fog.srv.Get(),depth.srv.Get(),nullptr);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        const auto pixels=readback(filtered);
        const float red=XMConvertHalfToFloat(pixels[4][0]),alpha=XMConvertHalfToFloat(pixels[4][3]);
        printf("Fog spatial filter %s: scatter %.4f, transmission %.4f\n",edge?"depth edge":"same depth",red,alpha);
        check(std::abs(red-(edge?1.f:.375f))<.002f && std::abs(alpha-(edge?.4f:.775f))<.002f,
              "Fog blur softens beams within their surface and preserves foreground silhouettes");
    }
    ctx->ClearState();
}
static void testFogDirections(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &contact,UINT w,UINT h,bool benchmark=false) {
    using DirectX::PackedVector::XMConvertFloatToHalf;
    constexpr auto format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    const UINT hw=std::max(1u,w/2),hh=std::max(1u,h/2);
    check(contact.fogSpatial.shader && contact.fogHorizontal.shader && contact.fogVertical.shader,"Fog blur shaders");
    Texture input,depth,scratch,reference,specialized;
    check(input.create(dev,hw,hh,format,format,{1,0},false) &&
          depth.create(dev,w,h,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},false) &&
          scratch.create(dev,hw,hh,format,format,{1,0},true) &&
          reference.create(dev,hw,hh,format,format,{1,0},true) &&
          specialized.create(dev,hw,hh,format,format,{1,0},true),"Fog blur textures");
    using Pixel=std::array<uint16_t,4>;
    std::vector<Pixel> fog(hw*hh);
    std::vector<float> z(w*h);
    uint32_t seed=123456789;
    auto next=[&] {
        seed=1664525u*seed+1013904223u;
        return float(seed>>16)/65535.f;
    };
    for (auto &p:fog)
        p={XMConvertFloatToHalf(4*next()),XMConvertFloatToHalf(next()),
           XMConvertFloatToHalf(.0001f*next()),XMConvertFloatToHalf(next())};
    for (UINT y=0;y<h;++y) for (UINT x=0;x<w;++x)
        z[y*w+x]=x<w/3?.8f:((x/21+y/11)%3==0?1.f:.95f+.049f*next());
    ctx->ClearState();
    ctx->UpdateSubresource(input.texture.Get(),0,nullptr,fog.data(),hw*sizeof(Pixel),0);
    ctx->UpdateSubresource(depth.texture.Get(),0,nullptr,z.data(),w*sizeof(float),0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(contact.vs.Get(),nullptr,0);
    ctx->PSSetConstantBuffers(0,1,contact.constants.GetAddressOf());
    ctx->PSSetSamplers(1,1,contact.point.GetAddressOf());
    ctx->PSSetSamplers(9,1,contact.point.GetAddressOf());
    constexpr float identity[]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    float rows[256][4]{};
    NorthlightEffectRegisters::cameraRows({w,h,1,1,.1f,100,0,1},identity,rows);
    auto draw=[&](unsigned mode) {
        if (mode==1) {
            contact.fogHorizontal.draw(ctx,scratch.rtv.Get(),hw,hh,input.srv.Get(),depth.srv.Get(),nullptr);
            contact.fogVertical.draw(ctx,specialized.rtv.Get(),hw,hh,scratch.srv.Get(),depth.srv.Get(),nullptr);
            return;
        }
        rows[34][0]=2; rows[34][1]=0;
        ctx->UpdateSubresource(contact.constants.Get(),0,nullptr,rows,0,0);
        contact.fogSpatial.draw(ctx,scratch.rtv.Get(),hw,hh,input.srv.Get(),depth.srv.Get(),nullptr);
        rows[34][0]=0; rows[34][1]=2;
        ctx->UpdateSubresource(contact.constants.Get(),0,nullptr,rows,0,0);
        contact.fogSpatial.draw(ctx,reference.rtv.Get(),hw,hh,scratch.srv.Get(),depth.srv.Get(),nullptr);
    };
    draw(0);
    draw(1);
    if (benchmark) {
        constexpr unsigned pairs=12,frames=8,modes=2;
        struct Sample { ComPtr<ID3D11Query> begin,end; };
        Sample samples[pairs][modes];
        ComPtr<ID3D11Query> interval;
        const D3D11_QUERY_DESC timestamp{D3D11_QUERY_TIMESTAMP,0},disjoint{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
        check(SUCCEEDED(dev->CreateQuery(&disjoint,&interval)),"Fog benchmark timebase");
        for (auto &pair:samples) for (auto &sample:pair)
            check(SUCCEEDED(dev->CreateQuery(&timestamp,&sample.begin)) &&
                  SUCCEEDED(dev->CreateQuery(&timestamp,&sample.end)),"Fog benchmark timestamps");
        for (unsigned warm=0;warm<4;++warm) for (unsigned mode=0;mode<modes;++mode) draw(mode);
        ctx->Begin(interval.Get());
        for (unsigned i=0;i<pairs;++i) for (unsigned j=0;j<modes;++j) {
            const unsigned mode=(i+j)%modes;
            const auto &sample=samples[i][mode];
            ctx->End(sample.begin.Get());
            for (unsigned k=0;k<frames;++k) draw(mode);
            ctx->End(sample.end.Get());
        }
        ctx->End(interval.Get());
        ctx->Flush();
        const auto deadline=GetTickCount64()+10000;
        auto result=[&](ID3D11Query *query,void *value,UINT bytes) {
            HRESULT hr;
            while ((hr=ctx->GetData(query,value,bytes,D3D11_ASYNC_GETDATA_DONOTFLUSH))==S_FALSE &&
                   GetTickCount64()<deadline) Sleep(1);
            check(hr==S_OK,"Fog benchmark timestamp collection");
        };
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT timing{};
        result(interval.Get(),&timing,sizeof timing);
        check(!timing.Disjoint && timing.Frequency,"Disjoint fog benchmark GPU timestamps");
        double times[modes][pairs]{};
        for (unsigned i=0;i<pairs;++i) for (unsigned mode=0;mode<modes;++mode) {
            UINT64 begin=0,end=0;
            result(samples[i][mode].begin.Get(),&begin,sizeof begin);
            result(samples[i][mode].end.Get(),&end,sizeof end);
            times[mode][i]=1000.0*(end-begin)/(timing.Frequency*frames);
        }
        const char *names[]={"two draws","fixed-direction draws"};
        for (unsigned mode=0;mode<modes;++mode) {
            std::sort(std::begin(times[mode]),std::end(times[mode]));
            printf("Fog %s at %ux%u: median %.5f ms per filter (range %.5f to %.5f, %u batches of %u)\n",
                   names[mode],w,h,(times[mode][pairs/2-1]+times[mode][pairs/2])*.5,
                   times[mode][0],times[mode][pairs-1],pairs,frames);
        }
    }
    ctx->ClearState();

    D3D11_TEXTURE2D_DESC desc{};
    reference.texture->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING; desc.BindFlags=0; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Fog tile readback");
    auto read=[&](const Texture &texture,std::vector<Pixel> &pixels) {
        ctx->CopyResource(staging.Get(),texture.texture.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"Read fog tile output");
        for (UINT y=0;y<hh;++y)
            std::memcpy(pixels.data()+hw*y,static_cast<const char *>(mapped.pData)+mapped.RowPitch*y,hw*sizeof(Pixel));
        ctx->Unmap(staging.Get(),0);
    };
    std::vector<Pixel> expected(hw*hh),actual(hw*hh);
    read(reference,expected);
    auto compare=[&](const char *name,const Texture &texture,unsigned allowedPixels) {
        read(texture,actual);
        unsigned differences=0;
        int maxSteps=0;
        bool alphaMatches=true;
        for (UINT i=0;i<actual.size();++i) if (expected[i]!=actual[i]) {
            if (differences++==0)
                printf("First fog difference at %u,%u: %04x/%04x/%04x/%04x vs %04x/%04x/%04x/%04x\n",i%hw,i/hw,
                       expected[i][0],expected[i][1],expected[i][2],expected[i][3],
                       actual[i][0],actual[i][1],actual[i][2],actual[i][3]);
            for (unsigned c=0;c<4;++c)
                maxSteps=std::max(maxSteps,std::abs(int(expected[i][c])-int(actual[i][c])));
            alphaMatches&=expected[i][3]==actual[i][3];
        }
        printf("Fog %s %ux%u: %u differing pixels of %u (%u RGBA16F bytes), max %d FP16 steps\n",
               name,hw,hh,differences,hw*hh,hw*hh*unsigned(sizeof(Pixel)),maxSteps);
        return differences<=allowedPixels && maxSteps<=1 && alphaMatches;
    };
    check(compare("fixed-direction draws",specialized,0),"Fixed-direction blur differs from the reference");
}

static std::vector<BYTE> contactImage(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &contact,
                                      UINT samples,UINT w,UINT h,float bounce) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=w; desc.Height=h; desc.ArraySize=desc.MipLevels=1; desc.SampleDesc.Count=samples;
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> color,depth,resolved,readback;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11DepthStencilView> dsv;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&color)) &&
          SUCCEEDED(dev->CreateRenderTargetView(color.Get(),nullptr,&rtv)),"Color target");
    desc.Format=DXGI_FORMAT_D24_UNORM_S8_UINT; desc.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&depth)) &&
          SUCCEEDED(dev->CreateDepthStencilView(depth.Get(),nullptr,&dsv)),"Stock depth target");
    const float white[]={1,1,1,.6f};
    ctx->ClearRenderTargetView(rtv.Get(),white);
    ctx->ClearDepthStencilView(dsv.Get(),D3D11_CLEAR_DEPTH,1,0);
    const char shader[]="float main(float4 p:SV_Position):SV_Depth {float z=(p.x>40 && p.x<70 && p.y>20 && p.y<55)?4.5:5;return .94*(100.-10./z)/99.9;}";
    ComPtr<ID3DBlob> blob;
    ComPtr<ID3D11PixelShader> ps;
    check(SUCCEEDED(D3DCompile(shader,sizeof shader,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&blob,nullptr)) &&
          SUCCEEDED(dev->CreatePixelShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&ps)),"Fixture shader");
    D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
    ctx->RSSetViewports(1,&vp);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(contact.vs.Get(),nullptr,0);
    ctx->PSSetShader(ps.Get(),nullptr,0);
    ctx->OMSetRenderTargets(0,nullptr,dsv.Get());
    ctx->Draw(3,0);
    ctx->OMSetRenderTargets(1,rtv.GetAddressOf(),dsv.Get());
    float rows[256][4]{};
    NorthlightEffectRegisters::contactRows({w,h,1,1,.1f,100,0,.94f},1,bounce,2,rows);
    check(contact.render(dev,ctx,rtv.Get(),dsv.Get(),rows),"Contact render");
    ComPtr<ID3D11DepthStencilView> restored;
    ComPtr<ID3D11RenderTargetView> restoredColor;
    ComPtr<ID3D11PixelShader> restoredShader;
    ctx->OMGetRenderTargets(1,&restoredColor,&restored);
    ctx->PSGetShader(&restoredShader,nullptr,nullptr);
    check(restored.Get()==dsv.Get() && restoredColor.Get()==rtv.Get() && restoredShader.Get()==ps.Get(),"Game state restoration");
    ctx->ClearState();
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count=1; desc.BindFlags=0;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&resolved)),"Color resolve");
    if (samples>1) ctx->ResolveSubresource(resolved.Get(),0,color.Get(),0,desc.Format);
    else ctx->CopyResource(resolved.Get(),color.Get());
    desc.Usage=D3D11_USAGE_STAGING; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&readback)),"Readback allocation");
    ctx->CopyResource(readback.Get(),resolved.Get());
    std::vector<BYTE> image(w*h);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    check(SUCCEEDED(ctx->Map(readback.Get(),0,D3D11_MAP_READ,0,&mapped)),"Readback map");
    unsigned shaded=0, flat=0,alphaErrors=0,minimum=255;
    bool neutral=true;
    for (UINT y=0;y<h;++y) for (UINT x=0;x<w;++x) {
        const auto *p=static_cast<const BYTE *>(mapped.pData)+mapped.RowPitch*y+4*x;
        image[y*w+x]=p[0];
        neutral&=p[0]==p[1] && p[1]==p[2];
        minimum=std::min(minimum,unsigned(p[0]));
        if (p[0]<251 && x>25 && x<82 && y>8 && y<68) ++shaded;
        if (x<10 && p[0]!=255) ++flat;
        if (p[3]!=153) ++alphaErrors;
    }
    ctx->Unmap(readback.Get(),0);
    printf("%ux%u MSAA x%u: %u shaded pixels, minimum %u, %u flat-field errors, %u alpha errors\n",w,h,samples,shaded,minimum,flat,alphaErrors);
    if (!shaded && samples==1) {
        for (auto *texture : {&contact.targets.depth,&contact.targets.raw,&contact.targets.blurred}) {
            D3D11_TEXTURE2D_DESC t{}; texture->texture->GetDesc(&t);
            t.Usage=D3D11_USAGE_STAGING; t.BindFlags=0; t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            ComPtr<ID3D11Texture2D> staging;
            check(SUCCEEDED(dev->CreateTexture2D(&t,nullptr,&staging)),"Diagnostic staging");
            ctx->CopyResource(staging.Get(),texture->texture.Get());
            check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"Diagnostic map");
            UINT low=~0u,high=0;
            for(UINT y=0;y<t.Height;++y) for(UINT x=0;x<t.Width;++x) {
                auto row=static_cast<BYTE *>(mapped.pData)+y*mapped.RowPitch;
                UINT value=t.Format==DXGI_FORMAT_R24G8_TYPELESS ? reinterpret_cast<UINT *>(row)[x]&0xffffff : reinterpret_cast<uint16_t *>(row)[4*x+3];
                low=std::min(low,value); high=std::max(high,value);
            }
            printf("format %u: %#x..%#x\n",unsigned(t.Format),low,high);
            ctx->Unmap(staging.Get(),0);
        }
    }
    check(shaded>10 && flat==0 && alphaErrors==0 && neutral && minimum>0,"Contact image parity");
    return image;
}

static void test(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &contact,UINT samples,UINT w,UINT h) {
    contactImage(dev,ctx,contact,samples,w,h,0);
}

static void testVBAO(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx) {
    Contact contact;
    check(contact.init(dev),"VBAO contact initialization");
    // At 4x, also exercise the alpha-only AO replacement over the bounce pass.
    for (UINT samples:{1u,4u}) {
        auto render=[&](unsigned method,unsigned quality) {
            contact.method=method;
            contact.ao=Pass{};
            check(contact.selectAO(dev,contact.ao,quality),"Contact method selection");
            return contactImage(dev,ctx,contact,samples,128,80,samples==1?0.f:.12f);
        };
        auto distinct=[](const auto &a,const auto &b) {
            unsigned changed=0;
            for (size_t i=0;i<a.size();++i) if (std::abs(int(a[i])-int(b[i]))>1) ++changed;
            return changed>10;
        };
        const auto ssao=render(0,0);
        std::array<std::vector<BYTE>,3> images;
        for (unsigned q=0;q<images.size();++q) {
            const auto gtao=render(3,q),assao=render(4,q);
            images[q]=render(5,q);
            check(distinct(images[q],ssao) && distinct(images[q],gtao) && distinct(images[q],assao),
                  "VBAO fell back to another contact method");
            for (unsigned other=0;other<q;++other)
                check(distinct(images[q],images[other]),"VBAO quality tiers produced the same image");
            printf("VBAO quality %u MSAA x%u: distinct contact shading, flat field and scene alpha preserved\n",q,samples);
        }
    }
}
static void testWaterGround(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx) {
    auto cells=std::make_shared<LiquidTiles::Region>();
    LiquidTiles::Cell bank{};bank.w=4;bank.h=8;bank.n=1;bank.kind=2;bank.mask=UINT32_MAX;bank.surface[0]=5;
    for (unsigned row=0;row<9;++row) for (unsigned col=0;col<9;++col) {
        bank.floor[row*17+col]=2.f*col;
        if (row<8 && col<8) bank.floor[row*17+9+col]=2.f*col+1;
    }
    auto liquidTile=std::make_shared<LiquidTiles::Tile>();
    (*liquidTile)[0].terrain.push_back(bank);
    cells->emplace(32*64+32,liquidTile);
    LiquidTiles::Window window{cells};
    const auto wet=window.sample(-16,-4,3,true),dry=window.sample(-16,-24,10);
    check(wet.kind==2 && wet.surface==5 && std::abs(wet.floor-1.92f)<.01f &&
          !dry.kind && dry.floorKnown && dry.floor>11,"Triangulated lake floor and authored coverage");
    WaterGround ground;
    const float camera[]={-16.f,-12.f,8.f};
    float c[256][4]{};
    const auto until=GetTickCount64()+5000;
    while (!ground.update(dev,ctx,"shore",camera,window,{},c) && GetTickCount64()<until) Sleep(1);
    check(c[31][2]==1,"Shore and seabed texture publication");
    auto read=[&](Texture &texture,float y,unsigned channel,bool coarse=false) {
        D3D11_TEXTURE2D_DESC desc{};texture.texture->GetDesc(&desc);
        check(desc.Format==DXGI_FORMAT_R32G32B32A32_FLOAT,"Seabed and shoreline both use RGBA float texels");
        desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Shore staging");
        ctx->CopyResource(staging.Get(),texture.texture.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"Shore readback");
        const auto *origin=c[coarse?90:26];
        const float spacing=GroundMap::kCellSize*(coarse?4:1);
        const UINT x=UINT((-16-origin[0])/spacing),row=UINT((y-origin[1])/spacing);
        const float value=reinterpret_cast<const float*>(static_cast<const BYTE*>(mapped.pData)+row*mapped.RowPitch)[4*x+channel];
        ctx->Unmap(staging.Get(),0);return value;
    };
    const float floor=read(ground.bed,-4,0),level=read(ground.bed,-4,2);
    const float wetDistance=read(ground.shore,-4,0),dryDistance=read(ground.shore,-24,0),hotShore=read(ground.shore,-24,1);
    check(read(ground.shore,-4,2)<0,"A non-water bank cannot seed swash");
    printf("Terrain shoreline: wet floor %.2f, liquid %.2f, wet and dry shore distances %.2f / %.2f, dry hot-shore distance %.2f\n",
        floor,level,wetDistance,dryDistance,hotShore);
    check(floor>1 && floor<3 && level==5 && wetDistance>4 && dryDistance<.2f && hotShore>4,"GPU seabed, wet shore and lava bank distances");
    WaterGround distantGround;
    const auto farUntil=GetTickCount64()+5000;
    while (!distantGround.update(dev,ctx,"shore",camera,window,{},c,true) && GetTickCount64()<farUntil) Sleep(1);
    check(c[90][2]>0 && read(distantGround.bed,-24,1,true)>.99f && read(distantGround.bed,-24,3,true)>4,"Coarse lava-bank field");
}
static void testMirror(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    using namespace NorthlightGI;
    constexpr UINT n=33;
    // The camera is above the water and looks straight down. Both reflectors
    // are behind the camera. The nearer one has an alpha cutout on its right.
    WorldScene scene;
    auto panel=[&](float lo,float hi,float z,std::vector<uint8_t> pixels) {
        WorldMaterial material;
        material.albedo={1,1,1}; material.width=UINT(pixels.size()/4); material.height=1;
        material.rgba=std::move(pixels); material.addressU=3;
        UINT start=UINT(scene.vertices.size()),m=UINT(scene.materials.size());
        scene.materials.push_back(std::move(material));
        scene.vertices.push_back({{lo,-30,z},{0,0,-1},0,0}); scene.vertices.push_back({{hi,-30,z},{0,0,-1},1,0});
        scene.vertices.push_back({{hi,30,z},{0,0,-1},1,1}); scene.vertices.push_back({{lo,30,z},{0,0,-1},0,1});
        scene.triangles.push_back({start,start+1,start+2,m}); scene.triangles.push_back({start,start+2,start+3,m});
    };
    panel(-8,8,3,{255,0,0,255,255,0,0,0}); panel(0,5,5,{0,255,0,255});
    NorthlightGI::SourcePieceRange detail{};
    detail.placement.category=3; detail.triangleCount=2; scene.sourcePieces.push_back(detail);
    auto mesh=std::make_shared<BVH>(); std::string error;
    check(mesh->build(std::move(scene),error),"Reflection test geometry");
    NorthlightWaterMirror::Selection filter{};
    auto without=WaterMirrorScene::pack(mesh,&filter);
    filter.details=true;
    auto with=WaterMirrorScene::pack(mesh,&filter);
    check(without.nodes && with.nodes && without.words[6]==2 && with.words[6]==4,
          "Reflection detail excludes only indoor props and leaves the shared tree intact");
    auto upload=[&](const auto &tree,ComPtr<ID3D11ShaderResourceView> &view) {
        const auto data=WaterMirrorScene::pack(tree);
        check(WaterMirrorScene::upload(dev,data,view),"Reflection geometry upload");
        return float(data.nodes);
    };
    ComPtr<ID3D11ShaderResourceView> buffers;
    const float staticCount=upload(mesh,buffers);
    WaterProgram shader; check(shader.init(dev,bytes_WaterMirror),"Reflection shader");
    Texture water,opaque,output;
    for (auto *texture:{&water,&opaque}) check(texture->create(dev,n,n,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},false),"Mirror depth");
    std::vector<float> depths(n*n,1.f-1.f/2.f);
    ctx->UpdateSubresource(water.texture.Get(),0,nullptr,depths.data(),n*4,0);
    for (UINT y=0;y<n;++y) for (UINT x=0;x<n;++x) depths[y*n+x]=y==0?.25f:.98f;
    ctx->UpdateSubresource(opaque.texture.Get(),0,nullptr,depths.data(),n*4,0);
    check(output.create(dev,n,n,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},true),"Mirror target");
    float c[256][4]{};
    c[0][2]=c[0][3]=c[46][0]=c[46][1]=float(n); c[1][0]=c[1][1]=1.f/n;
    c[2][0]=c[2][1]=c[3][0]=c[3][2]=c[3][3]=1; c[3][1]=-1;
    c[4][0]=c[5][1]=c[16][0]=c[17][1]=1; c[6][2]=c[18][2]=-1; c[7][2]=c[19][2]=2;
    c[8][3]=c[48][1]=1; std::fill_n(c[13],3,1.f); c[15][0]=100; c[15][1]=101;
    c[100][0]=staticCount; c[100][1]=50;
    ctx->ClearState(); ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
    ID3D11ShaderResourceView *inputs[18]={water.srv.Get(),opaque.srv.Get()};
    ctx->PSSetShaderResources(20,1,buffers.GetAddressOf());
    ID3D11SamplerState *samplers[16]; std::fill_n(samplers,16,renderer.point.Get()); ctx->PSSetSamplers(0,16,samplers);
    ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf()); shader.bind(ctx,inputs);
    ctx->VSSetShader(renderer.vs.Get(),nullptr,0); ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    D3D11_VIEWPORT vp{0,0,float(n),float(n),0,1}; ctx->RSSetViewports(1,&vp);
    const float clear[4]{}; ctx->ClearRenderTargetView(output.rtv.Get(),clear);
    ctx->OMSetRenderTargets(1,output.rtv.GetAddressOf(),nullptr); ctx->Draw(3,0); ctx->ClearState();
    D3D11_TEXTURE2D_DESC desc; output.texture->GetDesc(&desc);
    desc.BindFlags=0; desc.Usage=D3D11_USAGE_STAGING; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging; check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Mirror staging");
    ctx->CopyResource(staging.Get(),output.texture.Get());
    D3D11_MAPPED_SUBRESOURCE read{}; check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Mirror readback");
    auto pixel=[&](UINT x,UINT y){return static_cast<const BYTE*>(read.pData)+y*read.RowPitch+4*x;};
    bool correct=pixel(8,16)[0]==255 && pixel(8,16)[3]==255 && pixel(22,16)[1]==255 &&
                 pixel(22,16)[0]==0 && pixel(32,16)[3]==0 && pixel(8,0)[3]==0;
    printf("Water mirror: opaque red %u, green behind cutout %u, miss alpha %u, dry alpha %u\n",
           pixel(8,16)[0],pixel(22,16)[1],pixel(32,16)[3],pixel(8,0)[3]);
    ctx->Unmap(staging.Get(),0); check(correct,"Off-camera reflected geometry, cutout, miss and dry coverage");
    // The eye is two yards above the mirror. The panels add three and five yards.
    c[15][0]=4; c[15][1]=6;
    ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
    ctx->PSSetShaderResources(20,1,buffers.GetAddressOf());
    ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf()); shader.bind(ctx,inputs);
    ctx->PSSetSamplers(0,16,samplers); ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ctx->RSSetViewports(1,&vp);
    ctx->ClearRenderTargetView(output.rtv.Get(),clear); ctx->OMSetRenderTargets(1,output.rtv.GetAddressOf(),nullptr);
    ctx->Draw(3,0); ctx->ClearState(); ctx->CopyResource(staging.Get(),output.texture.Get());
    check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Fogged reflection readback");
    const unsigned nearAlpha=pixel(8,16)[3],farAlpha=pixel(22,16)[3];
    const bool premultiplied=pixel(8,16)[0]<=nearAlpha && pixel(22,16)[1]==0;
    ctx->Unmap(staging.Get(),0);
    printf("Fogged water mirror: near alpha %u, far alpha %u\n",nearAlpha,farAlpha);
    check(nearAlpha>=125 && nearAlpha<=136 && !farAlpha && premultiplied,"Mirror visibility over both fog segments");
    c[15][0]=100; c[15][1]=101;
    scene={};
    panel(-4,4,0,{0,0,255,255});
    auto ship=std::make_shared<BVH>();
    check(ship->build(std::move(scene),error),"Transport model space geometry");
    ComPtr<ID3D11ShaderResourceView> shipView;
    upload(ship,shipView);
    for (unsigned mode:{0u,1u,2u}) for (bool left:{true,false}) {
        ctx->PSSetShaderResources(20,1,buffers.GetAddressOf());
        ComPtr<ID3D11ShaderResourceView> posedView;
        c[100][2]=c[102][0]=0;
        if (!mode) {
            scene={};
            panel(left?-8.f:0.f,left?0.f:8.f,2.75f,{0,0,255,255});
            auto posed=std::make_shared<BVH>();
            check(posed->build(std::move(scene),error),"Posed reflection test scene");
            c[100][2]=upload(posed,posedView);
            ctx->PSSetShaderResources(21,1,posedView.GetAddressOf());
        } else {
            // The same uploaded model moves between pixels, then behind both panels.
            const ReflectionObject pose{1,7087,{1,0,0,0, 0,1,0,0, 0,0,1,0, left?-4.f:4.f,0,mode==1?2.75f:5.5f,1}};
            check(NorthlightWaterShips::instanceRows(pose,0,c+103),"Water transport pose");
            c[102][0]=1;
            ctx->PSSetShaderResources(22,1,shipView.GetAddressOf());
        }
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
        ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf()); shader.bind(ctx,inputs);
        ctx->PSSetSamplers(0,16,samplers); ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ctx->RSSetViewports(1,&vp);
        ctx->ClearRenderTargetView(output.rtv.Get(),clear); ctx->OMSetRenderTargets(1,output.rtv.GetAddressOf(),nullptr);
        ctx->Draw(3,0); ctx->ClearState(); ctx->CopyResource(staging.Get(),output.texture.Get());
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Posed reflection readback");
        const unsigned observed=pixel(left?8:22,16)[mode==2?(left?0:1):2],exposed=pixel(left?22:8,16)[left?1:0];
        const bool dry=pixel(8,0)[3]==0;
        ctx->Unmap(staging.Get(),0);
        printf("Offscreen mirror mode %u: %s foreground %u, exposed static channel %u\n",mode,left?"left":"right",observed,exposed);
        check(observed==255 && exposed==255 && dry,"Closest of static geometry, posed geometry and a moving ship");
    }
    c[100][2]=c[102][0]=0;
    Texture native;
    const auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
    check(native.create(dev,n,n,format,format,{1,0},false),"Native reflection source");
    inputs[2]=native.srv.Get();
    c[100][0]=0; // No cached scene. Only the moving opaque draw can supply a reflection.
    for (int side:{1,-1}) {
        std::vector<uint32_t> pixels(n*n,0);
        std::fill(depths.begin(),depths.end(),.98f);
        for (UINT y=14;y<=18;++y) for (int dx=4;dx<=6;++dx) {
            const auto index=y*n+16+side*dx;
            depths[index]=1-1.f/1.2f; pixels[index]=0xffff5500u;
        }
        ctx->UpdateSubresource(native.texture.Get(),0,nullptr,pixels.data(),n*4,0);
        ctx->UpdateSubresource(opaque.texture.Get(),0,nullptr,depths.data(),n*4,0);
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
        ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf()); shader.bind(ctx,inputs);
        ctx->PSSetSamplers(0,16,samplers); ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ctx->RSSetViewports(1,&vp);
        ctx->ClearRenderTargetView(output.rtv.Get(),clear); ctx->OMSetRenderTargets(1,output.rtv.GetAddressOf(),nullptr);
        ctx->Draw(3,0); ctx->ClearState(); ctx->CopyResource(staging.Get(),output.texture.Get());
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Moving reflection readback");
        bool followed=pixel(16+side*2,16)[2]==255 && pixel(16-side*2,16)[3]==0;
        ctx->Unmap(staging.Get(),0); check(followed,"Reflection must follow moving geometry without a cached mesh");
    }
    {
        Targets world;
        world.w=n;world.h=n;world.colorFormat=format;world.samples={1,0};
        bool writes=false;
        auto defer=[&](bool first=true){return canDeferMagma(ctx,output.rtv.Get(),world,first,writes);};
        check(!defer(),"A depth-writing magma draw must retain the immediate boundary");
        D3D11_DEPTH_STENCIL_DESC desc{};
        desc.DepthEnable=true;desc.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;desc.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
        ComPtr<ID3D11DepthStencilState> noWrites;
        check(SUCCEEDED(dev->CreateDepthStencilState(&desc,&noWrites)),"Read-only magma depth state");
        ctx->OMSetDepthStencilState(noWrites.Get(),0);
        check(defer() && defer(false),"Read-only magma allows late opaque casters");
        ++world.w;check(!defer(),"Do not use the previous size after a resize");
        --world.w;world.samples.Count=4;check(!defer(),"Do not mix multisample coverage layouts");
        world.samples.Count=1;world.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
        check(!defer(),"Do not mix SDR and HDR liquid coverage");
        world.colorFormat=format;world.depthFormat=DXGI_FORMAT_R24G8_TYPELESS;
        desc.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
        ComPtr<ID3D11DepthStencilState> writer;
        check(SUCCEEDED(dev->CreateDepthStencilState(&desc,&writer)),"Depth-writing magma state");
        ctx->OMSetDepthStencilState(writer.Get(),0);
        check(!defer(false) && defer() && writes && defer(false),"Keep native depth ownership per batch");
        world.samples.Count=4;check(!defer(),"Depth-writing MSAA retains its immediate boundary");
        ctx->OMSetDepthStencilState(nullptr,0);
        check(!defer(false),"An unknown state ends an existing magma batch");
    }
    WaterProgram lava,slime;LavaPatterns patterns;
    check(lava.init(dev,bytes_TideglassLava) && slime.init(dev,bytes_TideglassSlime),"Liquid surface shader creation");
    ctx->VSSetShader(renderer.vs.Get(),nullptr,0);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    check(patterns.prepare(dev,ctx,renderer),"Tideglass lava pattern bakes");
    ID3D11ShaderResourceView *surfaceInputs[29]={water.srv.Get(),opaque.srv.Get(),native.srv.Get(),native.srv.Get()};
    for (unsigned i=0;i<5;++i) surfaceInputs[19+i]=patterns.layers[i].srv.Get();
    std::fill(depths.begin(),depths.end(),.98f);std::fill_n(depths.begin(),n,.25f);
    std::fill_n(depths.begin()+n,n,.5f); // An opaque draw at the liquid depth owns the samples.
    ctx->UpdateSubresource(opaque.texture.Get(),0,nullptr,depths.data(),n*4,0);
    c[9][0]=16;c[9][1]=.45f;c[9][3]=.7f;c[11][2]=c[11][3]=1;c[15][3]=1;
    c[21][0]=.42f;c[21][1]=.70f;c[21][2]=.12f;c[21][3]=100;c[22][0]=.10f;c[22][1]=.28f;c[22][2]=.03f;c[22][3]=2.5f;
    c[23][0]=32;c[23][1]=1;c[25][1]=1;c[28][1]=.28f;c[28][3]=8;c[32][0]=1;c[33][3]=.70f;
    for (unsigned pass=0;pass<4;++pass) {
        c[101][1]=float(pass==3); // A deferred native writer also owns the equal-depth row.
        c[101][0]=float(pass==1); ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
        ctx->PSSetSamplers(0,16,samplers);ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        if (pass<2) patterns.bindSamplers(ctx);
        (pass==2?slime:lava).bind(ctx,surfaceInputs);ctx->RSSetViewports(1,&vp);
        ctx->ClearRenderTargetView(output.rtv.Get(),clear);ctx->OMSetRenderTargets(1,output.rtv.GetAddressOf(),nullptr);
        ctx->Draw(3,0);ctx->OMSetRenderTargets(0,nullptr,nullptr);ctx->CopyResource(staging.Get(),output.texture.Get());
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Liquid pigment readback");
        unsigned warm=0,green=0,dry=0,owned=0;
        for (unsigned y=0;y<n;++y) for (unsigned x=0;x<n;++x) {
            const BYTE *p=pixel(x,y);
            if (pass==3 && y==1) owned+=p[3]!=0;
            if (y==0 || (pass<2 && y==1)) dry+=p[3]!=0;
            else {warm+=p[0]>p[1]+8;green+=p[1]>p[0]+8;}
        }
        ctx->Unmap(staging.Get(),0);printf("Liquid surface %s: %u warm pixels, %u green pixels, %u dry coverage errors\n",
            pass==0?"magma":pass==1?"fel lava":pass==2?"slime":"early magma",warm,green,dry);
        check(!dry && ((pass==0 || pass==3)?warm:green)>n*n/2,"Original liquid pigment and dry coverage");
        if (pass==3) check(owned==n,"A native depth-writing lava surface owns its row, behind the foreground model");
    }
    c[101][1]=0;
    WaterProgram regional;Texture cells;
    const auto rgba32=DXGI_FORMAT_R32G32B32A32_FLOAT;
    check(regional.init(dev,bytes_RegionalSlime) && cells.create(dev,4,4,rgba32,rgba32,{1,0},false),"Regional slime shader and terrain cells");
    float ranges[4][4][4];
    for (unsigned y=0;y<4;++y) for (unsigned x=0;x<4;++x) {
        ranges[y][x][0]=ranges[y][x][1]=y<2?5:0;
        ranges[y][x][2]=ranges[y][x][3]=y<2?0:5;
    }
    ctx->UpdateSubresource(cells.texture.Get(),0,nullptr,ranges,64,0);
    c[146][0]=2;c[146][1]=1;
    c[96][0]=c[96][1]=c[96][2]=.12f;
    c[97][0]=c[97][2]=.1f;c[97][1]=.35f;
    surfaceInputs[28]=cells.srv.Get();
    const auto fade=[&] {
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
        ctx->ClearRenderTargetView(output.rtv.Get(),clear);ctx->OMSetRenderTargets(1,output.rtv.GetAddressOf(),nullptr);
        regional.bind(ctx,surfaceInputs);ctx->Draw(3,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);ctx->CopyResource(staging.Get(),output.texture.Get());
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Regional slime strength readback");
        const std::array<unsigned,3> samples={pixel(8,16)[3],pixel(24,16)[3],pixel(24,0)[3]};
        ctx->Unmap(staging.Get(),0);return samples;
    };
    const auto half=fade();
    c[96][3]=1;c[98][3]=10;c[130][0]=c[130][2]=.05f;c[130][1]=.5f;c[130][3]=1;
    const auto full=fade();
    printf("Regional slime ocean %u, river transition %u, river in green light %u, dry %u\n",half[0],half[1],full[1],full[2]);
    check(half[0]==0 && half[1]>=126 && half[1]<=129 && full[0]==0 && full[1]==255 && half[2]==0 && full[2]==0,
          "Ocean remains water next to a graded or fully green river while foreground occluders stay unchanged");
    WaterProgram lamps,halo,glow;Texture heat;
    check(lamps.init(dev,bytes_TideglassLamps) && halo.init(dev,bytes_TideglassHalo) && glow.init(dev,bytes_TideglassGlow) &&
          LavaPatterns::prepareHalo(dev,n,n,heat),"Water lamp and lava halo shaders and targets");
    c[10][1]=1;c[91][0]=0;c[91][2]=2;c[91][3]=8;c[95][0]=1;c[95][3]=1;
    ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
    ctx->ClearRenderTargetView(output.rtv.Get(),clear);ctx->OMSetRenderTargets(1,output.rtv.GetAddressOf(),nullptr);
    lamps.bind(ctx,surfaceInputs);ctx->Draw(3,0);ctx->OMSetRenderTargets(0,nullptr,nullptr);
    ctx->CopyResource(staging.Get(),output.texture.Get());
    check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Lamp reflection readback");
    const unsigned red=pixel(16,16)[0],off=pixel(0,0)[0];
    ctx->Unmap(staging.Get(),0);
    printf("Water lamp highlight: centre %u, dry corner %u\n",red,off);
    check(red>40 && !off,"Local-light water highlight and dry coverage");
    for (UINT y=0;y<n;++y) for (UINT x=0;x<n;++x) depths[y*n+x]=x<16?.5f:1.f;
    ctx->UpdateSubresource(water.texture.Get(),0,nullptr,depths.data(),n*4,0);
    for (UINT y=0;y<n;++y) for (UINT x=0;x<n;++x) depths[y*n+x]=x<16?.68f:.475f;
    ctx->UpdateSubresource(opaque.texture.Get(),0,nullptr,depths.data(),n*4,0);
    std::vector<uint32_t> grey(n*n,0xff505050);
    ctx->UpdateSubresource(native.texture.Get(),0,nullptr,grey.data(),n*4,0);
    c[9][0]=1.f/(n/4);c[9][1]=4;
    ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
    D3D11_VIEWPORT quarter{0,0,float(n/4),float(n/4),0,1};ctx->RSSetViewports(1,&quarter);
    ctx->OMSetRenderTargets(1,heat.rtv.GetAddressOf(),nullptr);halo.bind(ctx,surfaceInputs);ctx->Draw(3,0);
    ctx->OMSetRenderTargets(0,nullptr,nullptr);ctx->GenerateMips(heat.srv.Get());surfaceInputs[24]=heat.srv.Get();
    ctx->RSSetViewports(1,&vp);ctx->PSSetSamplers(3,1,renderer.linear.GetAddressOf());
    c[9][1]=c[9][0];c[9][2]=4;c[9][3]=.5f*n;
    for (unsigned fel:{0u,1u}) {
        c[91][0]=float(fel);c[91][1]=0;
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
        ctx->ClearRenderTargetView(output.rtv.Get(),clear);ctx->OMSetRenderTargets(1,output.rtv.GetAddressOf(),nullptr);
        glow.bind(ctx,surfaceInputs);ctx->Draw(3,0);ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CopyResource(staging.Get(),output.texture.Get());
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Lava receiver readback");
        unsigned r=pixel(19,16)[0],g=pixel(19,16)[1],lavaPixel=pixel(8,16)[3];
        ctx->Unmap(staging.Get(),0);
        printf("Lava bank glow: fel %u, red %u, green %u, liquid coverage %u\n",fel,r,g,lavaPixel);
        check(!lavaPixel && (fel?g>r+4:r>g+4),"Lava heats a nearby receiver with its own colour");
    }
    ctx->ClearState();
}
static void testHeatShimmer(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    constexpr UINT w=160,h=128;
    constexpr auto fmt=DXGI_FORMAT_R8G8B8A8_UNORM,scalar=DXGI_FORMAT_R32_FLOAT;
    Texture target,magma,names;
    ComPtr<ID3D11PixelShader> shader;
    check(SUCCEEDED(dev->CreatePixelShader(bytes_HeatShimmer,sizeof bytes_HeatShimmer,nullptr,&shader)) &&
          names.create(dev,w,h,fmt,fmt,{1,0},false) &&
          target.create(dev,w,h,fmt,fmt,{1,0},true) && magma.create(dev,w,h,scalar,scalar,{1,0},false),"Heat shimmer targets");
    D3D11_TEXTURE2D_DESC desc{};target.texture->GetDesc(&desc);
    auto depth=desc;depth.Format=DXGI_FORMAT_D32_FLOAT;
    check(renderer.targets.prepare(dev,desc,fmt,depth),"Heat shimmer snapshot");
    desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Heat shimmer staging");
    const float inverse[]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},projection[]={1,1,1};
    const auto view=NorthlightLocalLightScissor::view(inverse,projection,.1f,1,w,h);
    NorthlightHeat::Models models;
    models.fixed.push_back({"Azeroth",{0,0,4},1});
    std::vector<uint32_t> stripes(w*h);
    for(unsigned i=0;i<w*h;++i)stripes[i]=i%2?0x78101010:0x78efefef;
    ctx->UpdateSubresource(names.texture.Get(),0,nullptr,stripes.data(),w*4,0);
    std::vector<float> liquid(w*h,1.f);
    std::fill_n(liquid.begin()+w*h/2,w,.975f);
    ctx->UpdateSubresource(magma.texture.Get(),0,nullptr,liquid.data(),w*4,0);
    for(unsigned mode=0;mode<5;++mode){
        std::vector<float> z(w*h,mode==1 || mode==3?.5f:1.f);
        ctx->UpdateSubresource(renderer.targets.depth.texture.Get(),0,nullptr,z.data(),w*4,0);
        ctx->UpdateSubresource(target.texture.Get(),0,nullptr,stripes.data(),w*4,0);
        NorthlightHeat::Frame heat(view,.1f,100,0,1,1,mode>=2,&models);
        if(mode<2)heat.add(&models,{},"Azeroth",nullptr);
        renderHeatShimmer(ctx,renderer,target.rtv.Get(),shader.Get(),heat,magma.srv.Get(),
                          mode==4?names.srv.Get():nullptr,nullptr);
        ctx->CopyResource(staging.Get(),target.texture.Get());
        D3D11_MAPPED_SUBRESOURCE read{};
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Heat shimmer readback");
        unsigned changed=0,alpha=0;
        for(UINT y=0;y<h;++y){
            const auto *pixels=reinterpret_cast<const uint32_t*>(static_cast<const BYTE*>(read.pData)+y*read.RowPitch);
            for(UINT x=0;x<w;++x){
                changed+=pixels[x]!=stripes[y*w+x];
                alpha+=(pixels[x]>>24)!=0x78;
            }
        }
        ctx->Unmap(staging.Get(),0);
        check(!alpha && ((changed>0)==(mode==0 || mode==2)),"Fire and magma shimmer respect opaque depth, names and alpha");
    }
}

static void testWeather(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    Weather weather;
    check(weather.init(dev),"Weather shader initialization");
    constexpr UINT w=384,h=256;
    Texture target;
    constexpr auto fmt=DXGI_FORMAT_R8G8B8A8_UNORM;
    check(target.create(dev,w,h,fmt,fmt,{1,0},true),"Weather target");
    D3D11_TEXTURE2D_DESC desc{}; target.texture->GetDesc(&desc);
    auto depth=desc; depth.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;
    check(renderer.targets.prepare(dev,desc,fmt,depth),"Weather snapshot");
    desc.BindFlags=0; desc.Usage=D3D11_USAGE_STAGING; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Weather image staging");
    float background[]={.125f,.125f,.125f,.6f};
    NorthlightWeather::State climate{NorthlightWeather::Kind::Snow,1,1};
    UINT left,right,top,bottom;
    auto readTarget=[&](bool centerClear) {
        ctx->CopyResource(staging.Get(),target.texture.Get());
        D3D11_MAPPED_SUBRESOURCE read{}; check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Weather readback");
        unsigned changed=0,badAlpha=0,center=0;
        const int baseRed=int(background[0]*255+.5f);
        left=w;right=0;top=h;bottom=0;
        for (UINT y=0;y<h;++y) for (UINT x=0;x<w;++x) {
            auto *p=static_cast<const uint8_t*>(read.pData)+size_t(y)*read.RowPitch+x*4;
            if (std::abs(int(p[0])-baseRed)>2) {
                ++changed;
                left=std::min(left,x);right=std::max(right,x);
                top=std::min(top,y);bottom=std::max(bottom,y);
                if (x>w*2/5 && x<w*3/5 && y>h*2/5 && y<h*3/5) ++center;
            }
            badAlpha+=p[3]!=153;
        }
        ctx->Unmap(staging.Get(),0);
        check(!badAlpha && !(centerClear && center),"Weather changed scene alpha or frosted the lens center");
        return changed;
    };
    auto capture=[&](double seconds,bool centerClear) {
        ctx->ClearRenderTargetView(target.rtv.Get(),background);
        check(weather.drawLens(dev,ctx,renderer,target.rtv.Get(),climate,0,seconds),"Weather lens draw");
        return readTarget(centerClear);
    };
    {
        constexpr char shader[]="float4 main():SV_Target {return float4(.85,.7,.5,.5);}";
        ComPtr<ID3DBlob> code;ComPtr<ID3D11PixelShader> particle;
        check(SUCCEEDED(D3DCompile(shader,sizeof shader-1,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&code,nullptr)) &&
              SUCCEEDED(dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&particle)),"Native rain test pixel shader");
        D3D11_BLEND_DESC bs{};auto &rt=bs.RenderTarget[0];
        rt.BlendEnable=TRUE;rt.SrcBlend=D3D11_BLEND_DEST_COLOR;rt.DestBlend=D3D11_BLEND_SRC_COLOR;
        rt.SrcBlendAlpha=D3D11_BLEND_ZERO;rt.DestBlendAlpha=D3D11_BLEND_ONE;
        rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        ComPtr<ID3D11BlendState> original;
        check(SUCCEEDED(dev->CreateBlendState(&bs,&original)),"Native rain stock blend");
        const float factor[]={.25f,.5f,.75f,1};
        ctx->ClearState();ctx->ClearRenderTargetView(target.rtv.Get(),background);
        ctx->OMSetRenderTargets(1,target.rtv.GetAddressOf(),nullptr);ctx->OMSetBlendState(original.Get(),factor,~0u);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(renderer.vs.Get(),nullptr,0);ctx->PSSetShader(particle.Get(),nullptr,0);
        D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};ctx->RSSetViewports(1,&vp);
        D3D11_RENDER_TARGET_BLEND_DESC source{};const DrawCall draw{3,1,0,0,0,false};
        weather.bound=NorthlightWeather::Kind::Snow;
        check(!weather.drawNativeRain(dev,ctx,draw,source,weather.bound),"Snow blend is owned by the native game");
        weather.bound=NorthlightWeather::Kind::Rain;
        check(weather.drawNativeRain(dev,ctx,draw,source,weather.bound),"Replace native rain colour blend");
        float actualFactor[4]{};UINT sampleMask=0;ComPtr<ID3D11BlendState> restored;
        ctx->OMGetBlendState(&restored,actualFactor,&sampleMask);ctx->OMSetRenderTargets(0,nullptr,nullptr);
        check(restored==original && !std::memcmp(factor,actualFactor,sizeof factor) && sampleMask==~0u &&
              source.SrcBlend==D3D11_BLEND_DEST_COLOR,"Native rain restores the exact blend state");
        check(readTarget(false)==w*h,"Native rain brightens a dark surface and preserves its native alpha operation");
        ctx->CopyResource(staging.Get(),target.texture.Get());
        D3D11_MAPPED_SUBRESOURCE read{};check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Native rain blend readback");
        int red=static_cast<const uint8_t*>(read.pData)[0];ctx->Unmap(staging.Get(),0);
        check(std::abs(red-124)<=1,"Source alpha blends the original rain colour against the dark scene");
        printf("Native rain source-alpha red %d, original destination-alpha channel preserved\n",red);
        rt.SrcBlendAlpha=D3D11_BLEND_DEST_ALPHA;rt.DestBlendAlpha=D3D11_BLEND_SRC_ALPHA;
        ComPtr<ID3D11BlendState> coupled;
        check(SUCCEEDED(dev->CreateBlendState(&bs,&coupled)),"Native rain coupled colour and alpha");
        ctx->ClearRenderTargetView(target.rtv.Get(),background);ctx->OMSetRenderTargets(1,target.rtv.GetAddressOf(),nullptr);
        ctx->OMSetBlendState(coupled.Get(),factor,~0u);
        check(weather.drawNativeRain(dev,ctx,draw,source,weather.bound),"Native rain applies D3D9 coupled alpha");
        ctx->OMSetRenderTargets(0,nullptr,nullptr);ctx->CopyResource(staging.Get(),target.texture.Get());
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Native rain coupled readback");
        const int alpha=static_cast<const uint8_t*>(read.pData)[3];ctx->Unmap(staging.Get(),0);ctx->ClearState();
        check(std::abs(alpha-140)<=1,"Native glow receives rain alpha from the D3D9 source-alpha equation");
        check(Weather::stockRainArt(0x48bddb4cc6574852ull,0x33545844,4,32) &&
              Weather::stockRainArt(0x4242cd30979b5bafull,21,4,32) &&
              !Weather::stockRainArt(0x48bddb4cc6574853ull,0x33545844,4,32) &&
              !Weather::stockRainArt(0x48bddb4cc6574852ull,0x33545844,8,64),
              "Stock rain requires the expected compressed or decoded material and mip dimensions");
        check(Weather::stockSnowArt(0xd2b3bd323266bc3aull,0x33545844,32,32) &&
              Weather::stockSnowArt(0x069cffc0f345604eull,21,32,32) &&
              !Weather::stockSnowArt(0xd2b3bd323266bc3bull,0x33545844,32,32) &&
              !Weather::stockSnowArt(0xd2b3bd323266bc3aull,0x33545844,32,16),
              "Stock snow requires its authored flake mip");
        const auto snowfall=NorthlightWeather::Kind::Snow;
        weather.count(Weather::primitives(300,D3D11_PRIMITIVE_TOPOLOGY_POINTLIST),2,snowfall);
        weather.count(Weather::primitives(300,D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST),1,snowfall);
        weather.count(Weather::primitives(6,D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP),1,snowfall);
        check(weather.observed.primitives==704 && weather.observed.draws==3 && weather.observed.kind==snowfall,
              "Point flakes count once per vertex and triangle submissions count their actual primitives");
        NorthlightWeather::Sample rain;rain.memory=true;rain.memoryKind=NorthlightWeather::Kind::Rain;rain.memoryIntensity=1;
        weather.tracker.frame(rain,.1f);
        check(weather.rainMist(0x404641c553044cfcull,21,8,32) &&
              !weather.rainMist(0x404641c553044cfdull,21,8,32) && !weather.rainMist(0x404641c553044cfcull,21,32,8),
              "Only the identified rain mist art on its native mip layout is suppressed");
        weather.setBackdrop(true);
        check(!weather.rainMist(0x404641c553044cfcull,21,8,32),"Menu weather keeps its original mist");
        weather.setBackdrop(false);
        rain.memoryKind=NorthlightWeather::Kind::Snow;weather.tracker.frame(rain,.1f);
        check(!weather.rainMist(0x404641c553044cfcull,21,8,32),"Snow keeps the same mist art");
    }
    weather.frostStrength=0; const unsigned flakes=capture(1,false);
    weather.strength[1]=0; weather.frostStrength=1;
    for (int i=1;i<=25;++i) weather.lens.advance(1+i*.1,1,true,0,float(w)/h);
    const unsigned frost=capture(3.6,true);
    const float cold=weather.lens.frost;
    for (int i=1;i<=45;++i) weather.lens.advance(3.6+i*.1,1,true,1,float(w)/h);
    const unsigned thawed=capture(8.2,true);
    climate.kind=NorthlightWeather::Kind::Sand;
    const unsigned grains=capture(9,false);
    printf("Weather pixels: snow %u, frost %u, after heating %u, sand %u\n",flakes,frost,thawed,grains);
    check(flakes>35 && frost>100 && weather.lens.frost<cold*.7f && thawed<frost && grains>35,"Weather optics image response");
    weather.lens={};climate.kind=NorthlightWeather::Kind::Rain;
    // A neutral midtone resolves the thin grazing rim above 8-bit quantization.
    background[0]=background[1]=background[2]=.5f;
    auto& lens=weather.lens;lens.primed=true;lens.aspect=float(w)/h;lens.count=1;
    auto& drop=lens.drops[0];drop.x=drop.previousX=lens.aspect*.5f;drop.y=drop.previousY=.65f;
    drop.water=.000625f;drop.runLength=.38f;drop.age=1;drop.life=100;
    weather.strength[0]=1;weather.rivulets=true;
    const unsigned stream=capture(10,false);
    const UINT streamTop=top;
    weather.rivulets=false;
    const unsigned bead=capture(10,false);
    printf("Rain footprint: channel %u pixels from row %u, bead %u from row %u\n",stream,streamTop,bead,top);
    check(bead>0 && stream>bead && streamTop+h/4<top,"Rain channel must extend above the bead");
    const UINT beadWidth=right-left+1,beadHeight=bottom-top+1;
    check(beadWidth>=10 && beadHeight>=10 && std::abs(int(beadWidth)-int(beadHeight))<=2,"Resting bead must have a near-circular footprint");
    printf("Rain lens pixels: channel %u, bead %u (%u x %u)\n",stream,bead,beadWidth,beadHeight);
    Weather backdrop;
    check(backdrop.init(dev),"Backdrop weather shaders");
    backdrop.setBackdrop(true);
    NorthlightWeather::Sample snow;
    snow.memory=true; snow.memoryKind=NorthlightWeather::Kind::Snow; snow.memoryIntensity=.3f;
    for (int i=0;i<60;++i) backdrop.tracker.frame(snow,.1f);
    ctx->ClearRenderTargetView(target.rtv.Get(),background);
    check(backdrop.setBackdropScene("Menu:ui_human") && !backdrop.renderBackdrop(dev,ctx,renderer,target.rtv.Get()),
          "A dry human backdrop ignores incidental snowy texture packets");
    check(backdrop.setBackdropScene("Menu:ui_dwarf") && backdrop.menuClimate.intensity==.3f,
          "A dwarf backdrop selects the authored menu's snowfall");
    check(backdrop.renderBackdrop(dev,ctx,renderer,target.rtv.Get()),"Camera-independent native backdrop lens");
    check(backdrop.backdrop && renderer.targets.w==w && renderer.targets.h==h,"Backdrop weather uses the native target dimensions");
    backdrop.lens.frost=1;
    backdrop.setBackdrop(false);
    check(backdrop.tracker.state().kind==NorthlightWeather::Kind::None && backdrop.lens.frost==0 &&
          backdrop.lens.count==0 && backdrop.sandPoints==0,"World and backdrop weather histories are independent");

    Texture backdropDepth;
    check(backdropDepth.create(dev,w,h,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},false),"Backdrop depth fixture");
    std::vector<float> depths(w*h);
    for (UINT y=0;y<h;++y) std::fill_n(depths.data()+w*y+w/2,w/2,1.f);
    ctx->UpdateSubresource(backdropDepth.texture.Get(),0,nullptr,depths.data(),w*sizeof(float),0);
    float world[256][4]{};
    const float view[]={1,0,0,0,0,0,1,0,0,-1,0,0,0,0,0,1};
    NorthlightEffectRegisters::cameraRows({w,h,1,1,.1f,100,0,1},view,world);
    std::fill_n(world[17],3,1.f);std::fill_n(world[18],3,.5f);
    for (bool performance:{false,true}) {
        auto layer=std::make_unique<Weather>();layer->performance=performance;
        check(layer->init(dev),"Menu precipitation shaders");
        layer->particleSize[0]=layer->particleSize[1]=2.5f;
        for (auto kind:{NorthlightWeather::Kind::Rain,NorthlightWeather::Kind::Snow}) {
            NorthlightWeather::Sample observed; observed.memory=true;observed.memoryKind=kind;observed.memoryIntensity=1;
            layer->tracker={};
            for (int i=0;i<60;++i) layer->tracker.frame(observed,.1f);
            unsigned total=0;
            for (float seconds:{1.f,1.8f,2.6f,3.4f}) {
                ctx->ClearRenderTargetView(target.rtv.Get(),background);
                check(layer->drawPrecipitation(dev,ctx,renderer,target.rtv.Get(),backdropDepth.srv.Get(),world,seconds),
                      "Draw menu precipitation against native depth");
                total+=readTarget(false);
                check(left>=w/2,"Precipitation must stay behind foreground menu geometry");
            }
            printf("Menu %s precipitation (%s): %u visible pixel samples, foreground unchanged\n",
                   NorthlightWeather::kindName(kind),performance?"performance":"quality",total);
            check(total>15,"Open menu depth receives precipitation");
        }
    }
}
static void testTerrainPuddles(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    constexpr UINT w=32,h=16;
    constexpr auto fmt=DXGI_FORMAT_R8G8B8A8_UNORM;
    constexpr auto depthFormat=DXGI_FORMAT_R32_FLOAT;
    constexpr auto groundFormat=DXGI_FORMAT_R32G32B32A32_FLOAT;
    WaterProgram shader;check(shader.init(dev,bytes_TideglassPuddles),"Terrain puddle shader");
    Texture scene,depth,ground,out;
    check(scene.create(dev,1,1,fmt,fmt,{1,0},false) && out.create(dev,w,h,fmt,fmt,{1,0},true) &&
          depth.create(dev,w,h,depthFormat,depthFormat,{1,0},false) &&
          ground.create(dev,1,1,groundFormat,groundFormat,{1,0},false),"Terrain puddle targets");
    const BYTE color[]={128,128,128,77};ctx->UpdateSubresource(scene.texture.Get(),0,nullptr,color,sizeof color,0);
    const float groundCell[]={0,1,0,0};ctx->UpdateSubresource(ground.texture.Get(),0,nullptr,groundCell,sizeof groundCell,0);
    float raw[h][w];
    for (auto &row:raw) for (unsigned x=0;x<w;++x) row[x]=1.01f-1.f/(x<w/2?4.f:3.f);
    ctx->UpdateSubresource(depth.texture.Get(),0,nullptr,raw,sizeof raw[0],0);
    D3D11_TEXTURE2D_DESC desc;out.texture->GetDesc(&desc);
    desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Terrain puddle readback");
    D3D11_BLEND_DESC blend{};blend.RenderTarget[0].RenderTargetWriteMask=7;
    ComPtr<ID3D11BlendState> rgb;check(SUCCEEDED(dev->CreateBlendState(&blend,&rgb)),"Preserve puddle alpha");
    float c[256][4]{};
    c[0][2]=w;c[0][3]=h;c[1][0]=1.f/w;c[1][1]=1.f/h;c[2][0]=c[2][1]=1;
    c[3][0]=1.01f;c[3][1]=-1;c[3][2]=c[3][3]=1;
    c[4][0]=c[5][1]=1;c[6][2]=-1;c[7][2]=4;c[8][3]=1;
    c[16][0]=c[17][1]=1;c[18][2]=-1;c[19][2]=4;c[19][3]=1;
    c[14][2]=1;c[43][0]=c[43][1]=-32;c[43][2]=1.f/64;c[43][3]=GroundMap::kCellSize;c[45][3]=-1;
    constexpr float alpha=77.f/255.f;
    const float clear[]={128.f/255.f,128.f/255.f,128.f/255.f,alpha};
    const D3D11_VIEWPORT viewport{0,0,float(w),float(h),0,1};
    auto measure=[&](float wetness,ID3D11ShaderResourceView *shadow=nullptr,ID3D11ShaderResourceView *actor=nullptr) {
        ctx->ClearRenderTargetView(out.rtv.Get(),clear);
        c[42][0]=wetness;c[42][1]=wetness;c[42][2]=1;
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
        ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        ID3D11ShaderResourceView *inputs[29]={depth.srv.Get(),depth.srv.Get(),scene.srv.Get()};inputs[7]=ground.srv.Get();
        inputs[3]=shadow;
        shader.bind(ctx,inputs);
        ctx->PSSetShaderResources(32,1,&actor);
        ID3D11SamplerState *samplers[16];std::fill_n(samplers,16,renderer.point.Get());ctx->PSSetSamplers(0,16,samplers);
        ctx->RSSetViewports(1,&viewport);ctx->OMSetRenderTargets(1,out.rtv.GetAddressOf(),nullptr);
        ctx->OMSetBlendState(rgb.Get(),nullptr,~0u);ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);ctx->Draw(3,0);ctx->ClearState();
        ctx->CopyResource(staging.Get(),out.texture.Get());
        D3D11_MAPPED_SUBRESOURCE read{};check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Read terrain puddles");
        unsigned changed=0,raised=0,alphaChanged=0;
        for (unsigned y=0;y<h;++y) for (unsigned x=0;x<w;++x) {
            const auto *p=static_cast<const BYTE*>(read.pData)+y*read.RowPitch+x*4;
            if (std::memcmp(p,color,3)) ++(x<w/2?changed:raised);
            alphaChanged+=p[3]!=color[3];
        }
        ctx->Unmap(staging.Get(),0);
        check((shadow || !raised) && !alphaChanged,"Ground passes preserve native alpha and puddles skip raised geometry");
        return changed+raised;
    };
    const auto dry=measure(0),wet=measure(1);
    std::printf("Terrain puddles: %u dry pixels changed, %u wet ground pixels changed\n",dry,wet);
    check(!dry && wet>32,"Rain affects visible ground only");

    // Look up at a pier from just above the water, with no water visible.
    shader={};
    check(shader.init(dev,bytes_TideglassCausticBounce),"Caustic bounce shader");
    auto &rt=blend.RenderTarget[0];
    rt.BlendEnable=TRUE;rt.SrcBlend=D3D11_BLEND_DEST_COLOR;rt.DestBlend=D3D11_BLEND_ONE;
    rt.SrcBlendAlpha=rt.DestBlendAlpha=D3D11_BLEND_ONE;rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
    check(SUCCEEDED(dev->CreateBlendState(&blend,rgb.ReleaseAndGetAddressOf())),"Modulate pier lighting");
    const float cell[]={0,1,3.8f,1};
    ctx->UpdateSubresource(ground.texture.Get(),0,nullptr,cell,sizeof cell,0);
    c[6][2]=c[11][2]=c[11][3]=c[15][2]=c[15][3]=1;
    std::copy_n(c[43],4,c[57]);
    c[58][0]=c[59][1]=.02f;c[60][2]=.001f;c[60][3]=.5f;
    c[64][0]=-1;c[64][2]=1;
    c[20][3]=0;
    check(!measure(0,depth.srv.Get()),"Zero caustic gain preserves the pier");
    c[20][3]=1;
    const auto lit=measure(0,depth.srv.Get());
    std::printf("Caustic bounce: %u pier pixels lit by offscreen water\n",lit);
    check(lit>32,"Offscreen water lights the pier");
    check(!measure(0,ground.srv.Get()),"Shadowed water cannot light the pier");
    Texture actor;
    check(actor.create(dev,1024,1024,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true),"Fine caustic caster");
    std::memcpy(c+187,c+58,3*sizeof(c[0]));
    c[186][1]=-1;
    const float blocked[4]={},open[4]={1,1,1,1};
    ctx->ClearRenderTargetView(actor.rtv.Get(),blocked);
    check(!measure(0,depth.srv.Get(),actor.srv.Get()),"Fine actors shade the pier");
    ctx->ClearRenderTargetView(actor.rtv.Get(),open);
    check(measure(0,depth.srv.Get(),actor.srv.Get())==lit,"Empty fine map leaves the pier lit");
    c[186][1]=0;
    const float dryCell[]={4,1,3.8f,1};
    ctx->UpdateSubresource(ground.texture.Get(),0,nullptr,dryCell,sizeof dryCell,0);
    check(!measure(0,depth.srv.Get()),"Water below the ground cannot light the pier");
}

static void testWaterSky(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    WaterProgram shader; check(shader.init(dev,bytes_TideglassSkyMemory),"Sky memory shader");
    Texture scene,water,opaque,history;
    const auto fmt=DXGI_FORMAT_R8G8B8A8_UNORM;
    check(scene.create(dev,1,1,fmt,fmt,{1,0},false) && history.create(dev,2,8,fmt,fmt,{1,0},true),"Sky history targets");
    for (Texture *d:{&water,&opaque}) check(d->create(dev,1,1,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},false),"Sky depth input");
    const BYTE color[]={80,128,200,255}; ctx->UpdateSubresource(scene.texture.Get(),0,nullptr,color,4,0);
    D3D11_TEXTURE2D_DESC desc; history.texture->GetDesc(&desc);
    desc.BindFlags=0; desc.Usage=D3D11_USAGE_STAGING; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging; check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Sky observation staging");
    float c[256][4]{};
    c[0][2]=c[0][3]=32;c[1][0]=c[1][1]=1.f/32;c[2][0]=c[2][1]=1;
    c[3][0]=1.01f;c[3][1]=-1;c[3][2]=c[3][3]=1;
    c[4][0]=c[5][2]=c[6][1]=c[11][0]=1;
    ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
    auto sample=[&](float wet,float depth) {
        ctx->UpdateSubresource(water.texture.Get(),0,nullptr,&wet,4,0);
        ctx->UpdateSubresource(opaque.texture.Get(),0,nullptr,&depth,4,0);
        ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        ID3D11ShaderResourceView *inputs[19]={water.srv.Get(),opaque.srv.Get(),scene.srv.Get()}; shader.bind(ctx,inputs);
        ID3D11SamplerState *samplers[16]; std::fill_n(samplers,16,renderer.point.Get());ctx->PSSetSamplers(0,16,samplers);
        ctx->VSSetShader(renderer.vs.Get(),nullptr,0);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D11_VIEWPORT vp{0,0,2,8,0,1};ctx->RSSetViewports(1,&vp);ctx->OMSetRenderTargets(1,history.rtv.GetAddressOf(),nullptr);
        ctx->Draw(3,0);ctx->ClearState();ctx->CopyResource(staging.Get(),history.texture.Get());
        D3D11_MAPPED_SUBRESOURCE read{};check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Sky observation readback");
        int observed=0;bool matches=true;
        for (int y=0;y<8;++y) for (int x=0;x<2;++x) {
            const auto *p=static_cast<const BYTE*>(read.pData)+y*read.RowPitch+x*4;
            if (p[3]) { ++observed;matches&=std::memcmp(p,color,4)==0; }
        }
        ctx->Unmap(staging.Get(),0);check(matches,"Observed sky color");return observed;
    };
    const int sky=sample(1,1),liquid=sample(.5f,1),land=sample(1,.5f);
    printf("Water sky memory: %d sky cells, %d from water, %d from land\n",sky,liquid,land);
    check(sky>0 && liquid==0 && land==0,"Water sky observations must exclude liquid and opaque foreground");
    WaterProgram extend;check(extend.init(dev,bytes_TideglassSkyExtend),"Sky extension shader");
    Texture extended;check(extended.create(dev,2,8,fmt,fmt,{1,0},true),"Extended water sky");
    BYTE bands[8][2][4]{};std::memcpy(bands[3][0],color,4);
    ctx->UpdateSubresource(history.texture.Get(),0,nullptr,bands,sizeof bands[0],0);
    ID3D11ShaderResourceView *src[19]{};src[18]=history.srv.Get();extend.bind(ctx,src);
    ctx->PSSetSamplers(3,1,renderer.point.GetAddressOf());ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    D3D11_VIEWPORT vp{0,0,2,8,0,1};ctx->RSSetViewports(1,&vp);ctx->OMSetRenderTargets(1,extended.rtv.GetAddressOf(),nullptr);
    ctx->Draw(3,0);ctx->ClearState();ctx->CopyResource(staging.Get(),extended.texture.Get());
    D3D11_MAPPED_SUBRESOURCE read{};check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Extended sky readback");
    bool correct=true;
    for (unsigned y=0;y<8;++y) {
        const auto *p=static_cast<const BYTE*>(read.pData)+y*read.RowPitch;
        correct&=y==3?std::memcmp(p,color,4)==0:(p[0]==20 && p[1]==32 && p[2]==50 && p[3]==64);
        correct&=p[7]==0;
    }
    ctx->Unmap(staging.Get(),0);check(correct,"Extend only from an observed sky band with premultiplied confidence");
}
static void testWaterRefraction(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    constexpr UINT n=17;
    WaterRefraction fill;check(fill.init(dev),"Water refraction shaders");
    Texture water,opaque,scene;
    for (auto *texture:{&water,&opaque}) check(texture->create(dev,n,n,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},false),"Refraction depths");
    const auto fmt=DXGI_FORMAT_R8G8B8A8_UNORM;
    check(scene.create(dev,n,n,fmt,fmt,{1,0},false),"Refraction scene");
    std::vector<float> depths(n*n,.5f);ctx->UpdateSubresource(water.texture.Get(),0,nullptr,depths.data(),n*4,0);
    std::vector<uint32_t> colour(n*n,0xff00ff00u);
    std::fill(depths.begin(),depths.end(),.8f);
    for (UINT y=6;y<12;++y) for (UINT x=6;x<12;++x) {depths[y*n+x]=.25f;colour[y*n+x]=0xff0000ffu;}
    ctx->UpdateSubresource(opaque.texture.Get(),0,nullptr,depths.data(),n*4,0);
    ctx->UpdateSubresource(scene.texture.Get(),0,nullptr,colour.data(),n*4,0);
    float c[256][4]{};
    c[0][2]=c[0][3]=float(n);c[1][0]=c[1][1]=1.f/n;c[2][0]=c[2][1]=1;
    c[3][0]=c[3][2]=c[3][3]=1;c[3][1]=-1;
    ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
    ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
    ID3D11SamplerState *samplers[16];std::fill_n(samplers,16,renderer.point.Get());ctx->PSSetSamplers(0,16,samplers);
    ctx->VSSetShader(renderer.vs.Get(),nullptr,0);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11ShaderResourceView *inputs[29]={water.srv.Get(),opaque.srv.Get(),scene.srv.Get()};
    check(fill.draw(dev,ctx,renderer,n,n,inputs) && inputs[14] && inputs[15],"Render refraction fill chain");
    auto sample=[&](Texture &t,UINT x,UINT y,UINT channels,UINT channel) {
        D3D11_TEXTURE2D_DESC desc;t.texture->GetDesc(&desc);
        desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Refraction staging");
        ctx->CopyResource(staging.Get(),t.texture.Get());D3D11_MAPPED_SUBRESOURCE m{};
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m)),"Refraction readback");
        auto *row=reinterpret_cast<const uint16_t*>(static_cast<const BYTE*>(m.pData)+y*m.RowPitch);
        float value=DirectX::PackedVector::XMConvertHalfToFloat(row[x*channels+channel]);ctx->Unmap(staging.Get(),0);return value;
    };
    auto &refracted=fill.push[0];
    check(refracted.w==9 && refracted.h==9 && sample(refracted.hit,0,0,2,0)==3 &&
          sample(refracted.hit,4,4,2,0)==4 && sample(refracted.colour,4,4,4,0)==0 &&
          sample(refracted.colour,4,4,4,1)>.99f && sample(refracted.hit,4,4,2,1)>2.9f,
          "Filled refraction must keep submerged colour and thickness behind a dry foreground object");
    ctx->ClearState();
}
static void testWaterFog(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    constexpr UINT n=8;
    constexpr auto fmt=DXGI_FORMAT_R8G8B8A8_UNORM;
    Texture surface,water,solid,fog,result;
    check(surface.create(dev,n,n,fmt,fmt,{1,0},true) && result.create(dev,n,n,fmt,fmt,{1,0},true) &&
          fog.create(dev,n/2,n/2,fmt,fmt,{1,0},true),"Water fog colour targets");
    for (auto *texture:{&water,&solid}) check(texture->create(dev,n,n,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_FLOAT,{1,0},true),"Water fog depth");
    const float scene[]={.25f,.25f,.25f,1},medium[]={.0625f,0,0,.5f},green[]={0,1,0,1},background[]={.9f,0,0,0};
    ctx->ClearRenderTargetView(surface.rtv.Get(),scene);ctx->ClearRenderTargetView(fog.rtv.Get(),medium);
    ctx->ClearRenderTargetView(result.rtv.Get(),green);ctx->ClearRenderTargetView(solid.rtv.Get(),background);
    float depths[n][n];
    for (auto &row:depths) for (UINT x=0;x<n;++x) row[x]=x<n/2?.5f:.95f;
    ctx->UpdateSubresource(water.texture.Get(),0,nullptr,depths,n*sizeof(float),0);
    float c[256][4]{};
    c[0][0]=c[0][1]=1.f/n;c[0][2]=.2f;c[0][3]=100;
    c[1][0]=c[1][1]=c[1][2]=c[2][0]=1;
    c[33][0]=c[33][1]=n;c[33][2]=c[33][3]=n/2;
    ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
    ctx->PSSetSamplers(1,1,renderer.point.GetAddressOf());ctx->PSSetShaderResources(16,1,fog.srv.GetAddressOf());
    ID3D11ShaderResourceView *src[]={surface.srv.Get(),solid.srv.Get()};ctx->PSSetShaderResources(36,2,src);
    ctx->VSSetShader(renderer.vs.Get(),nullptr,0);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    Pass composite;check(composite.create(dev,bytes_WaterFogSurface),"Create water fog composite");
    composite.draw(ctx,result.rtv.Get(),n,n,nullptr,water.srv.Get(),nullptr);ctx->ClearState();
    D3D11_TEXTURE2D_DESC desc;result.texture->GetDesc(&desc);
    desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Water fog staging");
    ctx->CopyResource(staging.Get(),result.texture.Get());D3D11_MAPPED_SUBRESOURCE read{};
    check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Water fog readback");
    const auto *pixels=static_cast<const unsigned char*>(read.pData);
    const bool wet=pixels[0]>=82 && pixels[0]<=86 && pixels[1]>=42 && pixels[1]<=47 && pixels[2]==pixels[1];
    const bool dry=pixels[24]==0 && pixels[25]==255 && pixels[26]==0;
    std::printf("Water fog: submerged receiver %u/%u/%u, opaque foreground %u/%u/%u\n",
                pixels[0],pixels[1],pixels[2],pixels[24],pixels[25],pixels[26]);
    ctx->Unmap(staging.Get(),0);check(wet && dry,"Integrate foreground fog in linear colour only on visible water");
}
static void testWaterAtmosphereOwner(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    constexpr UINT n=32;
    LightingFixture f(dev,ctx,n,n);
    constexpr auto fmt=DXGI_FORMAT_R8G8B8A8_UNORM;
    D3D11_TEXTURE2D_DESC desc;f.scene.texture->GetDesc(&desc);
    auto depthDesc=desc;depthDesc.Format=DXGI_FORMAT_D32_FLOAT;
    Water water;
    check(water.init(dev,"") && renderer.targets.prepare(dev,desc,fmt,depthDesc) &&
          water.targets.prepare(dev,renderer.targets) && renderer.froxels.prepare(dev,n,n,256),
          "Water atmosphere compose targets");
    auto &source=renderer.targets.originalSamples;
    if (!source.srv) check(source.create(dev,n,n,fmt,fmt,{1,0},false),"Opaque refraction scene");
    const float scene[]={.2f,.25f,.3f,.6f};
    ctx->ClearRenderTargetView(f.scene.rtv.Get(),scene);
    ctx->CopyResource(source.texture.Get(),f.scene.texture.Get());
    std::vector<float> depths(n*n,1);
    for (UINT y=0;y<n;++y) for (UINT x=0;x<n/2;++x) depths[y*n+x]=.998f;
    ctx->UpdateSubresource(water.targets.coverage.texture.Get(),0,nullptr,depths.data(),n*4,0);
    std::fill(depths.begin(),depths.end(),.9999f);
    ctx->UpdateSubresource(renderer.targets.depth.texture.Get(),0,nullptr,depths.data(),n*4,0);
    {
        std::vector<uint32_t> ramp(n*n);
        for (UINT y=0;y<n;++y) for (UINT x=0;x<n;++x) ramp[y*n+x]=y>=x?0xffffffff:0xff000000;
        ctx->UpdateSubresource(water.targets.after.texture.Get(),0,nullptr,ramp.data(),4*n,0);
        const float clear[]={.2f,.2f,.2f,.6f};
        ctx->ClearRenderTargetView(f.scene.rtv.Get(),clear);
        float c[256][4]{};
        c[1][0]=c[1][1]=1.f/n;
        ctx->ClearState();ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
        ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        ID3D11SamplerState *samplers[]={renderer.point.Get(),renderer.point.Get(),renderer.linear.Get()};
        ctx->PSSetSamplers(0,3,samplers);
        ID3D11ShaderResourceView *src[]={water.targets.coverage.srv.Get(),renderer.targets.depth.srv.Get(),water.targets.after.srv.Get()};
        water.smooth.bind(ctx,src);
        ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),nullptr);ctx->OMSetBlendState(water.rgb.Get(),nullptr,~0u);
        ctx->VSSetShader(renderer.vs.Get(),nullptr,0);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D11_VIEWPORT vp{0,0,float(n),float(n),0,1};ctx->RSSetViewports(1,&vp);ctx->Draw(3,0);ctx->ClearState();
        const int edge=f.pixel(8,8)[0],flat=f.pixel(4,12)[0],dry=f.pixel(24,24)[0];
        printf("Water FXAA edge %d flat %d dry %d\n",edge,flat,dry);
        check(edge>128 && edge<255 && flat==255 && dry==51,
              "Water FXAA smooths a wet diagonal and preserves dry pixels and flat water");
    }
    const float integrated[]={.1f,.1f,.1f,1};
    auto &volume=renderer.froxels;
    ctx->ClearRenderTargetView(volume.atlas[volume.result].rtv.Get(),integrated);
    f.world[117][3]=256;
    NorthlightWmoContext::Lighting sky{};
    sky.packedAmbient=sky.packedDirect=0xffdddddd;sky.lightDirection[2]=1;sky.dayFraction=.836f;
    float palette[6][3]{};
    for (auto &row:palette) {row[0]=.85f;row[1]=.08f;row[2]=.04f;}
    Config cfg;cfg.enable=cfg.surface=true;cfg.screenReflections=cfg.fineHighlights=cfg.ripples=false;
    cfg.testSeconds=10;
    auto render=[&](int mode,bool host) {
        const float fogged[]={.25f,.75f,.75f,.6f};
        ctx->ClearRenderTargetView(f.scene.rtv.Get(),host?fogged:scene);
        ctx->CopyResource(water.targets.before.texture.Get(),f.scene.texture.Get());
        if (host) ctx->ClearRenderTargetView(f.scene.rtv.Get(),scene);
        renderer.fogRendered=renderer.froxelFogRendered=renderer.waterFogScene=volume.valid=host;
        cfg.waterAtmosphere=mode;water.settings.Override(cfg);
        check(water.compose(dev,ctx,renderer,f.scene.rtv.Get(),f.world,sky,false,true,{},palette),
              "Compose the water material with the available atmosphere");
        const auto wet=f.pixel(n/4,n/2),dry=f.pixel(3*n/4,n/2);
        check(dry==std::array<int,3>{51,64,76} || dry==std::array<int,3>{51,64,77},"Water atmosphere left dry foreground intact");
        check(water.foggedSurface==host && water.filteredSurface==(!host && mode!=0),
              "Only the owner of the water distance segment draws its atmosphere");
        if (host) {
            ctx->CopyResource(f.scene.texture.Get(),water.targets.before.texture.Get());
            check(f.pixel(n/4,n/2)==std::array<int,3>{64,191,191},"Water composition preserved the fogged shoreline snapshot");
        }
        return wet;
    };
    const auto material=render(1,false),host=render(1,true),reference=render(0,true);
    renderer.fogRendered=renderer.froxelFogRendered=renderer.waterFogScene=volume.valid=false;
    std::printf("WaterAtmosphere=1 distant water: material %d/%d/%d, host fog %d/%d/%d, host reference %d/%d/%d\n",
        material[0],material[1],material[2],host[0],host[1],host[2],reference[0],reference[1],reference[2]);
    check(host==reference && std::abs(host[0]-89)<=1 && host[0]==host[1] && host[1]==host[2] &&
          std::abs(material[0]-host[0])+std::abs(material[1]-host[1])+std::abs(material[2]-host[2])>30,
          "Host fog attenuates mode 1 water to the same optical endpoint as the world");
    // At depth .998 the .1..100 projection puts the water at 33.36 yards.
    // The native ramp still has half visibility here before the density power.
    cfg.waterGameFog=true;
    f.world[25][0]=-.015f;f.world[25][1]=1;f.world[25][2]=1;f.world[25][3]=1;
    f.world[26][1]=1;
    const auto linear=render(2,false);
    f.world[25][2]=4;
    const auto dense=render(2,false);
    f.world[25][0]=-.04f;
    const auto horizon=render(2,false);
    std::printf("Water visibility green: linear %d dense %d horizon %d\n",linear[1],dense[1],horizon[1]);
    check(dense[1]>linear[1]+15 && horizon[1]>=250 && horizon[0]<5 && horizon[2]<5 &&
          std::abs(dense[1]-horizon[1])<20,"Distant water follows the native powered fog ramp to the horizon");
}
static void testDirectWaterFog(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    constexpr UINT n=32;
    LightingFixture f(dev,ctx,n,n);
    Water water;check(water.init(dev,""),"Direct water fog material");
    Config cfg;cfg.enable=cfg.surface=true;cfg.screenReflections=cfg.fineHighlights=cfg.ripples=false;
    cfg.waterAtmosphere=1;water.settings.Override(cfg);
    Texture field;
    constexpr auto fmt=DXGI_FORMAT_R32G32B32A32_FLOAT;
    check(field.create(dev,1,1,fmt,fmt,{1,0},true),"Water march region");
    const float ground[]={0,.1f,0,32};ctx->ClearRenderTargetView(field.rtv.Get(),ground);
    f.world[15][2]=12;f.world[27][0]=1;
    f.world[31][0]=f.world[31][1]=-256;f.world[31][2]=1.f/(64*8);
    f.world[21][3]=128;f.world[52][0]=1;f.world[58][0]=.5f;f.world[58][1]=1;f.world[58][2]=.25f;f.world[58][3]=.5f;
    for (unsigned i=0;i<3;++i) f.world[18][i]=.2f;
    NorthlightForever::Frame authored;authored.valid=true;
    auto &layer=authored.layer[0];layer.flag[2]=layer.flag[3]=1;
    layer.p[1]=20;layer.p[5]=20;layer.p[7]=-20;layer.color[1][2]=layer.color[3][2]=.85f;
    NorthlightForever::constants(authored,f.world+116,128,0);
    LampConstants lamps;lamps.position[0][2]=6;lamps.position[0][3]=3;
    lamps.colour[0][0]=2;lamps.fogExtinction[0]=.8f;
    const auto depth=[](float d) {return (100.f-10.f/d)/99.9f;};
    D3D11_TEXTURE2D_DESC sampleDesc{1,1,1,1,DXGI_FORMAT_R16G16B16A16_FLOAT,{1,0},D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ,0};
    ComPtr<ID3D11Texture2D> staging;check(SUCCEEDED(dev->CreateTexture2D(&sampleDesc,nullptr,&staging)),"Water medium sample");
    const auto sample=[&](const Texture &src) {
        const D3D11_BOX box{n/4,n/4,0,n/4+1,n/4+1,1};
        ctx->CopySubresourceRegion(staging.Get(),0,0,0,0,src.texture.Get(),0,&box);
        D3D11_MAPPED_SUBRESOURCE read{};
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Read water optical depth");
        std::array<float,4> value{};
        for (int i=0;i<4;++i) value[i]=DirectX::PackedVector::XMConvertHalfToFloat(static_cast<const uint16_t*>(read.pData)[i]);
        ctx->Unmap(staging.Get(),0);return value;
    };
    const auto world=[&](float distance,bool retain) {
        f.clear();ctx->ClearDepthStencilView(f.depth.Get(),D3D11_CLEAR_DEPTH,depth(distance),0);
        renderer.waterFogRequested=retain;renderer.targets.fogHistory.valid=false;
        check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,
              nullptr,nullptr,nullptr,field.srv.Get(),&lamps,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,"Water") &&
              renderer.fogRendered && !renderer.froxelFogRendered && renderer.lampFogRendered,"World uses its direct march and local lamp");
        return sample(renderer.targets.fog);
    };
    for (int mode:{1,2}) {
        f.world[21][0]=float(mode);
        const auto nearFog=world(2,false),farFog=world(12,false),opaque=world(24,true);
        check(water.targets.prepare(dev,renderer.targets),"Direct water coverage");
        const auto liquid=[&](float distance) {
            const float z[]={depth(distance),0,0,0};ctx->ClearRenderTargetView(water.targets.coverage.rtv.Get(),z);
            float palette[6][3]{};NorthlightWmoContext::Lighting sky{};
            check(water.compose(dev,ctx,renderer,f.scene.rtv.Get(),f.world,sky,false,true,{},palette) &&
                  water.foggedSurface && !water.filteredSurface,"Default march owns the water endpoint");
            return sample(water.targets.medium);
        };
        const auto wetNear=liquid(2),wetFar=liquid(12);
        std::printf("Direct %s water: near/far T %.4f/%.4f, red scattering %.4f/%.4f, opaque T %.4f\n",
            mode==2?"authored":"regional",wetNear[3],wetFar[3],wetNear[0],wetFar[0],opaque[3]);
        check(farFog[0]>nearFog[0]+.03f && sample(renderer.targets.fog)==opaque,"Local lamp stops at the receiver and opaque medium survives water");
        for (unsigned i=0;i<4;++i) check(std::abs(nearFog[i]-wetNear[i])<.001f && std::abs(farFog[i]-wetFar[i])<.001f,
              "Direct water and opaque receiver have identical scattering and transmission at equal depth");
    }
}
static void testClouds(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    CloudLayer clouds;
    check(clouds.init(dev),"Cloud noise atlas");
    const UINT n=32;
    Texture scene;
    check(scene.create(dev,n,n,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},true),"Cloud test target");
    D3D11_TEXTURE2D_DESC desc; scene.texture->GetDesc(&desc);
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ; desc.Usage=D3D11_USAGE_STAGING; desc.BindFlags=0;
    ComPtr<ID3D11Texture2D> staging,depth;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"Cloud test readback");
    desc.Usage=D3D11_USAGE_DEFAULT; desc.CPUAccessFlags=0; desc.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    desc.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;
    ComPtr<ID3D11DepthStencilView> dsv;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&depth)) && SUCCEEDED(dev->CreateDepthStencilView(depth.Get(),nullptr,&dsv)),"Cloud test depth");
    auto sample=[&](bool sky,bool art,float coverage,float cameraZ,bool moon) {
        float rows[256][4]{},world[256][4]{};
        const float identity[]={1,0,0,0, 0,1,0,0, 0,0,sky?1.f:-1.f,0, 0,0,cameraZ,1};
        NorthlightEffectRegisters::Screen screen{n,n,1,1,.1f,100,0,1};
        NorthlightEffectRegisters::contactRows(screen,0,0,0,rows);
        NorthlightEffectRegisters::cameraRows(screen,identity,world);
        world[16][2]=1; world[16][3]=float(moon); world[165][2]=moon?-1.f:1.f;
        world[161][2]=moon?1.f:-1.f; world[165][3]=float(!moon);
        world[160][0]=coverage; world[160][1]=520;
        std::fill_n(world[17],3,1.f); std::fill_n(world[18],3,.25f);
        const float rgba[]={.75f,.75f,.75f,.6f};
        ctx->ClearRenderTargetView(scene.rtv.Get(),rgba); ctx->ClearDepthStencilView(dsv.Get(),D3D11_CLEAR_DEPTH,sky?1.f:.5f,0);
        clouds.artwork=art;
        check(renderer.render(dev,ctx,scene.rtv.Get(),dsv.Get(),rows,world,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,
                              nullptr,nullptr,nullptr,coverage?&clouds:nullptr),"Cloud world pass");
        ctx->CopyResource(staging.Get(),scene.texture.Get());
        D3D11_MAPPED_SUBRESOURCE read{};
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Cloud test map");
        auto *pixel=static_cast<const uint8_t*>(read.pData)+(n/2)*read.RowPitch+(n/2)*4;
        int red=pixel[0],alpha=pixel[3]; ctx->Unmap(staging.Get(),0); check(alpha==153,"Cloud pass changed alpha");
        return red;
    };
    const int clear=sample(false,false,0,0,false);
    const int sun=sample(false,false,1,0,false),moon=sample(false,false,1,0,true);
    const int hidden=sample(true,false,1,0,false),sky=sample(true,true,1,0,false);
    printf("Cloud readback: clear %d, sun-shadow %d, moon-shadow %d, sky off %d, sky on %d\n",clear,sun,moon,hidden,sky);
    check(clear>180 && sun<clear-15 && moon<clear-15 && std::abs(hidden-clear)<=1 && sky<hidden-15 &&
          std::abs(sample(false,true,1,700,false)-clear)<=1 && sample(false,true,1,0,false)==sun,"Cloud shadow, sky mask and altitude");

    // A uniform noise volume isolates the raymarch and its blend with the base fog.
    Texture field;
    check(field.create(dev,1,1,DXGI_FORMAT_R32G32B32A32_FLOAT,DXGI_FORMAT_R32G32B32A32_FLOAT,{1,0},false),"Fog field");
    D3D11_TEXTURE3D_DESC volume{1,1,1,1,DXGI_FORMAT_R8_UNORM,D3D11_USAGE_IMMUTABLE,D3D11_BIND_SHADER_RESOURCE,0,0};
    uint8_t full=255;
    D3D11_SUBRESOURCE_DATA noiseData{&full,1,1};
    ComPtr<ID3D11Texture3D> noise;
    ComPtr<ID3D11ShaderResourceView> noiseView;
    check(SUCCEEDED(dev->CreateTexture3D(&volume,&noiseData,&noise)) && SUCCEEDED(dev->CreateShaderResourceView(noise.Get(),nullptr,&noiseView)),"Fog noise");
    auto bankPixel=[&](bool enabled,float height,float tag) {
        float rows[256][4]{},world[256][4]{};
        const float basis[]={0,1,0,0, 0,0,1,0, 1,0,0,0, 0,0,height,1};
        NorthlightEffectRegisters::Screen screen{n,n,1,1,.1f,100,0,1};
        NorthlightEffectRegisters::cameraRows(screen,basis,world);
        NorthlightEffectRegisters::contactRows(screen,0,0,0,rows);
        world[15][2]=height; world[21][0]=1; world[21][3]=100;
        world[27][0]=1; world[31][0]=world[31][1]=-256; world[31][2]=1.f/512;
        world[58][1]=1; world[59][3]=.002f;
        NorthlightFogClouds::Frame bank{};
        bank.height=12; bank.sigmaMax=.08f; bank.sharpness=4; bank.threshold=.25f;
        bank.invLarge=1/192.f; bank.invSmall=1/48.f;
        NorthlightFogClouds::shaderConstants(bank,world+59);
        const float node[]={0,0,0,tag}; ctx->UpdateSubresource(field.texture.Get(),0,nullptr,node,sizeof node,0);
        const float white[]={1,1,1,.6f}; ctx->ClearRenderTargetView(scene.rtv.Get(),white);
        ctx->ClearDepthStencilView(dsv.Get(),D3D11_CLEAR_DEPTH,1,0);
        check(renderer.render(dev,ctx,scene.rtv.Get(),dsv.Get(),rows,world,nullptr,nullptr,nullptr,nullptr,nullptr,
                              field.srv.Get(),nullptr,nullptr,nullptr,nullptr,enabled?noiseView.Get():nullptr),"Fog bank pass");
        ctx->CopyResource(staging.Get(),scene.texture.Get());
        D3D11_MAPPED_SUBRESOURCE read{};
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"Fog bank map");
        auto *pixel=static_cast<const uint8_t*>(read.pData)+(n/2)*read.RowPitch+(n/2)*4;
        int red=pixel[0],alpha=pixel[3]; ctx->Unmap(staging.Get(),0);
        check(alpha==153,"Fog bank changed alpha");
        return red;
    };
    int base=bankPixel(false,4,1.25f),ground=bankPixel(true,4,1.25f);
    printf("Fog bank readback: base %d, ground %d\n",base,ground);
    check(ground<base-15 && bankPixel(true,90,1.25f)==bankPixel(false,90,1.25f) &&
          bankPixel(true,4,0)==bankPixel(false,4,0),"Fog bank altitude, coverage and attenuation");
}
static void testStaticCutouts(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    const float vertices[][5]={{-1,1,.5f,0,0},{3,1,.5f,2,0},{-1,-3,.5f,0,2}};
    D3D11_BUFFER_DESC bd{}; bd.ByteWidth=sizeof vertices; bd.BindFlags=D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA data{vertices,0,0};
    ComPtr<ID3D11Buffer> vertex,vsConstants,psConstants;
    check(SUCCEEDED(dev->CreateBuffer(&bd,&data,&vertex)),"Static cutout triangle");
    bd.ByteWidth=8*16; bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    float transforms[8][4]{};
    for (unsigned i=0;i<4;++i) transforms[i][i]=1;
    for (unsigned i=0;i<3;++i) transforms[4+i][i]=1;
    data.pSysMem=transforms;
    check(SUCCEEDED(dev->CreateBuffer(&bd,&data,&vsConstants)),"Static cutout projection");
    bd.ByteWidth=16;
    float material[]={0,0,0,.5f}; data.pSysMem=material;
    check(SUCCEEDED(dev->CreateBuffer(&bd,&data,&psConstants)),"Static cutout material");
    Texture alpha;
    check(alpha.create(dev,2,1,DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},false),"Static alpha art");
    const uint32_t pixels[]={0x00ffffff,0xffffffff};
    ctx->UpdateSubresource(alpha.texture.Get(),0,nullptr,pixels,8,0);
    D3D11_TEXTURE2D_DESC td{}; td.Width=td.Height=8; td.ArraySize=td.MipLevels=td.SampleDesc.Count=1;
    td.Format=DXGI_FORMAT_D32_FLOAT; td.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    ComPtr<ID3D11Texture2D> depth,staging;
    ComPtr<ID3D11DepthStencilView> dsv;
    check(SUCCEEDED(dev->CreateTexture2D(&td,nullptr,&depth)) &&
          SUCCEEDED(dev->CreateDepthStencilView(depth.Get(),nullptr,&dsv)),"Static cutout depth");
    td.BindFlags=0; td.Usage=D3D11_USAGE_STAGING; td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    check(SUCCEEDED(dev->CreateTexture2D(&td,nullptr,&staging)),"Static depth readback");
    for (unsigned mode=0;mode<5;++mode) {
        const bool point=mode==0||mode>=3;
        const auto *vsBytes=point?bytes_PointProject:bytes_ProjectCaster;
        const size_t vsSize=point?sizeof bytes_PointProject:sizeof bytes_ProjectCaster;
        const auto *psBytes=mode==4?bytes_PointSolid:point?bytes_PointCutout:mode==1?bytes_StaticCasterPS:bytes_StaticCasterOpaquePS;
        const size_t psSize=mode==4?sizeof bytes_PointSolid:point?sizeof bytes_PointCutout:mode==1?sizeof bytes_StaticCasterPS:sizeof bytes_StaticCasterOpaquePS;
        if (mode==3) {
            transforms[7][0]=.625f; transforms[7][1]=-.125f; transforms[7][2]=.5f; transforms[7][3]=.16f;
            ctx->UpdateSubresource(vsConstants.Get(),0,nullptr,transforms,0,0);
        }
        ComPtr<ID3D11VertexShader> vs; ComPtr<ID3D11PixelShader> ps; ComPtr<ID3D11InputLayout> layout;
        D3D11_INPUT_ELEMENT_DESC fields[]={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0}};
        check(SUCCEEDED(dev->CreateVertexShader(vsBytes,vsSize,nullptr,&vs)) &&
              SUCCEEDED(dev->CreatePixelShader(psBytes,psSize,nullptr,&ps)) &&
              SUCCEEDED(dev->CreateInputLayout(fields,2,vsBytes,vsSize,&layout)),"Static cutout shader linkage");
        ctx->ClearState(); ctx->ClearDepthStencilView(dsv.Get(),D3D11_CLEAR_DEPTH,1,0);
        D3D11_VIEWPORT vp{0,0,8,8,0,1}; ctx->RSSetViewports(1,&vp);
        UINT stride=20,offset=0;
        ctx->IASetInputLayout(layout.Get()); ctx->IASetVertexBuffers(0,1,vertex.GetAddressOf(),&stride,&offset);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs.Get(),nullptr,0); ctx->VSSetConstantBuffers(0,1,vsConstants.GetAddressOf());
        ctx->PSSetShader(ps.Get(),nullptr,0); ctx->PSSetConstantBuffers(0,1,psConstants.GetAddressOf());
        ctx->PSSetShaderResources(0,1,alpha.srv.GetAddressOf()); ctx->PSSetSamplers(0,1,renderer.point.GetAddressOf());
        ctx->OMSetRenderTargets(0,nullptr,dsv.Get()); ctx->Draw(3,0); ctx->ClearState();
        ctx->CopyResource(staging.Get(),depth.Get());
        D3D11_MAPPED_SUBRESOURCE map{}; check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&map)),"Static cutout readback");
        auto row=reinterpret_cast<const float *>(static_cast<const uint8_t *>(map.pData)+4*map.RowPitch);
        const float left=row[2],right=row[6]; ctx->Unmap(staging.Get(),0);
        check(left==(mode==2||mode==4?.5f:1.f) && right==(mode>=3?1.f:.5f),"Point gap, alpha cutout and opaque depth linkage");
    }
    std::printf("Static caster linkage: point and directional alpha cutouts, opaque depth passed\n");
}
static void testNativeLights(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx) {
    NativeLighting native;
    native.init(dev);
    check(native.partial,"D3D11 partial constant buffer updates");
    struct Rows { float c[31][4]{}; } rows;
    rows.c[17][0]=.8f; rows.c[17][1]=.4f; rows.c[17][2]=.2f;
    rows.c[21][0]=2; rows.c[21][1]=3; rows.c[21][2]=4;
    rows.c[25][0]=1; rows.c[26][0]=.7f; rows.c[27][0]=.03f;
    float world[256][4]{};
    for (int i=0;i<4;++i) world[3+i][i]=1;
    native.begin("Test");
    native.observe(rows,1,world,{});
    check(native.tracker.count==1,"Native light bank decode");
    const auto now=GetTickCount();
    native.tracker.publish(now);
    native.tracker.publish(now+50);
    check(native.tracker.outputCount==1 && !NorthlightPointShadow::eligible(native.tracker.output[0]),"Unshadowed held light");
    native.tracker.attachedShadows=true;
    native.tracker.publish(now+60);
    check(native.tracker.outputCount==1 && NorthlightPointShadow::eligible(native.tracker.output[0]) &&
          NorthlightPointShadow::attachedInner(native.tracker.output[0],40)==.01f*40,"Attached light shadow eligibility and gap");
    const auto light=NorthlightEquipmentLights::light(native.tracker.entries[0].source,1,.5f);
    float constants[256][4]{};
    std::copy_n(rows.c[0],31*4,constants[0]); constants[128][2]=37;
    D3D11_BUFFER_DESC desc{}; desc.ByteWidth=sizeof constants; desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SUBRESOURCE_DATA data{constants,0,0};
    ComPtr<ID3D11Buffer> buffer;
    check(SUCCEEDED(dev->CreateBuffer(&desc,&data,&buffer)),"Native lighting fixture constants");
    const UINT firstConstant=0,constantCount=256;
    ctx->VSSetConstantBuffers1(0,1,buffer.GetAddressOf(),&firstConstant,&constantCount);
    auto restore=native.bind(dev,ctx,buffer.Get(),rows,1,world,&light,1,constantCount);
    check(restore==buffer,"Native light ownership binding");
    ComPtr<ID3D11Buffer> bound; UINT actualFirst=0,actualCount=0;
    ctx->VSGetConstantBuffers1(0,1,&bound,&actualFirst,&actualCount);
    check(bound==native.replacement && actualFirst==firstConstant && actualCount==constantCount,"Native light replacement constant range");
    desc.BindFlags=0; desc.Usage=D3D11_USAGE_STAGING; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Buffer> staging;
    check(SUCCEEDED(dev->CreateBuffer(&desc,nullptr,&staging)),"Native constants readback");
    ctx->CopyResource(staging.Get(),native.replacement.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"Native constants map");
    const auto *pixels=static_cast<const float *>(mapped.pData);
    std::printf("Native ownership readback RGB %.4f, unrelated %.4f\n",pixels[17*4],pixels[128*4+2]);
    check(std::abs(pixels[17*4]-.4f)<.0001f && pixels[128*4+2]==37,"Native ownership preserves unrelated constants");
    ctx->Unmap(staging.Get(),0);
    ctx->VSSetConstantBuffers1(0,1,restore.GetAddressOf(),&firstConstant,&constantCount);
    ctx->CopyResource(staging.Get(),buffer.Get());
    check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"Native original constants map");
    check(std::memcmp(mapped.pData,constants,sizeof constants)==0,"Native source constants preserved");
    ctx->Unmap(staging.Get(),0);
    auto& tracked=native.tracker.entries[0];
    tracked.gain=1;
    native.tracker.publish(tracked.seen);
    rows.c[21][0]+=.025f;
    native.observe(rows,1,world,{});
    check(native.bind(dev,ctx,buffer.Get(),rows,1,world,&light,1,constantCount)==buffer,"Moving emitter retains ownership");
    ctx->VSSetConstantBuffers1(0,1,buffer.GetAddressOf(),&firstConstant,&constantCount);
    auto unrelated=light; ++unrelated.sourceId;
    check(!native.bind(dev,ctx,buffer.Get(),rows,1,world,&unrelated,1,constantCount),"Other identity retains native RGB");
    ctx->ClearState();
    std::printf("Native light ownership: 50%% transferred, source and unrelated rows preserved\n");
}
static void testHud(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    HdrHud hud;
    check(hud.init(dev),"Encoded HUD shader");
    const char vertex[]=R"(struct V { float4 p:SV_Position; float4 tint:COLOR0; float4 secondary:COLOR1; float4 uv:TEXCOORD0; };
        V main(uint i:SV_VertexID) { V v; v.uv=float4(float2((i<<1)&2,i&2),0,0); v.p=float4(v.uv.xy*float2(2,-2)+float2(-1,1),.5,1);
        v.tint=v.secondary=1; return v; })";
    ComPtr<ID3DBlob> blob;
    ComPtr<ID3D11VertexShader> vs;
    check(SUCCEEDED(D3DCompile(vertex,sizeof vertex,nullptr,nullptr,nullptr,"main","vs_5_0",0,0,&blob,nullptr)) &&
          SUCCEEDED(dev->CreateVertexShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&vs)),"HUD test vertex shader");
    constexpr auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
    Texture art,resolve;
    check(art.create(dev,1,1,fmt,fmt,{1,0},true) && resolve.create(dev,4,4,fmt,fmt,{1,0},false),"HUD test textures");
    D3D11_TEXTURE2D_DESC desc; resolve.texture->GetDesc(&desc);
    desc.BindFlags=0; desc.Usage=D3D11_USAGE_STAGING; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> readback;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&readback)),"HUD test readback");
    for (UINT samples:{1u,4u}) for (auto source:{D3D11_BLEND_SRC_ALPHA,D3D11_BLEND_ONE})
    for (bool occluded:{false,true}) for (float opacity:{.5f,1.5f}) {
        Texture frame;
        check(frame.create(dev,4,4,fmt,fmt,{samples,0},true),"HUD framebuffer");
        D3D11_TEXTURE2D_DESC depthDesc{}; frame.texture->GetDesc(&depthDesc);
        depthDesc.Format=DXGI_FORMAT_D24_UNORM_S8_UINT; depthDesc.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        ComPtr<ID3D11Texture2D> depth;
        ComPtr<ID3D11DepthStencilView> worldDepth;
        check(SUCCEEDED(dev->CreateTexture2D(&depthDesc,nullptr,&depth)) &&
              SUCCEEDED(dev->CreateDepthStencilView(depth.Get(),nullptr,&worldDepth)),"World text depth");
        // Red is a light glyph on dark grey. Green and blue are a dark
        // panel over white and a highlight above the legacy UNORM range.
        const float bg[]={.25f,1.f,1.5f,.375f},coverage=std::min(opacity,1.f);
        const float ink=source==D3D11_BLEND_ONE?.8f*coverage:.8f,rgba[]={ink,0,0,opacity};
        ctx->ClearRenderTargetView(frame.rtv.Get(),bg); ctx->ClearRenderTargetView(art.rtv.Get(),rgba);
        ctx->ClearDepthStencilView(worldDepth.Get(),D3D11_CLEAR_DEPTH,occluded?.25f:1.f,0);
        D3D11_BLEND_DESC bs{}; auto &rt=bs.RenderTarget[0];
        rt.BlendEnable=TRUE; rt.SrcBlend=source; rt.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD; rt.SrcBlendAlpha=D3D11_BLEND_ZERO; rt.DestBlendAlpha=D3D11_BLEND_ONE;
        rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        ComPtr<ID3D11BlendState> blend;
        check(SUCCEEDED(dev->CreateBlendState(&bs,&blend)),"HUD blend state");
        ctx->ClearState(); ctx->OMSetBlendState(blend.Get(),nullptr,5);
        ctx->OMSetRenderTargets(1,frame.rtv.GetAddressOf(),worldDepth.Get()); ctx->VSSetShader(vs.Get(),nullptr,0);
        D3D11_VIEWPORT vp{0,0,4,4,0,1}; ctx->RSSetViewports(1,&vp);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->PSSetShaderResources(0,1,art.srv.GetAddressOf()); ctx->PSSetSamplers(0,1,renderer.point.GetAddressOf());
        struct Triangle { void submit(ID3D11DeviceContext *ctx) const { ctx->Draw(3,0); } };
        check(hud.draw(ctx,frame.rtv.Get(),nullptr,Triangle{}),"Native HUD draw");
        ComPtr<ID3D11BlendState> restored; UINT mask=0; ctx->OMGetBlendState(&restored,nullptr,&mask);
        ComPtr<ID3D11DepthStencilView> restoredDepth; ctx->OMGetRenderTargets(0,nullptr,&restoredDepth);
        check(restored==blend && mask==5 && restoredDepth==worldDepth,"World text depth, sample mask and blend state restoration");
        ctx->ClearState();
        if (samples>1) ctx->ResolveSubresource(resolve.texture.Get(),0,frame.texture.Get(),0,fmt);
        else ctx->CopyResource(resolve.texture.Get(),frame.texture.Get());
        ctx->CopyResource(readback.Get(),resolve.texture.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(SUCCEEDED(ctx->Map(readback.Get(),0,D3D11_MAP_READ,0,&mapped)),"HUD image readback");
        auto *p=static_cast<const uint16_t *>(mapped.pData);
        const float alpha=DirectX::PackedVector::XMConvertHalfToFloat(p[3]);
        for (int channel=0;channel<3;++channel) {
            const float actual=DirectX::PackedVector::XMConvertHalfToFloat(p[channel]);
            const float weight=occluded?0.f:coverage*(samples==4?.5f:1.f);
            const float expected=bg[channel]*(1-weight)+(channel==0?.8f:0.f)*weight;
            check(std::abs(actual-expected)<.002f,"Native HUD opacity, depth and per-sample coverage");
        }
        ctx->Unmap(readback.Get(),0);
        check(alpha==.375f,"Native HUD destination alpha");
    }
}
static void testWorldEmission(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    WorldEmission emission;
    check(emission.init(dev),"World emission shaders");
    const char fixture[]=R"(
        Texture2D<float4> art:register(t0);
        float4 trailingVS(uint i:SV_VertexID,uint instance:SV_InstanceID):SV_Position {
            float2 uv=float2((i<<1)&2,i&2);
            return float4(uv*float2(2,-2)+float2(-1,1),instance?.875:0,1);
        }
        float4 main(float4 p:SV_Position):SV_Target {
            clip(p.x-4);
            return float4(p.x>7?3.0:.5,.25,.125,p.z==.875?0:.5)*art.Load(int3(0,0,0)).r;
        }
        struct Layers {float4 color:SV_Target0; float4 opacity:SV_Target1;};
        Layers mrt(float4 p:SV_Position) {Layers o; o.color=main(p); o.opacity=o.color; return o;}
    )";
    ComPtr<ID3DBlob> code;
    ComPtr<ID3D11PixelShader> native;
    check(SUCCEEDED(D3DCompile(fixture,sizeof fixture,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&code,nullptr)) &&
          SUCCEEDED(dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&native)),"World emitter fixture shader");
    const auto sampled=SkyEmission::sampledTextures(code->GetBufferPointer(),code->GetBufferSize());
    check(sampled==1,"Only the sampled flame texture is eligible");
    ComPtr<ID3D11PixelShader> withOpacity;
    code.Reset();
    check(SUCCEEDED(D3DCompile(fixture,sizeof fixture,nullptr,nullptr,nullptr,"mrt","ps_5_0",0,0,&code,nullptr)) &&
          SUCCEEDED(dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&withOpacity)),"World emitter opacity fixture shader");
    ComPtr<ID3D11VertexShader> trailing;
    check(SUCCEEDED(D3DCompile(fixture,sizeof fixture,nullptr,nullptr,nullptr,"trailingVS","vs_5_0",0,0,
                               code.ReleaseAndGetAddressOf(),nullptr)) &&
          SUCCEEDED(dev->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&trailing)),
          "World emitter trailing transparent instance");
    Texture art;
    constexpr auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
    constexpr auto artFormat=DXGI_FORMAT_B8G8R8A8_UNORM;
    check(art.create(dev,1,1,artFormat,artFormat,{1,0},false),"World emitter fixture texture");
    const uint8_t bytes[]={64,128,255,255};
    ctx->UpdateSubresource(art.texture.Get(),0,nullptr,bytes,sizeof bytes,0);
    uint64_t hash=14695981039346656037ull;
    for (auto index:{2,1,0,3}) hash=(hash^bytes[index])*1099511628211ull;
    const NorthlightEmission::Entry entry{hash,1,1,0,NorthlightEmission::Glow};
    const unsigned header[]={0x31454c4e,1,sizeof entry,1};
    wchar_t temporary[MAX_PATH]{},file[MAX_PATH]{};
    check(GetTempPathW(MAX_PATH,temporary) && GetTempFileNameW(temporary,L"nle",0,file),"World emitter fixture catalog path");
    {
        std::ofstream out(std::filesystem::path(file),std::ios::binary);
        out.write(reinterpret_cast<const char *>(header),sizeof header);
        out.write(reinterpret_cast<const char *>(&entry),sizeof entry);
    }
    SkyEmission identity;
    const bool loaded=identity.catalog.read(file);
    DeleteFileW(file);
    check(loaded,"World emitter fixture catalog");
    for (UINT samples:{1u,4u}) for (unsigned mode:{0u,1u,2u,3u,4u,5u,6u,7u,8u,9u,10u}) {
        const bool over=mode>=1&&mode<=4;
        Texture color,resolve;
        check(color.create(dev,8,8,fmt,fmt,{samples,0},true) && resolve.create(dev,8,8,fmt,fmt,{1,0},false),"HDR emitter targets");
        D3D11_TEXTURE2D_DESC desc{}; color.texture->GetDesc(&desc);
        desc.Format=DXGI_FORMAT_D24_UNORM_S8_UINT; desc.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        ComPtr<ID3D11Texture2D> depth;
        ComPtr<ID3D11DepthStencilView> dsv;
        check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&depth)) && SUCCEEDED(dev->CreateDepthStencilView(depth.Get(),nullptr,&dsv)),"HDR emitter depth");
        resolve.texture->GetDesc(&desc); desc.BindFlags=0; desc.Usage=D3D11_USAGE_STAGING; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;
        check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"HDR emitter readback texture");
        D3D11_BLEND_DESC bs{}; auto &rt=bs.RenderTarget[0];
        rt.BlendEnable=TRUE; rt.SrcBlend=mode==2?D3D11_BLEND_ONE:D3D11_BLEND_SRC_ALPHA;
        rt.DestBlend=over?D3D11_BLEND_INV_SRC_ALPHA:D3D11_BLEND_ONE;
        rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha=(mode==3||mode==4)?D3D11_BLEND_SRC_ALPHA:D3D11_BLEND_ONE;
        rt.DestBlendAlpha=over?D3D11_BLEND_INV_SRC_ALPHA:mode==7?D3D11_BLEND_ONE:D3D11_BLEND_ZERO;
        rt.RenderTargetWriteMask=(mode==3||mode==6)?7:D3D11_COLOR_WRITE_ENABLE_ALL;
        ComPtr<ID3D11BlendState> blend;
        check(SUCCEEDED(dev->CreateBlendState(&bs,&blend)),"HDR emitter native blend state");
        D3D11_DEPTH_STENCIL_DESC depthState{};
        depthState.DepthEnable=TRUE; depthState.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO; depthState.DepthFunc=D3D11_COMPARISON_LESS;
        ComPtr<ID3D11DepthStencilState> readOnly;
        check(SUCCEEDED(dev->CreateDepthStencilState(&depthState,&readOnly)),"HDR emitter read-only scene depth");
        const float background[]={.125f,.125f,.125f,.375f};
        ctx->ClearRenderTargetView(color.rtv.Get(),background); ctx->ClearDepthStencilView(dsv.Get(),D3D11_CLEAR_DEPTH,1,0);
        ctx->VSSetShader(mode>=9?trailing.Get():renderer.vs.Get(),nullptr,0); ctx->PSSetShader(native.Get(),nullptr,0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D11_VIEWPORT viewport{0,0,8,8,0,1}; ctx->RSSetViewports(1,&viewport);
        ctx->OMSetRenderTargets(1,color.rtv.GetAddressOf(),dsv.Get()); ctx->OMSetBlendState(blend.Get(),nullptr,5);
        ctx->OMSetDepthStencilState(readOnly.Get(),0);
        const DrawCall triangle{3,mode?2u:1u,0,0,0,false};
        ctx->PSSetShaderResources(1,1,art.srv.GetAddressOf());
        check(!emission.draw(dev,ctx,renderer,color.rtv.Get(),dsv.Get(),identity,sampled,triangle),"Unused flame binding stays native");
        ctx->PSSetShaderResources(0,1,art.srv.GetAddressOf());
        if (mode==4) {
            check(!emission.draw(dev,ctx,renderer,color.rtv.Get(),dsv.Get(),identity,sampled,triangle),"HDR squared alpha requires exact opacity program");
            ctx->PSSetConstantBuffers(13,1,renderer.constants.GetAddressOf());
        }
        const auto opacity=[&] { return (mode==8||mode==9)?nullptr:withOpacity.Get(); };
        check(emission.draw(dev,ctx,renderer,color.rtv.Get(),dsv.Get(),identity,sampled,triangle,opacity),"Catalogued world emission capture");
        ComPtr<ID3D11PixelShader> restored; ComPtr<ID3D11BlendState> restoredBlend; UINT mask=0;
        ctx->PSGetShader(&restored,nullptr,nullptr); ctx->OMGetBlendState(&restoredBlend,nullptr,&mask);
        check(restored==native && restoredBlend==blend && mask==5,"HDR emitter native state restoration");
        if (mode==4) {
            ComPtr<ID3D11Buffer> restoredFog; ctx->PSGetConstantBuffers(13,1,&restoredFog);
            check(restoredFog==renderer.constants,"HDR emitter restores native pixel constants");
        }
        ctx->ClearDepthStencilView(dsv.Get(),D3D11_CLEAR_DEPTH,0,0);
        check(emission.draw(dev,ctx,renderer,color.rtv.Get(),dsv.Get(),identity,sampled,triangle,opacity),"Occluded world emitter submission");
        ctx->ClearState();
        if (samples>1) ctx->ResolveSubresource(resolve.texture.Get(),0,color.texture.Get(),0,fmt);
        else ctx->CopyResource(resolve.texture.Get(),color.texture.Get());
        ctx->CopyResource(staging.Get(),resolve.texture.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&map)),"HDR emitter readback");
        const auto *pixels=static_cast<const uint16_t *>(map.pData);
        auto channel=[&](unsigned x,unsigned channel){return DirectX::PackedVector::XMConvertHalfToFloat(pixels[x*4+channel]);};
        const float measured=channel(6,0), alpha=channel(6,3), cutout=channel(2,0);
        const float hot=channel(7,0), hotAlpha=channel(7,3);
        ctx->Unmap(staging.Get(),0);
        const float weighted=mode==2?.75f:over?.375f:mode&&mode<9?.5f:.25f;
        const float opacityWeight=over?.75f:mode&&mode<10?1.f:.5f;
        const float emitter=std::pow((weighted/opacityWeight+.055f)/1.055f,2.4f);
        const float t=std::clamp(2*emitter-1,0.f,1.f);
        const float linear=std::pow((.125f+.055f)/1.055f,2.4f)*(over?.25f:1)+emitter*(1+2*t*t*(3-2*t))*opacityWeight;
        const float encoded=1.055f*std::pow(linear,1/2.4f)-.055f;
        const float expected=samples==4?(encoded+.125f)*.5f:encoded;
        const float coveredAlpha=mode==4?.46875f:(mode==3||mode==6)?.375f:over?.84375f:mode==7?1.375f:mode>=9?0.f:.5f;
        const float expectedAlpha=samples==4?(coveredAlpha+.375f)*.5f:coveredAlpha;
        const char *names[]={"additive","straight alpha","premultiplied","RGB-only straight alpha","stock straight alpha",
                             "overlapping additive","RGB-only additive","additive alpha sum",
                             "native additive delta","native trailing zero","MRT trailing zero"};
        std::printf("World HDR %s emission %ux MSAA: %.4f, alpha %.4f, cutout %.4f\n",names[mode],samples,measured,alpha,cutout);
        check((samples>1 || hot>1) && hotAlpha==expectedAlpha,"Hot core retains HDR and native opacity");
        check(std::abs(measured-expected)<.002f && alpha==expectedAlpha && cutout==.125f,
              "HDR emitter linear transfer, depth, cutout, sample mask and native alpha");
    }
}
static void testSpellFog(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx) {
    LightingFixture f(dev,ctx,4,4);
    SpellFog fog;
    fog.classes=7;
    check(fog.init(dev),"SpellFog constants");
    fog.projection(f.world);
    fog.active=true;
    for (unsigned i=0;i<6;++i) fog.data[1+i/4][i%4]=i*.3f;
    fog.data[0][1]=.3f;
    SpellFog::Variant variant;
    variant.code.assign(std::begin(bytes_SpellFogFixture),std::end(bytes_SpellFogFixture));
    const char vertex[]=R"(cbuffer TestConstants:register(b0) {float4 ray;}
        float4 main(uint id:SV_VertexID):SV_Position {
            float2 uv=float2((id<<1)&2,id&2);
            return float4(uv*float2(2,-2)+float2(-1,1),ray.y,1)*ray.x;
        })";
    ComPtr<ID3DBlob> code;
    ComPtr<ID3D11VertexShader> vs;
    check(SUCCEEDED(D3DCompile(vertex,sizeof vertex,nullptr,nullptr,nullptr,"main","vs_5_0",0,0,&code,nullptr)) &&
          SUCCEEDED(dev->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&vs)),"SpellFog perspective fixture");
    D3D11_BLEND_DESC bs{}; auto &rt=bs.RenderTarget[0];
    rt.BlendEnable=TRUE; rt.SrcBlend=D3D11_BLEND_SRC_ALPHA; rt.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
    rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD; rt.SrcBlendAlpha=D3D11_BLEND_ZERO; rt.DestBlendAlpha=D3D11_BLEND_ONE;
    rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    ComPtr<ID3D11BlendState> blend;
    check(SUCCEEDED(dev->CreateBlendState(&bs,&blend)),"SpellFog alpha blend");
    ComPtr<ID3D11BlendState> premultiplied;
    rt.SrcBlend=D3D11_BLEND_ONE;
    check(SUCCEEDED(dev->CreateBlendState(&bs,&premultiplied)),"SpellFog premultiplied blend");
    D3D11_DEPTH_STENCIL_DESC zs{}; zs.DepthEnable=TRUE; zs.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO; zs.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
    ComPtr<ID3D11DepthStencilState> readOnly;
    check(SUCCEEDED(dev->CreateDepthStencilState(&zs,&readOnly)),"SpellFog read-only depth state");
    D3D11_BUFFER_DESC cb{}; cb.ByteWidth=16; cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    ComPtr<ID3D11Buffer> ray;
    check(SUCCEEDED(dev->CreateBuffer(&cb,nullptr,&ray)),"SpellFog fixture depth constants");
    auto measure=[&](float distance,float opaqueDepth,unsigned source=0) {
        ctx->ClearState(); f.clear();
        const auto clear=f.pixel(0,2);
        ctx->ClearDepthStencilView(f.depth.Get(),D3D11_CLEAR_DEPTH,opaqueDepth,0);
        ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get()); ctx->OMSetBlendState(source==3?premultiplied.Get():blend.Get(),nullptr,~0u);
        D3D11_VIEWPORT vp{0,0,4,4,0,1}; ctx->RSSetViewports(1,&vp);
        check(!fog.admission(ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen[3]),"SpellFog rejects writable depth");
        ctx->OMSetDepthStencilState(readOnly.Get(),0);
        const auto mode=fog.admission(ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen[3]);
        const float input[4]={distance,(1.f/distance-fog.data[2][2])/fog.data[2][3]};
        ctx->UpdateSubresource(ray.Get(),0,nullptr,input,0,0);
        ctx->VSSetShader(vs.Get(),nullptr,0); ctx->VSSetConstantBuffers(0,1,ray.GetAddressOf());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        {
            SpellFog::Binding binding;
            check(mode==(source==3?1u:2u) && fog.bind(dev,ctx,variant,mode,binding,source),"SpellFog admitted the native blend");
            ctx->Draw(3,0);
        }
        ComPtr<ID3D11PixelShader> restored; ctx->PSGetShader(&restored,nullptr,nullptr);
        check(!restored,"SpellFog native pixel shader restored");
        ctx->ClearState();
        check(f.pixel(0,2)==clear,"SpellFog retains native clip");
        return f.pixel(source==3?3:2,2);
    };
    const auto nearby=measure(6,1),distant=measure(96,1),occluded=measure(96,.25f);
    std::printf("SpellFog native straight alpha: near RGB %d/%d/%d, far RGB %d/%d/%d\n",
                nearby[0],nearby[1],nearby[2],distant[0],distant[1],distant[2]);
    check(nearby[0]>150 && distant[0]<nearby[0]-24 && distant[1]>nearby[1]+11 && std::abs(occluded[0]-128)<=1,
          "SpellFog fragment depth, in-scatter and opaque occlusion");
    fog.hasHdr=true;
    const auto pure=measure(6,1,3);
    check(pure[0]>220 && pure[3]==nearby[3] && measure(96,.25f,3)==occluded,
          "Premultiplied zero-alpha light survives while preserving native depth and alpha");
    const auto flame=measure(6,1,2),veiled=measure(96,1,2);
    check(flame[0]>nearby[0]+4 && flame[3]==nearby[3] && veiled[0]<flame[0] &&
          measure(96,.25f,2)==occluded && measure(6,1,1)==nearby && measure(6,1)==nearby,
          "Single-pass HDR emission before fog preserves opacity, coverage and subsequent native draws");

    NorthlightRegionalFog::Field field;
    field.originX=field.originY=-64;
    field.texels.fill({0,.018f,0,6});
    const float eye[]={0,0,3,1,0},ambient[]={.1f,.1f,.1f};
    f.world[25][3]=1;
    f.world[26][1]=.4f;
    f.world[29][3]=1; // Neutral regional ground fog strength.
    f.world[58][0]=3.5f; f.world[58][1]=1.f/12;
    f.world[59][3]=.0017f;
    const auto clearAir= [&] {
        fog.frame();
        fog.sample(field,f.world,eye,ambient,{},nullptr);
        check(fog.active && !fog.bankContribution,"SpellFog clear regional medium");
        return measure(96,1);
    }();
    NorthlightFogClouds::Frame bank;
    bank.active=true; bank.height=8; bank.sigmaMax=.08f; bank.sharpness=1;
    constexpr size_t n=NorthlightFogClouds::N;
    std::vector<uint8_t> volume(n*n*n,255);
    fog.frame();
    fog.sample(field,f.world,eye,ambient,bank,volume.data());
    check(fog.active && fog.bankContribution,"SpellFog integrates the active world bank");
    const auto inBank=measure(96,1);
    std::printf("SpellFog ground bank: clear RGB %d/%d/%d, bank RGB %d/%d/%d\n",
                clearAir[0],clearAir[1],clearAir[2],inBank[0],inBank[1],inBank[2]);
    check(inBank[0]+15<clearAir[0] && inBank[1]>clearAir[1]+15 && inBank[3]==clearAir[3],
          "SpellFog ground bank adds extinction and bank colour with native alpha");
    fog.frame();
    fog.sample(field,f.world,eye,ambient,{},nullptr);
    check(!fog.bankContribution && measure(96,1)==clearAir,"SpellFog bank retires without stale data");
    NorthlightForever::Frame authored;
    authored.valid=true; authored.layer[0].flag[3]=1; authored.layer[0].p[1]=10;
    fog.frame();
    fog.sample(field,f.world,eye,ambient,bank,volume.data(),&authored);
    const auto inAuthored=measure(96,1);
    check(fog.active && !fog.bankContribution && inAuthored[0]<inBank[0] && inAuthored[3]==clearAir[3],
          "SpellFog uses authored extinction in place of regional banks");
    float savedRows[38][4];std::memcpy(savedRows,f.world[116],sizeof savedRows);
    authored.layer[0].color[1][0]=.2f; authored.layer[0].color[1][1]=.8f; authored.layer[0].color[1][2]=.3f;
    NorthlightForever::constants(authored,f.world+116,128,0);
    float fill[3];NorthlightForever::ambientScatter(f.world+116,fill);
    fog.frame();
    fog.sample(field,f.world,eye,ambient,bank,volume.data(),&authored);
    check(fog.data[0][0]==fill[0] && fog.data[0][1]==fill[1] && fog.data[0][2]==fill[2] && fog.data[0][1]>fog.data[0][0],
          "SpellFog in-scatter is the authored volume's ambient fill");
    std::memcpy(f.world[116],savedRows,sizeof savedRows);
}
static void testMovingParticleLights(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    MovingParticleLights capture;
    check(capture.init(dev),"Moving particle capture initialization");
    const char fixture[]=R"(
        struct V {float4 p:SV_Position;float4 c[2]:COLOR0;float4 uv[8]:TEXCOORD0;float4 fog:FOG0;
                  float4 clip0:SV_ClipDistance0;float2 clip1:SV_ClipDistance1;};
        cbuffer Pose:register(b0) {float4 centre;float4 tint;};
        V VS(uint id:SV_VertexID) {
            uint corners[6]={0,1,2,2,1,3};
            uint corner=centre.z>0?id:corners[id];
            V o=(V)0;
            o.p=float4(centre.xy+.1*float2(corner&1,corner>>1),10.99,11);
            o.c[0]=tint; o.uv[0].x=centre.w; o.fog=0; o.clip0=1; o.clip1=1; return o;
        }
        Texture2D<float4> art:register(t0);
        float4 PS(V v):SV_Target {clip(v.uv[0].x); return v.c[0]*art.Load(int3(0,0,0))*v.fog.x;}
    )";
    ComPtr<ID3DBlob> vsCode,psCode;
    ComPtr<ID3D11VertexShader> vs; ComPtr<ID3D11PixelShader> ps;
    check(SUCCEEDED(D3DCompile(fixture,sizeof fixture,nullptr,nullptr,nullptr,"VS","vs_5_0",0,0,&vsCode,nullptr)) &&
          SUCCEEDED(D3DCompile(fixture,sizeof fixture,nullptr,nullptr,nullptr,"PS","ps_5_0",0,0,&psCode,nullptr)) &&
          SUCCEEDED(dev->CreateVertexShader(vsCode->GetBufferPointer(),vsCode->GetBufferSize(),nullptr,&vs)) &&
          SUCCEEDED(dev->CreatePixelShader(psCode->GetBufferPointer(),psCode->GetBufferSize(),nullptr,&ps)),"Native particle fixture shaders");
    const auto *code=static_cast<const char *>(psCode->GetBufferPointer());
    const std::vector<char> native(code,code+psCode->GetBufferSize());
    const auto sampled=SkyEmission::sampledTextures(native.data(),native.size());
    check(sampled==1,"Particle shader samples the first texture");
    Texture art;
    constexpr auto fmt=DXGI_FORMAT_B8G8R8A8_UNORM;
    check(art.create(dev,1,1,fmt,fmt,{1,0},false),"Particle emission fixture texture");
    const uint8_t bytes[]={224,208,240,255};
    ctx->UpdateSubresource(art.texture.Get(),0,nullptr,bytes,sizeof bytes,0);
    uint64_t hash=14695981039346656037ull;
    for (auto channel:{2,1,0,3}) hash=(hash^bytes[channel])*1099511628211ull;
    const NorthlightEmission::Entry entry{hash,1,1,0,NorthlightEmission::Glow};
    const uint32_t header[]={0x31454c4e,1,sizeof entry,1};
    wchar_t temporary[MAX_PATH]{},file[MAX_PATH]{};
    check(GetTempPathW(MAX_PATH,temporary) && GetTempFileNameW(temporary,L"nlp",0,file),"Particle emission catalog path");
    {
        std::ofstream out(std::filesystem::path(file),std::ios::binary);
        out.write(reinterpret_cast<const char *>(header),sizeof header);
        out.write(reinterpret_cast<const char *>(&entry),sizeof entry);
    }
    SkyEmission identity;
    const bool loaded=identity.catalog.read(file);
    DeleteFileW(file);
    check(loaded,"Particle emission catalog");
    LightingFixture f(dev,ctx);
    D3D11_BLEND_DESC bs{}; auto &rt=bs.RenderTarget[0];
    rt.BlendEnable=TRUE; rt.SrcBlend=D3D11_BLEND_SRC_ALPHA; rt.DestBlend=D3D11_BLEND_ONE;
    rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD; rt.SrcBlendAlpha=D3D11_BLEND_ZERO; rt.DestBlendAlpha=D3D11_BLEND_ONE;
    rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    ComPtr<ID3D11BlendState> blend;
    check(SUCCEEDED(dev->CreateBlendState(&bs,&blend)),"Particle fixture blend");
    D3D11_DEPTH_STENCIL_DESC depth{}; depth.DepthEnable=TRUE; depth.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
    depth.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
    ComPtr<ID3D11DepthStencilState> readOnly;
    check(SUCCEEDED(dev->CreateDepthStencilState(&depth,&readOnly)),"Particle read-only depth");
    D3D11_BUFFER_DESC cb{}; cb.ByteWidth=32; cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    ComPtr<ID3D11Buffer> pose;
    check(SUCCEEDED(dev->CreateBuffer(&cb,nullptr,&pose)),"Particle pose constants");
    const std::vector<NorthlightLocalLights::Light> empty;
    NorthlightLocalLightSelection::Tracker tracker;
    const auto *eye=f.world[6];
    std::chrono::steady_clock::time_point now{};
    auto measure=[&](float x,bool strip,bool blue,bool visible,int milliseconds=125) {
        now+=std::chrono::milliseconds(milliseconds);
        ctx->ClearState();
        const float input[8]={x,0,strip?1.f:0.f,visible?1.f:-1.f,blue?.05f:1,0,blue?1.f:.05f,.75f};
        ctx->UpdateSubresource(pose.Get(),0,nullptr,input,0,0);
        ctx->VSSetShader(vs.Get(),nullptr,0); ctx->VSSetConstantBuffers(0,1,pose.GetAddressOf());
        ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->IASetPrimitiveTopology(strip?D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP:D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D11_VIEWPORT viewport{0,0,64,64,0,1}; ctx->RSSetViewports(1,&viewport);
        ctx->OMSetRenderTargets(1,f.scene.rtv.GetAddressOf(),f.depth.Get());
        ctx->OMSetDepthStencilState(readOnly.Get(),0); ctx->OMSetBlendState(blend.Get(),nullptr,~0u);
        const DrawCall draw{strip?4u:6u,1,0,0,0,false};
        check(!capture.capture(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),draw,f.world,1,"Fixture",native,identity,sampled),"Uncatalogued particle remains native");
        ctx->PSSetShaderResources(0,1,art.srv.GetAddressOf());
        check(capture.capture(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),draw,f.world,1,"Fixture",native,identity,sampled),"Capturing translated particle geometry");
        ComPtr<ID3D11RenderTargetView> restored; ComPtr<ID3D11DepthStencilView> restoredDepth;
        ctx->OMGetRenderTargets(1,&restored,&restoredDepth);
        check(restored==f.scene.rtv && restoredDepth==f.depth,"Particle capture restores native targets");
        withFalsePredicate(dev,ctx,[&]{capture.finish(ctx);});
        ctx->Flush();
        bool ready=false;
        for (unsigned attempt=0;attempt<500 && !ready;++attempt) {
            ready=capture.sample(ctx,"Fixture",eye);
            if (!ready) Sleep(1);
        }
        check(ready,"Particle GPU signal and asynchronous readback");
        capture.publish(ctx,"Fixture",eye,empty,nullptr,0,tracker,now);
    };
    measure(0,false,false,true);
    check(capture.lights.outputCount==1,"Native particle clusters to one local light");
    const auto red=capture.lights.output[0];
    measure(1,true,true,true);
    check(capture.lights.outputCount==1,"Native ribbon strip clusters to one local light");
    const auto blue=capture.lights.output[0];
    std::printf("Particle positions %.3f to %.3f, colors %.3f/%.3f and %.3f/%.3f, tracking %u\n",
                red.position[0],blue.position[0],red.diffuse[0],red.diffuse[2],blue.diffuse[0],blue.diffuse[2],
                unsigned(red.sourceId==blue.sourceId));
    check(red.sourceId==blue.sourceId && blue.position[0]>red.position[0]+.9f &&
          red.diffuse[0]>red.diffuse[2]*4 && blue.diffuse[2]>blue.diffuse[0]*4,
          "Native particle position and emitted texture colour follow the animation");
    auto receiver=[&](const NorthlightLocalLights::Light *light) {
        LampConstants lamps;
        if (light) {
            std::copy_n(light->position,3,lamps.position[0]); lamps.position[0][3]=light->attenuationEnd;
            std::copy_n(light->diffuse,3,lamps.colour[0]); lamps.colour[0][3]=NorthlightLocalLightSelection::transport(*light);
        }
        ctx->ClearState(); f.clear();
        f.world[52][0]=light?1.f:0.f; f.world[52][1]=1;
        check(renderer.render(dev,ctx,f.scene.rtv.Get(),f.depth.Get(),f.screen,f.world,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,
                              light?&lamps:nullptr),"Particle light reaches the world receiver");
        return f.pixel(35,32);
    };
    const auto lit=receiver(&blue),emptyPixel=receiver(nullptr);
    check(lit[2]>emptyPixel[2]+3,"Blue particle illuminates nearby geometry");
    measure(1,true,true,false,16);
    check(capture.lights.outputCount==1 && capture.lights.output[0].sourceId==blue.sourceId,
          "A short capture gap keeps the moving light stable");
    measure(1,true,true,false);
    check(!capture.lights.outputCount,"An absent particle expires after the bounded hold and release");
    std::printf("Moving particle lights: red %.3f, moved blue %.3f, receiver blue %d vs %d\n",
                red.diffuse[0],blue.diffuse[2],lit[2],emptyPixel[2]);
}
static void testHdr(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer) {
    testHud(dev,ctx,renderer);
    using namespace NorthlightHdrSettingsContract;
    Hdr hdr;
    hdr.settings[ExposureMode]=0; hdr.settings[BloomStrength]=0;
    hdr.settings[PaperWhite]=200; hdr.settings[UIWhite]=120; hdr.settings[PeakMode]=0; hdr.settings[MaxNits]=800;
    check(hdr.init(dev),"HDR shader initialization");
    Texture scene;
    check(scene.create(dev,8,8,DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R16G16B16A16_FLOAT,{1,0},true),"HDR target");
    D3D11_TEXTURE2D_DESC desc{}; scene.texture->GetDesc(&desc);
    desc.BindFlags=0; desc.Usage=D3D11_USAGE_STAGING; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging; check(SUCCEEDED(dev->CreateTexture2D(&desc,nullptr,&staging)),"HDR readback");
    // Neutral contact shading must preserve the encoded sky before fog.
    auto depthDesc=desc;
    depthDesc.Usage=D3D11_USAGE_DEFAULT; depthDesc.CPUAccessFlags=0;
    depthDesc.BindFlags=D3D11_BIND_DEPTH_STENCIL; depthDesc.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;
    ComPtr<ID3D11Texture2D> depth;
    ComPtr<ID3D11DepthStencilView> dsv;
    check(SUCCEEDED(dev->CreateTexture2D(&depthDesc,nullptr,&depth)) &&
          SUCCEEDED(dev->CreateDepthStencilView(depth.Get(),nullptr,&dsv)),"HDR contact depth");
    {
        HdrFlipBinding flip;
        ctx->OMSetRenderTargets(1,scene.rtv.GetAddressOf(),dsv.Get());
        flip.remember(ctx,scene.texture.Get());
        ctx->OMSetRenderTargets(0,nullptr,dsv.Get()); // flip-model Present
        check(flip.restore(ctx,scene.texture.Get()),"Restore retained backdrop colour after flip");
        ComPtr<ID3D11RenderTargetView> view;
        ComPtr<ID3D11DepthStencilView> z;
        ctx->OMGetRenderTargets(1,&view,&z);
        check(view==scene.rtv && z==dsv && !flip.restore(ctx,scene.texture.Get()),"Restore the original binding once");
        flip.remember(ctx,scene.texture.Get());
        check(!flip.restore(ctx,scene.texture.Get()),"Leave a valid client binding intact");
        flip.remember(ctx,scene.texture.Get());
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        check(!flip.restore(ctx,scene.texture.Get()),"A changed depth target rejects stale colour");
        ctx->OMSetRenderTargets(0,nullptr,dsv.Get());
        flip.remember(ctx,scene.texture.Get());
        check(!flip.restore(ctx,scene.texture.Get()),"Depth-only work must stay depth-only");
        ctx->ClearState();
    }
    ctx->ClearDepthStencilView(dsv.Get(),D3D11_CLEAR_DEPTH,1,0);
    for (bool fp16:{false,true}) {
        const float rgba[]={2.f,1.5f,.5f,.375f};
        ctx->ClearRenderTargetView(scene.rtv.Get(),rgba);
        float rows[256][4]{};
        NorthlightEffectRegisters::contactRows({8,8,1,1,.1f,100,0,1},0,0,0,rows);
        NorthlightEffectRegisters::contactOutput(rows,fp16);
        check(renderer.render(dev,ctx,scene.rtv.Get(),dsv.Get(),rows),"HDR contact draw");
        ctx->CopyResource(staging.Get(),scene.texture.Get());
        D3D11_MAPPED_SUBRESOURCE read{};
        check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"HDR contact map");
        auto *pixel=static_cast<const uint16_t*>(read.pData);
        for (int c=0;c<4;++c)
            check(DirectX::PackedVector::XMConvertHalfToFloat(pixel[c])==(fp16?rgba[c]:std::min(rgba[c],1.f)),
                  "Contact sky headroom and alpha");
        ctx->Unmap(staging.Get(),0);
    }
    {
        LightingFixture f(dev,ctx,8,8);
        NorthlightEffectRegisters::contactOutput(f.screen,true);
        f.world[52][0]=f.world[52][1]=1;
        std::fill_n(f.world[18],3,.15f);
        LampConstants lamps{};
        lamps.position[0][2]=7; lamps.position[0][3]=30;
        std::fill_n(lamps.colour[0],3,4.f); lamps.colour[0][3]=1.f/30;
        auto lamp=[&](bool headroom,bool fog) {
            f.world[205][2]=headroom?1.f:0.f;
            f.world[25][1]=.5f; f.world[25][2]=1; f.world[25][3]=fog?1.f:0.f;
            f.world[26][0]=1; f.world[26][1]=.5f; f.world[26][2]=.25f;
            const float scale=fog?.5f:1.f;
            const float rgba[]={scale,.5f*scale,.25f*scale,.375f};
            ctx->ClearRenderTargetView(scene.rtv.Get(),rgba);
            check(renderer.render(dev,ctx,scene.rtv.Get(),f.depth.Get(),f.screen,f.world,
                  nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&lamps),"HDR point light draw");
            ctx->CopyResource(staging.Get(),scene.texture.Get());
            D3D11_MAPPED_SUBRESOURCE read{};
            check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&read)),"HDR point light readback");
            const auto *pixel=reinterpret_cast<const uint16_t*>(static_cast<const BYTE*>(read.pData)+4*read.RowPitch)+16;
            std::array<float,4> sample{};
            for (int c=0;c<4;++c) sample[c]=DirectX::PackedVector::XMConvertHalfToFloat(pixel[c]);
            ctx->Unmap(staging.Get(),0);
            check(sample[3]==rgba[3],"Point lighting preserves alpha");
            return sample;
        };
        const auto lit=lamp(true,false),legacy=lamp(false,false),fog=lamp(true,true);
        check(lit[0]>1.2f && lit[0]<2.1f && legacy[0]>lit[0]+.2f,"HDR bounds reflectance and retains lamp headroom");
        auto decode=[](float x){return std::pow((x+.055f)/1.055f,2.4f);};
        check(std::abs(decode(lit[1])/decode(lit[0])-decode(.5f))<.005f &&
              std::abs(decode(lit[2])/decode(lit[0])-decode(.25f))<.005f,"Neutral lamp preserves receiver hue");
        check(std::abs(fog[0]-.5f)<.003f && std::abs(fog[1]-.25f)<.003f && std::abs(fog[2]-.125f)<.003f,
              "Native fog alone cannot reflect a point light");
    }
    NorthlightHdrPipeline::View view;
    auto measure=[&](float input,bool world) {
        const float rgba[]={input,input,input,.375f};
        ctx->ClearRenderTargetView(scene.rtv.Get(),rgba);
        if (world) check(hdr.process(dev,ctx,renderer,scene.rtv.Get(),true,nullptr,nullptr,view),"HDR world pass");
        check(hdr.process(dev,ctx,renderer,scene.rtv.Get(),false),"HDR display pass");
        ctx->CopyResource(staging.Get(),scene.texture.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{}; check(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"HDR map");
        auto *pixel=static_cast<const uint16_t *>(mapped.pData);
        float value=DirectX::PackedVector::XMConvertHalfToFloat(pixel[0]),alpha=DirectX::PackedVector::XMConvertHalfToFloat(pixel[3]);
        ctx->Unmap(staging.Get(),0);
        check(alpha==.375f,"HDR alpha");
        return value*80;
    };
    float paper=measure(1,true),ui=measure(1,false),high=measure(2,true);
    printf("scRGB readback: world white %.2f nits, UI white %.2f nits, highlight %.2f nits\n",paper,ui,high);
    check(std::abs(paper-200)<1 && std::abs(ui-120)<1 && high>paper && high<=800,"HDR reference white and headroom");
    {
        Hdr pq;
        pq.settings=hdr.settings; pq.settings[ColorSpace]=1;
        Texture output;
        constexpr auto unorm=DXGI_FORMAT_R10G10B10A2_UNORM;
        check(pq.init(dev) && pq.prepareHdr10(dev,8,8) && output.create(dev,8,8,unorm,unorm,{1,0},true),"HDR10 targets");
        auto info=desc; info.Format=unorm;
        ComPtr<ID3D11Texture2D> packed;
        check(SUCCEEDED(dev->CreateTexture2D(&info,nullptr,&packed)),"HDR10 staging");
        ctx->OMSetRenderTargets(1,output.rtv.GetAddressOf(),dsv.Get());
        check(!pq.redirect(ctx,output.texture.Get(),scene.rtv.Get(),dsv.Get()) &&
              pq.redirect(ctx,output.texture.Get(),output.rtv.Get(),dsv.Get()),"Redirect only the client back buffer");
        ComPtr<ID3D11RenderTargetView> bound;
        ComPtr<ID3D11DepthStencilView> z;
        ctx->OMGetRenderTargets(1,&bound,&z);
        check(bound==pq.canvas.rtv && z==dsv,"Keep the native depth target on the extended-range canvas");
        ctx->ClearState();
        const auto read=[&](float input,bool world,bool red=false) {
            const float rgba[]={input,red?0.f:input,red?0.f:input,.375f};
            ctx->ClearRenderTargetView(pq.canvas.rtv.Get(),rgba);
            if (world) check(pq.process(dev,ctx,renderer,pq.canvas.rtv.Get(),true),"HDR10 world pass");
            check(pq.process(dev,ctx,renderer,output.rtv.Get(),false),"HDR10 transfer");
            ctx->CopyResource(packed.Get(),output.texture.Get());
            D3D11_MAPPED_SUBRESOURCE mapped{};
            check(SUCCEEDED(ctx->Map(packed.Get(),0,D3D11_MAP_READ,0,&mapped)),"Read packed HDR10");
            const auto v=*static_cast<const uint32_t *>(mapped.pData);
            ctx->Unmap(packed.Get(),0);
            std::array<int,3> rgb={int(v&1023),int((v>>10)&1023),int((v>>20)&1023)};
            check((v>>30)==3 && (red || (rgb[0]==rgb[1] && rgb[1]==rgb[2])),"PQ neutral axis and opaque alpha");
            return rgb;
        };
        // ST 2084 at 120 and 200 nits, and the Rec. 2020 components of linear Rec. 709 red.
        const auto hud=read(1,false),world=read(1,true),glint=read(2,true),red=read(1,false,true);
        check(read(0,false)[0]==0 && std::abs(hud[0]-539)<=2 && std::abs(world[0]-592)<=2 &&
              glint[0]>world[0] && glint[0]<=746 && std::abs(red[0]-491)<=2 &&
              std::abs(red[1]-292)<=2 && std::abs(red[2]-192)<=2,"HDR10 white levels, headroom and Rec. 2020 primaries");
        printf("HDR10 reference codes UI %d world %d highlight %d red %d/%d/%d\n",hud[0],world[0],glint[0],red[0],red[1],red[2]);
    }
    {
        namespace Perf=NorthlightPerformance;
        Perf::Frame timing;
        renderer.costs=std::make_unique<FamilyProfile>(dev,ctx,true);
        measure(1,true);
        renderer.costs->present(timing);
        check(timing.familyCpuAvailable && !timing.familyGpuAvailable &&
              timing.details.find(CostFamily::Hdr,"World decode and expansion"),"CPU timing before the first GPU read");
        // The normal test readback drains the previous frame, even on a
        // device that buffers queries until the next command submission.
        for (int attempt=0;attempt<4 && !timing.familyGpuAvailable;++attempt) {
            measure(1,true);
            renderer.costs->present(timing);
        }
        const auto *grade=timing.details.find(CostFamily::Hdr,"Tone mapping and UI transfer");
        check(timing.familyGpuAvailable && !timing.effectsGpuPartial && grade &&
              grade->cpuMs>=0 && grade->gpuMs>=0 &&
              timing.effectsGpuByFamilyMs[unsigned(CostFamily::Hdr)]>=grade->gpuMs &&
              timing.effectsGpuByFamilyMs[unsigned(CostFamily::Hdr)]==timing.effectsGpuMs &&
              timing.effectsGpuByFamilyMs[unsigned(CostFamily::Sky)]<0,"Delayed D3D11 GPU timing by family and pass");
        renderer.costs.reset();
        FamilyProfile cpu(dev,ctx,false);
        {
            FamilyPass parent(&cpu,CostFamily::Other,"Draw inspection");
            FamilyPass child(&cpu,CostFamily::Gi,"Probe updates");
            child.next(CostFamily::Gi,"Probe updates");
        }
        cpu.present(timing);
        const auto *probes=timing.details.find(CostFamily::Gi,"Probe updates");
        const auto *draw=timing.details.find(CostFamily::Other,"Draw inspection");
        check(timing.familyCpuAvailable && !timing.familyGpuAvailable && timing.details.count==2 &&
              probes && draw && probes->gpuMs<0 && probes->cpuMs==timing.effectsCpuByFamilyMs[unsigned(CostFamily::Gi)] &&
              std::abs(draw->cpuMs+probes->cpuMs-timing.effectsCpuMs)<1e-6,
              "CPU-only mode charges nested stages once and sums repeated passes");
    }
    hdr.settings[BloomStrength]=1;
    for (float wide:{0.f,1.f}) {
        hdr.settings[WideBloom]=wide;
        check(measure(2,true)>high+1,"HDR bloom energy");
    }
    hdr.settings[BloomStrength]=0; hdr.settings[ExposureMode]=1;
    hdr.settings[AutoMinEV]=-4; hdr.settings[AutoMaxEV]=4;
    hdr.settings[LightAdaptation]=hdr.settings[DarkAdaptation]=10;
    view={"Kalimdor",0,0,0,.18f};
    check(std::abs(measure(1,true)-36)<1,"HDR snap to world reference");
    view.reference=.36f; view.x=40;
    check(measure(1,true)<50,"HDR retain adaptation at cut threshold");
    view.x=81;
    check(std::abs(measure(1,true)-72)<1,"HDR reset on camera cut");
    view.map="Azeroth"; view.reference=.18f;
    check(std::abs(measure(1,true)-36)<1,"HDR reset on map change");
    view={};
    check(std::abs(measure(1,true)-200)<1,"HDR menu bypass");
    view={"Azeroth",81,0,0,.36f};
    check(std::abs(measure(1,true)-72)<1,"HDR reset after menu");
    check(std::abs(measure(1,false)-120)<1,"HDR UI-only frame");
    view.reference=.18f;
    check(std::abs(measure(1,true)-36)<1,"HDR reset after UI-only frame");
    // The client copies the world into a larger BGRA texture before drawing the HUD.
    // Check an offset rectangle and its unchanged border on the actual device.
    const float color[]={.25f,.5f,.75f,.375f};
    ctx->ClearRenderTargetView(scene.rtv.Get(),color);
    desc.Width=16; desc.Height=12; desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    std::vector<uint32_t> zeros(desc.Width*desc.Height);
    D3D11_SUBRESOURCE_DATA initial{zeros.data(),desc.Width*4,0};
    ComPtr<ID3D11Texture2D> legacy;
    check(SUCCEEDED(dev->CreateTexture2D(&desc,&initial,&legacy)),"Client copy target");
    const D3D11_BOX rectangle={2,1,0,6,4,1};
    check(hdr.copyLegacy(dev,ctx,renderer,scene.texture.Get(),legacy.Get(),0,&rectangle,5,3),"Client FP16 rectangle copy");
    D3D11_MAPPED_SUBRESOURCE mapped{};
    check(SUCCEEDED(ctx->Map(legacy.Get(),0,D3D11_MAP_READ,0,&mapped)),"Client rectangle readback");
    bool matches=true;
    for (UINT y=0;y<desc.Height;++y) for (UINT x=0;x<desc.Width;++x) {
        const auto *p=static_cast<const uint8_t*>(mapped.pData)+y*mapped.RowPitch+4*x;
        if (x>=5 && x<9 && y>=3 && y<6) matches&=p[0]==191 && (p[1]==127 || p[1]==128) && p[2]==64 && p[3]==96;
        else matches&=(p[0]|p[1]|p[2]|p[3])==0;
    }
    ctx->Unmap(legacy.Get(),0);
    check(matches,"Client BGRA scene copy channel order, alpha and rectangle bounds");
}
int wmain(int argc,wchar_t **argv) try {
    ComPtr<ID3D11Device> device;
    check(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,nullptr)),"Hardware D3D11 device");
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC adapterDesc{};
    if (SUCCEEDED(device.As(&dxgi)) && SUCCEEDED(dxgi->GetAdapter(&adapter)) &&
        SUCCEEDED(adapter->GetDesc(&adapterDesc))) printf("D3D11 GPU: %ls\n",adapterDesc.Description);
    ComPtr<ID3D11Device1> dev;
    ComPtr<ID3D11DeviceContext1> ctx;
    check(SUCCEEDED(device.As(&dev)),"Device 11.1 interface");
    dev->GetImmediateContext1(&ctx);
    if (argc==2 && std::wstring_view(argv[1])==L"--vbao") {
        testVBAO(dev.Get(),ctx.Get());
        return 0;
    }
    if (argc==2 && std::wstring_view(argv[1])==L"--probe-updates") {
        probeUpdates::test(dev.Get(),ctx.Get(),true);
        return 0;
    }
    if (argc==2 && std::wstring_view(argv[1])==L"--flash-readback") {
        flashReadback::test(dev.Get(),ctx.Get(),true);
        return 0;
    }
    if (argc==2 && std::wstring_view(argv[1])==L"--shoreline") {
        Contact renderer;
        check(renderer.init(dev.Get()),"Shoreline initialization");
        testWaterGround(dev.Get(),ctx.Get());
        testShoreline(dev.Get(),ctx.Get(),renderer,1);
        testShoreline(dev.Get(),ctx.Get(),renderer,4);
        return 0;
    }
    if (argc==2 && std::wstring_view(argv[1])==L"--flash-demand") {
        Contact renderer;
        check(renderer.init(dev.Get()),"Sky lighting initialization");
        testSkyEmission(dev.Get(),ctx.Get(),renderer);
        testAngularSky(dev.Get(),ctx.Get(),renderer);
        testDirectFlash(dev.Get(),ctx.Get(),renderer);
        return 0;
    }
    if (argc==3 && std::wstring_view(argv[1])==L"--grizzly-transmission-cache") {
        testArchivedGrizzlyLamp(dev.Get(),ctx.Get(),argv[2]);
        return 0;
    }
    for (int i=1;i<argc;++i) {
        if (std::wstring_view(argv[i])==L"--spell-fog") {
            SpellFog fog;
            check(++i<argc && fog.load(argv[i]),"Invalid native SpellFog cache");
            for (const auto &item:fog.pixels) {
                const auto &code=item.second.code;
                ComPtr<ID3D11PixelShader> ps;
                check(SUCCEEDED(dev->CreatePixelShader(code.data(),code.size(),nullptr,&ps)),"Unsupported native SpellFog shader");
            }
            printf("%zu native SpellFog shaders accepted by the hardware driver\n",fog.pixels.size());
            continue;
        }
        if (std::wstring_view(argv[i])==L"--materials") {
            unsigned accepted=0,neutralAccepted=0,normalPixelAccepted=0,normalVertexAccepted=0,earlyAccepted=0,hdrAccepted=0,hdrNormalAccepted=0,emissiveAccepted=0;
            const auto linksNormal=[](const std::vector<char> &code,bool vertex) {
                ComPtr<ID3D11ShaderReflection> reflection;D3D11_SHADER_DESC desc{};
                if (FAILED(D3DReflect(code.data(),code.size(),IID_PPV_ARGS(&reflection))) || FAILED(reflection->GetDesc(&desc))) return false;
                const UINT count=vertex?desc.OutputParameters:desc.InputParameters;
                for (UINT i=0;i<count;++i) {
                    D3D11_SIGNATURE_PARAMETER_DESC param{};
                    if (FAILED(vertex?reflection->GetOutputParameterDesc(i,&param):reflection->GetInputParameterDesc(i,&param))) return false;
                    if (!std::strcmp(param.SemanticName,"NLRECEIVERNORMAL")) return !param.SemanticIndex && param.Register==12 && (param.Mask&7)==7;
                }
                return false;
            };
            check(++i<argc && readMaterialCache(argv[i],[&](uint64_t,unsigned,MaterialLayout,const std::vector<char> &code,
                                                          const NeutralTerrainCode &neutral,const std::vector<char> &normal,
                                                          const std::vector<char> &early){
                ComPtr<ID3D11PixelShader> ps;
                if (FAILED(dev->CreatePixelShader(code.data(),code.size(),nullptr,&ps))) return false;
                ++accepted;
                if (!early.empty()) {
                    ps.Reset();
                    ComPtr<ID3D11ShaderReflection> reflection;
                    if (FAILED(D3DReflect(early.data(),early.size(),IID_PPV_ARGS(&reflection))) ||
                        !(reflection->GetRequiresFlags()&D3D_SHADER_REQUIRES_EARLY_DEPTH_STENCIL) ||
                        FAILED(dev->CreatePixelShader(early.data(),early.size(),nullptr,&ps))) return false;
                    ++earlyAccepted;
                }
                if (!neutral.material.empty()) {
                    ps.Reset();
                    if (FAILED(dev->CreatePixelShader(neutral.material.data(),neutral.material.size(),nullptr,&ps))) return false;
                    ps.Reset();
                    if (FAILED(dev->CreatePixelShader(neutral.stock.data(),neutral.stock.size(),nullptr,&ps))) return false;
                    ++neutralAccepted;
                }
                if (!normal.empty()) {
                    ps.Reset();
                    if (!linksNormal(normal,false) || FAILED(dev->CreatePixelShader(normal.data(),normal.size(),nullptr,&ps))) return false;
                    ++normalPixelAccepted;
                }
                return true;
            },[&](MaterialVertexKind kind,uint64_t,const std::vector<char> &code) {
                ComPtr<ID3D11VertexShader> vs;
                if (linksNormal(code,true)!=(kind==MaterialVertexKind::Normal || kind==MaterialVertexKind::HdrNormal) ||
                    FAILED(dev->CreateVertexShader(code.data(),code.size(),nullptr,&vs))) return false;
                if (kind==MaterialVertexKind::Hdr) ++hdrAccepted;
                else if (kind==MaterialVertexKind::HdrNormal) ++hdrNormalAccepted;
                else if (kind==MaterialVertexKind::Emissive) ++emissiveAccepted;
                else ++normalVertexAccepted;
                return true;
            }),"Invalid native material cache or unsupported material shader");
            printf("%u native material shaders, %u terrain-shadow derivatives accepted by the hardware driver\n",accepted,neutralAccepted);
            printf("%u model material shaders with early depth testing\n",earlyAccepted);
            printf("%u native HDR vertex shaders, %u with receiver normals, %u emissive accepted by the hardware driver\n",hdrAccepted,hdrNormalAccepted,emissiveAccepted);
            printf("%u receiver vertex shaders and %u receiver pixel shaders accepted by the hardware driver\n",normalVertexAccepted,normalPixelAccepted);
            continue;
        }
        unsigned accepted=0;
        for (const auto &entry:std::filesystem::recursive_directory_iterator(argv[i])) {
            if (entry.path().extension()!=L".cso") continue;
            ComPtr<ID3DBlob> code;
            check(SUCCEEDED(D3DReadFileToBlob(entry.path().c_str(),&code)),"Read shader binary");
            auto *data=code->GetBufferPointer(); auto size=code->GetBufferSize();
            ComPtr<ID3D11ShaderReflection> reflection;
            D3D11_SHADER_DESC desc{};
            check(SUCCEEDED(D3DReflect(data,size,IID_PPV_ARGS(&reflection))) && SUCCEEDED(reflection->GetDesc(&desc)),"Reflect shader");
            ComPtr<ID3D11VertexShader> vs;
            ComPtr<ID3D11PixelShader> ps;
            HRESULT hr=E_INVALIDARG;
            switch (D3D11_SHVER_GET_TYPE(desc.Version)) {
            case D3D11_SHVER_VERTEX_SHADER: hr=dev->CreateVertexShader(data,size,nullptr,&vs); break;
            case D3D11_SHVER_PIXEL_SHADER: hr=dev->CreatePixelShader(data,size,nullptr,&ps); break;
            }
            if (FAILED(hr)) { fwprintf(stderr,L"Rejected %ls (%#lx)\n",entry.path().c_str(),hr); return 1; }
            ++accepted;
        }
        check(accepted>0,"Empty shader pack");
        printf("%u shader binaries accepted by the hardware driver\n",accepted);
    }
    Contact contact;
    check(contact.init(dev.Get()),"Contact initialization");
    unsigned failed=0;
    auto run=[&](auto fixture,auto&&... args) {
        try { fixture(dev.Get(),ctx.Get(),args...); }
        catch (const std::exception &e) { fprintf(stderr,"GPU check failed: %s\n",e.what()); ++failed; ctx->ClearState(); }
    };
    run(testActorPacketRanges);
    run(testActorPenumbra,contact);
    run(testStaticCutouts,contact);
    run(testDirectionalCasterBounds);
    run(testPointTransmission);
    run(testConstantRing);
    run(testGradeReuse);
    run(testNativeLights);
    run(testParticleReadbacks);
    run(testMovingParticleLights,contact);
    run(testWorldEmission,contact);
    run(testSpellFog);
    run(testHdr,contact);
    run(testAuthoredFog,contact);
    run(testDualCelestialFog,contact,1);
    run(testDualCelestialFog,contact,4);
    run(testMenuLighting,contact,1);
    run(testMenuLighting,contact,4);
    run(testMenuPointShadow,contact,1);
    run(testMenuPointShadow,contact,4);
    run(testPrelitReceivers,contact,1);
    run(testPrelitReceivers,contact,4);
    run(testQuestMarkers,contact,1);
    run(testQuestMarkers,contact,4);
    run(testReceiverNormals,contact,1);
    run(testReceiverNormals,contact,4);
    run(testMaterialSpecular,contact,1);
    run(testMaterialSpecular,contact,4);
    run(testContactShadows,contact,1);
    run(testContactShadows,contact,4);
    run(testDualSurface,contact,1);
    run(testDualSurface,contact,4);
    run(testActorLighting,contact);
    run(testShadowQuality,contact);
    run(testWorldNames,contact,1);
    run(testWorldNames,contact,4);
    run(testWaterInteractions,contact);
    probeUpdates::test(dev.Get(),ctx.Get(),false);
    run(testProbeLighting,contact);
    run(testMaterialHeightProfile,contact);
    run(testDisplacement,contact);
    run(testCompositeSampleDarkening,contact);
    run(testContactColorChain,1);
    run(testContactColorChain,4);
    run(testLocalLampFog,contact);
    run(testHorizonFogComposite,contact);
    run(testFogHistory,contact);
    if (contact.useFogActorTiles) run(testFogActorTileGuard,contact);
    run(testFogDirections,contact,1,1,false);
    run(testFogDirections,contact,13,11,false);
    run(testFogDirections,contact,35,19,false);
    run(testFogDirections,contact,96,72,false);
    run(testFogDirections,contact,2560,1440,GetEnvironmentVariableW(L"NORTHLIGHT_D3D11_FOG_BENCH",nullptr,0)>0);
    run(test,contact,1,128,80);
    run(test,contact,4,125,81);
    run(testVBAO);
    run(testClouds,contact);
    run(testWaterGround);
    run(testNativeBlobShadow,contact);
    run(testMirror,contact);
    run(testWaterSky,contact);
    run(testTerrainPuddles,contact);
    run(testShoreline,contact,1);
    run(testShoreline,contact,4);
    run(testWaterRefraction,contact);
    run(testWaterFog,contact);
    run(testWaterAtmosphereOwner,contact);
    run(testDirectWaterFog,contact);
    run(testWaterWaveMoments,contact);
    run(testUnderwaterSurface,contact);
    run(testShoreReflection,contact);
    run(testLavaBeforeWater,contact);
    run(testHeatShimmer,contact);
    run(testWeather,contact);
    run(testSkyEmission,contact);
    run(testNativeGlare,contact);
    run(testAngularSky,contact);
    run(testDirectFlash,contact);
    run(flashReadback::test,false);
    run(test,contact,1,128,80);
    return failed?1:0;
} catch (const std::exception &e) {
    fprintf(stderr,"%s\n",e.what()); return 1;
}
