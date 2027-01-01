#define ImTextureID ImU64
#include <imgui.h>
#include <reshade.hpp>
#include "../core/material_highlight_parameters.h"
#include "d3d11_contact.h"
#include "d3d11_constant_ring.h"
#include "atmosphere_parameters.h"
#include "imported_fog_bank.h"
#include "directional_shadow_parameters.h"
#include "moon_cloud_field.h"
#include "d3d11_shader_warmup.h"
#include "../overlay/shader_warmup_overlay.h"
#include "d3d11_appearance.h"
#include "replay_worker_budget.h"
#include "d3d11_shadows.h"
#include "../vklayer/vklayer_logic.h"
#include "d3d11_haze.h"
#include "underwater_fade.h"
#include "../sky/sun_hue.h"
#include "../sky/night_floor.h"
#include "../world/world_context_x64_image.h"
#include "../world/weather_x64.h"
#include "../world/world_camera_decode.h"
#include "../world/sky_lighting_decode.h"
#include "d3d11_probes.h"
#include "d3d11_environment.h"
#include "d3d11_actor.h"
#include "benchmark_present_windows.h"
#include "d3d11_prelit.h"
#include "d3d11_receiver_normals.h"
#include "d3d11_actor_geometry.h"
#include "d3d11_water.h"
#include "d3d11_puddles.h"
#include "d3d11_weather.h"
#include "d3d11_hdr.h"
#include "d3d11_spell_fog.h"
#include "d3d11_spell_phase.h"
#include "d3d11_native_shadows.h"
#include "d3d11_materials.h"
#include "d3d11_sky.h"
#include "d3d11_planets.h"
#include "d3d11_sky_emission.h"
#include "d3d11_frame_capture.h"
#include "d3d11_settings.h"
#include "d3d11_native_lights.h"
#include "d3d11_particle_lights.h"
#include "d3d11_quest_markers.h"
#include "d3d11_names.h"
#include "d3d11_heat_pass.h"
#include "d3d11_menu_weather_catalog.h"
#include "d3d11_menu_scene.h"
#include "d3d11_menu_lighting.h"

using namespace reshade;
using namespace nl11;
namespace {
enum class Shader { Other, Terrain, Model, Actor, Water, Boundary, UI, Magma, RainSplash, WorldGlow, Grass, RainStreak, SnowPoint, DistanceFieldText };
constexpr GUID shaderClass={0xd24334b2,0xec6f,0x4432,{0xa2,0x5c,0x52,0xc3,0x89,0xe3,0xce,0x71}};
constexpr GUID weatherTexture={0xb62eb79b,0x26cf,0x4ba7,{0xab,0x3c,0xf5,0x46,0xca,0xca,0x0f,0x18}};
constexpr GUID shaderFingerprint={0x8bc98e5d,0xaa7b,0x42c8,{0xb7,0x94,0x3f,0xdd,0x81,0xcf,0x96,0x64}};
constexpr GUID shaderLights={0xc7579096,0xba56,0x4efa,{0x98,0xe4,0x91,0x28,0x8a,0x12,0xa6,0x44}};
constexpr GUID receiverShader={0x49ccc441,0x18b6,0x4064,{0x91,0xf5,0xa2,0xdb,0x20,0xad,0x61,0xfc}};
constexpr GUID normalDerivativeId={0x09d0b1c2,0xd730,0x44b7,{0x8e,0xb7,0xd9,0xa0,0x01,0x47,0xe3,0x8a}};
constexpr GUID emissionTextures={0xf92e10e9,0x1af1,0x4aa6,{0x81,0xcd,0x1f,0xe9,0x22,0xde,0xea,0x23}};
constexpr GUID receiverPixel={0x70cd4643,0x4a2c,0x49fa,{0x91,0xdd,0xc3,0x0b,0x50,0x71,0xe7,0x94}};
struct ColorChainTimer {
    struct Sample {
        ComPtr<ID3D11Query> disjoint,begin,end;
        LARGE_INTEGER qpc{};
        unsigned copies=0;
        bool pending=false,valid=false;
    };
    std::array<Sample,8> samples;
    LARGE_INTEGER frequency{};
    unsigned frame=0;

    bool init(ID3D11Device *device) {
        const D3D11_QUERY_DESC span{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
        const D3D11_QUERY_DESC stamp{D3D11_QUERY_TIMESTAMP,0};
        if (!QueryPerformanceFrequency(&frequency)) return false;
        for (auto &sample:samples)
            if (FAILED(device->CreateQuery(&span,&sample.disjoint)) ||
                FAILED(device->CreateQuery(&stamp,&sample.begin)) ||
                FAILED(device->CreateQuery(&stamp,&sample.end))) return false;
        return true;
    }

    Sample *begin(ID3D11DeviceContext *context) {
        Sample *available=nullptr;
        for (auto &sample:samples) {
            if (sample.pending) {
                constexpr auto flags=D3D11_ASYNC_GETDATA_DONOTFLUSH;
                D3D11_QUERY_DATA_TIMESTAMP_DISJOINT duration{};
                UINT64 begin=0,end=0;
                auto status=context->GetData(sample.disjoint.Get(),&duration,sizeof duration,flags);
                if (status==S_OK) status=context->GetData(sample.begin.Get(),&begin,sizeof begin,flags);
                if (status==S_OK) status=context->GetData(sample.end.Get(),&end,sizeof end,flags);
                if (status==S_FALSE) continue;
                sample.pending=false;
                if (status==S_OK && sample.valid && !duration.Disjoint && duration.Frequency && end>begin) {
                    char message[192];
                    std::snprintf(message,sizeof message,
                        "Northlight D3D11 color chain gpuMs=%.6f copies=%u qpc=%lld qpcHz=%lld",
                        1000.0*(end-begin)/duration.Frequency,sample.copies,sample.qpc.QuadPart,frequency.QuadPart);
                    log::message(log::level::info,message);
                }
            }
            if (!available) available=&sample;
        }
        if (!available || frame++%4!=0) return nullptr;
        QueryPerformanceCounter(&available->qpc);
        context->Begin(available->disjoint.Get());
        context->End(available->begin.Get());
        return available;
    }
    static void end(ID3D11DeviceContext *context,Sample &sample,bool valid,unsigned copies) {
        context->End(sample.end.Get());
        context->End(sample.disjoint.Get());
        sample.pending=true;
        sample.valid=valid;
        sample.copies=copies;
    }
};
struct Frame {
    ComPtr<ID3D11RenderTargetView> backdropColor;
    MenuFrame backdropModel,backdropProof;
    ComPtr<ID3D11RenderTargetView> color;
    ComPtr<ID3D11DepthStencilView> depth;
    float rows[256][4]{},world[256][4]{};
    float gradeWeights[4]{};
    float treeLight[3][4]{};
    bool dualSurface=false,skyDomeDrawn=false;
    float probeDirectScale=1;
    float shadowDirection[3]{};
    uint32_t shadowTime=0;
    LampConstants lamps;
    std::array<NorthlightLocalLights::Light,128> pointLights{};
    NorthlightPointShadow::Picks pointPicks;
    unsigned actorDraws=0,waterDraws=0,materialDraws=0;
    unsigned rainDraws=0,mistDraws=0;
    uint64_t rainVertices=0;
    unsigned snowDraws=0,snowAttempts=0,largestSnowPacket=0;
    uint64_t snowPrimitives=0;
    unsigned grassDirectionalDraws=0,grassPointDraws=0;
    unsigned twilightActorDraws[2]{},mergedTwilightActorDraws[2]{};
    bool heatMask=false;
    bool worldRendered=false,waterFinished=false,lensChecked=false,magmaWritesDepth=false;
    ComPtr<ID3D11ShaderResourceView> fogField;
    NorthlightFogClouds::Frame fogBanks;
    CelestialFogLighting fogLighting;
    NorthlightForever::Frame authoredFog;
    bool done=false,terrain=false,camera=false,graded=false,checkedScene=false,hasScene=false,hasSky=false;
    NorthlightX64World::Scene scene;
    NorthlightWmoContext::Lighting sky;
};
struct __declspec(uuid("4f69c4e8-a53e-4e31-b66c-fb59bc3893eb")) Device {
    ShaderWarmup shaderWarmup;
    Contact contact;
    std::unique_ptr<ColorChainTimer> colorChainTimer;
    std::unique_ptr<FogGpuProfile> fogProfile;
    PrelitReceivers prelit;
    ReceiverNormals receiverNormals;
    ReceiverKind receiver=ReceiverKind::Ordinary;
    bool prelitEnabled=false,rigidPrelit=false,receiverReplay=false,reportedPrelit=false;
    bool reportedReceiverNormal[2]{};
    CloudLayer clouds;
    FrameCapture capture;
    Frame frame;
    NorthlightUnlitReceiver::OutdoorLightHistory outdoorLightHistory;
    api::swapchain *chain=nullptr;
    UINT width=0,height=0,frames=0;
    bool reportedTerrain=false,reportedRows=false,reportedBuffer=false;
    bool reportedAuthoredGlow=false;
    bool reportedWaterFog=false;
    unsigned reportedWaterLights=0;
    bool ready=false,enabled=false,contactAO=false;
    nlvk::AoSettings settings;
    NorthlightHorizonHaze::Settings haze;
    RegionalHaze atmosphere;
    NorthlightUnderwater::Fade submersion;
    bool reportedRegionalHaze=false;
    std::unique_ptr<Appearance> appearance;
    std::unique_ptr<StaticShadows> shadows;
    std::unique_ptr<ActorCasters> actors;
    nl11::ShadowStatistics staticPointStats;
    std::unique_ptr<ActorCasters> twilightActors[2];
    bool attemptedTwilightActors[2]{},reportedTwilightActors=false;
    std::unique_ptr<ActorGeometry> actorGeometry;
    std::unique_ptr<ActorGeometry> menuGeometry;
    std::unique_ptr<MenuLighting> menuLighting;
    bool dynamicProbes=false,reportedMovingGI=false;
    std::unique_ptr<Water> water;
    GroundPuddles puddles;
    bool reportedPuddles=false,reportedFilteredWater=false;
    std::unique_ptr<Sky> sky;
    std::unique_ptr<Planets> planets;
    std::unique_ptr<SkyEmission> skyEmission;
    bool skyBand=false;
    SkyEmission textureIdentity;
    std::unique_ptr<QuestMarkers> questMarkers;
    std::unique_ptr<WorldNames> names;
    std::unique_ptr<Hdr> hdr;
    unsigned sampledTextures=0;
    std::unique_ptr<SpellFog> spellFog;
    SpellFog::Variant *boundSpellFog=nullptr;
    bool spellGeometry=false;
    std::unique_ptr<SettingsOverlay> overlay;
    NativeLighting nativeLights;
    std::unique_ptr<MovingParticleLights> particleLights;
    NorthlightLocalLightSelection::Tracker particleSelection;
    std::vector<std::pair<uint64_t,uint32_t>> particleQueries;
    unsigned nativeSlots=0,nativeReports=0;
    bool equipmentLights=true;
    std::unique_ptr<Materials> materials;
    Materials::Variant *boundMaterial=nullptr;
    Materials::ReceiverVertex *boundReceiverVertex=nullptr,*boundHdrVertex=nullptr,*boundHdrNormal=nullptr,*boundHdrEmissive=nullptr;
    bool materialSpecular=false,reportedMaterialSpecular=false;
    NativeBlobShadow nativeBlob;
    bool hideTerrainShadows=false;
    std::unique_ptr<Weather> weather;
    bool probeLighting=false;
    std::unique_ptr<Probes> probes;
    std::unique_ptr<Environment> environment;
    ComPtr<ID3D11PixelShader> heatShader;
    bool reportedGI=false,reportedBanks=false,reportedMirror=false,reportedRings=false,reportedHud=false,reportedBackdrop=false;
    bool reportedHdrEmission=false,reportedHdrSquaredEmission=false;
    bool reportedAuthoredFog=false,reportedLampFog=false;
    bool reportedFogHistory=false;
    bool probeTravelEvidence=false;
    uint64_t reportedGeometryBuild=0;
    bool reportedBackdropContact=false;
    bool reportedBackdropGI=false;
    bool reportedBackdropShadows=false,reportedBackdropAtmosphere=false,reportedBackdropSky=false;
    bool reportedBackdropPoint=false;
    ULONGLONG backdropGIStarted=0;
    ULONGLONG startedAt=GetTickCount64();
    unsigned pointLimit=0,reportedPoints=0,reportedWeather=0,reportedMedium=0;
    float pointDistance=48;
    float shadowStrength=0;
    bool contactShadows=false;
    float shadowTuning[4]{};
    bool grassShadows=false,reportedGrassShadows=false,reportedGrassPoints=false,reportedTransmission=false;
    unsigned reportedShadowSteps=0;
    float projectionSign=0;
    bool worldFog=true;
    bool godrays=true,fogCelestial=true,fogForever=true,reportedDualFog=false,reportedMoonFloor=false,reportedFogActors=false;
    bool fogFroxels=false,reportedFroxels=false,reportedFroxelReuse=false,reportedFroxelReprojection=false;
    bool reportedDualSurface=false;
    unsigned nightBrightness=50,pointLightFogScatter=100;
    Shader vertex=Shader::Other,pixel=Shader::Other;
    ComPtr<ID3D11Device1> device;
    ComPtr<ID3D11DeviceContext1> context;
};

void mapConstants(api::device *d,api::resource res,uint64_t offset,uint64_t size,api::map_access access,void **data) {
    if (d->get_api()!=api::device_api::d3d11 || !res.handle || !data || !*data || offset || size!=UINT64_MAX ||
        (access!=api::map_access::write_discard && access!=api::map_access::write_only)) return;
    const auto *s=d->get_private_data<Device>();
    if (s && s->enabled && s->ready)
        ConstantRing::map(reinterpret_cast<ID3D11Buffer *>(res.handle),data,access==api::map_access::write_discard);
}
void unmapConstants(api::device *d,api::resource res) {
    if (d->get_api()==api::device_api::d3d11 && res.handle)
        ConstantRing::unmap(reinterpret_cast<ID3D11Buffer *>(res.handle));
}
bool vertexRows(ID3D11DeviceContext1 *ctx,Rows &rows) {
    ComPtr<ID3D11Buffer> buffer;
    UINT first=0,count=0;
    ctx->VSGetConstantBuffers1(0,1,&buffer,&first,&count);
    return constantRows(buffer.Get(),first,count,rows);
}
// Translated shader instructions vary with the client's SM3 compiler. Use
// vertex semantics and the register banks actually consumed by the shader.
Shader translatedVertex(const api::shader_desc &shader,ReceiverKind &receiver) {
    if (!materialVertexSignature(shader.code,shader.code_size)) return Shader::Other;
    ComPtr<ID3D11ShaderReflection> reflection;
    D3D11_SHADER_DESC desc{};
    if (FAILED(D3DReflect(shader.code,shader.code_size,IID_PPV_ARGS(&reflection))) ||
        FAILED(reflection->GetDesc(&desc))) return Shader::Other;
    unsigned position=0,normal=0,color=0,tex=0,indices=0;
    for (unsigned i=0;i<desc.InputParameters;++i) {
        D3D11_SIGNATURE_PARAMETER_DESC param{};
        if (FAILED(reflection->GetInputParameterDesc(i,&param))) return Shader::Other;
        if (!_stricmp(param.SemanticName,"POSITION")) position=param.ReadWriteMask;
        if (!_stricmp(param.SemanticName,"NORMAL")) normal=param.ReadWriteMask;
        if (!_stricmp(param.SemanticName,"COLOR")) color=param.ReadWriteMask;
        if (!_stricmp(param.SemanticName,"TEXCOORD")) ++tex;
        if (!_stricmp(param.SemanticName,"BLENDINDICES")) indices=param.ReadWriteMask;
    }
    if (!position) return Shader::Other;
    ComPtr<ID3DBlob> assembly;
    if (FAILED(D3DDisassemble(shader.code,shader.code_size,0,nullptr,&assembly))) return Shader::Other;
    const std::string_view code(static_cast<const char *>(assembly->GetBufferPointer()),assembly->GetBufferSize());
    const auto reads=[&](unsigned row){return code.find("cb0["+std::to_string(row)+"]")!=code.npos;};
    // The extended UI uses the shared pixel-grid constants for snapping.
    if (!normal && color && tex==1 && desc.InputParameters==3 && reads(0) && reads(1) &&
        reads(2) && reads(3) && reads(222) && !reads(4)) return Shader::UI;
    const bool projection=reads(2)&&reads(3)&&reads(4)&&reads(5);
    const bool indexed=code.find("cb0[r")!=code.npos;
    if (indices && indexed && projection && reads(30)) return Shader::Actor;
    if (normal && color && tex==1 && projection && reads(0) && reads(12) && reads(23) && reads(34) && !indexed)
        return Shader::Grass;
    if (normal && color && tex && projection && !reads(0) && reads(30) && reads(31) && reads(32) && reads(33)) {
        if (code.find("mov o1.xyzw, v2.xyzw")!=code.npos && !reads(29))
            receiver=ReceiverKind::BakedWmo;
        return Shader::Model;
    }
    if (normal && desc.InputParameters==2 && projection && reads(0) && reads(1) && reads(6) && reads(7) && reads(12))
        return Shader::Terrain;
    if (indexed && !indices && color==8 && tex==1 && projection && reads(6))
        return normal?Shader::RainStreak:Shader::RainSplash;
    // Lava shares its pixel program with slime. Texture identity and the
    // paired liquid pixel shader are checked again at draw time.
    if (!normal && color && tex==1 && desc.InputParameters==3 && projection && reads(0) && reads(1) &&
        reads(6) && reads(7) && reads(8) && reads(9) && reads(10) && reads(12) &&
        code.find("add o3.xy,")!=code.npos && code.find("cb0[12].xy")!=code.npos)
        return Shader::Magma;
    return Shader::Other;
}

bool distanceFieldText(const api::shader_desc &shader,bool pixel) {
    ComPtr<ID3D11ShaderReflection> reflection;
    if (FAILED(D3DReflect(shader.code,shader.code_size,IID_PPV_ARGS(&reflection)))) return false;
    D3D11_SHADER_INPUT_BIND_DESC bank{},atlas{};
    return SUCCEEDED(reflection->GetResourceBindingDescByName("MSDFCB",&bank)) && bank.Type==D3D_SIT_CBUFFER &&
           bank.BindPoint==4 && (!pixel || (SUCCEEDED(reflection->GetResourceBindingDescByName("atlas0",&atlas)) &&
           atlas.Type==D3D_SIT_TEXTURE && atlas.BindPoint==12));
}

bool translatedUiPixel(const api::shader_desc &shader) {
    ComPtr<ID3D11ShaderReflection> reflection;
    D3D11_SHADER_DESC desc{};
    if (FAILED(D3DReflect(shader.code,shader.code_size,IID_PPV_ARGS(&reflection))) ||
        FAILED(reflection->GetDesc(&desc)) || desc.TextureNormalInstructions!=1 || desc.OutputParameters!=1) return false;
    ComPtr<ID3DBlob> assembly;
    if (FAILED(D3DDisassemble(shader.code,shader.code_size,0,nullptr,&assembly))) return false;
    const std::string_view code(static_cast<const char *>(assembly->GetBufferPointer()),assembly->GetBufferSize());
    return code.find("cb0[222].")!=code.npos && code.find("dcl_input_ps linear v1.xyzw")!=code.npos &&
           code.find("dcl_input_ps linear v3.xy")!=code.npos;
}

Shader classify(const api::shader_desc &desc,uint64_t &fingerprint) {
    // Hash only executable instructions. Compiler metadata and signature chunks vary between builds.
    const auto *bytes=static_cast<const unsigned char *>(desc.code);
    auto word=[&](size_t offset){uint32_t x; std::memcpy(&x,bytes+offset,sizeof x); return x;};
    if (desc.code_size<32 || std::memcmp(bytes,"DXBC",4)!=0) return Shader::Other;
    const size_t count=word(28);
    if (count>(desc.code_size-32)/4) return Shader::Other;
    for (size_t i=0;i<count;++i) {
        size_t pos=word(32+4*i);
        if (pos>desc.code_size-8) return Shader::Other;
        if (std::memcmp(bytes+pos,"SHDR",4) && std::memcmp(bytes+pos,"SHEX",4)) continue;
        size_t len=word(pos+4);
        if (len>desc.code_size-pos-8) return Shader::Other;
        uint64_t hash=14695981039346656037ull;
        for (size_t k=0;k<len;++k) hash=(hash^bytes[pos+8+k])*1099511628211ull;
        fingerprint=hash;
        switch(hash) {
#include "d3d11_shader_ids.inl"
        }
    }
    return Shader::Other;
}

void onDevice(api::device *d) {
    if (d->get_api()==api::device_api::d3d11) d->create_private_data<Device>();
}
void endDevice(api::device *d) {
    if (d->get_api()==api::device_api::d3d11) d->destroy_private_data<Device>();
}
bool createChain(api::device_api api,api::swapchain_desc &desc,void *handle) {
    if (api!=api::device_api::d3d11 || !handle || desc.fullscreen_state || desc.back_buffer.texture.samples!=1) return false;
    wchar_t classname[64]{},path[32768]{};
    GetClassNameW(static_cast<HWND>(handle),classname,64);
    auto length=GetModuleFileNameW(nullptr,path,32768);
    if (wcscmp(classname,L"GxWindowClassD3d11") || !length || length==32768) return false;
    auto root=std::filesystem::path(path).parent_path();
    if (!GetPrivateProfileIntW(L"Renderer",L"ExperimentalHDR",0,(root/L"northlight-renderer.ini").c_str()) ||
        !GetPrivateProfileIntW(L"Quality",L"Effects",1,(root/L"northlight-quality.ini").c_str())) return false;
    float peak=0;
    if (!advancedOutput(static_cast<HWND>(handle),peak)) {
        log::message(log::level::info,"Northlight D3D11 HDR requested, output is SDR"); return false;
    }
    const bool pq=GetPrivateProfileIntW(L"Renderer",L"HDRColorSpace",0,(root/L"northlight-renderer.ini").c_str())!=0;
    desc.back_buffer.texture.format=pq?api::format::r10g10b10a2_unorm:api::format::r16g16b16a16_float;
    desc.back_buffer_count=std::max(desc.back_buffer_count,2u);
    desc.present_mode=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.color_space=pq?api::color_space::hdr10_pq:api::color_space::scrgb;
    return true;
}
void loadSwapchain(api::swapchain *chain,const SettingsOverlay *panel) {
    auto *s=chain->get_device()->get_private_data<Device>();
    wchar_t name[64]{};
    GetClassNameW(static_cast<HWND>(chain->get_hwnd()),name,64);
    if (!s || wcscmp(name,L"GxWindowClassD3d11") || s->chain) return;
    s->chain=chain;
    s->capture.init();
    s->probeTravelEvidence=GetEnvironmentVariableW(L"NORTHLIGHT_D3D11_BVH_TRAVEL",nullptr,0)>0;
    auto desc=chain->get_device()->get_resource_desc(chain->get_back_buffer(0));
    s->width=desc.texture.width; s->height=desc.texture.height;
    auto *d=reinterpret_cast<ID3D11Device *>(chain->get_device()->get_native());
    if (FAILED(d->QueryInterface(IID_PPV_ARGS(&s->device)))) return;
    s->device->GetImmediateContext1(&s->context);
    if (GetEnvironmentVariableW(L"NORTHLIGHT_D3D11_PROFILE_COLOR_CHAIN",nullptr,0)>0) {
        auto timer=std::make_unique<ColorChainTimer>();
        if (timer->init(d)) s->colorChainTimer=std::move(timer);
    }
    if (GetEnvironmentVariableW(L"NORTHLIGHT_D3D11_PROFILE_FOG",nullptr,0)>0) {
        auto profile=std::make_unique<FogGpuProfile>();
        if (profile->init(d)) s->fogProfile=std::move(profile);
    }
    {
        const auto &image=NorthlightX64World::verifiedImage();
        const auto &layout=image.world.layout;
        char status[160];
        std::snprintf(status,sizeof status,"CLIENT dynamic image=%d d3d11=%d sky=%d weather=%d spellPhase=%d",
            int(image.world.base!=0),int(layout.d3d11Vtable!=0),int(layout.sky!=0),int(layout.weather!=0),
            int(bool(SpellPhase::verified())));
        log::message(log::level::info,status);
    }
    s->nativeLights.init(d);
    wchar_t exe[32768];
    auto length=GetModuleFileNameW(nullptr,exe,32768);
    if (!length || length==32768) return;
    auto root=std::filesystem::path(exe).parent_path();
    if (!panel && GetPrivateProfileIntW(L"Renderer",L"SettingsOverlay",1,(root/L"northlight-renderer.ini").c_str())) {
        s->overlay=std::make_unique<SettingsOverlay>(root);
        NorthlightPerformance::Adapter info;
        info.owner=reinterpret_cast<uintptr_t>(chain);
        info.window=chain->get_hwnd();
        ComPtr<IDXGIDevice> graphics;
        ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC description{};
        if (SUCCEEDED(d->QueryInterface(IID_PPV_ARGS(&graphics))) &&
            SUCCEEDED(graphics->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&description))) {
            info.vendor=description.VendorId;
            info.device=description.DeviceId;
            info.luid=uint64_t(uint32_t(description.AdapterLuid.HighPart))<<32|description.AdapterLuid.LowPart;
        }
        s->overlay->monitor.attach(info);
    }
    const auto *preview=panel?panel->visiblePreview():nullptr;
    const bool pq=desc.texture.format==api::format::r10g10b10a2_unorm &&
        (chain->get_color_space()==api::color_space::hdr10_pq ||
         (GetPrivateProfileIntW(L"Renderer",L"ExperimentalHDR",0,(root/L"northlight-renderer.ini").c_str()) &&
          GetPrivateProfileIntW(L"Renderer",L"HDRColorSpace",0,(root/L"northlight-renderer.ini").c_str())));
    if (pq || desc.texture.format==api::format::r16g16b16a16_float) {
        auto hdr=std::make_unique<Hdr>();
        if (preview) hdr->settings=preview->hdr;
        else hdr->load(root);
        advancedOutput(static_cast<HWND>(chain->get_hwnd()),hdr->peak);
        ComPtr<IDXGISwapChain3> dxgi; UINT support=0;
        auto *native=reinterpret_cast<IDXGISwapChain *>(chain->get_native());
        const auto space=pq?DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
        const bool available=SUCCEEDED(native->QueryInterface(IID_PPV_ARGS(&dxgi))) &&
            SUCCEEDED(dxgi->CheckColorSpaceSupport(space,&support)) && (support&DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT);
        if (available && hdr->init(d) && (!pq || hdr->prepareHdr10(d,s->width,s->height)) && SUCCEEDED(dxgi->SetColorSpace1(space))) {
            s->hdr=std::move(hdr);
            s->textureIdentity.catalog.read(root/"northlight-emission.bin");
            log::message(log::level::info,pq?"Northlight D3D11 HDR10 PQ presentation active":"Northlight D3D11 FP16 scRGB presentation active");
        } else {
            if (pq && dxgi) dxgi->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
            log::message(log::level::error,"Northlight D3D11 HDR presentation unavailable on this swap chain");
        }
    }
    const auto ini=root/L"northlight-quality.ini";
    NorthlightQuality::Settings appearanceQuality;
    if (preview) {
        appearanceQuality=preview->quality;
    } else if (panel && panel->previewQuality) {
        appearanceQuality=*panel->previewQuality;
    } else {
        std::istringstream qualityFile;
        try { qualityFile.str(NorthlightSettings::Document(NorthlightSettings::readImage(ini).raw).text()); }
        catch (const std::exception &e) { log::message(log::level::warning,e.what()); }
        std::vector<std::string> settingIssues;
        appearanceQuality=NorthlightQuality::load(&qualityFile,nullptr,settingIssues);
    }
    s->nightBrightness=appearanceQuality.nightBrightness;
    s->pointLightFogScatter=appearanceQuality.pointLightFogScatter;
    s->equipmentLights=appearanceQuality.equipmentLights!=0;
    s->nativeLights.tracker.attachedShadows=appearanceQuality.pointShadows && appearanceQuality.attachedLightShadows;
    auto setting=[&](const wchar_t *key,int fallback){
        const std::wstring_view wide(key);
        for (const auto &field:NorthlightQuality::Keys)
            if (std::equal(wide.begin(),wide.end(),field.name,field.name+std::strlen(field.name)))
                return field.get(appearanceQuality);
        return int(GetPrivateProfileIntW(L"Quality",key,fallback,ini.c_str()));
    };
    s->enabled=setting(L"Effects",1)!=0;
    if (s->enabled && (appearanceQuality.celestialEffects || NorthlightQuality::visibleSkyClouds(appearanceQuality)) && appearanceQuality.skyCloudCoverage && s->clouds.init(d)) {
        s->clouds.coverage=.01f*appearanceQuality.skyCloudCoverage;
        s->clouds.artwork=NorthlightQuality::visibleSkyClouds(appearanceQuality);
        s->clouds.forever=NorthlightQuality::foreverCelestial(appearanceQuality);
    }
    const bool autoBump=setting(L"AutoBump",1)!=0;
    s->materialSpecular=autoBump && NorthlightQuality::foreverCelestial(appearanceQuality);
    const bool treeLight=NorthlightQuality::treeLighting(appearanceQuality);
    s->hideTerrainShadows=appearanceQuality.shadowProvider && appearanceQuality.disableOriginalTerrainShadows;
    s->nativeBlob.configure(appearanceQuality.blobShadows!=0,appearanceQuality.blobShadowStrength);
    if (s->enabled && (s->hdr || autoBump || treeLight || s->hideTerrainShadows || appearanceQuality.giStrength || appearanceQuality.shadowProvider || appearanceQuality.localLights)) {
        auto mats=std::make_unique<Materials>();
        if (mats->load(d,root/"northlight-materials-d3d11.bin")) {
            const NorthlightMaterialRelief::Parameters relief(appearanceQuality);
            std::copy_n(relief.modes,4,mats->modes);
            if (!autoBump) std::fill_n(mats->modes,4,0);
            mats->treeCanopy=treeLight && appearanceQuality.treeCanopy;
            mats->treeCrown=treeLight && appearanceQuality.treeCrown;
            mats->strength=relief.strength;
            mats->distance=relief.distance;
            mats->pom=relief.depth;
            mats->reach=relief.reach;
            mats->steps=relief.steps;
            mats->heightPolarity=appearanceQuality.autoHeightPolarity;
            mats->heightDetails=appearanceQuality.autoHeightDetails;
            mats->heightBalance=appearanceQuality.autoHeightBalance;
            mats->normalFilter=appearanceQuality.autoNormalFilter!=0;
            mats->shadow=relief.shadow;
            mats->shadowSteps=relief.shadowSteps;
            mats->cavity=relief.cavity;
            mats->occlusionDistance=relief.occlusionDistance;
            auto &geometry=mats->displacement.settings;
            NorthlightMaterialRelief::displacement(appearanceQuality,false).write(geometry[0]);
            NorthlightMaterialRelief::displacement(appearanceQuality,true).write(geometry[1]);
            s->materials=std::move(mats);
            log::message(log::level::info,"Northlight D3D11 native material cache ready");
        }
    }
    if (s->enabled) {
        if (appearanceQuality.celestialEffects) {
            s->planets=std::make_unique<Planets>(); s->planets->init(d,root);
        }
        if (s->planets || s->hdr) {
            s->skyEmission=std::make_unique<SkyEmission>();
            s->skyEmission->strength=appearanceQuality.auroraStrength;
            s->skyEmission->forever=NorthlightQuality::foreverCelestial(appearanceQuality);
            if (!s->skyEmission->init(d,root)) s->skyEmission.reset();
        }
        if (NorthlightQuality::foreverCelestial(appearanceQuality)) {
            s->sky=std::make_unique<Sky>();
            if (!s->sky->init(d,root)) s->sky.reset();
        }
        if (setting(L"Weather",1)) {
            s->weather=std::make_unique<Weather>();
            s->weather->rainFog=std::clamp(setting(L"RainFog",1),0,2);
            auto percent=[&](const wchar_t *key,int fallback){return .01f*std::clamp(setting(key,fallback),0,300);};
            auto &w=*s->weather;
            w.strength[0]=setting(L"RainLens",1)?percent(L"RainLensStrength",60):0;
            w.strength[1]=setting(L"SnowLens",1)?percent(L"SnowLensStrength",60):0;
            w.size[0]=percent(L"RainLensSize",100); w.size[1]=percent(L"SnowLensSize",100);
            w.strength[2]=appearanceQuality.sandLens?.01f*appearanceQuality.sandLensStrength:0;
            w.size[2]=.01f*appearanceQuality.sandLensSize;
            w.memoryEnabled=appearanceQuality.weatherMemory!=0;
            w.heading=appearanceQuality.weatherWindDirection; w.wind=appearanceQuality.weatherWindStrength;
            w.respond=appearanceQuality.weatherCameraMotion!=0;
            w.rivulets=setting(L"RainRivulets",1)!=0;
            w.performance=appearanceQuality.preset==NorthlightQuality::Preset::Performance;
            w.particleSize[0]=appearanceQuality.rainDropSize*.01f;w.particleSize[1]=appearanceQuality.snowFlakeSize*.01f;
            w.frostStrength=setting(L"SnowFrost",1)?percent(L"SnowFrostStrength",70):0;
            if (!w.init(d)) s->weather.reset();
        }
        s->water=std::make_unique<Water>();
        s->water->foreverCelestial=NorthlightQuality::foreverCelestial(appearanceQuality);
        s->water->celestialEffects=appearanceQuality.celestialEffects!=0;
        if (!s->water->init(d,(root/"water.ini").string())) {
            log::message(log::level::error,"Northlight D3D11 Tideglass initialization failed");
            s->water.reset();
        }
    }
    if (s->enabled) s->appearance=std::make_unique<Appearance>(root,
        panel && panel->previewAppearance?&*panel->previewAppearance:nullptr);
    // Keep preset and INI origins, including an explicit GIThreads=1.
    auto quality=appearanceQuality;
    quality.giStrength=std::clamp(setting(L"GIStrength",quality.giStrength),0,240);
    quality.giPrelitMix=std::clamp(setting(L"GIPrelitMix",quality.giPrelitMix),0,100);
    quality.giRoomLightRetention=std::clamp(setting(L"GIRoomLightRetention",quality.giRoomLightRetention),0,100);
    quality.giBrightness=std::clamp(setting(L"GIBrightness",quality.giBrightness),-100,200);
    quality.giDistance=std::clamp(setting(L"GIDistance",quality.giDistance),36,156);
    quality.giThreads=std::clamp(setting(L"GIThreads",quality.giThreads),1,4);
    quality.giRays=std::clamp(setting(L"GIRays",quality.giRays),16,64);
    quality.giBounces=std::clamp(setting(L"GIBounces",quality.giBounces),1,3);
    quality.giChunkRadius=std::clamp(setting(L"GIChunkRadius",quality.giChunkRadius),1,3);
    quality.giFastBVH=setting(L"GIFastBVH",1)!=0;
    if (!setting(L"GI",1)) quality.giStrength=0;
    const auto budget=NorthlightJobs::hostWorkerBudget(quality);
    std::shared_ptr<GeometryJobs> geometryJobs;
    if (s->enabled && budget.replayWorkers) {
        try { geometryJobs=std::make_shared<GeometryJobs>(budget.replayWorkers); }
        catch (const std::bad_alloc &) {} // Continue with the serial geometry path.
    }
    s->probeLighting=quality.giStrength>0;
    s->dynamicProbes=s->probeLighting && setting(L"GIDynamicProbes",1);
    if (s->enabled && (s->dynamicProbes || (s->water && s->water->wantsMirror()))) {
        auto capture=std::make_unique<ActorGeometry>(geometryJobs);
        if (capture->init(d)) s->actorGeometry=std::move(capture);
    }
    if (s->enabled && (s->probeLighting || s->weather)) {
        auto capture=std::make_unique<ActorGeometry>(geometryJobs);
        if (capture->init(d)) s->menuGeometry=std::move(capture);
    }
    if (s->enabled && (s->probeLighting || s->weather || (s->water &&
        (s->water->wantsMirror() || s->water->settings.Get().puddles>0))))
        s->probes=std::make_unique<Probes>(root/"world-cache",quality,budget);
    const bool directional=NorthlightQuality::directionalShadowWork(appearanceQuality);
    const bool localShadows=NorthlightQuality::localShadowWork(appearanceQuality);
    s->shadowStrength=directional?NorthlightDirectionalShadow::gain(appearanceQuality.shadowStrength):0;
    NorthlightDirectionalShadow::Tuning(appearanceQuality.shadowStrength,appearanceQuality.shadowSoftness,
                                       appearanceQuality.shadowContactRadius).write(s->shadowTuning);
    s->shadowTuning[3]=appearanceQuality.softShadows?2.f:1.f;
    s->grassShadows=NorthlightQuality::grassShadowWork(appearanceQuality,directional||localShadows);
    s->contactShadows=NorthlightQuality::contactShadowWork(appearanceQuality);
    if (directional || localShadows) {
        s->shadows=std::make_unique<StaticShadows>(NorthlightFiles::pathUtf8(root/"world-cache"),geometryJobs);
        s->shadows->precision=appearanceQuality.shadowDirectionSteps;
        s->shadows->attachedShadowInner=appearanceQuality.attachedShadowInner;
        if (!s->shadows->init(d,directional)) {
            log::message(log::level::error,"Northlight D3D11 static shadow initialization failed");
            s->shadows.reset();
        }
        if (s->shadows && localShadows && s->shadows->initPoints(d)) {
            s->pointLimit=NorthlightQuality::localShadowLimit(appearanceQuality);
            s->pointDistance=float(appearanceQuality.pointShadowDistance);
        }
        if (s->shadows && appearanceQuality.actorShadows && (directional || s->pointLimit)) {
            s->actors=std::make_unique<ActorCasters>();
            s->actors->attachedShadowInner=appearanceQuality.attachedShadowInner;
            s->actors->pointRefreshMs=appearanceQuality.pointShadowRefreshMs;
            if (appearanceQuality.pointShadowFacesPerFrame==6)
                s->actors->pointBudgetMs=appearanceQuality.shadowRefreshCpuMs;
            s->actors->radius=float(appearanceQuality.actorShadowRadius);
            if (!s->actors->init(d,appearanceQuality.actorShadowDetail!=0,s->pointLimit!=0,directional)) s->actors.reset();
        }
    }
    s->contactAO=appearanceQuality.contactAO!=0;
    s->settings.strength=NorthlightEffectRegisters::contactStrength(appearanceQuality.aoStrength);
    s->settings.radius=NorthlightEffectRegisters::contactRadius(appearanceQuality.aoRadius);
    s->settings.debug=std::clamp(setting(L"D3D11DebugView",0),0,2);
    s->settings.masks=false;
    s->worldFog=setting(L"WorldFog",1)!=0;
    if (s->enabled) {
        auto menu=std::make_unique<MenuLighting>();
        const bool shadows=directional && appearanceQuality.actorShadows;
        const bool points=localShadows && appearanceQuality.actorShadows;
        if (menu->init(s->device.Get(),shadows,s->worldFog,appearanceQuality.celestialEffects!=0,points,setting(L"Diagnostics",0)!=0))
            s->menuLighting=std::move(menu);
    }
    const bool spellEnabled=s->worldFog && appearanceQuality.spellLayer && appearanceQuality.spellFog;
    const bool particleEnabled=s->equipmentLights && setting(L"LocalLights",1) && setting(L"LocalLightLimit",64)>0;
    if (s->enabled && (spellEnabled || s->hdr || particleEnabled || appearanceQuality.nameMask)) {
        auto fog=std::make_unique<SpellFog>();
        fog->classes=spellEnabled?appearanceQuality.spellLayerClasses:0;
        if (fog->load(root/"northlight-spell-fog-d3d11.bin") && fog->init(d)) {
            s->spellFog=std::move(fog);
            log::message(log::level::info,"Northlight D3D11 native SpellFog cache ready");
        }
    }
    if (s->enabled && appearanceQuality.nameMask && s->spellFog && s->spellFog->hasQuest) {
        auto markers=std::make_unique<QuestMarkers>();
        if (markers->init(d)) s->questMarkers=std::move(markers);
    }
    if (s->enabled && particleEnabled && s->spellFog &&
        (s->textureIdentity.catalog.size() || s->textureIdentity.catalog.read(root/"northlight-emission.bin"))) {
        auto particles=std::make_unique<MovingParticleLights>();
        if (particles->init(d)) s->particleLights=std::move(particles);
    }
    s->godrays=setting(L"Godrays",1)!=0;
    s->fogFroxels=GetPrivateProfileIntW(L"Renderer",L"D3D11FogFroxels",0,(root/L"northlight-renderer.ini").c_str())!=0;
    s->fogCelestial=appearanceQuality.celestialEffects!=0;
    s->fogForever=NorthlightQuality::foreverCelestial(appearanceQuality);
    if (s->enabled) s->environment=std::make_unique<Environment>(NorthlightFiles::pathUtf8(root/"world-cache"),
        setting(L"LocalLights",1)?std::clamp(setting(L"LocalLightLimit",64),0,128):0,s->worldFog);
    if (s->environment) {
        auto &env=*s->environment;
        env.heat=NorthlightHeat::options(appearanceQuality);
        env.models=NorthlightHeat::loadModels(root);
        if ((env.heat.lava || (env.models && env.heat.fires())) &&
            FAILED(d->CreatePixelShader(bytes_HeatShimmer,sizeof bytes_HeatShimmer,nullptr,&s->heatShader)))
            log::message(log::level::warning,"Northlight D3D11 heat shimmer shader unavailable");
    }
    if (s->environment) s->environment->heatEnabled=s->weather && (s->weather->strength[1]>0 || s->weather->frostStrength>0);
    if (s->environment && s->worldFog) {
        s->environment->authoredFog=bool(s->sky);
        if (appearanceQuality.fogClouds) s->environment->bankDensity=appearanceQuality.fogCloudDensity;
    }
    s->haze={unsigned(std::clamp(setting(L"HorizonHaze",50),0,100)),unsigned(std::clamp(setting(L"HorizonHazeStart",75),50,95)),
             unsigned(std::clamp(setting(L"HorizonHazeBand",6),2,15)),unsigned(setting(L"HorizonHazeTerrain",1)!=0)};
    s->ready=s->context && s->contact.init(s->device.Get(),std::clamp(setting(L"AOMethod",0),0,5),
                                            std::clamp(setting(L"AOQuality",0),0,2));
    if (s->ready && s->enabled) s->prelitEnabled=s->prelit.init(s->device.Get());
    if (s->ready && s->enabled && appearanceQuality.nameMask) {
        auto names=std::make_unique<WorldNames>();
        names->debug=appearanceQuality.nameMaskDebug!=0;
        if (names->init(s->device.Get())) s->names=std::move(names);
    }
    s->rigidPrelit=appearanceQuality.giPreserveRigidRoomLight!=0;
    log::message(s->ready ? log::level::info : log::level::error,
                 s->ready ? "Northlight D3D11 device ready" : "Northlight D3D11 pass initialization failed");
    if (s->ready && !s->enabled) log::message(log::level::info,"Northlight D3D11 Effects=0");
}
void onSwapchain(api::swapchain *chain,bool) {
    loadSwapchain(chain,nullptr);
}
void endSwapchain(api::swapchain *chain,bool) {
    auto *s=chain->get_device()->get_private_data<Device>();
    if (s && s->chain==chain) {
        auto queries=std::move(s->particleQueries);
        auto shaders=std::move(s->shaderWarmup);
        *s=Device{};
        s->particleQueries=std::move(queries);
        s->shaderWarmup=std::move(shaders);
    }
}
bool overlayVisibility(api::effect_runtime *runtime,bool open,api::input_source) {
    if (runtime->get_device()->get_api()==api::device_api::d3d11) {
        auto *s=runtime->get_device()->get_private_data<Device>();
        if (s && s->overlay && s->chain && s->chain->get_hwnd()==runtime->get_hwnd()) s->overlay->overlayOpen=open;
    }
    return false;
}
void runtimeOverlay(api::effect_runtime *runtime) {
    if (runtime->get_device()->get_api()!=api::device_api::d3d11) return;
    auto *s=runtime->get_device()->get_private_data<Device>();
    if (!s || !s->chain || s->chain->get_hwnd()!=runtime->get_hwnd()) return;
    const float scale=std::clamp(ImGui::GetFontSize()/16.f,1.f,1.8f);
    if (s->overlay && s->overlay->monitor.hud && !s->overlay->overlayOpen) {
        FamilyPass timing(s->contact.costs.get(),CostFamily::Settings,"Performance HUD",false);
        s->overlay->drawHud(scale);
    }
    if (!s->shaderWarmup.visible()) return;
    const NorthlightOverlay::ShaderWarmupProgress progress{
        s->shaderWarmup.completedCount(),ShaderWarmup::total(),s->shaderWarmup.failedCount()};
    NorthlightOverlay::drawShaderWarmup(progress,scale);
}
void settingsOverlay(api::effect_runtime *runtime) {
    if (runtime->get_device()->get_api()!=api::device_api::d3d11) return;
    auto *s=runtime->get_device()->get_private_data<Device>();
    if (s && s->overlay && s->chain && s->chain->get_hwnd()==runtime->get_hwnd()) {
        s->overlay->overlayOpen=true;
        if (s->overlay->showIntroduction && !s->overlay->shortcutLoaded) {
            s->overlay->shortcutLoaded=true;
            char keys[64]={};
            size_t length=sizeof(keys);
            if (get_config_value(runtime,"INPUT","KeyOverlay",keys,&length))
                s->overlay->shortcut=SettingsOverlay::overlayShortcut(keys,length);
        }
        FamilyPass timing(s->contact.costs.get(),CostFamily::Settings,"ReShade settings panel",false);
        s->overlay->draw();
    }
}

void pipeline(api::device *d,api::pipeline_layout,uint32_t count,const api::pipeline_subobject *subs,api::pipeline p) {
    if (d->get_api()!=api::device_api::d3d11 || !p.handle || count!=1 ||
        (subs->type!=api::pipeline_subobject_type::vertex_shader && subs->type!=api::pipeline_subobject_type::pixel_shader)) return;
    uint64_t hash=0;
    auto kind=classify(*static_cast<const api::shader_desc *>(subs->data),hash);
    auto receiver=receiverKind(hash);
    if (kind==Shader::Other && subs->type==api::pipeline_subobject_type::vertex_shader)
        kind=translatedVertex(*static_cast<const api::shader_desc *>(subs->data),receiver);
    if (kind==Shader::Other && subs->type==api::pipeline_subobject_type::pixel_shader &&
        translatedUiPixel(*static_cast<const api::shader_desc *>(subs->data))) kind=Shader::UI;
    if (kind==Shader::Other && distanceFieldText(*static_cast<const api::shader_desc *>(subs->data),
        subs->type==api::pipeline_subobject_type::pixel_shader)) kind=Shader::DistanceFieldText;
    if (kind==Shader::SnowPoint) {
        auto *s=d->get_private_data<Device>();
        if (s && s->weather && !s->weather->reportedSnowPipeline) {
            log::message(log::level::info,"Northlight D3D11 recognized stock snow vertex shader");
            s->weather->reportedSnowPipeline=true;
        }
    }
    if (subs->type==api::pipeline_subobject_type::vertex_shader && (kind==Shader::Actor || kind==Shader::Model)) {
        const auto &desc=*static_cast<const api::shader_desc *>(subs->data);
        NativeLighting::ReceiverInputs reads;
        const auto slots=NativeLighting::slots(desc.code,desc.code_size,&reads);
        if (receiver==ReceiverKind::Ordinary) {
            if (kind==Shader::Actor && reads.modelSun) receiver=ReceiverKind::PosedRoom;
            if (kind==Shader::Actor && reads.emissive) receiver=ReceiverKind::Emissive;
            if (kind==Shader::Model && reads.wmoSun) receiver=ReceiverKind::LitWmo;
        }
        if (slots) reinterpret_cast<ID3D11DeviceChild *>(p.handle)->SetPrivateData(shaderLights,sizeof slots,&slots);
    }
    if (subs->type==api::pipeline_subobject_type::vertex_shader) {
        const auto &shader=*static_cast<const api::shader_desc *>(subs->data);
        const bool compatible=materialVertexSignature(shader.code,shader.code_size);
        if (compatible) reinterpret_cast<ID3D11DeviceChild *>(p.handle)->SetPrivateData(materialVertexLayout,sizeof compatible,&compatible);
        auto *s=d->get_private_data<Device>();
        if (s && s->materials && compatible && (kind==Shader::Terrain || kind==Shader::Actor || kind==Shader::Model)) {
            const auto key=s->materials->normalDerivative(hash,shader.code,shader.code_size);
            if (key && key!=hash)
                reinterpret_cast<ID3D11DeviceChild *>(p.handle)->SetPrivateData(normalDerivativeId,sizeof key,&key);
        }
        if (receiver!=ReceiverKind::Ordinary)
            reinterpret_cast<ID3D11DeviceChild *>(p.handle)->SetPrivateData(receiverShader,sizeof receiver,&receiver);
    } else {
        const auto &shader=*static_cast<const api::shader_desc *>(subs->data);
        const unsigned sampled=SkyEmission::sampledTextures(shader.code,shader.code_size);
        if (sampled) reinterpret_cast<ID3D11DeviceChild *>(p.handle)->SetPrivateData(emissionTextures,sizeof sampled,&sampled);
        const bool compatible=hash && PrelitReceivers::replayable(shader.code,shader.code_size);
        if (compatible) {
            auto *pixel=reinterpret_cast<ID3D11DeviceChild *>(p.handle);
            pixel->SetPrivateData(receiverPixel,sizeof compatible,&compatible);
            if (vertexAlphaShader(hash)) pixel->SetPrivateData(actorVertexAlpha,sizeof compatible,&compatible);
        }
    }
    if (hash) reinterpret_cast<ID3D11DeviceChild *>(p.handle)->SetPrivateData(shaderFingerprint,sizeof hash,&hash);
    if (kind!=Shader::Other) reinterpret_cast<ID3D11DeviceChild *>(p.handle)->SetPrivateData(shaderClass,sizeof kind,&kind);
}
void bind(api::command_list *cmd,api::pipeline_stage stage,api::pipeline p) {
    if (stage!=api::pipeline_stage::vertex_shader && stage!=api::pipeline_stage::pixel_shader) return;
    auto *s=cmd->get_device()->get_private_data<Device>();
    if (!s || !s->ready || !s->enabled || reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return;
    Shader kind=Shader::Other;
    UINT size=sizeof kind;
    if (p.handle) reinterpret_cast<ID3D11DeviceChild *>(p.handle)->GetPrivateData(shaderClass,&size,&kind);
    (stage==api::pipeline_stage::vertex_shader ? s->vertex : s->pixel)=kind;
    if (stage==api::pipeline_stage::vertex_shader) {
        if (s->materials) {
            uint64_t hash=0;size=sizeof hash;
            if (p.handle) reinterpret_cast<ID3D11DeviceChild *>(p.handle)->GetPrivateData(shaderFingerprint,&size,&hash);
            // Input compatibility is sufficient for a normal, never for a light
            // equation. Match the exact stock VS before the normal fallback.
            if (s->hdr) {
                const auto lookup=[&](auto &table) {
                    const auto entry=table.find(hash);
                    return entry==table.end()?nullptr:&entry->second;
                };
                s->boundHdrVertex=lookup(s->materials->hdrVertices);
                s->boundHdrNormal=lookup(s->materials->hdrNormalVertices);
                s->boundHdrEmissive=lookup(s->materials->emissiveVertices);
            }
            if (p.handle && !s->materials->receiverVertices.count(hash)) {
                size=sizeof hash;
                reinterpret_cast<ID3D11DeviceChild *>(p.handle)->GetPrivateData(normalDerivativeId,&size,&hash);
            }
            const auto entry=s->materials->receiverVertices.find(hash);
            s->boundReceiverVertex=entry==s->materials->receiverVertices.end()?nullptr:&entry->second;
        }
        s->receiver=ReceiverKind::Ordinary;size=sizeof s->receiver;
        if (p.handle) reinterpret_cast<ID3D11DeviceChild *>(p.handle)->GetPrivateData(receiverShader,&size,&s->receiver);
        s->nativeSlots=0; size=sizeof s->nativeSlots;
        if (p.handle) reinterpret_cast<ID3D11DeviceChild *>(p.handle)->GetPrivateData(shaderLights,&size,&s->nativeSlots);
        if (s->spellFog) {
            uint64_t hash=0; size=sizeof hash;
            if (p.handle) reinterpret_cast<ID3D11DeviceChild *>(p.handle)->GetPrivateData(shaderFingerprint,&size,&hash);
            s->spellGeometry=kind==Shader::Actor || s->spellFog->vertices.count(hash)!=0;
        }
    }
    if (stage==api::pipeline_stage::pixel_shader) {
        s->sampledTextures=0;size=sizeof s->sampledTextures;
        if (p.handle && (s->hdr || s->particleLights))
            reinterpret_cast<ID3D11DeviceChild *>(p.handle)->GetPrivateData(emissionTextures,&size,&s->sampledTextures);
        s->receiverReplay=false;size=sizeof s->receiverReplay;
        if (p.handle) reinterpret_cast<ID3D11DeviceChild *>(p.handle)->GetPrivateData(receiverPixel,&size,&s->receiverReplay);
    }
    if (stage==api::pipeline_stage::pixel_shader && (s->materials || s->spellFog)) {
        uint64_t hash=0; size=sizeof hash;
        if (p.handle) reinterpret_cast<ID3D11DeviceChild *>(p.handle)->GetPrivateData(shaderFingerprint,&size,&hash);
        if (s->materials) {
            auto it=s->materials->variants.find(hash);
            s->boundMaterial=it!=s->materials->variants.end()?&it->second:nullptr;
        }
        if (s->spellFog) {
            auto it=s->spellFog->pixels.find(hash);
            s->boundSpellFog=it!=s->spellFog->pixels.end()?&it->second:nullptr;
        }
    }
}
void invalidateMaterial(api::device *d,api::resource res,uint32_t sub) {
    if (d->get_api()!=api::device_api::d3d11 || !res.handle) return;
    auto *object=reinterpret_cast<ID3D11Resource *>(res.handle);
    const auto *s=d->get_private_data<Device>();
    if (s && s->materials && s->materials->hasCanopy) forgetCanopy(object,sub);
    if (!sub) NativeBlobShadow::invalidate(object);
    uint64_t version; UINT length=sizeof version;
    if (SUCCEEDED(object->GetPrivateData(materialVersion,&length,&version))) {
        static std::atomic<uint64_t> serial{1};version=serial.fetch_add(1,std::memory_order_relaxed);
        object->SetPrivateData(materialVersion,sizeof version,&version);
    }
}
void canopyUpload(api::device *d,const api::resource_desc &desc,const api::subresource_data *data,
                  api::resource resource,unsigned first,unsigned count) {
    if (d->get_api()!=api::device_api::d3d11 || !resource.handle || !data || desc.type!=api::resource_type::texture_2d ||
        desc.texture.depth_or_layers!=1 || desc.texture.samples!=1 || desc.texture.levels>32 || first>=desc.texture.levels) return;
    const auto *s=d->get_private_data<Device>();
    if (!s || !s->materials || !s->materials->hasCanopy || (!s->materials->treeCanopy && !s->materials->treeCrown)) return;
    auto *object=reinterpret_cast<ID3D11Resource *>(resource.handle);
    for (unsigned i=0;i<std::min(count,unsigned(desc.texture.levels)-first);++i)
        noteCanopy(object,static_cast<DXGI_FORMAT>(desc.texture.format),desc.texture.width,desc.texture.height,
                   first+i,data[i].data,data[i].row_pitch);
}
void textureCreated(api::device *d,const api::resource_desc &desc,const api::subresource_data *data,
                    api::resource_usage,api::resource resource) {
    if (desc.type!=api::resource_type::texture_2d) return;
    canopyUpload(d,desc,data,resource,0,desc.texture.levels);
    if (d->get_api()==api::device_api::d3d11 && resource.handle && data && desc.texture.depth_or_layers==1 && desc.texture.samples==1)
        NativeBlobShadow::upload(reinterpret_cast<ID3D11Resource *>(resource.handle),static_cast<DXGI_FORMAT>(desc.texture.format),
                                 desc.texture.width,desc.texture.height,data->data,data->row_pitch);
}
bool updateTexture(api::device *d,const api::subresource_data &data,api::resource dest,uint32_t sub,const api::subresource_box *box) {
    invalidateMaterial(d,dest,sub);
    if (d->get_api()==api::device_api::d3d11 && dest.handle && sub<32) {
        const auto desc=d->get_resource_desc(dest);
        if (desc.type==api::resource_type::texture_2d && (!box || (!box->left && !box->top && !box->front && box->back==1 &&
            box->right==std::max(1u,desc.texture.width>>sub) && box->bottom==std::max(1u,desc.texture.height>>sub)))) {
            canopyUpload(d,desc,&data,dest,sub,1);
            if (!sub && desc.texture.depth_or_layers==1 && desc.texture.samples==1)
                NativeBlobShadow::upload(reinterpret_cast<ID3D11Resource *>(dest.handle),static_cast<DXGI_FORMAT>(desc.texture.format),
                                         desc.texture.width,desc.texture.height,data.data,data.row_pitch);
        }
    }
    return false;
}
// The client derives its multisampled world colour format from the chain.
// Only its full-size multisampled colour targets need promotion in HDR10.
bool promoteHdrSamples(api::device *d,api::resource_desc &desc,api::subresource_data *initial,api::resource_usage) {
    if (d->get_api()!=api::device_api::d3d11 || initial || desc.type!=api::resource_type::texture_2d ||
        desc.texture.samples<=1 || desc.texture.format!=api::format::r10g10b10a2_unorm ||
        (desc.usage&api::resource_usage::render_target)==api::resource_usage::undefined) return false;
    auto *s=d->get_private_data<Device>();
    if (!s || !s->hdr || !s->hdr->hdr10() || desc.texture.width!=s->width || desc.texture.height!=s->height) return false;
    desc.texture.format=api::format::r16g16b16a16_float;
    return true;
}

bool promoteHdrView(api::device *d,api::resource resource,api::resource_usage,api::resource_view_desc &view) {
    if (d->get_api()!=api::device_api::d3d11 || view.format!=api::format::r10g10b10a2_unorm) return false;
    auto *s=d->get_private_data<Device>();
    if (!s || !s->hdr || !s->hdr->hdr10()) return false;
    const auto desc=d->get_resource_desc(resource);
    if (desc.type!=api::resource_type::texture_2d || desc.texture.samples<=1 ||
        desc.texture.format!=api::format::r16g16b16a16_float || desc.texture.width!=s->width || desc.texture.height!=s->height) return false;
    view.format=api::format::r16g16b16a16_float;
    return true;
}

void bindHdrTarget(api::command_list *cmd,uint32_t count,const api::resource_view *views,api::resource_view depth) {
    if (count!=1 || !views || !views[0].handle) return;
    auto *s=cmd->get_device()->get_private_data<Device>();
    if (!s || !s->ready || !s->hdr || !s->hdr->hdr10() || !s->chain ||
        reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return;
    s->hdr->redirect(s->context.Get(),reinterpret_cast<ID3D11Resource *>(s->chain->get_current_back_buffer().handle),
        reinterpret_cast<ID3D11RenderTargetView *>(views[0].handle),reinterpret_cast<ID3D11DepthStencilView *>(depth.handle));
}

bool clearTarget(api::command_list *cmd,api::resource_view view,const float *color,uint32_t count,const api::rect *rects) {
    bool redirected=false;
    if (auto *s=cmd->get_device()->get_private_data<Device>(); s &&
        reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()==D3D11_DEVICE_CONTEXT_IMMEDIATE) {
        if (s->ready && s->hdr && s->hdr->hdr10() && s->chain && color &&
            cmd->get_device()->get_resource_from_view(view)==s->chain->get_current_back_buffer()) {
            auto *target=s->hdr->canvas.rtv.Get();
            if (count) s->context->ClearView(target,color,reinterpret_cast<const D3D11_RECT *>(rects),count);
            else s->context->ClearRenderTargetView(target,color);
            view.handle=reinterpret_cast<uintptr_t>(target);
            redirected=true;
        }
        if (view.handle==reinterpret_cast<uintptr_t>(s->receiverNormals.frameColor)) s->receiverNormals.frame();
        if (s->water && view.handle==reinterpret_cast<uintptr_t>(s->water->shoreline.frameColor)) s->water->shoreline.frame();
    }
    if (auto *s=cmd->get_device()->get_private_data<Device>(); s && s->prelit.active &&
        reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()==D3D11_DEVICE_CONTEXT_IMMEDIATE &&
        view.handle==reinterpret_cast<uintptr_t>(s->frame.color.Get())) s->prelit.invalidate();
    return redirected;
}
bool clearReceiverDepth(api::command_list *cmd,api::resource_view dsv,const float *depth,const uint8_t *,uint32_t,const api::rect *) {
    if (auto *s=cmd->get_device()->get_private_data<Device>(); depth && s &&
        reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()==D3D11_DEVICE_CONTEXT_IMMEDIATE) {
        if (dsv.handle==reinterpret_cast<uintptr_t>(s->receiverNormals.frameDepth)) s->receiverNormals.frame();
        if (s->water && dsv.handle==reinterpret_cast<uintptr_t>(s->water->shoreline.frameDepth)) s->water->shoreline.frame();
    }
    if (auto *s=cmd->get_device()->get_private_data<Device>(); depth && s && s->prelit.active &&
        reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()==D3D11_DEVICE_CONTEXT_IMMEDIATE &&
        dsv.handle==reinterpret_cast<uintptr_t>(s->frame.depth.Get())) s->prelit.invalidate();
    return false;
}
bool copyResource(api::command_list *cmd,api::resource source,api::resource dest) {
    auto *d=cmd->get_device();
    invalidateMaterial(d,dest,0);
    auto *s=d->get_private_data<Device>();
    if (!s || !s->ready || !s->hdr || !s->hdr->hdr10() || !s->chain ||
        reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
    const auto back=s->chain->get_current_back_buffer();
    if (source==back && d->get_resource_desc(dest).type==api::resource_type::texture_2d)
        return s->hdr->copyLegacy(s->device.Get(),s->context.Get(),s->contact,s->hdr->canvas.texture.Get(),
            reinterpret_cast<ID3D11Texture2D *>(dest.handle),0,nullptr,0,0);
    if (dest!=back || d->get_resource_desc(source).type!=api::resource_type::texture_2d ||
        d->get_resource_desc(source).texture.format!=api::format::r16g16b16a16_float) return false;
    s->context->CopyResource(s->hdr->canvas.texture.Get(),reinterpret_cast<ID3D11Resource *>(source.handle));
    return true;
}
bool copyTexture(api::command_list *cmd,api::resource source,uint32_t sourceSub,const api::subresource_box *from,api::resource dest,uint32_t sub,
                 const api::subresource_box *to,api::filter_mode) {
    auto *d=cmd->get_device(); invalidateMaterial(d,dest,sub);
    auto *s=d->get_private_data<Device>();
    if (!s || !s->ready || !s->hdr || !s->chain || sourceSub || source!=s->chain->get_current_back_buffer() ||
        reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE ||
        d->get_resource_desc(dest).type!=api::resource_type::texture_2d || (to && to->front)) return false;
    D3D11_BOX box{};
    if (from) box={from->left,from->top,from->front,from->right,from->bottom,from->back};
    return s->hdr->copyLegacy(s->device.Get(),s->context.Get(),s->contact,
        s->hdr->hdr10()?s->hdr->canvas.texture.Get():reinterpret_cast<ID3D11Texture2D *>(source.handle),
        reinterpret_cast<ID3D11Texture2D *>(dest.handle),sub,from?&box:nullptr,to?to->left:0,to?to->top:0);
}
void viewCreated(api::device *d,api::resource res,api::resource_usage usage,const api::resource_view_desc &view,api::resource_view handle) {
    if (d->get_api()!=api::device_api::d3d11 || usage!=api::resource_usage::shader_resource || !handle.handle) return;
    const bool bgra=view.format==api::format::b8g8r8a8_unorm || view.format==api::format::r8g8b8a8_unorm ||
                    view.format==api::format::b8g8r8a8_unorm_srgb || view.format==api::format::r8g8b8a8_unorm_srgb;
    if (!bgra && view.format!=api::format::bc2_unorm && view.format!=api::format::bc2_unorm_srgb) return;
    const auto desc=d->get_resource_desc(res);
    if (desc.type!=api::resource_type::texture_2d) return;
    Weather::TextureTag tag;
    if (bgra) {
        tag.kind=NorthlightWeatherDetect::classify(desc.texture.width,desc.texture.height,desc.texture.levels,NorthlightWeatherDetect::kFmtA8R8G8B8);
        tag.mist=NorthlightWeatherDetect::isMistShape(desc.texture.width,desc.texture.height,NorthlightWeatherDetect::kFmtA8R8G8B8);
    }
    const auto w=desc.texture.width;
    tag.stockSnow=w==desc.texture.height && (w==16 || w==32 || w==64);
    if (tag.mist || tag.stockSnow || tag.kind!=NorthlightWeather::Kind::None)
        reinterpret_cast<ID3D11DeviceChild *>(handle.handle)->SetPrivateData(weatherTexture,sizeof tag,&tag);
}
void textures(api::command_list *cmd,api::shader_stage stage,api::pipeline_layout,uint32_t,const api::descriptor_table_update &update) {
    if (stage!=api::shader_stage::pixel || update.type!=api::descriptor_type::shader_resource_view ||
        update.binding || !update.count) return;
    auto *s=cmd->get_device()->get_private_data<Device>();
    if (!s || !s->weather || reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return;
    auto *view=reinterpret_cast<ID3D11DeviceChild *>(static_cast<const api::resource_view *>(update.descriptors)->handle);
    Weather::TextureTag tag;UINT size=sizeof tag;
    if (view) view->GetPrivateData(weatherTexture,&size,&tag);
    s->weather->bound=tag.kind;s->weather->potentialMist=tag.mist;s->weather->potentialStockSnow=tag.stockSnow;
}
bool update(api::device *d,const void *data,api::resource res,uint64_t offset,uint64_t size) {
    if (d->get_api()!=api::device_api::d3d11 || !res.handle || !data) return false;
    auto *s=d->get_private_data<Device>();
    const bool constant=offset<sizeof(Rows) && size;
    if (!constant && (!s || !s->questMarkers)) return false;
    auto *buffer=reinterpret_cast<ID3D11Buffer *>(res.handle);
    D3D11_BUFFER_DESC desc;
    buffer->GetDesc(&desc);
    if (constant && desc.BindFlags==D3D11_BIND_CONSTANT_BUFFER && (desc.ByteWidth==256*16 || desc.ByteWidth==1024*16))
        updateRows(buffer,data,offset,size);
    else if (s && s->questMarkers)
        QuestMarkers::upload(buffer,desc,data,offset,size);
    return false;
}

// A proven intervening scene may contain no eligible actors or particles.
// Invalidate older work as soon as the scene is known, before draw filtering.
void observeCaptureScene(Device &s,const char *key) {
    if (s.actorGeometry) s.actorGeometry->observeMap(key);
    if (s.menuGeometry) s.menuGeometry->observeMap(key);
    if (s.particleLights) s.particleLights->observeMap(key);
}

void observeScene(Device &s) {
    auto &frame=s.frame;
    if (frame.checkedScene) return;
    using namespace NorthlightX64World;
    auto get=static_cast<bool(*)(uintptr_t,void*,size_t)>(read);
    frame.checkedScene=true;
    frame.hasScene=readSceneWith(get,worldImage(),frame.scene) && std::memchr(frame.scene.map,0,sizeof frame.scene.map)
        && NorthlightCelestialProfiles::safeMapName(frame.scene.map) && !frame.scene.transformed;
    for (int i=0;i<3 && frame.hasScene;++i)
        frame.hasScene=std::isfinite(frame.scene.pose[i]) && std::abs(frame.scene.pose[i])<=100000;
    unsigned char bytes[SkySize];
    frame.hasSky=frame.hasScene && readSkyWith(get,worldImage(),bytes) &&
        NorthlightWmoContext::decodeSkyLighting(bytes,sizeof bytes,frame.scene.pose,SkyDirection,SkyDirect,SkyAmbient,frame.sky);
    // Keep the native bank before the sky effects adjust the float colours.
    if (frame.hasSky) s.outdoorLightHistory.update(frame.scene.map,frame.sky.ambient,frame.sky.direct,GetTickCount());
    else s.outdoorLightHistory={};
    if (s.water && frame.hasScene) s.water->observe(frame.scene.map,frame.scene.pose);
    if (frame.hasScene) {
        observeCaptureScene(s,frame.scene.map);
        s.nativeLights.begin(frame.scene.map);
        if (s.weather) {
            s.weather->setBackdrop(false);
            if (s.weather->memoryEnabled) {
                const auto climate=readWorldWeather(get,worldImage());
                auto &sample=s.weather->observed;
                sample.memory=climate.valid;
                sample.memoryKind=climate.kind;
                sample.memoryIntensity=climate.intensity;
            }
        }
    }
    if (frame.hasScene && s.skyEmission) s.skyEmission->angular.begin(s.context.Get(),frame.scene.map);
}
void selectWorldLights(Device &s,bool includeSky) {
    FamilyPass timing(s.contact.costs.get(),CostFamily::Lights,"Light selection",false);
    auto &frame=s.frame;
    const auto &env=*s.environment;
    const auto &resident=env.resident;
    const auto *eye=frame.scene.pose;
    const float night=NorthlightRegionalFog::nightFactor(frame.sky.dayFraction);
    auto sources=resident.lamps;
    if (s.equipmentLights) {
        if (!includeSky) s.nativeLights.tracker.publish(GetTickCount(),&resident.lamps,nullptr,
                                                        s.nativeLights.tracker.attachedShadows);
        const auto &native=s.nativeLights.tracker;
        if (s.particleLights) {
            auto &capture=*s.particleLights;
            capture.publish(s.context.Get(),frame.scene.map,eye,resident.lamps,native.output.data(),native.outputCount,s.particleSelection);
            const auto &lights=capture.lights;
            sources.insert(sources.end(),lights.output.begin(),lights.output.begin()+lights.outputCount);
        } else sources.insert(sources.end(),native.output.begin(),native.output.begin()+native.outputCount);
    }
    if (includeSky) {
        const auto &flashes=s.skyEmission->angular.flashes;
        sources.insert(sources.end(),flashes.output.begin(),flashes.output.begin()+flashes.outputCount);
    }
    auto picked=NorthlightLocalLightSelection::select(sources,eye,env.limit,{&resident.windows,frame.hasSky?night:0.f});
    if (s.particleLights && !s.particleLights->reported) {
        const auto &lights=s.particleLights->lights;
        const auto end=lights.immediate.begin()+lights.immediateCount;
        const bool selected=std::any_of(picked.sources.begin(),picked.sources.begin()+picked.count,[&](const auto &light) {
            return std::find(lights.immediate.begin(),end,light.sourceId)!=end;
        });
        if (selected) {
            log::message(log::level::info,"Northlight D3D11 native moving particle lights");
            s.particleLights->reported=true;
        }
    }
    if (s.hdr) NorthlightLocalLightSelection::EmitterLighting(s.hdr->settings[NorthlightHdrSettingsContract::LightBoost]).apply(picked);
    std::memcpy(frame.lamps.position,picked.position.data(),picked.count*16);
    std::memcpy(frame.lamps.colour,picked.color.data(),picked.count*16);
    std::copy_n(picked.sources.begin(),picked.count,frame.pointLights.begin());
    if (s.pointLimit) {
        frame.pointPicks=NorthlightPointShadow::selectMany(frame.pointLights.data(),picked.count,eye,s.pointLimit,{},s.pointDistance,
            false,nullptr,nullptr,NorthlightPointShadow::HeldLimit);
        for (unsigned i=0;i<picked.count;++i) if (frame.pointLights[i].flags&NorthlightLocalLights::Flash) {
            const auto first=frame.pointPicks.index.begin(),end=first+frame.pointPicks.count;
            auto slot=std::find(first,end,int(i));
            if (slot==end) {
                if (frame.pointPicks.count<s.pointLimit) ++frame.pointPicks.count;
                else --slot;
                *slot=int(i);
            }
            std::rotate(first,slot,slot+1);
        }
    }
    frame.world[52][0]=float(picked.count); frame.world[52][1]=NorthlightLocalLightSelection::lampGains(night).surface;
}
// The D3D11 world and fog shaders loop over one dense bank. Filter only
// their upload, after assigning shadow cubes. Water and subsequent draws
// still use the original selection, even for lamps outside this view.
struct ScreenLamps {
    LampConstants lamps;
    float rows[256][4];
    bool filter(const Frame &frame) {
        namespace R=NorthlightEffectRegisters;
        const auto &c=frame.world;
        const unsigned count=unsigned(c[52][0]);
        if (!count) return false;
        const auto view=NorthlightLocalLightScissor::view(c[R::InverseView],c[R::Lighting],
            c[R::ImageAndClip][2],NorthlightAtmosphere::LampNear,UINT(c[R::TargetSize][0]),UINT(c[R::TargetSize][1]));
        if (!view.valid) return false;
        unsigned written=0,reflection=0;
        for (unsigned i=0;i<count;++i) {
            if (!NorthlightPointShadow::visible(frame.pointLights[i],&view)) continue;
            std::copy_n(frame.lamps.position[i],4,lamps.position[written]);
            std::copy_n(frame.lamps.colour[i],4,lamps.colour[written]);
            lamps.cube[written]=frame.lamps.cube[i];
            lamps.actorCube[written]=frame.lamps.actorCube[i];
            std::copy_n(frame.lamps.shadowOrigin[i],4,lamps.shadowOrigin[written]);
            lamps.fogExtinction[written]=frame.lamps.fogExtinction[i];
            if (float(i+1)==c[204][0]) reflection=written+1;
            ++written;
        }
        if (written==count) return false;
        std::memcpy(rows,c,sizeof rows);
        rows[52][0]=float(written);
        rows[204][0]=float(reflection);
        return true;
    }
};
void prepareLampFog(Frame &frame,const NorthlightRegionalFog::Field &field,unsigned scatterPercent,float weatherGain,bool hdr) {
    using namespace NorthlightSpellFog;
    auto &c=frame.world;
    const auto gains=NorthlightLocalLightSelection::lampGains(NorthlightRegionalFog::nightFactor(frame.sky.dayFraction));
    NorthlightAtmosphere::lampRow(c[58],gains.fog,weatherGain,scatterPercent,hdr);
    const auto medium=worldMedium(c,c[59][3]);
    for (unsigned i=0;i<unsigned(c[52][0]);++i) {
        const auto *p=frame.lamps.position[i];
        FieldSample cell;
        if (frame.authoredFog.valid) {
            cell=fieldAt(field,p[0],p[1]);
            // Rays use the volume profile while fixture glow is seeded only above the covered ground.
            frame.lamps.fogExtinction[i]=cell.coverage>0 && p[2]>=cell.ground?
                NorthlightForever::sigma(frame.authoredFog,128,p[2],cell.ground)*cell.coverage:0.f;
        } else frame.lamps.fogExtinction[i]=sigma(field,medium,p[0],p[1],p[2],cell);
    }
}
void observeWorld(Device &s) {
    D3D11_VIEWPORT vp{};
    UINT count=1;
    auto *ctx=s.context.Get();
    ctx->RSGetViewports(&count,&vp);
    if (!s.reportedTerrain) {
        char text[220];
        std::snprintf(text,sizeof text,"Terrain viewport %.2f,%.2f %.2fx%.2f depth %.4f..%.4f, display %ux%u",
            vp.TopLeftX,vp.TopLeftY,vp.Width,vp.Height,vp.MinDepth,vp.MaxDepth,s.width,s.height);
        log::message(log::level::info,text); s.reportedTerrain=true;
    }
    if (count!=1 || vp.TopLeftX!=0 || vp.TopLeftY!=0 || vp.Width!=s.width || vp.Height!=s.height ||
        vp.MaxDepth<=vp.MinDepth || vp.MinDepth>=.999f) return;
    ComPtr<ID3D11Buffer> vs,ps;
    UINT vf=0,vc=0,pf=0,pc=0;
    ctx->VSGetConstantBuffers1(0,1,&vs,&vf,&vc);
    ctx->PSGetConstantBuffers1(0,1,&ps,&pf,&pc);
    if (!s.reportedBuffer && vs) {
        D3D11_BUFFER_DESC cb{}; vs->GetDesc(&cb);
        char text[100]; std::snprintf(text,sizeof text,"Terrain vertex constants: %u bytes, flags %u",cb.ByteWidth,cb.BindFlags);
        log::message(log::level::info,text); s.reportedBuffer=true;
    }
    Rows v{},p{};
    if (!constantRows(vs.Get(),vf,vc,v)) return;
    if (!s.reportedRows) {
        char text[210];
        std::snprintf(text,sizeof text,"Terrain camera rows: %.3f %.3f %.3f %.3f %.3f %.3f, viewport %.4f..%.4f",
            v.c[4][0],v.c[5][1],v.c[6][2],v.c[6][3],v.c[7][2],v.c[7][3],vp.MinDepth,vp.MaxDepth);
        log::message(log::level::info,text); s.reportedRows=true;
    }
    NorthlightEffectRegisters::Screen screen;
    const bool terrain=s.vertex==Shader::Terrain;
    auto &frame=s.frame;
    observeScene(s);
    if (terrain) {
        if (!NorthlightEffectRegisters::screenFromProjection(v.c[4],s.width,s.height,vp.MinDepth,vp.MaxDepth,screen)) return;
    } else {
        nlvk::Projection projection;
        if (!nlvk::projectionAt(v.c[2],projection)) return;
        // The character list also draws models with a perspective camera.
        // Admit model-only frames only when the client publishes a loaded world.
        if (!frame.hasScene) return;
        screen={s.width,s.height,projection.px,projection.py,projection.nearZ,projection.farZ,vp.MinDepth,vp.MaxDepth};
    }
    ComPtr<ID3D11RenderTargetView> color;
    ComPtr<ID3D11DepthStencilView> depth;
    ctx->OMGetRenderTargets(1,&color,&depth);
    if (!color || !depth) return;
    frame.terrain=terrain;
    if (terrain) {
        float inverse[16]{};
        for (int i=0;i<3;++i) for (int j=0;j<3;++j) inverse[4*i+j]=v.c[j][i];
        inverse[15]=1;
        if (frame.hasScene) std::copy_n(frame.scene.pose,3,inverse+12);
        NorthlightEffectRegisters::cameraRows(screen,inverse,frame.world);
        frame.camera=true;
        if (frame.hasScene && !s.projectionSign) {
            float rotation[16]{};
            for (int i=0;i<3;++i) std::copy_n(v.c[i],3,rotation+i*4);
            rotation[15]=1;
            NorthlightWorldCamera::Camera verified;
            for (float sign:{1.f,-1.f}) if (NorthlightWorldCamera::decode(frame.scene.pose,rotation,sign,verified)) {
                NorthlightWorldCamera::learnSideColumn(frame.scene.pose,rotation);
                s.projectionSign=sign; break;
            }
        }
        if (frame.hasScene && !frame.hasSky) {
            // Terrain lighting rows are in view space, as in the original Terrain vertex shader.
            float length=0;
            for (int j=0;j<3;++j) {
                frame.sky.lightDirection[j]=v.c[24][0]*inverse[j]+v.c[24][1]*inverse[4+j]+v.c[24][2]*inverse[8+j];
                length+=frame.sky.lightDirection[j]*frame.sky.lightDirection[j];
            }
            if (std::abs(length-1)<.01f) {
                std::copy_n(v.c[25],3,frame.sky.ambient); std::copy_n(v.c[26],3,frame.sky.direct);
            }
        }
    } else {
        NorthlightWorldCamera::Camera camera;
        frame.camera=s.projectionSign && NorthlightWorldCamera::decodeBasis(frame.scene.pose,s.projectionSign,camera,nullptr);
        if (!frame.camera) {
            // An interior can render for the entire session without a terrain draw.
            using namespace NorthlightX64World;
            const auto &image=worldImage();
            float rotation[16];
            if (image.layout.d3d11Vtable && readViewWith(static_cast<bool(*)(uintptr_t,void*,size_t)>(read),
                image,image.base+image.layout.d3d11Vtable,rotation)) {
                for (float sign:{1.f,-1.f}) if (NorthlightWorldCamera::decode(frame.scene.pose,rotation,sign,camera)) {
                    NorthlightWorldCamera::learnSideColumn(frame.scene.pose,rotation);
                    s.projectionSign=sign;
                    frame.camera=true;
                    break;
                }
            }
        }
        if (frame.camera) NorthlightEffectRegisters::cameraRows(screen,camera.inverseView,frame.world);
    }
    NorthlightCelestialProfiles::Profile profile;
    NorthlightCelestial::Context resolvedOrbit;
    nlvk::Fog fog;
    if (constantRows(ps.Get(),pf,pc,p)) nlvk::fogFromRows(v.c[terrain?12:30],p.c[2],fog);
    frame.probeDirectScale=1;
    if (frame.hasScene && s.environment && !s.settings.debug) {
        frame.fogField.Reset(); frame.authoredFog={}; frame.fogBanks={}; frame.fogLighting={};
        std::fill_n(frame.world[21],4,0.f);
        frame.world[59][3]=0;
        auto &env=*s.environment;
        const auto *eye=frame.scene.pose;
        env.update(s.device.Get(),frame.scene.map,eye);
        auto &resident=env.resident;
        const bool current=resident.map==frame.scene.map;
        if (s.water) s.water->zone=current?NorthlightRegionalFog::zoneAt(resident.areas,eye[0],eye[1]):0;
        if (s.sky && frame.hasSky && frame.camera) {
            const float storm=s.weather?NorthlightWeather::stormWeight(s.weather->tracker.state(),true):0;
            const float nativeFog[]={fog.r,fog.g,fog.b};
            s.sky->update(frame.scene,frame.sky,frame.world[1],current?&resident.areas:nullptr,storm,fog.on?nativeFog:nullptr);
            if (s.sky->lighting.skyValid) {
                std::copy_n(s.sky->lighting.direct,3,frame.sky.direct); std::copy_n(s.sky->lighting.ambient,3,frame.sky.ambient);
            }
        }
        if (s.appearance->loaded) profile=current?
            NorthlightCelestialProfiles::sample(s.appearance->profiles,resident.areas,resident.map,eye[0],eye[1]):
            s.appearance->profiles.fallbackFor(frame.scene.map);
        if (s.water) s.water->lightProfile=profile;
        const auto clock=NorthlightTone::clockWeights(frame.hasSky?frame.sky.dayFraction*24:-1);
        if (s.nightBrightness && frame.hasSky && frame.camera) {
            NorthlightCelestial::Context naturalSky;
            const bool valid=NorthlightCelestial::fromWorldClock(frame.sky.dayFraction,frame.scene.map,naturalSky);
            const float weight=NorthlightNightFloor::weight(valid,naturalSky.sun.direction[2]);
            NorthlightNightFloor::nightAmbient(s.nightBrightness,weight,frame.sky.ambient,frame.world[19]);
        }
        if (s.planets) s.planets->profile=profile;
        const bool profileReady=current && s.sky && s.sky->map==frame.scene.map && s.sky->lighting.valid;
        const bool celestial=s.fogCelestial && frame.hasSky && frame.camera &&
            NorthlightCelestial::fromWorldClock(frame.sky.dayFraction,frame.scene.map,resolvedOrbit,profileReady);
        if (celestial) {
            NorthlightCelestial::resolveRendererSky(resolvedOrbit,frame.sky.direct,s.fogForever,frame.scene.map);
            NorthlightCelestialProfiles::applyDiscSize(profile,frame.sky.direct,resolvedOrbit);
            NorthlightCelestialProfiles::apply(profile,frame.sky.direct,resolvedOrbit);
            if (s.fogForever && frame.skyDomeDrawn)
                frame.probeDirectScale=NorthlightCelestial::probeDirectWeight(resolvedOrbit);
        }
        if (s.shadows && s.shadowStrength>0 && celestial) {
            const auto &orbit=resolvedOrbit;
            const auto active=[](const float *color) {return color[0]*color[0]+color[1]*color[1]+color[2]*color[2]>1e-10f;};
            s.shadows->dominantBody(orbit.moonWeight>orbit.sunWeight);
            frame.dualSurface=orbit.sunWeight>0 && orbit.moonWeight>0 && active(orbit.sunColor) && active(orbit.moonColor);
            if (frame.dualSurface) {
                std::copy_n(orbit.sun.direction,3,frame.world[206]);std::copy_n(orbit.moon.direction,3,frame.world[207]);
                NorthlightCelestial::clampLightElevation(frame.world[206]);NorthlightCelestial::clampLightElevation(frame.world[207]);
                std::copy_n(orbit.sunColor,3,frame.world[224]);std::copy_n(orbit.moonColor,3,frame.world[225]);
            }
        }
        if (s.materialSpecular && s.materials && s.materials->deviceDepth && s.materials->strength>0 && frame.hasSky && frame.camera) {
            auto &c=frame.world;
            for (unsigned row=199;row<205;++row) std::fill_n(c[row],4,0.f);
            NorthlightCelestial::Context orbit;
            if (NorthlightCelestial::fromWorldClock(frame.sky.dayFraction,frame.scene.map,orbit)) {
                NorthlightCelestial::resolveRendererSky(orbit,frame.sky.direct,true,frame.scene.map);
                float wetness=0;
                if (orbit.sunWeight>.6f && profile.sunWetStoneSpecular>0 && s.weather && s.probes) {
                    const float rain=NorthlightWeatherEffects::derive(s.weather->tracker.state(),1,s.weather->rainFog).rain;
                    if (rain>0) if (auto scene=s.probes->sceneFor(frame.scene.map)) {
                        if (!s.weather->shelter) s.weather->shelter=std::make_unique<NorthlightWeatherShelter::Worker>();
                        if (s.weather->shelter->sample(scene,{eye[0],eye[1],eye[2]},frame.scene.map,GetTickCount64())) wetness=rain;
                    }
                }
                std::copy_n(orbit.sun.direction,3,c[199]);std::copy_n(orbit.moon.direction,3,c[200]);
                std::copy_n(orbit.sunColor,3,c[201]);std::copy_n(orbit.moonColor,3,c[202]);
                const NorthlightMaterialHighlights::Surface highlights(profile,orbit.sunWeight,wetness);
                c[199][3]=highlights.sun;c[200][3]=highlights.moon;
                c[201][3]=s.materials->distance;c[202][3]=c[200][3]>0?128.f:0;
                c[203][0]=wetness;c[203][1]=profile.sunTerrainIce;c[203][2]=profile.sunTerrainSnow;c[203][3]=profile.localSurfaceSpecular;
            }
        }
        if (celestial && s.materials && s.materials->hasCanopy &&
            (s.materials->treeCanopy || s.materials->treeCrown)) {
            const auto &orbit=resolvedOrbit;
            const bool moon=orbit.moonWeight>orbit.sunWeight;
            const auto &direction=moon?orbit.moon.direction:orbit.sun.direction;
            const auto &color=moon?orbit.moonColor:orbit.sunColor;
            const float gain=profile.foliageTransmission[moon]*(moon?orbit.moonWeight:orbit.sunWeight);
            for (int i=0;i<3;++i) {
                frame.treeLight[1][i]=0;
                for (int j=0;j<3;++j) frame.treeLight[1][i]+=frame.world[3+i][j]*direction[j];
            }
            frame.treeLight[1][2]*=s.projectionSign;
            const NorthlightMaterialHighlights::Foliage foliage(s.materials->treeCanopy,s.materials->treeCrown,
                                                                   moon,gain,direction[2],frame.treeLight[1][2]);
            frame.treeLight[0][0]=foliage.crown;
            const float transmission=s.weather?NorthlightWeatherEffects::derive(s.weather->tracker.state(),1,s.weather->rainFog).discGain():1.f;
            for (int i=0;i<3;++i) frame.treeLight[2][i]=color[i]*transmission;
            frame.treeLight[1][3]=foliage.transmission;
            frame.treeLight[2][3]=foliage.reflection;
        }
        frame.graded=s.appearance->prepare(s.device.Get(),profile,clock,frame.gradeWeights);
        frame.gradeWeights[3]=s.hdr?2.f:0.f; // Encoded FP16 colour, before display mapping.
        frame.world[29][3]=1; // FogStrength neutral; the profile block below overrides it
        if (current && frame.camera && frame.hasSky) {
            std::copy_n(eye,3,frame.world[15]);
            std::copy_n(frame.sky.lightDirection,3,frame.world[16]);
            std::copy_n(frame.sky.direct,3,frame.world[17]); std::copy_n(frame.sky.ambient,3,frame.world[18]);
            float night=NorthlightRegionalFog::nightFactor(frame.sky.dayFraction);
            if (env.fogMap && resident.fog) {
                frame.fogField=env.fogMap;
                frame.fogLighting.froxels=s.fogFroxels;
                const auto medium=NorthlightImportedFog::medium(profile,night);
                const float density=medium.airDensity,height=medium.heightScale;
                frame.world[21][0]=1; frame.world[21][1]=s.godrays?NorthlightAtmosphere::ShaftGain*profile.fogGain[0]:0; frame.world[21][2]=NorthlightAtmosphere::scatterCeiling(bool(s.hdr)); frame.world[21][3]=128;
                std::fill_n(frame.world[22],3,1.f);
                frame.world[27][0]=frame.world[27][3]=1;
                frame.world[29][3]=profile.fogStrength; // ground fog; the air rows above already carry it
                frame.world[31][0]=resident.fog->originX; frame.world[31][1]=resident.fog->originY;
                frame.world[31][2]=1.f/(NorthlightRegionalFog::N*NorthlightRegionalFog::Spacing); frame.world[31][3]=night;
                frame.world[59][3]=NorthlightAtmosphere::air(night,density,height,frame.world[32],frame.world[22][3]);
                frame.world[58][0]=NorthlightAtmosphere::LampNear;
                frame.world[58][1]=NorthlightAtmosphere::LampInvFade;
                const auto climate=s.weather?NorthlightWeatherEffects::derive(s.weather->tracker.state(),1,s.weather->rainFog):NorthlightWeatherEffects::Frame{};
                const auto &orbit=resolvedOrbit;
                const float sun=celestial?orbit.sunWeight:1.f,moon=celestial?orbit.moonWeight:0.f;
                if (s.sky && s.sky->lighting.valid) {
                    frame.authoredFog=s.sky->lighting;
                    NorthlightImportedFog::scaleLayers(frame.authoredFog,medium,sun);
                    float fogRows[38][4];
                    NorthlightImportedFog::base(frame.authoredFog,screen.farZ,0.f,climate.rain,
                        NorthlightSpellFog::fieldAt(*resident.fog,eye[0],eye[1]).ground,
                        1.f-climate.shadowSoften(),true,fogRows);
                    std::memcpy(frame.world[116],fogRows,sizeof fogRows);
                    frame.world[21][0]=2;
                }
                if (s.godrays) for (unsigned body=0;body<2;++body) {
                    const float weight=body?moon:sun;
                    const float *direct=celestial?(body?orbit.moonColor:orbit.sunColor):frame.sky.direct;
                    if (!(weight>0) || direct[0]*direct[0]+direct[1]*direct[1]+direct[2]*direct[2]<=1e-10f ||
                        !(profile.fogGain[body]>0)) continue;
                    CelestialFogLighting::Source source;
                    std::copy_n(celestial?(body?orbit.moon.direction:orbit.sun.direction):frame.sky.lightDirection,3,source.direction);
                    if (celestial) NorthlightCelestial::clampLightElevation(source.direction);
                    source.direction[3]=float(body);
                    std::copy_n(direct,3,source.color);
                    source.gain=NorthlightAtmosphere::ShaftGain*profile.fogGain[body]*climate.shaftGain();
                    source.cap=NorthlightAtmosphere::scatterCeiling(bool(s.hdr),body?NorthlightSunHue::MoonForwardCap:NorthlightSunHue::SunForwardCap);
                    source.authoredGain=NorthlightImportedFog::directGain(profile,body,celestial && orbit.clockOnly,weight,1.f,climate.discGain());
                    if (!(frame.authoredFog.valid?source.authoredGain:source.gain)) continue;
                    std::copy_n(profile.glow[body],3,source.tint);source.tintMix=profile.glowMix[body];
                    for (unsigned i=0;i<3;++i)
                        source.anisotropy[i]=NorthlightImportedFog::anisotropy(frame.authoredFog,i,body,celestial && orbit.clockOnly);
                    frame.fogLighting.source[frame.fogLighting.count++]=source;
                }
                if (!frame.fogLighting.count) frame.fogLighting.count=1;
            }
            if (!resident.lamps.empty() || !resident.windows.empty() || s.particleLights || (s.equipmentLights && s.nativeLights.tracker.count))
                selectWorldLights(s,false);
        }
    }
    NorthlightEffectRegisters::contactRows(screen,s.contactAO?s.settings.strength:0,
        s.contactAO && !s.settings.debug?NorthlightEffectRegisters::ContactBounce:0,s.settings.radius,s.frame.rows);
    NorthlightEffectRegisters::contactOutput(s.frame.rows,bool(s.hdr));
    frame.world[205][2]=s.hdr?1.f:0.f; // Encoded FP16 world colour, before HDR presentation.
    s.frame.rows[2][0]=s.settings.debug || s.hdr?0:NorthlightEffectRegisters::ContactBloom;
    s.frame.rows[2][2]=float(s.settings.debug);
    if (fog.on) {
        float rows[2][4]={{fog.x,fog.y,fog.power,1},{fog.r,fog.g,fog.b,0}};
        std::memcpy(s.frame.rows[5],rows,sizeof rows);
        std::memcpy(frame.world[25],rows,sizeof rows);
    }
    if (frame.hasScene && frame.camera) {
        const bool nativeLiquid=frame.hasSky && frame.sky.predictors;
        const bool waterKnown=s.water && s.water->map==frame.scene.map && s.water->cameraKind!=WaterHostLiquidUnknown;
        const bool underwater=nativeLiquid?frame.sky.liquidType!=0:waterKnown && s.water->cameraDepth>0;
        s.submersion.update(frame.scene.map,nativeLiquid||waterKnown,underwater,GetTickCount());
    }
    // Only the replacement dome owns the palette. Keep model stars, menus,
    // a camera with no verified fog and the conventional haze path separate.
    const auto climate=s.weather?NorthlightWeatherEffects::derive(s.weather->tracker.state(),1,s.weather->rainFog):NorthlightWeatherEffects::Frame{};
    frame.world[88][3]=0;
    if (frame.camera && frame.skyDomeDrawn && frame.authoredFog.valid && frame.authoredFog.skyValid &&
        frame.hasScene && frame.hasSky && fog.on && s.worldFog && !s.settings.debug) {
        const auto &orbit=resolvedOrbit;
        const float night=NorthlightRegionalFog::nightFactor(frame.sky.dayFraction);
        NorthlightHorizonHaze::ridgeRows(frame.world+84,frame.world,frame.authoredFog.sky.color[2],frame.world[26],
            night,climate.fog,s.submersion.scale(),NorthlightCelestialProfiles::fogHeightScale(profile,night),
            orbit.sun.direction,orbit.sunWeight,orbit.moon.direction,orbit.moonWeight);
    }
    if (frame.camera && s.worldFog && s.haze.strength && !s.settings.debug) {
        const char *map=frame.hasScene?frame.scene.map:"";
        const auto *field=s.environment && s.environment->resident.map==map?s.environment->resident.fog.get():nullptr;
        const auto *palette=s.sky && s.sky->map==map && s.sky->lighting.skyValid?&s.sky->lighting.sky:nullptr;
        s.atmosphere.upload(frame.world,s.haze,profile,frame.hasSky?&frame.sky:nullptr,map,field,palette,
            frame.authoredFog.valid,s.fogCelestial,s.fogForever,s.submersion.scale(),GetTickCount64(),climate.hazeTauScale());
    } else {
        std::fill_n(frame.world[34],4,0.f);
    }
    if (s.weather) {
        frame.world[59][3]+=climate.airExtinction(); frame.world[21][1]*=climate.shaftGain();
        frame.world[59][2]=climate.shadowSoften();
        frame.world[18][3]+=climate.ambientLift();
    }
    const float surfaceLight=s.submersion.scale();
    frame.world[21][1]*=surfaceLight;
    frame.world[59][2]=std::max(frame.world[59][2],1-surfaceLight);
    for (unsigned i=0;i<frame.fogLighting.count;++i) {
        frame.fogLighting.source[i].gain*=surfaceLight;
        frame.fogLighting.source[i].authoredGain*=surfaceLight;
    }
    s.frame.color=std::move(color); s.frame.depth=std::move(depth);
    if (s.shadows && s.shadowStrength>0 && frame.hasScene && frame.camera) {
        if (!frame.shadowTime) frame.shadowTime=GetTickCount();
        const auto *eye=frame.scene.pose;
        const auto choose=[&](unsigned channel,const float *raw,float *dest) {
            const auto v=s.shadows->selectDirection(channel,frame.scene.map,{eye[0],eye[1],eye[2]},{raw[0],raw[1],raw[2]},frame.shadowTime);
            std::copy_n(&v.x,3,dest);
        };
        choose(0,frame.sky.lightDirection,frame.shadowDirection);
        for (unsigned body=0;body<2;++body) {
            auto *fog=std::find_if(frame.fogLighting.source,frame.fogLighting.source+frame.fogLighting.count,
                [&](const auto &source){return unsigned(source.direction[3])==body;});
            const bool fogActive=fog!=frame.fogLighting.source+frame.fogLighting.count;
            if (frame.dualSurface) {
                choose(body+1,frame.world[206+body],frame.world[206+body]);
                if (fogActive) std::copy_n(frame.world[206+body],3,fog->direction);
            } else if (fogActive) choose(body+1,fog->direction,fog->direction);
            else s.shadows->deactivate(body+1);
        }
    }
    if (s.actorGeometry && frame.hasScene && frame.camera && !s.settings.debug)
        s.actorGeometry->startFrame(ctx,frame.scene.map,GetTickCount64());
}
void drawHeatShimmer(Device &s) {
    auto &frame=s.frame;
    const auto family=frame.heatMask?CostFamily::Tideglass:CostFamily::Lights;
    FamilyPass timing(s.contact.costs.get(),family,"Heat source selection",false);
    auto &renderer=s.contact;
    auto &env=*s.environment;
    const auto &t=renderer.targets;
    const auto &c=frame.world;
    const auto view=NorthlightLocalLightScissor::view(c[3],c[1],c[0][2],NorthlightAtmosphere::LampNear,t.w,t.h);
    const float seconds=frame.heatMask && s.water->settings.Get().testSeconds>=0?s.water->settings.Get().testSeconds:
        float((GetTickCount64()-s.startedAt)%3600000)*.001f;
    NorthlightHeat::Frame heat(view,c[0][2],c[0][3],c[1][3],c[1][3]+1.f/c[2][0],seconds,frame.heatMask,env.models.get());
    heat.add(env.models.get(),env.heat,frame.scene.map,env.resident.map==frame.scene.map?&env.resident.heatFires:nullptr);
    if (!heat.active() || !t.scene.srv) return;
    timing.next(family,frame.heatMask?"Lava and local heat shimmer":"Heat shimmer");
    const bool ms=t.samples.Count>1;
    auto *names=s.names?s.names->labels.view(frame.color.Get(),frame.depth.Get()):nullptr;
    auto *other=frame.heatMask && (s.water->material==LiquidSurface::Water || s.water->material==LiquidSurface::Slime)?
        (ms?s.water->targets.nearest.srv.Get():s.water->targets.coverage.srv.Get()):nullptr;
    renderHeatShimmer(s.context.Get(),renderer,frame.color.Get(),s.heatShader.Get(),heat,
                      frame.heatMask?s.water->targets.magmaDepth.srv.Get():nullptr,names,other);
}

void finishSurface(Device *s) {
    auto &frame=s->frame;
    const auto &cfg=s->water->settings.Get();
    const auto weather=s->weather?s->weather->tracker.state():NorthlightWeather::State{};
    const float rain=cfg.testRain>=0?cfg.testRain:(weather.kind==NorthlightWeather::Kind::Rain?weather.intensity:0.f);
    const bool surface=s->water->compose(s->device.Get(),s->context.Get(),s->contact,frame.color.Get(),frame.world,frame.sky,false,true,
                     s->probes?s->probes->sceneFor(frame.scene.map):nullptr,
                     s->sky && s->sky->map==frame.scene.map && s->sky->lighting.skyValid?s->sky->lighting.sky.color:nullptr,weather,
                     s->actorGeometry?s->actorGeometry->sceneFor(frame.scene.map):nullptr,&frame.lamps,frame.magmaWritesDepth,
                     s->heatShader && s->environment->heat.lava && (!s->environment->models || s->environment->models->lavaDistance>0)?
                         &frame.heatMask:nullptr);
    const auto kind=s->water->material;
    const auto visible=s->water->coverage[unsigned(kind)].visible;
    if (surface && s->water->filteredSurface && visible && !s->reportedFilteredWater) {
        s->reportedFilteredWater=true;
        log::message(log::level::info,"Northlight D3D11 Tideglass filtered water waves");
    }
    if (surface && s->water->foggedSurface && !s->reportedWaterFog) {
        s->reportedWaterFog=true;
        const char *source=s->contact.froxelFogRendered?"authored-froxels":
            frame.authoredFog.valid?"authored-march":"regional-march";
        char msg[126];
        std::snprintf(msg,sizeof msg,"Northlight D3D11 Tideglass surface resolved fog at liquid depth source=%s",source);
        log::message(log::level::info,msg);
    }
    if (surface && s->water->regionalCoverage.visible && !s->water->reportedRegional) {
        s->water->reportedRegional=true;
        char msg[128];
        std::snprintf(msg,sizeof msg,"Northlight D3D11 Tideglass regional slime %s, first visible samples=%llu",
                      s->water->regionalWitness?"transition":"blend",
                      static_cast<unsigned long long>(s->water->regionalCoverage.visible));
        log::message(log::level::info,msg);
    }
    if (surface && s->water->groundActive && !s->water->reportedGround) {
        s->water->reportedGround=true;
        log::message(log::level::info,"Northlight D3D11 Tideglass terrain seabed and shoreline active");
    }
    if (surface && visible && kind!=LiquidSurface::Water && !(s->water->reportedSurfaces&(1u<<unsigned(kind)))) {
        s->water->reportedSurfaces|=1u<<unsigned(kind);
        char msg[128];std::snprintf(msg,sizeof msg,"Northlight D3D11 Tideglass %s surface, first visible samples=%llu",
            kind==LiquidSurface::Slime?"slime":kind==LiquidSurface::Fel?"fel lava":"lava",static_cast<unsigned long long>(visible));
        log::message(log::level::info,msg);
    }
    if (surface && kind==LiquidSurface::Water && rain>0 && cfg.rainRingStrength>0 && !s->reportedRings) {
        log::message(log::level::info,"Northlight D3D11 Tideglass surface rain rings");
        s->reportedRings=true;
    }
    if (surface && kind==LiquidSurface::Water)
        s->capture.save(s->device.Get(),s->context.Get(),s->water->targets.detail.rtv.Get(),"water-detail.frame");
    if (s->water->mirroredFrame)
        s->capture.save(s->device.Get(),s->context.Get(),s->water->targets.reflection.rtv.Get(),"water-reflection.frame");
    if (s->water->skyRead>=0)
        s->capture.save(s->device.Get(),s->context.Get(),s->water->skyHistory[s->water->skyRead].rtv.Get(),"water-sky.frame");
    if (s->water->mirrorHits && !s->reportedMirror) {
        char msg[128];
        std::snprintf(msg,sizeof msg,"Northlight D3D11 Tideglass scenery reflection samples=%llu",
                      static_cast<unsigned long long>(s->water->mirrorHits));
        log::message(log::level::info,msg); s->reportedMirror=true;
    }
    const auto &light=s->water->surfaceLight;
    const unsigned lightBody=1u<<unsigned(light.moon!=0);
    if (kind==LiquidSurface::Water && (s->frames==1 || s->frames==60 || s->capture.active ||
        (visible && !(s->reportedWaterLights&lightBody)))) {
        char msg[320]; std::snprintf(msg,sizeof msg,"Northlight D3D11 Tideglass surface frame %u, liquid draws=%u, first visible samples=%llu, %s direction=(%.3f %.3f %.3f) visibility=%.3f color=(%.3f %.3f %.3f) gameDay=%.7f weights=%.5f/%.5f",
            s->frames,frame.waterDraws,static_cast<unsigned long long>(visible),light.moon?"moon":"sun",
            light.direction[0],light.direction[1],light.direction[2],light.visibility,
            light.colour[0],light.colour[1],light.colour[2],frame.sky.dayFraction,s->water->lightWeights[0],s->water->lightWeights[1]);
        log::message(log::level::info,msg);
        if (visible) s->reportedWaterLights|=lightBody;
    }
    frame.waterFinished=true;
    frame.magmaWritesDepth=false;
}
void apply(Device &s,bool waterFollows=false) {
    if (!s.frame.color || s.frame.done) return;
    s.frame.done=true;
    const bool preserveNames=s.names && s.names->snapshot(s.device.Get(),s.context.Get(),s.frame.color.Get(),s.frame.depth.Get());
    s.capture.save(s.device.Get(),s.context.Get(),s.frame.color.Get(),"opaque.frame");
    auto &frame=s.frame;
    auto &light=frame.sky;
    std::copy_n(s.shadowTuning,4,frame.world[115]);
    if (s.skyEmission && frame.camera && frame.hasScene) {
        FamilyPass timing(s.contact.costs.get(),CostFamily::Sky,"Sky emission resolve");
        auto &emitter=*s.skyEmission;
        // The game can submit the sky after its first opaque world draw.
        const bool useLightning=s.environment && s.environment->limit && s.environment->resident.map==frame.scene.map;
        emitter.angular.finish(s.context.Get(),frame.scene.pose,s.contact.state.Get(),useLightning);
        if (useLightning && emitter.angular.flashes.outputCount) {
            selectWorldLights(s,true);
            if (!(emitter.reported&8)) {
                log::message(log::level::info,"Northlight D3D11 native lightning world illumination");emitter.reported|=8;
            }
        }
    }
    if (s.actorGeometry) s.actorGeometry->finish(s.context.Get());
    ID3D11ShaderResourceView *fogNoise=nullptr;
    if (frame.fogField && s.environment && s.environment->resident.fog && s.environment->fogMap==frame.fogField &&
        s.environment->resident.map==frame.scene.map) {
        FamilyPass timing(s.contact.costs.get(),CostFamily::Fog,"Fog bank and lamp preparation",false);
        const auto climate=s.weather?NorthlightWeatherEffects::derive(s.weather->tracker.state(),1,s.weather->rainFog):
            NorthlightWeatherEffects::Frame{};
        if (frame.authoredFog.valid) {
            if (frame.world[150][0]>0 || frame.world[150][1]>0 || frame.world[150][2]>0)
                fogNoise=s.environment->noiseMap.Get();
        } else {
            frame.fogBanks=s.environment->prepareBanks(frame.scene.pose,climate.fog,frame.world);
            if (frame.fogBanks.active) fogNoise=s.environment->noiseMap.Get();
            frame.fogLighting.moonFloor=s.environment->floorMap.Get();
            frame.fogLighting.floorMin=s.environment->resident.floorMin;
        }
        if (frame.world[52][0]>0) prepareLampFog(frame,*s.environment->resident.fog,s.pointLightFogScatter,climate.lampFogGain(),bool(s.hdr));
    }
    const CloudLayer *clouds=nullptr;
    NorthlightCelestial::Context orbit;
    if (s.clouds.coverage>0 && frame.camera && frame.hasScene && frame.hasSky && !s.settings.debug &&
        NorthlightCelestial::fromWorldClock(light.dayFraction,frame.scene.map,orbit)) {
        NorthlightCelestial::resolveRendererSky(orbit,light.direct,s.clouds.forever,frame.scene.map);
        const bool moon=orbit.moonWeight>orbit.sunWeight;
        const double seconds=GetTickCount64()*.001;
        auto &c=frame.world;
        NorthlightMoonClouds::layer(c[160],s.clouds.coverage,frame.scene.map,seconds);
        NorthlightMoonClouds::sources(c[161],c[165],orbit.moon.direction,orbit.sun.direction,orbit.sunWeight);
        c[16][3]=moon?1.f:0.f;
        std::copy_n(light.lightDirection,3,c[16]); std::copy_n(light.direct,3,c[17]); std::copy_n(light.ambient,3,c[18]);
        std::copy_n(moon?orbit.moonColor:orbit.sunColor,3,c[162]);
        clouds=&s.clouds;
    }
    const auto weather=s.weather?s.weather->tracker.state():NorthlightWeather::State{};
    const bool wetGround=s.water && s.puddles.advance(s.water->settings.Get(),weather,GetTickCount64(),
        frame.hasScene?std::string_view(frame.scene.map):std::string_view());
    const ComPtr<ID3D11ShaderResourceView> *probes=nullptr;
    if (s.probes && (s.probeLighting || wetGround || (s.weather && s.weather->tracker.state().blend>0) ||
                     (s.water && s.water->lastWaterDraw && s.water->wantsMirror())) &&
        frame.hasScene && frame.camera && frame.hasSky && !s.settings.debug) {
        FamilyPass timing(s.contact.costs.get(),CostFamily::Gi,"Probe updates and uploads");
        // The native key can still cast a shadow while both discs are down.
        // Keep it out of the probe bounce without changing ambient or lamps.
        auto probeLight=light;
        for (int i=0;i<3;++i) probeLight.direct[i]*=frame.probeDirectScale;
        probes=s.probes->acquire(s.device.Get(),frame.scene.map,frame.scene.pose,probeLight,
            s.skyEmission?s.skyEmission->angular.published:nullptr,frame.world,
            s.dynamicProbes && s.actorGeometry?s.actorGeometry->sceneFor(frame.scene.map):nullptr);
        if (s.probeTravelEvidence) if (const auto *build=s.probes->geometryPublication(frame.scene.map);
            build && build->id!=s.reportedGeometryBuild) {
            s.reportedGeometryBuild=build->id;
            char msg[320]; std::snprintf(msg,sizeof msg,
                "Northlight D3D11 probe geometry id=%llu map=%s center=%.3f,%.3f,%.3f triangles=%llu reused=%llu retained=%llu atlas=%u priority=%u build_ms=%.3f bvh_ms=%.3f",
                static_cast<unsigned long long>(build->id),frame.scene.map,build->center.x,build->center.y,build->center.z,
                static_cast<unsigned long long>(build->triangles),static_cast<unsigned long long>(build->reusedTriangles),
                static_cast<unsigned long long>(build->retainedBytes),unsigned(build->atlasSize),unsigned(build->prioritized),
                build->buildMs,build->bvhMs);
            log::message(log::level::info,msg);
        }
        std::copy_n(light.lightDirection,3,frame.world[16]);
        std::copy_n(light.direct,3,frame.world[17]); std::copy_n(light.ambient,3,frame.world[18]);
        if (probes) frame.rows[1][3]=0; // World probes own indirect light once resident.
        if (probes && s.skyEmission && s.probes->hasAurora() && !(s.skyEmission->reported&4)) {
            log::message(log::level::info,"Northlight D3D11 native aurora probe illumination");s.skyEmission->reported|=4;
        }
    }
    if (wetGround && frame.hasScene && frame.camera && frame.hasSky && !s.settings.debug && !s.water->submerged() &&
        s.puddles.draw(s.device.Get(),s.context.Get(),s.contact,*s.water,frame.color.Get(),frame.depth.Get(),frame.world,light,
            !frame.authoredFog.valid && s.sky && s.sky->map==frame.scene.map && s.sky->lighting.skyValid
                ?s.sky->lighting.sky.color:nullptr,
            s.weather?NorthlightWeatherEffects::derive(weather,1,s.weather->rainFog).discGain():1.f,
            s.probes?s.probes->sceneFor(frame.scene.map):nullptr,waterFollows)) {
        s.capture.save(s.device.Get(),s.context.Get(),frame.color.Get(),"puddles.frame");
        if (!s.reportedPuddles) {
            s.reportedPuddles=true;
            log::message(log::level::info,"Northlight D3D11 Tideglass terrain puddles");
        }
    }
    bool shadow=false;
    unsigned pointCount=0,transmissionDraws=0;
    ActorLighting actorLighting;
    const auto reportStats=[](const char *line){log::message(log::level::info,line);};
    if (s.actors) s.actors->pointStats.finish(s.context.Get(),"actors",reportStats);
    s.staticPointStats.finish(s.context.Get(),"static",reportStats);
    if (frame.actorDraws && s.actors->cubeCount) {
        s.actors->bindPoints(frame.pointLights.data(),frame.pointPicks,frame.lamps.actorCube,frame.lamps.shadowOrigin);
        actorLighting.cubes=s.actors->cubes.Get();
    }
    ID3D11ShaderResourceView *nearMap=nullptr;
    const bool useDirectional=s.shadowStrength>0 &&
        (frame.dualSurface || light.direct[0]>0 || light.direct[1]>0 || light.direct[2]>0);
    if (s.shadows && frame.hasScene && frame.camera && !s.settings.debug && (frame.pointPicks.count || useDirectional)) {
        FamilyPass timing(s.contact.costs.get(),CostFamily::Shadows,"World shadow maps");
        StaticShadow::Request request;
        request.map=frame.scene.map;
        request.center={frame.scene.pose[0],frame.scene.pose[1],frame.scene.pose[2]};
        request.active[0]=useDirectional;
        if (useDirectional) {
            request.recordCoverage=frame.dualSurface || frame.fogLighting.count>0;
            request.directions[0]={frame.shadowDirection[0],frame.shadowDirection[1],frame.shadowDirection[2]};
            for (unsigned i=0;i<frame.fogLighting.count;++i) {
                const auto &source=frame.fogLighting.source[i];
                request.directions[i+1]={source.direction[0],source.direction[1],source.direction[2]};
                request.active[i+1]=source.gain>0 || source.authoredGain>0;
            }
            if (frame.dualSurface) for (unsigned body=0;body<2;++body) {
                const auto &direction=frame.world[206+body];
                request.directions[body+1]={direction[0],direction[1],direction[2]};
                request.active[body+1]=true;
            }
        }
        ComPtr<ID3DDeviceContextState> previous;
        s.context->SwapDeviceContextState(s.contact.state.Get(),&previous); s.context->ClearState();
        const bool geometryReady=s.shadows->prepare(s.device.Get(),request);
        shadow=useDirectional && geometryReady && s.shadows->renderDirectional(s.device.Get(),s.context.Get(),request,frame.world);
        if (shadow) {
            nearMap=frame.actorDraws?s.actors->combine(s.context.Get(),s.contact.vs.Get(),s.shadows->view(0)):s.shadows->view(0);
            if (frame.actorDraws) actorLighting.historyMaps[0][2]=s.actors->nearMap.view.Get();
        }
        if (shadow && frame.actorDraws && s.actors->fineActive) {
            actorLighting.depth=s.actors->fineMap.view.Get(); actorLighting.tiles=s.actors->tiles.srv.Get();
            actorLighting.visibility=&s.actors->visibility;
        }
        if (shadow && frame.dualSurface) {
            bool complete=true;
            for (unsigned body=0;body<2;++body) for (unsigned level=0;level<2;++level) {
                const unsigned index=2*body+level;
                auto *map=s.shadows->surfaceView(s.device.Get(),s.context.Get(),request,body,level,request.directions[body+1],frame.world+208+4*index);
                complete&=map!=nullptr;
                if (!level && map) {
                    auto *extra=s.twilightActors[body].get();
                    if (map==s.shadows->view(0) && frame.actorDraws &&
                        !std::memcmp(s.actors->nearProjection,frame.world+208+4*index,64)) {
                        map=nearMap;frame.world[206+body][3]=actorLighting.visibility?1.f:0.f;
                        actorLighting.celestialFine[body].visibility=actorLighting.visibility;
                        actorLighting.historyMaps[body+1][2]=s.actors->nearMap.view.Get();
                        frame.mergedTwilightActorDraws[body]=frame.actorDraws;
                    } else if (frame.twilightActorDraws[body] &&
                        !std::memcmp(extra->nearProjection,frame.world+208+4*index,64)) {
                        map=extra->combine(s.context.Get(),s.contact.vs.Get(),map);
                        actorLighting.historyMaps[body+1][2]=extra->nearMap.view.Get();
                        if (extra->fineActive) {
                            frame.world[206+body][3]=1;
                            actorLighting.celestialFine[body]={&extra->visibility,extra->fineMap.view.Get(),extra->tiles.srv.Get(),extra->fineRows};
                        }
                        frame.mergedTwilightActorDraws[body]=frame.twilightActorDraws[body];
                    }
                }
                actorLighting.celestialSurface[index]=map;
            }
            frame.world[205][0]=complete?1.f:0.f;
        }
        if (shadow) for (unsigned i=0;i<frame.fogLighting.count;++i) {
            auto &source=frame.fogLighting.source[i];
            if (!(source.gain>0 || source.authoredGain>0)) continue;
            source.farMap=s.shadows->fogView(s.device.Get(),s.context.Get(),request,unsigned(source.direction[3]),
                {source.direction[0],source.direction[1],source.direction[2]},source.matrix,source.shadowRevision);
            if (source.farMap) {
                float matrix[16],directionWeight[4]{};
                source.previousFar=s.shadows->history(unsigned(source.direction[3])+1,1,matrix,directionWeight,source.previousTransform[0]);
                source.previousWeight=directionWeight[3];
            }
            if (source.farMap && frame.actorDraws)
                s.actors->bindFog(source,frame.shadowDirection,frame.actorDraws);
        }
        if (geometryReady && frame.pointPicks.count) {
            FamilyPass pointTiming(s.contact.costs.get(),CostFamily::Lights,"Lamp shadow cubes");
            s.context->ClearState();
            // Static and animated depth share a ray. Preserve the current
            // lamp position for direct lighting, fog and native receivers.
            auto shadowLights=frame.pointLights;
            for (unsigned i=0;i<frame.pointPicks.count;++i) {
                const auto index=frame.pointPicks.index[i];
                const auto *origin=frame.lamps.shadowOrigin[index];
                if (origin[3]) std::copy_n(origin,3,shadowLights[index].position);
            }
            s.staticPointStats.startFrame();
            auto *query=s.staticPointStats.begin(s.context.Get());
            pointCount=s.shadows->renderPoints(s.device.Get(),s.context.Get(),shadowLights.data(),frame.pointPicks,frame.lamps.cube,request,transmissionDraws);
            if (query) s.context->End(query);
        }
        s.context->ClearState(); s.context->SwapDeviceContextState(previous.Get(),nullptr);
        if (shadow) {
            for (unsigned channel=0;channel<(frame.dualSurface?3u:1u);++channel) {
                auto *bank=frame.world+226+channel*10;
                for (unsigned level=0;level<2;++level) {
                    float directionWeight[4]{};
                    actorLighting.historyMaps[channel][level]=s.shadows->history(channel,level,bank[level*4],directionWeight);
                    if (directionWeight[3]>0) std::copy_n(directionWeight,3,bank[8]);
                    if (level) bank[9][0]=directionWeight[3]; else bank[8][3]=directionWeight[3];
                }
                bank[9][1]=actorLighting.historyMaps[channel][2]?1.f:0.f;
            }
            std::copy_n(frame.shadowDirection,3,frame.world[16]);
            std::copy_n(light.direct,3,frame.world[17]); frame.world[17][3]=1;
            std::copy_n(light.ambient,3,frame.world[18]);
            frame.world[2][1]=NorthlightShadowCascades::NearRadius; frame.world[2][2]=request.farRadius;
            frame.world[2][3]=1.f/1024; frame.world[20][2]=std::min(s.shadowStrength,1.f);
            frame.world[205][1]=s.contactShadows?1.f:0.f;
            frame.world[24][0]=NorthlightWorldMath::ShadowBiasWorld*NorthlightWorldMath::InverseShadowDepth;
            frame.world[35][0]=NorthlightWorldMath::InverseShadowDepth;
            frame.world[52][2]=NorthlightLocalLightSelection::sunlitCut(1-NorthlightRegionalFog::nightFactor(light.dayFraction),frame.hasSky);
        }
    }
    frame.world[72][0]=actorLighting.visibility?1.f:0.f;
    if (frame.authoredFog.valid) {
        if (!shadow || !s.godrays) std::fill_n(frame.world[125],3,0.f);
        if (!probes) {
            const auto now=GetTickCount64();
            frame.world[24][3]=s.probes?s.probes->secondsAt(now):float(now-s.startedAt)*.001f;
        }
    }
    auto *prelit=s.prelit.view(frame.color.Get(),frame.depth.Get());
    auto *rigid=prelit&&s.prelit.rigidActive?s.prelit.rigidMask.srv.Get():nullptr;
    frame.world[195][0]=prelit?float(s.prelit.dims.SampleDesc.Count):0.f;
    frame.world[195][2]=rigid?1.f:0.f;
    frame.world[195][3]=prelit && s.prelit.questActive?1.f:0.f;
    actorLighting.receiverNormals=s.receiverNormals.view(frame.color.Get(),frame.depth.Get());
    if (actorLighting.receiverNormals && frame.world[203][3]>0) {
        const auto *eye=frame.scene.pose;
        float best=0;
        for (unsigned i=0;i<unsigned(frame.world[52][0]);++i) {
            const auto &lamp=frame.pointLights[i];
            if (lamp.flags&(NorthlightLocalLights::Baked|NorthlightLocalLights::Flash)) continue;
            const bool moonwell=(lamp.flags&NorthlightLocalLights::Moonwell)!=0;
            const bool shadowed=frame.lamps.cube[i]>0;
            if ((lamp.flags&NorthlightLocalLights::CastShadow) && !shadowed) continue;
            const float dx=lamp.position[0]-eye[0],dy=lamp.position[1]-eye[1],dz=lamp.position[2]-eye[2];
            const float squared=dx*dx+dy*dy+dz*dz,reach=moonwell?lamp.attenuationEnd+4.f:30.f;
            if (squared>=reach*reach) continue;
            const float score=std::max({lamp.diffuse[0],lamp.diffuse[1],lamp.diffuse[2]})/(1+.05f*squared);
            if (score>best) {
                best=score;frame.world[204][0]=float(i+1);frame.world[204][1]=moonwell?1.f:0.f;frame.world[204][3]=1;
            }
        }
    }
    frame.world[196][0]=actorLighting.receiverNormals?float(s.receiverNormals.dims.SampleDesc.Count):0.f;
    frame.world[196][2]=s.materials && s.materials->deviceDepth?1.f:0.f;
    ScreenLamps screen;
    const bool filtered=screen.filter(frame);
    const auto &world=filtered?screen.rows:frame.world;
    const auto &lamps=filtered?screen.lamps:frame.lamps;
    auto *fogSample=s.fogProfile?s.fogProfile->begin(s.context.Get(),
        [](const FogGpuProfile::Sample &sample,double marchMs,double lampMs,LONGLONG hz) {
            char msg[224];
            std::snprintf(msg,sizeof msg,
                "Northlight D3D11 fog GPU marchMs=%.6f lampMs=%.6f mode=%s sources=%u tiled=%u qpc=%lld qpcHz=%lld",
                marchMs,lampMs,sample.mode,sample.sources,sample.tiledSources,sample.qpc.QuadPart,hz);
            log::message(log::level::info,msg);
        }):nullptr;
    auto *colorSample=s.colorChainTimer?s.colorChainTimer->begin(s.context.Get()):nullptr;
    const bool colorRendered=s.contact.render(s.device.Get(),s.context.Get(),s.frame.color.Get(),s.frame.depth.Get(),s.frame.rows,world,
                         s.frame.graded?s.appearance->volumes:nullptr,s.frame.gradeWeights,
                         nearMap,shadow?s.shadows->view(1):nullptr,probes,
                         frame.fogField.Get(),world[52][0]>0?&lamps:nullptr,
                         pointCount?s.shadows->points():nullptr,(pointCount || actorLighting.cubes)?s.shadows->pointSampler():nullptr,
                         clouds,fogNoise,&actorLighting,prelit,rigid,&frame.fogLighting,
                         frame.hasScene && frame.camera && !s.settings.debug?frame.scene.map:nullptr,
                         s.capture.active || s.capture.finished,fogSample,&s.capture);
    if (fogSample) FogGpuProfile::end(s.context.Get(),*fogSample);
    if (colorSample)
        ColorChainTimer::end(s.context.Get(),*colorSample,colorRendered,s.contact.intermediateColorCopies);
    if (colorRendered) {
        frame.worldRendered=true;
        if (s.water && shadow && frame.hasScene && frame.camera && frame.hasSky && !s.settings.debug)
            s.water->drawCaustics(s.device.Get(),s.context.Get(),s.contact,frame.color.Get(),frame.world,light,weather,
                s.probes?s.probes->sceneFor(frame.scene.map):nullptr,nearMap,s.shadows->view(1),actorLighting);
        if (shadow) {
            unsigned surfaces=0,fogSources=0;float prior=0;
            for (unsigned i=0;i<(frame.dualSurface?3u:1u);++i) {
                const float weight=std::max(frame.world[234+i*10][3],frame.world[235+i*10][0]);
                if (weight>0 && weight<1) {++surfaces;prior=weight;}
            }
            if (s.contact.fogRendered || s.contact.froxelFogRendered) for (unsigned i=0;i<frame.fogLighting.count;++i) {
                const auto &source=frame.fogLighting.source[i];
                if (source.previousFar && source.previousWeight>0 && source.previousWeight<1) {++fogSources;prior=source.previousWeight;}
            }
            const unsigned flags=(surfaces?1:0)|(fogSources?(s.contact.froxelFogRendered?4:2):0);
            if (flags & ~s.reportedShadowSteps) {
                char msg[152];std::snprintf(msg,sizeof msg,"Northlight D3D11 directional shadow step surfaces=%u fogSources=%u froxels=%u previousWeight=%.3f",
                    surfaces,fogSources,unsigned(s.contact.froxelFogRendered),prior);
                log::message(log::level::info,msg);s.reportedShadowSteps|=flags;
            }
        }
        if (!s.reportedRegionalHaze && frame.hasScene && frame.hasSky && frame.world[34][3]>0 &&
            s.environment && s.environment->resident.map==frame.scene.map) {
            char msg[256];
            std::snprintf(msg,sizeof msg,"Northlight D3D11 supplemental haze map=%s day=%.6f tau=%.4f start=%.1f edge=%.5f solarXY=%.5f/%.5f rgb=%.4f/%.4f/%.4f",
                frame.scene.map,frame.sky.dayFraction,frame.world[34][3]/NorthlightHorizonHaze::Log2e,frame.world[57][1],
                frame.world[64][3],frame.world[67][2],frame.world[67][3],frame.world[34][0],frame.world[34][1],frame.world[34][2]);
            log::message(log::level::info,msg);s.reportedRegionalHaze=true;
        }
        if (s.contact.fogHistoryReused && !s.reportedFogHistory) {
            s.reportedFogHistory=true;
            log::message(log::level::info,"Northlight D3D11 reprojected fog history");
        }
        auto &fogHistory=s.contact.targets.fogHistory;
        if (fogHistory.reportedAt && fogHistory.changedPixels) {
            char msg[132]; std::snprintf(msg,sizeof msg,"Northlight D3D11 moving fog history qpc_ns=%llu changed_pixels=%llu",
                static_cast<unsigned long long>(fogHistory.reportedAt),static_cast<unsigned long long>(fogHistory.changedPixels));
            log::message(log::level::info,msg);
        }
        fogHistory.reportedAt=0;
        if (s.contact.dualSurfaceRendered && !s.reportedDualSurface) {
            s.reportedDualSurface=true;
            log::message(log::level::info,"Northlight D3D11 simultaneous solar and lunar surface shadows");
        }
        if (shadow && frame.grassDirectionalDraws && (!s.reportedGrassShadows || (!s.reportedGrassPoints && frame.grassPointDraws))) {
            char msg[128];std::snprintf(msg,sizeof msg,"Northlight D3D11 detail doodad shadow caster directionalDraws=%u pointDraws=%u",
                frame.grassDirectionalDraws,frame.grassPointDraws);
            log::message(log::level::info,msg);
            s.reportedGrassShadows=true;
            s.reportedGrassPoints|=frame.grassPointDraws>0;
        }
        if (pointCount && transmissionDraws && !s.reportedTransmission) {
            char msg[128];std::snprintf(msg,sizeof msg,"Northlight D3D11 point transmission caster draws=%u readyCubes=%u",transmissionDraws,pointCount);
            log::message(log::level::info,msg);s.reportedTransmission=true;
        }
        if (s.contact.dualSurfaceRendered && !s.reportedTwilightActors && frame.mergedTwilightActorDraws[0] && frame.mergedTwilightActorDraws[1]) {
            s.reportedTwilightActors=true;
            char msg[128];std::snprintf(msg,sizeof msg,"Northlight D3D11 dual moving actor surfaces sun=%u moon=%u fine=%u/%u",
                frame.mergedTwilightActorDraws[0],frame.mergedTwilightActorDraws[1],unsigned(frame.world[206][3]),unsigned(frame.world[207][3]));
            log::message(log::level::info,msg);
        }
        if (s.contact.dualFogRendered && !s.reportedDualFog) {
            s.reportedDualFog=true;
            log::message(log::level::info,"Northlight D3D11 simultaneous solar and lunar fog contributions");
        }
        if (!s.reportedFogActors && s.contact.fogActorDraws[0] && s.contact.fogActorDraws[1]) {
            s.reportedFogActors=true;
            char msg[128];std::snprintf(msg,sizeof msg,"Northlight D3D11 dual moving actor fog sun=%u moon=%u",
                s.contact.fogActorDraws[0],s.contact.fogActorDraws[1]);
            log::message(log::level::info,msg);
        }
        if (s.contact.froxelFogRendered && !s.reportedFroxels) {
            s.reportedFroxels=true;
            log::message(log::level::info,"Northlight D3D11 authored fog froxel atlas resolved");
        }
        if (s.contact.froxelFogReused && !s.reportedFroxelReuse) {
            s.reportedFroxelReuse=true;
            log::message(log::level::info,"Northlight D3D11 authored fog froxel atlas reused");
        }
        if (s.contact.froxelFogReprojected && !s.reportedFroxelReprojection) {
            s.reportedFroxelReprojection=true;
            log::message(log::level::info,"Northlight D3D11 authored fog froxel coefficients reprojected");
        }
        if (s.contact.moonFloorRendered && !s.reportedMoonFloor) {
            s.reportedMoonFloor=true;
            char msg[128];std::snprintf(msg,sizeof msg,"Northlight D3D11 regional MoonFloor shadowed march cells=%u map=%s",
                s.environment->resident.floorCells,frame.scene.map);
            log::message(log::level::info,msg);
        }
        if (s.contact.questSamples && s.questMarkers && !(s.questMarkers->reported&1)) {
            s.questMarkers->reported|=1;
            char msg[112];std::snprintf(msg,sizeof msg,"Northlight D3D11 quest-marker samples restored=%llu",
                static_cast<unsigned long long>(s.contact.questSamples));
            log::message(log::level::info,msg);
        }
        if (s.contact.prelitSamples && !s.reportedPrelit) {
            s.reportedPrelit=true;
            char msg[128];std::snprintf(msg,sizeof msg,"Northlight D3D11 authored receiver protection samples=%llu",
                static_cast<unsigned long long>(s.contact.prelitSamples));
            log::message(log::level::info,msg);
        }
        for (unsigned kind=0;kind<2;++kind) if (s.contact.normalSamples[kind] && !s.reportedReceiverNormal[kind]) {
            s.reportedReceiverNormal[kind]=true;
            char msg[128];std::snprintf(msg,sizeof msg,"Northlight D3D11 %s receiver normals samples=%llu",kind?"material":"native",
                static_cast<unsigned long long>(s.contact.normalSamples[kind]));
            log::message(log::level::info,msg);
        }
        if (s.contact.materialSpecularSamples && !s.reportedMaterialSpecular) {
            s.reportedMaterialSpecular=true;
            char msg[128];std::snprintf(msg,sizeof msg,"Northlight D3D11 material specular samples=%llu",
                static_cast<unsigned long long>(s.contact.materialSpecularSamples));
            log::message(log::level::info,msg);
        }
        if (s.planets && !s.settings.debug) {
            FamilyPass timing(s.contact.costs.get(),CostFamily::Sky,"Celestial glare");
            auto &planets=*s.planets;
            const float gain=s.weather?NorthlightWeatherEffects::derive(s.weather->tracker.state(),1,s.weather->rainFog).discGain():1;
            const float glare=gain*s.submersion.scale();
            const float strength[]={glare*planets.profile.glowStrength[0],glare*planets.profile.glowStrength[1]};
            if (planets.glare.render(s.context.Get(),s.contact,frame.color.Get(),planets.profile.disc,strength,
                                     planets.bodies[1].art.Get(),bool(s.hdr))) {
                if (!(planets.reported&4)) log::message(log::level::info,"Northlight D3D11 native-anchored late glare");
                planets.reported|=4;
                if (planets.glare.layered && !(planets.reported&8)) {
                    log::message(log::level::info,"Northlight D3D11 native sky layer transmission");
                    planets.reported|=8;
                }
            }
        }
        const auto &extinction=frame.world[116];
        if (s.contact.fogRendered && frame.authoredFog.valid && !s.reportedAuthoredFog &&
            (extinction[0]>0 || extinction[1]>0 || extinction[2]>0)) {
            char msg[256];std::snprintf(msg,sizeof msg,
                "Northlight D3D11 authored volumetric fog eye=%.4f,%.4f,%.4f ground=%.4f field=%.3f,%.3f density=%.7f,%.7f,%.7f range=%.4f",
                frame.world[6][0],frame.world[6][1],frame.world[6][2],extinction[3],frame.world[31][0],frame.world[31][1],
                extinction[0],extinction[1],extinction[2],frame.world[117][3]);
            log::message(log::level::info,msg);
            s.reportedAuthoredFog=true;
        }
        if (s.contact.fogRendered && frame.fogBanks.active && !s.reportedBanks) {
            log::message(log::level::info,"Northlight D3D11 regional fog banks");
            s.reportedBanks=true;
        }
        if (s.contact.fogRendered && s.contact.lampFogRendered && !s.reportedLampFog) {
            log::message(log::level::info,"Northlight D3D11 local lamp volumetric scattering");
            s.reportedLampFog=true;
        }
        if (preserveNames) {
            FamilyPass timing(s.contact.costs.get(),CostFamily::Other,"World name protection");
            s.names->finish(s.device.Get(),s.context.Get(),s.contact,frame.color.Get(),frame.depth.Get(),false);
        }
        s.capture.save(s.device.Get(),s.context.Get(),frame.color.Get(),"world.frame");
        if (s.contact.fogRendered)
            s.capture.save(s.device.Get(),s.context.Get(),s.contact.targets.fog.rtv.Get(),"fog-medium.frame");
        if (NorthlightBenchmark::enabled() && frame.hasScene) {
            NorthlightBenchmark::trace().world(frame.scene.map,frame.scene.pose,
                {s.enabled,s.probeLighting,s.shadows && s.shadowStrength>0,s.worldFog},
                {probes!=nullptr,bool(shadow),bool(shadow) && frame.actorDraws!=0});
        }
        const unsigned movingGI=probes?s.probes->movingProbeCount(frame.scene.map):0;
        if (++s.frames==1 || s.frames==60 || (probes && !s.reportedGI) || (pointCount && !s.reportedPoints) || (movingGI && !s.reportedMovingGI)) {
            if (clouds && s.frames==60) {
                char state[120];
                std::snprintf(state,sizeof state,"Northlight D3D11 cloud layer coverage=%.2f artwork=%u map=%s",
                              clouds->coverage,unsigned(clouds->artwork),frame.scene.map);
                log::message(log::level::info,state);
            }
            char msg[512];
            std::snprintf(msg,sizeof msg,"Northlight D3D11 world frame %u, %ux%u, MSAA x%u, AO=%u method=%u bounce=%u bloom=%u haze=%u grade=%u staticShadows=%u probeGI=%u regionalFog=%u lamps=%u pointCubes=%u actorDraws=%u materialDraws=%u map=%s sky=%u profiles=%u fineActor=%u actorCubes=%u movingProbes=%u nativeNormalDraws=%u materialNormalDraws=%u",
                s.frames,s.width,s.height,s.contact.targets.samples.Count,unsigned(s.frame.rows[1][2]>0),s.contact.method,
                unsigned(s.frame.rows[1][3]>0),unsigned(s.frame.rows[2][0]>0),unsigned(s.frame.world[34][3]>0),unsigned(s.frame.graded),
                unsigned(shadow),unsigned(probes!=nullptr),unsigned(frame.fogField!=nullptr),unsigned(frame.world[52][0]),
                pointCount,frame.actorDraws,frame.materialDraws,frame.hasScene?frame.scene.map:"unknown",unsigned(frame.hasSky),unsigned(s.appearance && s.appearance->loaded),
                unsigned(actorLighting.visibility!=nullptr),actorLighting.cubes?s.actors->cubeCount:0,movingGI,
                s.receiverNormals.draws[0],s.receiverNormals.draws[1]);
            log::message(log::level::info,msg);
            s.reportedGI|=probes!=nullptr;
            s.reportedMovingGI|=movingGI!=0;
            s.reportedPoints|=pointCount;
            if (s.water && s.frames==60) {
                char state[180];
                std::snprintf(state,sizeof state,"Northlight D3D11 water camera z=%.2f type=%u depth=%.2f layout=%u enabled=%u ships=%d",
                    frame.scene.pose[2],unsigned(s.water->cameraKind),s.water->cameraDepth,unsigned(NorthlightTideglassX64::waterLayout().liquid),
                    unsigned(s.water->settings.Get().underwater),s.water->transport.boatCount);
                log::message(log::level::info,state);
            }
        }
    }
    // Early lava already has its own mask. Resolve against the final
    // opaque depth, including models submitted after the liquid batch.
    if (frame.waterDraws && !frame.waterFinished) {
        if (frame.worldRendered) finishSurface(&s);
        else frame.waterFinished=true;
    }
}
void viewports(api::command_list *cmd,uint32_t first,uint32_t count,const api::viewport *views) {
    if (first) return;
    auto *s=cmd->get_device()->get_private_data<Device>();
    if (s && (s->planets || s->skyEmission) && reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()==D3D11_DEVICE_CONTEXT_IMMEDIATE) {
        s->skyBand=count==1 && views[0].min_depth>=.999f && views[0].max_depth==1 &&
            views[0].width==s->width && views[0].height==s->height && views[0].x==0 && views[0].y==0;
        if (s->planets) s->planets->skyBand=s->skyBand;
    }
}
void finishBackdrop(Device &s) {
    auto &frame=s.frame;
    ComPtr<ID3D11RenderTargetView> uiColor;
    s.context->OMGetRenderTargets(1,&uiColor,nullptr);
    if (uiColor!=frame.backdropColor) return;
    frame.lensChecked=true;
    auto &proof=frame.backdropProof;
    std::copy_n(s.shadowTuning,4,proof.world[115]);
    const bool verified=proof.depth && proof.color==frame.backdropColor && !s.settings.debug;
    if (verified && s.weather && !proof.key.empty()) {
        s.weather->setBackdrop(true);
        if (s.weather->setBackdropScene(proof.key)) {
            std::string climate="Northlight D3D11 native backdrop climate scene="+proof.key+" kind="+
                NorthlightWeather::kindName(s.weather->menuClimate.kind);
            log::message(log::level::info,climate.c_str());
        }
    }
    std::shared_ptr<const NorthlightGI::BVH> geometry;
    const ComPtr<ID3D11ShaderResourceView> *probes=nullptr;
    if (s.menuGeometry) {
        FamilyPass timing(s.contact.costs.get(),CostFamily::Gi,"Backdrop probes");
        s.menuGeometry->finish(s.context.Get());
        if (verified && proof.lit && !proof.key.empty()) geometry=s.menuGeometry->sceneFor(proof.key.c_str());
        if (geometry && s.probeLighting)
            probes=s.probes->acquire(s.device.Get(),proof.key.c_str(),proof.world[6],proof.light,{},proof.world,{},geometry,proof.points);
    }
    const auto now=GetTickCount64();
    if (!probes) s.backdropGIStarted=0;
    else if (!s.backdropGIStarted) s.backdropGIStarted=now;
    const bool recordGI=probes && !s.reportedBackdropGI && now-s.backdropGIStarted>=500;
    MenuLighting::Inputs menu;
    if (verified && s.menuLighting) {
        FamilyPass timing(s.contact.costs.get(),CostFamily::Shadows,"Backdrop shadows and lighting");
        menu=s.menuLighting->prepare(s.context.Get(),s.contact,proof,proof.casterDraws>0,s.shadowStrength);
    }
    if (s.menuLighting) {
        const auto diagnostic=s.menuLighting->diagnosePoints(s.context.Get(),s.contact,proof,menu,verified);
        if (!diagnostic.empty()) log::message(log::level::info,diagnostic.c_str());
    }
    const bool recordLighting=(menu.nearMap && !s.reportedBackdropShadows) || (menu.field && !s.reportedBackdropAtmosphere);
    const bool recordPoint=menu.lamps && s.contact.menuPointSamples && !s.reportedBackdropPoint;
    const bool precipitation=verified && s.weather && s.weather->backdropExposed(geometry,proof.key.c_str(),proof.world[6],now);
    if (verified && (s.contactAO || !s.hdr || probes || menu.nearMap || menu.field || menu.lamps || precipitation)) {
        float rows[256][4]{};
        NorthlightEffectRegisters::contactRows(proof.camera,s.contactAO?s.settings.strength:0,
            s.contactAO && !probes?NorthlightEffectRegisters::ContactBounce:0,s.settings.radius,rows);
        NorthlightEffectRegisters::contactOutput(rows,bool(s.hdr));
        rows[2][0]=s.hdr?0:NorthlightEffectRegisters::ContactBloom;
        if (!s.reportedBackdropContact && (s.contactAO || !s.hdr))
            s.capture.save(s.device.Get(),s.context.Get(),frame.backdropColor.Get(),"menu-opaque.frame",true);
        if (recordGI) s.capture.save(s.device.Get(),s.context.Get(),proof.color.Get(),"menu-gi-before.frame",true);
        if (recordLighting) s.capture.save(s.device.Get(),s.context.Get(),proof.color.Get(),"menu-lighting-before.frame",true);
        if (recordPoint) s.capture.save(s.device.Get(),s.context.Get(),proof.color.Get(),"menu-point-before.frame",true);
        D3D11_DEPTH_STENCIL_VIEW_DESC depthView{};
        proof.depth->GetDesc(&depthView);
        proof.world[198][0]=probes?1.f:0.f;
        proof.world[198][1]=probes && depthView.ViewDimension==D3D11_DSV_DIMENSION_TEXTURE2DMS?1.f:0.f;
        const auto *world=(probes || menu.nearMap || menu.field || menu.lamps)?proof.world:nullptr;
        if (s.contact.render(s.device.Get(),s.context.Get(),proof.color.Get(),proof.depth.Get(),rows,
                             world,nullptr,nullptr,menu.nearMap,menu.farMap,probes,menu.field,
                             menu.lamps,nullptr,menu.pointCompare,nullptr,nullptr,menu.lamps?&menu.actor:nullptr)) {
            if (!s.reportedBackdropContact && (s.contactAO || !s.hdr)) {
                s.capture.save(s.device.Get(),s.context.Get(),frame.backdropColor.Get(),"menu-contact.frame",true);
                log::message(log::level::info,"Northlight D3D11 native backdrop contact composite");
                s.reportedBackdropContact=true;
            }
            if (recordGI) {
                s.capture.save(s.device.Get(),s.context.Get(),proof.color.Get(),"menu-gi-after.frame",true);
                char msg[128];std::snprintf(msg,sizeof msg,"Northlight D3D11 native backdrop probe GI triangles=%zu",
                                           geometry->triangleCount());
                log::message(log::level::info,msg);s.reportedBackdropGI=true;
            }
            if (recordLighting) s.capture.save(s.device.Get(),s.context.Get(),proof.color.Get(),"menu-lighting-after.frame",true);
            if (recordPoint) {
                s.capture.save(s.device.Get(),s.context.Get(),proof.color.Get(),"menu-point-after.frame",true);
                char msg[126];std::snprintf(msg,sizeof msg,"Northlight D3D11 native backdrop point shadow pixels=%llu",
                                           static_cast<unsigned long long>(s.contact.menuPointSamples));
                log::message(log::level::info,msg);
                s.reportedBackdropPoint=true;
            }
            if (menu.nearMap && !s.reportedBackdropShadows) {
                char msg[126];std::snprintf(msg,sizeof msg,"Northlight D3D11 native backdrop shadows casters=%u",proof.casterDraws);
                log::message(log::level::info,msg);s.reportedBackdropShadows=true;
            }
            if (menu.authored && s.contact.fogRendered && !s.reportedBackdropAtmosphere) {
                log::message(log::level::info,"Northlight D3D11 native backdrop authored atmosphere");
                s.reportedBackdropAtmosphere=true;
            }
            if (precipitation) {
                FamilyPass timing(s.contact.costs.get(),CostFamily::ScreenWeather,"Backdrop precipitation");
                auto &t=s.contact.targets;
                auto *z=t.samples.Count>1?t.resolved.srv.Get():t.depth.srv.Get();
                auto &weather=*s.weather;const auto &climate=weather.menuClimate;
                const bool capture=!weather.reportedPrecipitation && climate.blend>.8f && weather.precipitationAttempts<16 &&
                    now>=weather.nextPrecipitationCapture;
                std::vector<uint8_t> before,after;
                if (capture) s.capture.save(s.device.Get(),s.context.Get(),proof.color.Get(),"menu-precipitation-before.frame",true,&before);
                const float seconds=float(now-weather.backdropStarted)*.001f;
                if (s.weather->drawPrecipitation(s.device.Get(),s.context.Get(),s.contact,proof.color.Get(),z,proof.world,
                    seconds) && capture) {
                    s.capture.save(s.device.Get(),s.context.Get(),proof.color.Get(),"menu-precipitation.frame",true,&after);
                    ++weather.precipitationAttempts;weather.nextPrecipitationCapture=now+650;
                    const bool changed=FrameCapture::visibleDifference(before,after,t.colorFormat);
                    if (changed || s.capture.dir.empty() || weather.precipitationAttempts==1) {
                        char msg[285];std::snprintf(msg,sizeof msg,
                            "Northlight D3D11 %s scene=%s kind=%s near=%.3f far=%.2f projection=%.3f,%.3f phase=%.2f amount=%.3f size=%.2f samples=%u",
                            changed?"native backdrop precipitation":"backdrop precipitation submission",
                            proof.key.c_str(),NorthlightWeather::kindName(climate.kind),proof.camera.nearZ,proof.camera.farZ,
                            proof.camera.px,proof.camera.py,seconds,climate.blend*(.35f+.65f*climate.intensity),
                            weather.particleSize[climate.kind==NorthlightWeather::Kind::Snow],t.samples.Count);
                        log::message(log::level::info,msg);
                    }
                    weather.reportedPrecipitation=changed || s.capture.dir.empty();
                }
            }
        }
    }
    if (s.weather && s.weather->renderBackdrop(s.device.Get(),s.context.Get(),s.contact,frame.backdropColor.Get()) &&
        s.weather->menuClimate.blend>.8f && !s.reportedBackdrop) {
        log::message(log::level::info,"Northlight D3D11 native backdrop weather lens");
        s.capture.save(s.device.Get(),s.context.Get(),frame.backdropColor.Get(),"menu-weather.frame",true);
        s.reportedBackdrop=true;
    }
    if (!s.hdr) return;
    ComPtr<ID3D11Resource> resource; ComPtr<ID3D11Texture2D> texture;
    frame.backdropColor->GetResource(&resource);
    if (FAILED(resource.As(&texture))) return;
    D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
    D3D11_RENDER_TARGET_VIEW_DESC view{}; frame.backdropColor->GetDesc(&view);
    auto depth=desc; depth.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;
    if (s.contact.targets.prepare(s.device.Get(),desc,view.Format,depth))
        s.hdr->process(s.device.Get(),s.context.Get(),s.contact,frame.backdropColor.Get(),true);
}
void gradeWorld(Device *s) {
    auto &frame=s->frame;
    if (s->hdr && frame.worldRendered) {
        const auto &t=s->contact.targets;
        NorthlightHdrPipeline::View view;
        if (frame.hasScene && frame.camera && !s->settings.debug) {
            const auto *eye=frame.scene.pose;
            view={frame.scene.map,eye[0],eye[1],eye[2]};
            if (frame.hasSky) view.reference=NorthlightNightFloor::exposureReference(frame.sky.ambient,frame.world[19]);
        }
        if (s->hdr->process(s->device.Get(),s->context.Get(),s->contact,frame.color.Get(),true,
                            t.samples.Count>1?t.resolved.srv.Get():t.depth.srv.Get(),frame.rows[3],view) &&
            !s->hdr->reportedWorld) {
            s->hdr->reportedWorld=true;
            log::message(log::level::info,"Northlight D3D11 FP16 HDR world processed");
        }
    }
}

// Only native self-lit materials can use their expanded colour on additive
// draws. Ordinary alpha and modulation need the original bounded factors.
struct HdrVertexBinding {
    ComPtr<ID3D11VertexShader> original;
    ID3D11DeviceContext *ctx=nullptr;
    void bind(Device *s,Materials::ReceiverVertex *v,bool additive,bool confirmedOpaque=false) {
        auto &frame=s->frame;
        if (!v || !s->hdr || !frame.camera || !frame.color || !frame.depth || !frame.hasScene || frame.lensChecked ||
            s->settings.debug || s->pixel==Shader::UI || !s->particleQueries.empty()) return;
        D3D11_VIEWPORT viewport{};
        ComPtr<ID3D11DepthStencilState> z;
        UINT ref=0;
        if (((!confirmedOpaque || additive) &&
             !worldSurfaceDraw(s->context.Get(),frame.color.Get(),frame.depth.Get(),frame.world,viewport,z,ref,additive)) ||
            (!v->shader && FAILED(s->device->CreateVertexShader(v->code.data(),v->code.size(),nullptr,&v->shader)))) return;
        ctx=s->context.Get();
        ctx->VSGetShader(&original,nullptr,nullptr);
        if (original) ctx->VSSetShader(v->shader.Get(),nullptr,0);
    }
    ~HdrVertexBinding() { if (original) ctx->VSSetShader(original.Get(),nullptr,0); }
};

bool beforeDraw(api::command_list *cmd,const DrawCall &call) {
    if (!call.count || !call.instances) return false;
    auto *s=cmd->get_device()->get_private_data<Device>();
    if (!s || !s->ready || !s->enabled ||
        reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
    FamilyPass drawTiming(s->contact.costs.get(),CostFamily::Other,"Draw inspection and world state",false);
    auto &frame=s->frame;
    // Keep stock glow out of the authored medium if Northlight owns bloom.
    if (s->pixel==Shader::WorldGlow && frame.worldRendered && !frame.lensChecked &&
        NorthlightImportedFog::ownsWorldGlow(bool(s->hdr),frame.authoredFog.valid && s->contact.fogRendered,
            frame.rows[2][0]>0 && (frame.rows[1][2]>0 || frame.rows[1][3]>0),
            s->hdr?s->hdr->settings[NorthlightHdrSettingsContract::BloomStrength]:0.f) &&
        call.count==4 && call.instances==1) {
        ComPtr<ID3D11RenderTargetView> color;s->context->OMGetRenderTargets(1,&color,nullptr);
        D3D11_VIEWPORT viewport{};UINT count=1;s->context->RSGetViewports(&count,&viewport);
        if (color==frame.color && count==1 && viewport.TopLeftX==0 && viewport.TopLeftY==0 &&
            viewport.Width==s->width && viewport.Height==s->height && viewport.MinDepth==0 && viewport.MaxDepth==1) {
            if (!s->reportedAuthoredGlow) {
                s->reportedAuthoredGlow=true;
                log::message(log::level::info,"Northlight D3D11 authored fog owns world bloom");
            }
            return true;
        }
    }
    if (s->names && frame.hasScene && !frame.lensChecked && s->vertex==Shader::DistanceFieldText &&
        s->pixel==Shader::DistanceFieldText && WorldNames::worldTarget(s->context.Get(),frame.color.Get(),frame.depth.Get(),s->width,s->height)) {
        s->names->captureText(s->device.Get(),s->context.Get(),call,frame.color.Get(),frame.depth.Get());
        return false;
    }
    if (s->names && s->names->labels.active && !frame.lensChecked && s->pixel!=Shader::UI)
        s->names->labels.observe(s->device.Get(),s->context.Get(),call,frame.color.Get(),frame.depth.Get(),false,s->receiverReplay);
    if (s->water && s->vertex==Shader::RainSplash && !call.indexed && call.instances==1 && frame.camera && frame.hasScene &&
        s->water->settings.Get().rainRings>0 && !s->settings.debug) {
        Rows rows{};
        if (vertexRows(s->context.Get(),rows) &&
            s->water->splashes.capture(s->device.Get(),s->context.Get(),call.first,call.count,rows.c[6][0],GetTickCount64()*.001) &&
            !s->water->reportedSplash) {
            log::message(log::level::info,"Northlight D3D11 received native rain splash packet");
            s->water->reportedSplash=true;
        }
    }
    if (s->skyBand && !frame.done) {
        FamilyPass timing(s->contact.costs.get(),CostFamily::Sky,"Sky and celestial draws");
        observeScene(*s);
        if (s->skyEmission && frame.hasScene && frame.hasSky) {
            auto &emitter=*s->skyEmission;
            const auto style=NorthlightAurora::style(frame.scene.map,emitter.strength,true,frame.sky.dayFraction,emitter.forever);
            const unsigned source=emitter.kind(s->device.Get(),s->context.Get(),call,s->hdr && (s->sampledTextures&1));
            const unsigned family=s->planets || source==SkyEmission::Stars?source:0;
            if (s->projectionSign && AngularSky::wantsProjection(family,s->environment?s->environment->limit:0u)) {
                Rows rows{};
                nlvk::Projection projection;NorthlightWorldCamera::Camera camera;
                if (vertexRows(s->context.Get(),rows) && nlvk::projectionAt(rows.c[2],projection) &&
                    NorthlightWorldCamera::decodeBasis(frame.scene.pose,s->projectionSign,camera,nullptr)) {
                    const float p[]={projection.px,projection.py,s->projectionSign};
                    emitter.angular.observe(s->device.Get(),s->context.Get(),s->contact,call,family,emitter.batch,
                        frame.scene.map,style,p,camera.inverseView);
                }
            }
            if (emitter.render(s->device.Get(),s->context.Get(),s->contact,call,style,bool(s->hdr),family,
                               s->hdr?s->hdr->settings[NorthlightHdrSettingsContract::LegacyExpansion]:0.f)) {
                if (!(emitter.reported&family)) log::message(log::level::info,family==1?
                    "Northlight D3D11 native aurora emission":family==SkyEmission::Stars?
                    "Northlight D3D11 native star emission":"Northlight D3D11 native sky lightning emission");
                emitter.reported|=family; return true;
            }
        }
        if (s->planets) {
            const float gain=s->weather?NorthlightWeatherEffects::derive(s->weather->tracker.state(),1,s->weather->rainFog).discGain():1;
            int body=s->planets->draw(s->device.Get(),s->context.Get(),call,s->contact.constants.Get(),bool(s->hdr),gain*s->submersion.scale());
            if (body>=0) {
                if (!(s->planets->reported & (1u<<body))) log::message(log::level::info,body?
                    "Northlight D3D11 lunar surface":"Northlight D3D11 solar surface");
                s->planets->reported|=1u<<body;
                return true;
            }
            s->planets->glare.skyLayer(s->device.Get(),s->context.Get(),call);
        }
    }
    if (s->sky && s->sky->draw(s->context.Get(),s->contact.constants.Get(),call,s->width,s->height,s->contact.costs.get())) {
        if (!s->sky->reported) log::message(log::level::info,"Northlight D3D11 native sky dome palette");
        s->sky->reported=true;
        frame.skyDomeDrawn=true;
        return true;
    }
    if (!frame.color && !frame.lensChecked && (s->vertex==Shader::Actor || s->vertex==Shader::Model) &&
        s->pixel!=Shader::UI) {
        observeScene(*s);
        if (!frame.hasScene) {
            if (s->weather) s->weather->setBackdrop(true);
            D3D11_VIEWPORT vp{}; UINT count=1; s->context->RSGetViewports(&count,&vp);
            if (count==1 && vp.TopLeftX==0 && vp.TopLeftY==0 && vp.Width==s->width && vp.Height==s->height &&
                vp.MinDepth==0 && vp.MaxDepth==1) {
                ComPtr<ID3D11RenderTargetView> color;
                ComPtr<ID3D11DepthStencilView> depth;
                s->context->OMGetRenderTargets(1,&color,&depth);
                frame.backdropColor=color;
                auto &model=frame.backdropModel;
                const bool changed=model.color!=color || model.depth!=depth;
                if (color && depth && (changed || (!model.lit && s->vertex==Shader::Actor))) {
                    Rows rows{};
                    nlvk::Projection projection;
                    if (vertexRows(s->context.Get(),rows) &&
                        nlvk::projectionAt(rows.c[2],projection)) {
                        if (changed) {
                            model={};
                            model.camera={s->width,s->height,projection.px,projection.py,projection.nearZ,projection.farZ,0,1};
                            model.color=std::move(color); model.depth=std::move(depth); model.projection();
                        }
                        if (s->vertex==Shader::Actor) model.lighting(rows.c);
                    }
                }
            }
        }
    }
    if (s->weather && frame.color && !frame.lensChecked && !call.indexed)
        s->weather->countSand(s->context.Get(),call,frame.depth.Get());
    if ((s->weather || s->contactAO || !s->hdr || s->menuGeometry || s->menuLighting) &&
        !frame.color && !frame.lensChecked && s->pixel!=Shader::UI) {
        observeScene(*s);
        if (!frame.hasScene) {
            D3D11_VIEWPORT vp{}; UINT count=1; s->context->RSGetViewports(&count,&vp);
            if (count==1 && vp.TopLeftX==0 && vp.TopLeftY==0 && vp.Width==s->width && vp.Height==s->height) {
                ComPtr<ID3D11ShaderResourceView> texture; s->context->PSGetShaderResources(0,1,&texture);
                const auto identity=s->textureIdentity.identify(s->device.Get(),s->context.Get(),texture.Get());
                const auto match=NorthlightMenu::backdropMatch(identity.hash,identity.format,identity.w,identity.h);
                if (match.kind!=NorthlightMenu::Texture::Other && vp.MinDepth==0 && vp.MaxDepth==1) {
                    ComPtr<ID3D11RenderTargetView> color;
                    ComPtr<ID3D11DepthStencilView> depth;
                    s->context->OMGetRenderTargets(1,&color,&depth);
                    auto &proof=frame.backdropProof;
                    if (color && color==frame.backdropModel.color && depth==frame.backdropModel.depth) {
                        if (proof.color!=color || proof.depth!=depth) proof=frame.backdropModel;
                        if (!proof.lit && frame.backdropModel.lit) {
                            proof.light=frame.backdropModel.light; proof.lit=true;
                            std::memcpy(proof.world[16],frame.backdropModel.world[16],3*16);
                        }
                        if (proof.key.empty() && match.scene) {
                            proof.key=std::string("Menu:")+match.scene;
                            proof.mood=match.mood;
                            observeCaptureScene(*s,proof.key.c_str());
                        }
                    }
                }
                if (match.kind==NorthlightMenu::Texture::Snow && s->weather) {
                    s->weather->setBackdrop(true);
                    s->context->OMGetRenderTargets(1,&frame.backdropColor,nullptr);
                }
            }
        }
    }
    // Finish the liquid batch before weather can submit and return from this hook.
    LiquidSurface liquid=LiquidSurface::Unknown;
    if (frame.color && !frame.lensChecked) {
        if (s->pixel==Shader::Water) liquid=LiquidSurface::Water;
        else if (s->water && s->pixel==Shader::Magma && s->vertex==Shader::Magma)
            liquid=s->water->textures.identify(s->device.Get(),s->context.Get());
    }
    if (frame.done && frame.waterDraws && !frame.waterFinished && s->water->material!=liquid && !s->water->submerged())
        finishSurface(s);
    if (s->weather && s->weather->potentialMist && !s->weather->backdrop && !frame.lensChecked &&
        frame.hasScene && frame.camera && s->weather->tracker.state().kind==NorthlightWeather::Kind::Rain && !s->settings.debug) {
        ComPtr<ID3D11DepthStencilView> depth;ComPtr<ID3D11RenderTargetView> color;
        s->context->OMGetRenderTargets(1,&color,&depth);
        if (color && color==frame.color && depth==frame.depth) {
            ComPtr<ID3D11ShaderResourceView> view;s->context->PSGetShaderResources(0,1,&view);
            const auto id=s->textureIdentity.identify(s->device.Get(),s->context.Get(),view.Get());
            if (s->weather->rainMist(id.hash,id.format,id.w,id.h)) {
                ++frame.mistDraws;
                if (!s->weather->reportedMist) {
                    char msg[170];std::snprintf(msg,sizeof msg,"Northlight D3D11 native rain mist suppressed mip=%ux%u hash=%016llx afterWorld=%d",
                        id.w,id.h,static_cast<unsigned long long>(id.hash),int(frame.worldRendered));
                    log::message(log::level::info,msg);s->weather->reportedMist=true;
                }
                return true;
            }
        }
    }
    const bool nativeSnow=s->vertex==Shader::SnowPoint,nativeRain=s->vertex==Shader::RainStreak;
    if (s->weather && nativeSnow && !s->weather->reportedSnowShaderDraw) {
        ComPtr<ID3D11DepthStencilView> depth;ComPtr<ID3D11RenderTargetView> color;
        s->context->OMGetRenderTargets(1,&color,&depth);
        D3D11_PRIMITIVE_TOPOLOGY topology;s->context->IAGetPrimitiveTopology(&topology);char msg[190];
        std::snprintf(msg,sizeof msg,"Northlight D3D11 stock snow shader draw vertices=%u topology=%u scene=%d colorMatch=%d depthMatch=%d ui=%d",
            call.count,unsigned(topology),int(frame.hasScene),int(color && color==frame.color),int(depth && depth==frame.depth),int(frame.lensChecked));
        log::message(log::level::info,msg);s->weather->reportedSnowShaderDraw=true;
    }
    const bool possibleSnow=s->weather && s->weather->potentialStockSnow && frame.camera && frame.hasScene;
    if (s->weather && !frame.lensChecked && (s->weather->bound!=NorthlightWeather::Kind::None || nativeRain || nativeSnow || possibleSnow)) {
        FamilyPass timing(s->contact.costs.get(),CostFamily::ScreenWeather,"Precipitation detection",false);
        observeScene(*s);
        ComPtr<ID3D11DepthStencilView> z;ComPtr<ID3D11RenderTargetView> color;
        s->context->OMGetRenderTargets(1,&color,&z);
        if (frame.color && z==frame.depth && color==frame.color) {
            auto kind=s->weather->bound;
            bool stock=false;
            D3D11_PRIMITIVE_TOPOLOGY topology;s->context->IAGetPrimitiveTopology(&topology);
            const UINT primitives=Weather::primitives(call.count,topology);
            const bool snowArt=nativeSnow || (!nativeRain && possibleSnow && Weather::transparentParticles(s->context.Get()));
            if (kind==NorthlightWeather::Kind::None && (nativeRain || snowArt) && primitives) {
                if (snowArt || topology!=D3D11_PRIMITIVE_TOPOLOGY_POINTLIST) {
                    ComPtr<ID3D11ShaderResourceView> view;s->context->PSGetShaderResources(0,1,&view);
                    const auto id=s->textureIdentity.identify(s->device.Get(),s->context.Get(),view.Get());
                    stock=snowArt?Weather::stockSnowArt(id.hash,id.format,id.w,id.h):Weather::stockRainArt(id.hash,id.format,id.w,id.h);
                    if ((nativeSnow || nativeRain || stock) && !s->weather->reportedStockAtlas[snowArt]) {
                        char msg[170];std::snprintf(msg,sizeof msg,
                            "Northlight D3D11 stock %s material mip=%ux%u format=%08x hash=%016llx matched=%d nativeVS=%d",
                            snowArt?"snow":"rain",id.w,id.h,id.format,static_cast<unsigned long long>(id.hash),int(stock),int(nativeSnow || nativeRain));
                        log::message(log::level::info,msg);s->weather->reportedStockAtlas[snowArt]=true;
                    }
                    if (stock) kind=snowArt?NorthlightWeather::Kind::Snow:NorthlightWeather::Kind::Rain;
                }
            }
            if (!stock || kind==NorthlightWeather::Kind::Snow) s->weather->count(primitives,call.instances,kind);
            if (kind==NorthlightWeather::Kind::Snow && primitives) {
                ++frame.snowDraws;frame.snowPrimitives+=uint64_t(primitives)*call.instances;
                frame.largestSnowPacket=std::max(frame.largestSnowPacket,primitives);
                if (!s->weather->reportedWorldSnow) {
                    char msg[160];std::snprintf(msg,sizeof msg,"Northlight D3D11 native world snow vertices=%u primitives=%u topology=%u stockArt=%d",
                        call.count,primitives,unsigned(topology),int(stock));
                    log::message(log::level::info,msg);s->weather->reportedWorldSnow=true;
                }
                if (s->capture.active && !s->weather->capturedWorldSnow && frame.snowAttempts<32) {
                    std::vector<uint8_t> before,after;
                    s->capture.save(s->device.Get(),s->context.Get(),color.Get(),"world-snow-before.frame",false,&before);
                    call.submitNative(s->context.Get());
                    s->capture.save(s->device.Get(),s->context.Get(),color.Get(),"world-snow.frame",false,&after);
                    D3D11_RENDER_TARGET_VIEW_DESC view{};color->GetDesc(&view);
                    s->weather->capturedWorldSnow=FrameCapture::visibleDifference(before,after,view.Format);
                    ++frame.snowAttempts;return true;
                }
            }
            if (kind==NorthlightWeather::Kind::Rain) {
                if (!s->weather->reportedRainSource) {
                    ComPtr<ID3D11BlendState> blend;s->context->OMGetBlendState(&blend,nullptr,nullptr);
                    D3D11_BLEND_DESC state{};if (blend) blend->GetDesc(&state);
                    const auto &rt=state.RenderTarget[0];char msg[190];
                    std::snprintf(msg,sizeof msg,
                        "Northlight D3D11 rain strip vertices=%u sourceBlend=%u destBlend=%u op=%u sourceAlpha=%u destAlpha=%u afterWorld=%d",
                        call.count,unsigned(rt.SrcBlend),unsigned(rt.DestBlend),unsigned(rt.BlendOp),
                        unsigned(rt.SrcBlendAlpha),unsigned(rt.DestBlendAlpha),int(frame.worldRendered));
                    log::message(log::level::info,msg);s->weather->reportedRainSource=true;
                }
                const bool capture=s->capture.active && !s->weather->capturedNativeRain;
                if (capture) s->capture.save(s->device.Get(),s->context.Get(),color.Get(),"rain-streaks-before.frame");
                D3D11_RENDER_TARGET_BLEND_DESC original{};
                timing.next(CostFamily::ScreenWeather,"Native rain streaks");
                if (s->weather->drawNativeRain(s->device.Get(),s->context.Get(),call,original,kind)) {
                    if (stock) s->weather->count(primitives,call.instances,kind);
                    ++frame.rainDraws;frame.rainVertices+=uint64_t(call.count)*call.instances;
                    if (!s->weather->reportedNativeRain) {
                        char msg[180];std::snprintf(msg,sizeof msg,
                            "Northlight D3D11 native rain streaks vertices=%u sourceBlend=%u destBlend=%u afterWorld=%d stockArt=%d",
                            call.count,unsigned(original.SrcBlend),unsigned(original.DestBlend),int(frame.worldRendered),int(stock));
                        log::message(log::level::info,msg);s->weather->reportedNativeRain=true;
                    }
                    if (capture) {
                        s->capture.save(s->device.Get(),s->context.Get(),color.Get(),"rain-streaks.frame");
                        s->weather->capturedNativeRain=true;
                    }
                    return true;
                }
            }
        }
        else if (!frame.hasScene && s->pixel!=Shader::UI) {
            D3D11_VIEWPORT vp{}; UINT count=1; s->context->RSGetViewports(&count,&vp);
            if (count==1 && vp.TopLeftX==0 && vp.TopLeftY==0 && vp.Width==s->width && vp.Height==s->height) {
                s->weather->setBackdrop(true);
                s->context->OMGetRenderTargets(1,&frame.backdropColor,nullptr);
            }
        }
    }
    auto &backdrop=frame.backdropProof;
    if (!frame.hasScene && !frame.lensChecked && !backdrop.key.empty() && s->particleQueries.empty() && !s->settings.debug) {
        if (s->menuLighting && !backdrop.skySeeded && s->menuLighting->seedSky(s->context.Get(),s->contact,backdrop)) {
            backdrop.skySeeded=true;
            if (!s->reportedBackdropSky) {
                log::message(log::level::info,"Northlight D3D11 native backdrop authored sky");
                s->reportedBackdropSky=true;
            }
        }
        if (backdrop.lit && s->vertex==Shader::Actor && s->pixel!=Shader::UI && s->receiverReplay) {
            ComPtr<ID3D11Buffer> buffer; Rows rows{};
            UINT offset=0,constantCount=0;
            if (s->nativeSlots) {
                ComPtr<ID3D11RenderTargetView> color; ComPtr<ID3D11DepthStencilView> depth;
                s->context->OMGetRenderTargets(1,&color,&depth);
                if (color==backdrop.color && depth==backdrop.depth)
                    s->context->VSGetConstantBuffers1(0,1,&buffer,&offset,&constantCount);
            }
            const unsigned slots=constantCount>=NorthlightEquipmentLights::BankEnd && constantRows(buffer.Get(),offset,constantCount,rows)?s->nativeSlots:0;
            if (s->menuLighting && s->menuLighting->capture(s->device.Get(),s->context.Get(),backdrop,call,
                !backdrop.casterDraws,slots?buffer.Get():nullptr,rows,slots,constantCount,offset))
                ++backdrop.casterDraws;
            if (s->menuGeometry && (s->probeLighting || (s->weather && s->weather->backdrop))) {
                if (!backdrop.geometryStarted) {
                    s->menuGeometry->startFrame(s->context.Get(),backdrop.key.c_str(),GetTickCount64());
                    backdrop.geometryStarted=true;
                }
                const auto *material=s->boundMaterial;
                s->menuGeometry->capture(s->context.Get(),backdrop.color.Get(),backdrop.depth.Get(),call,backdrop.world,
                    material?material->layout.uv[0]:0,!material || (material->layout.active&1),std::clamp(backdrop.camera.farZ,64.f,384.f));
                if (slots) backdrop.observePoints(rows.c[17],slots);
            }
        } else if (s->menuLighting && s->pixel!=Shader::UI)
            s->menuLighting->unprovenReceiver(s->device.Get(),s->context.Get(),backdrop,call,s->receiverReplay);
    }
    if (s->pixel==Shader::UI && frame.backdropColor && !frame.hasScene && !frame.lensChecked) finishBackdrop(*s);
    if (liquid!=LiquidSurface::Unknown) {
        if (s->water) {
            s->water->lastWaterDraw=GetTickCount64();
            const auto &cfg=s->water->settings.Get();
            if (liquid==LiquidSurface::Water && !s->water->submerged() && cfg.enable && cfg.surface)
                s->contact.waterFogRequested=true;
        }
        // Unlike refractive water, lava has no dependency on pre-liquid
        // scene colour. Keep collecting current-frame casters and receivers.
        if (s->water && !frame.done && (liquid==LiquidSurface::Lava || liquid==LiquidSurface::Fel) &&
            frame.camera && frame.hasScene && frame.hasSky && !s->settings.debug && !s->water->submerged() &&
            (!frame.waterDraws || s->water->material==liquid) &&
            canDeferMagma(s->context.Get(),frame.color.Get(),s->contact.targets,!frame.waterDraws,frame.magmaWritesDepth)) {
            FamilyPass timing(s->contact.costs.get(),CostFamily::Tideglass,"Magma capture");
            s->water->material=liquid;
            if (s->water->capture(s->device.Get(),s->context.Get(),s->contact,frame.color.Get(),frame.depth.Get(),
                                  call,!frame.waterDraws)) {
                ++frame.waterDraws;
                return false;
            }
        }
        apply(*s,liquid==LiquidSurface::Water);
        frame.magmaWritesDepth=false;
        if (s->water && frame.worldRendered && frame.camera && frame.hasSky && !s->settings.debug) {
            FamilyPass timing(s->contact.costs.get(),CostFamily::Tideglass,"Liquid capture");
            const bool first=!frame.waterDraws || frame.waterFinished || s->water->material!=liquid;
            s->water->material=liquid;
            if (s->water->capture(s->device.Get(),s->context.Get(),s->contact,frame.color.Get(),frame.depth.Get(),call,first)) {
                frame.waterFinished=false;
                ++frame.waterDraws;
            }
        }
        return false;
    }
    if (s->pixel==Shader::UI && s->vertex==Shader::UI && frame.color && frame.hasScene && !frame.lensChecked) {
        ComPtr<ID3D11Buffer> buffer;UINT first=0,count=0;Rows rows{};
        s->context->VSGetConstantBuffers1(0,1,&buffer,&first,&count);
        if (count>=4 && constantRows(buffer.Get(),first,count,rows) &&
            WorldNames::matches(s->context.Get(),rows.c[3],frame.color.Get(),frame.depth.Get(),s->width,s->height)) {
            if (s->names) s->names->capture(s->device.Get(),s->context.Get(),call,frame.color.Get(),frame.depth.Get());
            return false;
        }
    }
    if (s->pixel==Shader::UI && frame.color && !frame.lensChecked) {
        apply(*s);
        frame.lensChecked=true;
        const bool preserveNames=s->names && s->names->snapshot(s->device.Get(),s->context.Get(),frame.color.Get(),frame.depth.Get());
        const auto weather=s->weather?s->weather->tracker.state():NorthlightWeather::State{};
        if (frame.worldRendered && frame.camera && frame.hasSky && frame.hasScene && s->water && s->water->submerged() &&
            !s->settings.debug && s->water->compose(s->device.Get(),s->context.Get(),s->contact,frame.color.Get(),
                frame.world,frame.sky,true,frame.waterDraws!=0,s->probes?s->probes->sceneFor(frame.scene.map):nullptr,nullptr,weather,
                s->actorGeometry?s->actorGeometry->sceneFor(frame.scene.map):nullptr)) {
            frame.waterFinished=true;
            auto medium=1u<<unsigned(s->water->cameraKind);
            if (!(s->reportedMedium&medium))
                log::message(log::level::info,s->water->cameraKind==WaterHostLiquidWater?
                             "Northlight D3D11 Tideglass underwater":"Northlight D3D11 Tideglass submerged slime");
            s->reportedMedium|=medium;
            constexpr unsigned wmoCache=1u<<8;
            if (!(s->reportedMedium&wmoCache)) {
                const auto *eye=frame.scene.pose;
                const auto archived=s->water->liquids.window.sample(eye[0],eye[1],eye[2],true);
                if (archived.wmo && archived.kind==unsigned(s->water->cameraKind)) {
                    log::message(log::level::info,"Northlight D3D11 Tideglass submerged WMO cache");
                    s->reportedMedium|=wmoCache;
                }
            }
            constexpr unsigned sharedFoam=1u<<9, sceneryMirror=1u<<10, observedAir=1u<<11;
            if (s->water->underwaterFoamApplied && !(s->reportedMedium&sharedFoam)) {
                log::message(log::level::info,"Northlight D3D11 Tideglass shared underwater foam");
                s->reportedMedium|=sharedFoam;
            }
            if (s->water->underwaterMirrorHits && !(s->reportedMedium&sceneryMirror)) {
                char msg[128];
                std::snprintf(msg,sizeof msg,"Northlight D3D11 Tideglass submerged scenery reflection samples=%llu",
                              static_cast<unsigned long long>(s->water->underwaterMirrorHits));
                log::message(log::level::info,msg);
                s->reportedMedium|=sceneryMirror;
            }
            if (s->water->underwaterAirWeight>0 && !(s->reportedMedium&observedAir)) {
                char msg[128];
                std::snprintf(msg,sizeof msg,"Northlight D3D11 Tideglass submerged observed air weight=%.4f",
                              s->water->underwaterAirWeight);
                log::message(log::level::info,msg);
                s->reportedMedium|=observedAir;
            }
        }
        if (s->heatShader && frame.worldRendered && frame.camera && frame.hasScene && !s->settings.debug &&
            s->submersion.scale()>=.9f) drawHeatShimmer(*s);
        if (frame.worldRendered && frame.camera && frame.hasScene && s->weather && s->probes && !s->settings.debug &&
            s->submersion.scale()>=.9f &&
            s->weather->render(s->device.Get(),s->context.Get(),s->contact,frame.color.Get(),frame.world,
                               s->probes->sceneFor(frame.scene.map),frame.scene.map,
                               s->environment && s->environment->resident.map==frame.scene.map?&s->environment->resident.flames:nullptr)) {
            auto kind=1u<<unsigned(s->weather->tracker.state().kind);
            if (!(s->reportedWeather&kind)) {
                char msg[96]; std::snprintf(msg,sizeof msg,"Northlight D3D11 weather lens %s",
                    NorthlightWeather::kindName(s->weather->tracker.state().kind)); log::message(log::level::info,msg);
            }
            s->reportedWeather|=kind;
        }
        gradeWorld(s);
        if (preserveNames) {
            FamilyPass timing(s->contact.costs.get(),CostFamily::Other,"World name restore");
            s->names->finish(s->device.Get(),s->context.Get(),s->contact,frame.color.Get(),frame.depth.Get(),true);
            if (!s->names->reportedVisible && s->names->visibleSamples) {
                char msg[128];std::snprintf(msg,sizeof msg,"Northlight D3D11 protected world names visibleSamples=%llu debug=%u",
                    static_cast<unsigned long long>(s->names->visibleSamples),unsigned(s->names->debug));
                log::message(log::level::info,msg);s->names->reportedVisible=true;
            }
        }
        s->capture.save(s->device.Get(),s->context.Get(),frame.color.Get(),"pre-ui.frame");
    }
    if (s->hdr && s->pixel==Shader::UI) {
        auto *back=reinterpret_cast<ID3D11Resource *>(s->chain->get_current_back_buffer().handle);
        if (s->hdr->hud.draw(s->context.Get(),
                            frame.color?frame.color.Get():frame.backdropColor.Get(),s->hdr->scene(back),call,s->contact.costs.get())) {
            if (!s->reportedHud && frame.worldRendered) {
                s->reportedHud=true;
                log::message(log::level::info,"Northlight D3D11 encoded HDR HUD blend");
            }
            return true;
        }
    }
    const bool grass=s->boundMaterial && s->boundMaterial->kind==4 && !frame.lensChecked;
    if (!frame.done || grass) {
        if ((!frame.color && (s->vertex==Shader::Terrain || s->vertex==Shader::Model || s->vertex==Shader::Actor ||
                             s->receiver!=ReceiverKind::Ordinary)) ||
            (s->vertex==Shader::Terrain && !frame.terrain)) observeWorld(*s);
        else if (s->pixel==Shader::Boundary) apply(*s);
        if (!frame.done && s->vertex==Shader::Terrain && frame.camera && frame.hasScene && !s->settings.debug &&
            s->water && s->water->wantsShore()) {
            FamilyPass timing(s->contact.costs.get(),CostFamily::Tideglass,"Shoreline terrain");
            s->water->shoreline.record(s->device.Get(),s->context.Get(),call,frame.color.Get(),frame.depth.Get(),frame.world);
        }
    }
    if (s->questMarkers && (s->spellGeometry || s->vertex==Shader::Model) && frame.camera && frame.color && frame.depth &&
        frame.hasScene && !s->settings.debug && s->particleQueries.empty()) {
        auto &quest=*s->questMarkers;
        const bool late=frame.done || frame.lensChecked;
        const auto tone=quest.draw(s->device.Get(),s->context.Get(),call,frame.color.Get(),frame.depth.Get(),s->width,s->height,
            frame.rows[3],s->textureIdentity,*s->spellFog,s->boundSpellFog,s->prelitEnabled && !late?&s->prelit:nullptr,s->receiverReplay);
        if (tone) {
            if (late && !(quest.reported&16)) {
                quest.reported|=16;
                log::message(log::level::info,"Northlight D3D11 native quest marker late phase");
            }
            if (!(quest.reported&(1u<<tone))) {
                const char *names[]={"","Northlight D3D11 native quest marker","Northlight D3D11 native quest marker gray body",
                    "Northlight D3D11 native quest marker gray glow"};
                log::message(log::level::info,names[tone]);quest.reported|=1u<<tone;
            }
            return true;
        }
    }
    if (s->particleLights && s->particleQueries.empty() && s->spellGeometry && s->boundSpellFog && frame.camera && frame.hasScene && !frame.lensChecked &&
        !s->settings.debug && (!s->weather || s->weather->bound==NorthlightWeather::Kind::None))
        s->particleLights->capture(s->device.Get(),s->context.Get(),frame.color.Get(),frame.depth.Get(),call,
                                   frame.world,s->projectionSign,frame.scene.map,s->boundSpellFog->code,s->textureIdentity,s->sampledTextures);
    SpellFog::Binding spell;
    bool directHdr=false;
    const bool medium=frame.fogField && s->environment && s->environment->fogMap==frame.fogField &&
                      s->environment->resident.fog && frame.hasSky;
    const bool hdrTransfer=s->hdr && s->spellFog && s->spellFog->hasHdr && s->particleQueries.empty();
    if (s->boundSpellFog && s->spellGeometry && frame.camera && (medium || hdrTransfer) && frame.hasScene &&
        !frame.lensChecked && !s->settings.debug && call.count && call.instances==1 &&
        (!s->weather || s->weather->bound==NorthlightWeather::Kind::None)) {
        auto &fog=*s->spellFog;
        D3D11_RENDER_TARGET_BLEND_DESC blend{};
        auto mode=fog.admission(s->context.Get(),frame.color.Get(),frame.depth.Get(),frame.rows[3],hdrTransfer?&blend:nullptr);
        if (!medium) mode=0;
        const bool early=mode && !frame.done && SpellPhase::currentEarlyDraw() &&
            fog.pixel(s->device.Get(),*s->boundSpellFog);
        if (early) apply(*s);
        if (mode && frame.worldRendered && s->contact.fogRendered && !fog.sampled) {
            const auto &region=s->environment->resident;
            fog.sample(*region.fog,frame.world,frame.scene.pose,frame.sky.ambient,frame.fogBanks,
                       fog.hasOpacity && region.noise?region.noise->voxels.data():nullptr,
                       frame.authoredFog.valid?&frame.authoredFog:nullptr);
        }
        // The translated program already has native cutouts, blend and
        // coverage. Transfer proven emitters here in one draw without copying
        // two full-size colour buffers or inferring alpha from the result.
        unsigned source=0;
        if (hdrTransfer && blend.BlendEnable) {
            source=1;
            const bool over=blend.DestBlend==D3D11_BLEND_INV_SRC_ALPHA;
            const bool add=blend.DestBlend==D3D11_BLEND_ONE;
            if ((over || add) && ((add && s->boundHdrEmissive) ||
                s->textureIdentity.glow(s->device.Get(),s->context.Get(),s->sampledTextures)))
                source=over && blend.SrcBlend==D3D11_BLEND_ONE?3:2;
        }
        const unsigned attenuate=frame.worldRendered && s->contact.fogRendered && fog.active?mode:0;
        if ((attenuate || source) && fog.bind(s->device.Get(),s->context.Get(),*s->boundSpellFog,attenuate,spell,source)) {
            directHdr=source!=0;
        }
        if (spell.context && attenuate) {
            if (!fog.reported) {
                log::message(log::level::info,"Northlight D3D11 native SpellFog draw");
                fog.reported=true;
            }
            if (early && !fog.reportedEarly) {
                log::message(log::level::info,"Northlight D3D11 SpellFog early transparent phase");
                fog.reportedEarly=true;
            }
            if (fog.bankContribution && !fog.reportedBanks) {
                log::message(log::level::info,"Northlight D3D11 SpellFog ground bank contribution");
                fog.reportedBanks=true;
            }
        }
    }
    const auto opacity=[&]()->ID3D11PixelShader * {
        if (!s->spellGeometry || !s->boundSpellFog || !s->spellFog || !s->spellFog->hasOpacity) return nullptr;
        return s->spellFog->pixel(s->device.Get(),*s->boundSpellFog);
    };
    HdrVertexBinding hdrVertex;
    if (s->boundHdrEmissive) hdrVertex.bind(s,s->boundHdrEmissive,true);
    if (directHdr) {
        FamilyPass timing(s->contact.costs.get(),CostFamily::Hdr,"World material transfer");
        call.submit(s->context.Get());
        return true;
    }
    bool nativeSquaredDraw=false;
    if (s->hdr && frame.hasScene && !frame.lensChecked && !s->settings.debug && s->particleQueries.empty() &&
        call.count && call.instances && s->hdr->emission.draw(s->device.Get(),s->context.Get(),s->contact,frame.color.Get(),frame.depth.Get(),s->textureIdentity,s->sampledTextures,call,
                             opacity,&nativeSquaredDraw)) {
        if (!s->reportedHdrEmission) log::message(log::level::info,"Northlight D3D11 HDR world emission");
        if (nativeSquaredDraw && !s->reportedHdrSquaredEmission) {
            log::message(log::level::info,"Northlight D3D11 HDR native squared-alpha emission");
            s->reportedHdrSquaredEmission=true;
        }
        s->reportedHdrEmission=true;
        return true;
    }
    if (spell.context) {
        FamilyPass timing(s->contact.costs.get(),CostFamily::Fog,"Spell fog");
        call.submit(s->context.Get()); return true;
    }
    if (frame.hasScene && !frame.lensChecked && !s->settings.debug &&
        s->nativeBlob.draw(s->device.Get(),s->context.Get(),call,frame.color.Get(),frame.depth.Get(),s->actors && s->shadowStrength>0)) {
        if (!s->nativeBlob.reported) {
            const auto strength=s->nativeBlob.level(s->actors && s->shadowStrength>0);
            char msg[120];std::snprintf(msg,sizeof msg,"Northlight D3D11 native round ground shadow control mode=%s strength=%u",
                                        strength?"attenuated":"disabled",strength);
            log::message(log::level::info,msg);
            s->nativeBlob.reported=true;
        }
        return true;
    }
    if (frame.done && !grass) return false;
    bool actorOpaque=false;
    const bool grassCaster=s->grassShadows && s->vertex==Shader::Grass && s->pixel==Shader::Grass;
    if (!frame.done && frame.camera && frame.hasScene && !s->settings.debug && (s->vertex==Shader::Actor || grassCaster)) {
        FamilyPass timing(s->contact.costs.get(),CostFamily::Shadows,"Actor and grass casters");
        ActorDrawState state{s->context.Get(),frame.color.Get(),frame.depth.Get(),frame.world,grassCaster};
        if (s->actorGeometry && !grassCaster) {
            FamilyPass geometryTiming(s->contact.costs.get(),CostFamily::Gi,"Moving probe geometry");
            const auto *material=s->boundMaterial;
            s->actorGeometry->capture(state,call,material?material->layout.uv[0]:0,!material || (material->layout.active&1));
        }
        ActorCasters::Batch batch(state);
        if (s->actors && frame.hasSky && (s->shadowStrength>0 || frame.pointPicks.count) &&
            s->actors->capture(batch,call,frame.scene.map,
                frame.shadowDirection,frame.pointLights.data(),frame.pointPicks,!frame.actorDraws,frame.scene.pose,&frame.fogLighting,
                !frame.actorDraws && s->shadows?s->shadows->lampScene(frame.scene.map):nullptr)) {
            ++frame.actorDraws;
            if (grassCaster) {
                if (s->shadowStrength>0) frame.grassDirectionalDraws+=1+unsigned(s->actors->fineActive);
                frame.grassPointDraws+=(s->actors->batchCubes.count+ActorCasters::GroupSize-1)/ActorCasters::GroupSize;
            }
            if (frame.dualSurface) for (unsigned body=0;body<2;++body) {
                const auto *direction=frame.world[206+body];
                if (!std::memcmp(direction,frame.shadowDirection,3*sizeof(float))) continue;
                if (!s->attemptedTwilightActors[body]) {
                    s->attemptedTwilightActors[body]=true;
                    auto casters=std::make_unique<ActorCasters>();
                    casters->radius=s->actors->radius;
                    if (casters->init(s->device.Get(),s->actors->fineProject.Get()!=nullptr,false)) s->twilightActors[body]=std::move(casters);
                }
                if (auto *casters=s->twilightActors[body].get(); casters &&
                    casters->capture(batch,call,frame.scene.map,
                        direction,nullptr,{},!frame.twilightActorDraws[body],frame.scene.pose,nullptr,nullptr,false)) ++frame.twilightActorDraws[body];
            }
        }
        // The stream-output and shadow draws restore the native state.
        // Reuse a successful proof until the material submission changes it.
        actorOpaque=!grassCaster && state.checked && state.accepted;
    }
    struct ReceiverSubmission {Device *owner;int level;};
    ReceiverSubmission receiver{s,-1};
    DrawCall finalCall=call;
    if (s->boundMaterial && !s->boundMaterial->receiverCode.empty() && !frame.done && frame.color && frame.depth &&
        frame.camera && frame.hasScene && !s->settings.debug && (s->shadowStrength>0 || s->probeLighting || frame.world[52][0]>0)) {
        finalCall.normalOwner=s;
        finalCall.normalDraw=[](void *data,ID3D11DeviceContext *ctx,const DrawCall &draw) {
            auto &state=*static_cast<Device *>(data);
            FamilyPass timing(state.contact.costs.get(),CostFamily::Materials,"Receiver normals");
            ID3D11VertexShader *vs=nullptr;
            ID3D11PixelShader *ps=nullptr;
            if (!draw.materialNormal) {
                auto *vertex=state.boundReceiverVertex;
                auto &pixel=*state.boundMaterial;
                if (!vertex) return false;
                auto *dev=state.device.Get();
                if (!vertex->shader && FAILED(dev->CreateVertexShader(vertex->code.data(),vertex->code.size(),nullptr,&vertex->shader))) return false;
                if (!pixel.receiverShader && FAILED(dev->CreatePixelShader(pixel.receiverCode.data(),pixel.receiverCode.size(),nullptr,&pixel.receiverShader))) return false;
                vs=vertex->shader.Get();ps=pixel.receiverShader.Get();
            }
            return state.receiverNormals.draw(state.device.Get(),ctx,draw,state.frame.color.Get(),state.frame.depth.Get(),state.frame.world,vs,ps);
        };
    }
    if (s->prelitEnabled && !s->prelit.invalid && !frame.done && frame.color && frame.depth && frame.hasScene && !s->settings.debug &&
        (s->prelit.active || s->receiver!=ReceiverKind::Ordinary)) {
        if (s->receiver==ReceiverKind::BakedWmo) receiver.level=NorthlightUnlitReceiver::RoomSharedTint;
        if (s->receiver==ReceiverKind::Emissive) receiver.level=0;
        if ((s->receiver==ReceiverKind::RigidRoom || s->receiver==ReceiverKind::PosedRoom ||
             s->receiver==ReceiverKind::LitWmo) && frame.hasSky) {
            ComPtr<ID3D11Buffer> buffer;UINT first=0,count=0;Rows rows{};
            s->context->VSGetConstantBuffers1(0,1,&buffer,&first,&count);
            if (count>=12 && constantRows(buffer.Get(),first,count,rows)) {
                float ambient[3],direct[3];
                NorthlightWmoContext::rgb(frame.sky.packedAmbient,ambient);NorthlightWmoContext::rgb(frame.sky.packedDirect,direct);
                if (s->receiver==ReceiverKind::LitWmo) {
                    if (NorthlightUnlitReceiver::lightingOverride(rows.c[10],ambient,direct))
                        receiver.level=NorthlightUnlitReceiver::authoredLevel(true);
                } else {
                    receiver.level=NorthlightUnlitReceiver::modelRoomReceiver(rows.c[10],ambient,direct,false,
                        s->receiver==ReceiverKind::PosedRoom,s->rigidPrelit,&s->outdoorLightHistory,
                        count>=13?rows.c[12]:nullptr,frame.camera?frame.world[3]:nullptr,frame.sky.lightDirection);
                }
            }
        }
        if (receiver.level>=0 || s->prelit.active) {
            finalCall.observer=&receiver;
            finalCall.observe=[](void *data,ID3D11DeviceContext *ctx,const DrawCall &draw) {
                auto &record=*static_cast<ReceiverSubmission *>(data);auto &s=*record.owner;
                FamilyPass timing(s.contact.costs.get(),CostFamily::Materials,"Prelit receiver capture");
                s.prelit.observe(s.device.Get(),ctx,draw,s.frame.color.Get(),s.frame.depth.Get(),record.level>=0,s.receiverReplay,
                    record.level>=0?unsigned(record.level):0,false,s.receiver);
            };
        }
    }
    ComPtr<ID3D11Buffer> nativeRestore;
    UINT nativeFirst=0,nativeCount=0;
    if (s->equipmentLights && s->nativeSlots && frame.camera && frame.hasScene && !frame.done && !s->settings.debug) {
        FamilyPass timing(s->contact.costs.get(),CostFamily::Lights,"Native lamp bindings",false);
        ComPtr<ID3D11DepthStencilView> depth; ComPtr<ID3D11Buffer> buffer;
        Rows values{};
        s->context->OMGetRenderTargets(0,nullptr,&depth);
        s->context->VSGetConstantBuffers1(0,1,&buffer,&nativeFirst,&nativeCount);
        if (depth==frame.depth && nativeCount>=NorthlightEquipmentLights::BankEnd && constantRows(buffer.Get(),nativeFirst,nativeCount,values)) {
            static const std::vector<NorthlightLocalLights::Light> empty;
            const auto &fixed=s->environment && s->environment->resident.map==frame.scene.map?s->environment->resident.lamps:empty;
            s->nativeLights.observe(values,s->nativeSlots,frame.world,fixed);
            nativeRestore=s->nativeLights.bind(s->device.Get(),s->context.Get(),buffer.Get(),values,s->nativeSlots,
                frame.world,frame.pointLights.data(),unsigned(frame.world[52][0]),nativeCount,NativeLighting::Source::Tracked,nativeFirst);
        }
    }
    auto *normalRestore=s->boundReceiverVertex;
    if (!frame.done && !hdrVertex.original) {
        hdrVertex.bind(s,s->boundHdrVertex?s->boundHdrVertex:s->boundHdrEmissive,false,actorOpaque);
        // Keep the native HDR colour if this VS has no combined derivative.
        if (hdrVertex.original) s->boundReceiverVertex=s->boundHdrNormal;
    }
    bool materialDrawn=false;
    const bool suppressTerrain=s->hideTerrainShadows && frame.hasScene && s->vertex==Shader::Terrain &&
        s->boundMaterial && !s->boundMaterial->neutral.stock.empty();
    if (s->boundMaterial && frame.camera && (frame.hasSky || suppressTerrain) && (!frame.done || grass) && !s->settings.debug) {
        FamilyPass timing(s->contact.costs.get(),CostFamily::Materials,"Material replacement");
        ComPtr<ID3D11RenderTargetView> color;ComPtr<ID3D11DepthStencilView> depth;
        const auto before=s->materials->seen;
        s->context->OMGetRenderTargets(1,&color,&depth);
        if (color==frame.color && depth==frame.depth && s->materials->draw(s->device.Get(),s->context.Get(),s->contact,
            *s->boundMaterial,finalCall,frame.world,frame.sky,frame.treeLight,suppressTerrain,frame.hasSky)) {
            ++frame.materialDraws;materialDrawn=true;
            if (suppressTerrain && !s->materials->reportedTerrainShadow) {
                log::message(log::level::info,"Northlight D3D11 native terrain shadow suppressed");
                s->materials->reportedTerrainShadow=true;
            }
            auto &materials=*s->materials;
            if (materials.generated && !materials.reportedHeightProfile) {
                char msg[132];
                std::snprintf(msg,sizeof msg,"Northlight D3D11 material height polarity=%u details=%u balance=%u filter=%u",
                              materials.heightPolarity,materials.heightDetails,materials.heightBalance,unsigned(materials.normalFilter));
                log::message(log::level::info,msg);materials.reportedHeightProfile=true;
            }
            const auto added=s->materials->seen&~before;
            if (added&Materials::Layered) log::message(log::level::info,"Northlight D3D11 multi-layer materials active");
            if (added&Materials::Grass) log::message(log::level::info,"Northlight D3D11 vegetation materials active");
            if (added&Materials::Tessellated) log::message(log::level::info,"Northlight D3D11 tessellated displacement active");
            if (added&Materials::Canopy) log::message(log::level::info,"Northlight D3D11 native tree canopy lighting active");
        }
    }
    const bool handled=materialDrawn || hdrVertex.original || nativeRestore || finalCall.observe || (finalCall.normalDraw && s->boundReceiverVertex);
    if (!materialDrawn && handled) finalCall.submit(s->context.Get());
    s->boundReceiverVertex=normalRestore;
    if (nativeRestore) {
        s->context->VSSetConstantBuffers1(0,1,nativeRestore.GetAddressOf(),&nativeFirst,&nativeCount);
        if (!s->nativeReports++) log::message(log::level::info,"Northlight D3D11 native local-light ownership active");
    }
    return handled;
}
bool draw(api::command_list *cmd,uint32_t n,uint32_t instances,uint32_t first,uint32_t start) {
    return beforeDraw(cmd,{n,instances,first,start,0,false});
}
bool indexed(api::command_list *cmd,uint32_t n,uint32_t instances,uint32_t first,int32_t base,uint32_t start) {
    return beforeDraw(cmd,{n,instances,first,start,base,true});
}
Device *particleQueryDevice(api::command_list *cmd) {
    if (cmd->get_device()->get_api()!=api::device_api::d3d11 ||
        reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return nullptr;
    return cmd->get_device()->get_private_data<Device>();
}
bool beginParticleQuery(api::command_list *cmd,api::query_heap heap,api::query_type,uint32_t index) {
    if (auto *s=particleQueryDevice(cmd)) {
        const auto key=std::make_pair(heap.handle,index);
        if (std::find(s->particleQueries.begin(),s->particleQueries.end(),key)==s->particleQueries.end()) s->particleQueries.push_back(key);
    }
    return false;
}
bool endParticleQuery(api::command_list *cmd,api::query_heap heap,api::query_type,uint32_t index) {
    if (auto *s=particleQueryDevice(cmd)) {
        const auto key=std::make_pair(heap.handle,index);
        auto &q=s->particleQueries;
        q.erase(std::remove(q.begin(),q.end(),key),q.end());
    }
    return false;
}
void destroyParticleQuery(api::device *dev,api::query_heap heap) {
    if (dev->get_api()!=api::device_api::d3d11) return;
    if (auto *s=dev->get_private_data<Device>()) {
        auto &q=s->particleQueries;
        q.erase(std::remove_if(q.begin(),q.end(),[&](const auto &key){return key.first==heap.handle;}),q.end());
    }
}
void present(api::command_queue *,api::swapchain *chain,const api::rect *,const api::rect *,uint32_t,const api::rect *) {
    auto *s=chain->get_device()->get_private_data<Device>();
    if (s && s->chain==chain) {
        if (NorthlightBenchmark::enabled()) NorthlightBenchmark::trace().present(s);
        if (s->hdr && s->ready)
            s->hdr->flip.remember(s->context.Get(),reinterpret_cast<ID3D11Resource *>(chain->get_current_back_buffer().handle));
        if(s->device)s->shaderWarmup.advance(s->device.Get());
        if (s->capture.active && s->weather && s->frame.snowDraws) {
            char msg[180];std::snprintf(msg,sizeof msg,
                "Northlight D3D11 captured native snow packets=%u primitives=%llu largestPacket=%u attempts=%u visible=%d",
                s->frame.snowDraws,static_cast<unsigned long long>(s->frame.snowPrimitives),
                s->frame.largestSnowPacket,s->frame.snowAttempts,int(s->weather->capturedWorldSnow));
            log::message(log::level::info,msg);
        }
        if (s->capture.active && s->weather && (s->frame.rainDraws || s->frame.mistDraws)) {
            char msg[200];std::snprintf(msg,sizeof msg,
                "Northlight D3D11 captured native rain packets=%u vertices=%llu mistDraws=%u intensity=%.3f",
                s->frame.rainDraws,static_cast<unsigned long long>(s->frame.rainVertices),
                s->frame.mistDraws,s->weather->tracker.state().intensity);
            log::message(log::level::info,msg);
        }
        if (s->actorGeometry) s->actorGeometry->finish(s->context.Get());
        if (s->menuGeometry) s->menuGeometry->finish(s->context.Get());
        if (s->particleLights) s->particleLights->finish(s->context.Get());
        if ((s->hdr && s->ready) || s->capture.active || s->capture.menu) {
            auto *back=reinterpret_cast<ID3D11Resource *>(chain->get_current_back_buffer().handle);
            ComPtr<ID3D11RenderTargetView> view;
            if (back && SUCCEEDED(s->device->CreateRenderTargetView(back,nullptr,&view))) {
                if (s->capture.menu)
                    s->capture.save(s->device.Get(),s->context.Get(),view.Get(),"menu-scene.frame",true);
                if (s->hdr && s->ready) {
                    // With the HUD hidden the first-UI boundary never fires.
                    if (!s->frame.lensChecked) gradeWorld(s);
                    s->hdr->process(s->device.Get(),s->context.Get(),s->contact,view.Get(),false);
                }
                if (s->capture.menu)
                    s->capture.save(s->device.Get(),s->context.Get(),view.Get(),"menu-present.frame",true);
                s->capture.save(s->device.Get(),s->context.Get(),view.Get(),"present.frame");
            }
        }
        auto &costs=s->contact.costs;
        auto &monitor=NorthlightPerformance::store();
        const auto owner=reinterpret_cast<uintptr_t>(chain);
        if (s->overlay && s->context && s->device && monitor.wanted(owner)) {
            if (costs) {
                NorthlightPerformance::Frame sample;
                const auto tick=std::chrono::steady_clock::now().time_since_epoch();
                const auto window=static_cast<HWND>(chain->get_hwnd());
                const bool eligible=window && GetForegroundWindow()==window && !IsIconic(window) && !s->capture.active;
                sample.sceneWidth=s->frame.worldRendered?s->contact.targets.w:s->width;
                sample.sceneHeight=s->frame.worldRendered?s->contact.targets.h:s->height;
                costs->present(sample,eligible);
                monitor.publish(owner,std::chrono::duration_cast<std::chrono::nanoseconds>(tick).count(),1000000000,eligible,sample);
            } else {
                costs=std::make_unique<FamilyProfile>(s->device.Get(),s->context.Get(),!s->fogProfile && !s->colorChainTimer);
            }
        } else costs.reset();
        s->capture.advance();
        if (s->weather) s->weather->frame();
        if (s->planets) s->planets->glare.beginFrame();
        if (s->skyEmission) s->skyEmission->angular.nextFrame();
        if (s->spellFog) s->spellFog->frame();
        if (s->materials) s->materials->generated=0;
        s->prelit.frame();
        if (s->names) s->names->labels.frame();
        s->receiverNormals.frame();
        if (s->water) s->water->shoreline.frame();
        s->contact.targets.fogHistory.endFrame();
        if (!s->frame.checkedScene) s->outdoorLightHistory={};
        s->frame={};
        if (s->overlay) s->overlay->endFrame();
        if (s->overlay && s->overlay->reload) {
            auto panel=std::move(s->overlay);
            panel->reload=false;
            // Keep the extended-range target alive if the game caches its OM
            // binding over a settings reload without a ResizeBuffers call.
            Texture canvas;
            if (s->hdr) canvas=s->hdr->canvas;
            endSwapchain(chain,false);
            loadSwapchain(chain,panel.get());
            if (canvas.rtv && s->hdr && s->hdr->hdr10()) s->hdr->canvas=std::move(canvas);
            s->overlay=std::move(panel);
        }
    }
}
void finishPresent(api::command_queue *,api::swapchain *chain) {
    auto *s=chain->get_device()->get_private_data<Device>();
    if (s && s->chain==chain && s->hdr && s->ready)
        s->hdr->flip.restore(s->context.Get(),reinterpret_cast<ID3D11Resource *>(chain->get_current_back_buffer().handle));
}
bool resolve(api::command_list *cmd,api::resource source,uint32_t sub,const api::subresource_box *box,api::resource dest,
             uint32_t destSub,uint32_t x,uint32_t y,uint32_t z,api::format format) {
    // The client keeps its original swap-chain format in its ResolveSubresource call.
    // Its actual MSAA render target inherits the promoted back buffer's FP16 format.
    auto *s=cmd->get_device()->get_private_data<Device>();
    if (!s || !s->hdr || !s->chain || box || x || y || z || sub || destSub ||
        (!s->hdr->hdr10() && format==api::format::r16g16b16a16_float) ||
        dest!=s->chain->get_current_back_buffer()) return false;
    const auto desc=cmd->get_device()->get_resource_desc(source);
    if (desc.type!=api::resource_type::texture_2d || desc.texture.samples<=1 || desc.texture.format!=api::format::r16g16b16a16_float) return false;
    reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->ResolveSubresource(s->hdr->scene(reinterpret_cast<ID3D11Resource *>(dest.handle)),0,
        reinterpret_cast<ID3D11Resource *>(source.handle),0,DXGI_FORMAT_R16G16B16A16_FLOAT);
    return true;
}
}

extern "C" __declspec(dllexport) const char *NAME="Northlight D3D11";
extern "C" __declspec(dllexport) const char *DESCRIPTION="Northlight world lighting for WowClient64.";
BOOL WINAPI DllMain(HINSTANCE dll,DWORD reason,LPVOID) {
    if (reason==DLL_PROCESS_ATTACH) {
        waterClientThread=NorthlightTideglassX64::currentThreadBlock();
        if (!register_addon(dll)) return FALSE;
        register_overlay("Northlight",settingsOverlay);
        register_event<addon_event::reshade_open_overlay>(overlayVisibility);
        register_event<addon_event::reshade_overlay>(runtimeOverlay);
        register_event<addon_event::init_device>(onDevice);
        register_event<addon_event::create_swapchain>(createChain);
        register_event<addon_event::create_resource>(promoteHdrSamples);
        register_event<addon_event::create_resource_view>(promoteHdrView);
        register_event<addon_event::bind_render_targets_and_depth_stencil>(bindHdrTarget);
        register_event<addon_event::resolve_texture_region>(resolve);
        register_event<addon_event::destroy_device>(endDevice);
        register_event<addon_event::init_swapchain>(onSwapchain);
        register_event<addon_event::destroy_swapchain>(endSwapchain);
        register_event<addon_event::init_pipeline>(pipeline);
        register_event<addon_event::init_resource>(textureCreated);
        register_event<addon_event::init_resource_view>(viewCreated);
        register_event<addon_event::unmap_texture_region>(invalidateMaterial);
        register_event<addon_event::copy_resource>(copyResource);
        register_event<addon_event::copy_texture_region>(copyTexture);
        register_event<addon_event::clear_render_target_view>(clearTarget);
        register_event<addon_event::clear_depth_stencil_view>(clearReceiverDepth);
        register_event<addon_event::update_texture_region>(updateTexture);
        register_event<addon_event::push_descriptors>(textures);
        register_event<addon_event::bind_pipeline>(bind);
        register_event<addon_event::bind_viewports>(viewports);
        register_event<addon_event::update_buffer_region>(update);
        register_event<addon_event::map_buffer_region>(mapConstants);
        register_event<addon_event::unmap_buffer_region>(unmapConstants);
        register_event<addon_event::draw>(draw);
        register_event<addon_event::draw_indexed>(indexed);
        register_event<addon_event::begin_query>(beginParticleQuery);
        register_event<addon_event::end_query>(endParticleQuery);
        register_event<addon_event::destroy_query_heap>(destroyParticleQuery);
        register_event<addon_event::present>(present);
        register_event<addon_event::finish_present>(finishPresent);
    } else if (reason==DLL_PROCESS_DETACH) unregister_addon(dll);
    return TRUE;
}
