#define ImTextureID ImU64
#include <imgui.h>
#include <reshade.hpp>
#include "d3d11_contact.h"
#include "d3d11_appearance.h"
#include "d3d11_shadows.h"
#include "../vklayer/vklayer_logic.h"
#include "../sky/horizon_haze.h"
#include "../sky/night_floor.h"
#include "../world/world_context_x64_image.h"
#include "../world/world_camera_decode.h"
#include "../world/sky_lighting_decode.h"
#include "d3d11_probes.h"
#include "d3d11_environment.h"
#include "d3d11_actor.h"
#include "d3d11_prelit.h"
#include "d3d11_actor_geometry.h"
#include "d3d11_water.h"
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
#include "d3d11_menu_weather_catalog.h"

using namespace reshade;
using namespace nl11;
namespace {
enum class Shader { Other, Terrain, Model, Actor, Water, Boundary, UI, Magma, RainSplash };
constexpr GUID shaderClass={0xd24334b2,0xec6f,0x4432,{0xa2,0x5c,0x52,0xc3,0x89,0xe3,0xce,0x71}};
constexpr GUID bufferRows={0x1afca730,0xb081,0x44e7,{0xac,0x77,0xeb,0x2d,0x58,0xb5,0xa0,0x4e}};
constexpr GUID weatherTexture={0xb62eb79b,0x26cf,0x4ba7,{0xab,0x3c,0xf5,0x46,0xca,0xca,0x0f,0x18}};
constexpr GUID shaderFingerprint={0x8bc98e5d,0xaa7b,0x42c8,{0xb7,0x94,0x3f,0xdd,0x81,0xcf,0x96,0x64}};
constexpr GUID shaderLights={0xc7579096,0xba56,0x4efa,{0x98,0xe4,0x91,0x28,0x8a,0x12,0xa6,0x44}};
constexpr GUID receiverShader={0x49ccc441,0x18b6,0x4064,{0x91,0xf5,0xa2,0xdb,0x20,0xad,0x61,0xfc}};
constexpr GUID receiverPixel={0x70cd4643,0x4a2c,0x49fa,{0x91,0xdd,0xc3,0x0b,0x50,0x71,0xe7,0x94}};
struct Rows { float c[31][4]; };
struct Frame {
    ComPtr<ID3D11RenderTargetView> backdropColor;
    ComPtr<ID3D11RenderTargetView> backdropProof,backdropModel;
    ComPtr<ID3D11DepthStencilView> backdropDepth;
    NorthlightEffectRegisters::Screen backdropCamera{};
    ComPtr<ID3D11RenderTargetView> color;
    ComPtr<ID3D11DepthStencilView> depth;
    float rows[256][4]{},world[256][4]{};
    float gradeWeights[4]{};
    float treeLight[3][4]{};
    LampConstants lamps;
    std::array<NorthlightLocalLights::Light,128> pointLights{};
    NorthlightPointShadow::Picks pointPicks;
    unsigned actorDraws=0,waterDraws=0,materialDraws=0;
    bool worldRendered=false,waterFinished=false,lensChecked=false;
    ComPtr<ID3D11ShaderResourceView> fogField;
    NorthlightFogClouds::Frame fogBanks;
    NorthlightForever::Frame authoredFog;
    bool done=false,terrain=false,camera=false,graded=false,checkedScene=false,hasScene=false,hasSky=false;
    NorthlightX64World::Scene scene;
    NorthlightWmoContext::Lighting sky;
};
struct __declspec(uuid("4f69c4e8-a53e-4e31-b66c-fb59bc3893eb")) Device {
    Contact contact;
    PrelitReceivers prelit;
    ReceiverKind receiver=ReceiverKind::Ordinary;
    bool prelitEnabled=false,rigidPrelit=false,receiverReplay=false,reportedPrelit=false;
    CloudLayer clouds;
    FrameCapture capture;
    Frame frame;
    api::swapchain *chain=nullptr;
    UINT width=0,height=0,frames=0;
    bool reportedTerrain=false,reportedRows=false,reportedBuffer=false;
    bool ready=false,enabled=false,contactAO=false;
    nlvk::AoSettings settings;
    NorthlightHorizonHaze::Settings haze;
    NorthlightHorizonHaze::State atmosphere;
    std::unique_ptr<Appearance> appearance;
    std::unique_ptr<StaticShadows> shadows;
    std::unique_ptr<ActorCasters> actors;
    std::unique_ptr<ActorGeometry> actorGeometry;
    bool dynamicProbes=false,reportedMovingGI=false;
    std::unique_ptr<Water> water;
    std::unique_ptr<Sky> sky;
    std::unique_ptr<Planets> planets;
    std::unique_ptr<SkyEmission> skyEmission;
    SkyEmission textureIdentity;
    std::unique_ptr<Hdr> hdr;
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
    NativeBlobShadow nativeBlob;
    bool hideTerrainShadows=false;
    std::unique_ptr<Weather> weather;
    bool probeLighting=false;
    std::unique_ptr<Probes> probes;
    std::unique_ptr<Environment> environment;
    bool reportedGI=false,reportedWater=false,reportedBanks=false,reportedMirror=false,reportedRings=false,reportedHud=false,reportedBackdrop=false;
    bool reportedHdrEmission=false,reportedHdrSquaredEmission=false;
    bool reportedAuthoredFog=false;
    bool reportedBackdropContact=false;
    ULONGLONG startedAt=GetTickCount64();
    unsigned pointLimit=0,reportedPoints=0,reportedWeather=0,reportedMedium=0;
    float pointDistance=48;
    float shadowStrength=0;
    float projectionSign=0;
    bool worldFog=true;
    bool godrays=true;
    unsigned nightBrightness=50;
    Shader vertex=Shader::Other,pixel=Shader::Other;
    ComPtr<ID3D11Device1> device;
    ComPtr<ID3D11DeviceContext1> context;
};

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
    desc.back_buffer.texture.format=api::format::r16g16b16a16_float;
    desc.back_buffer_count=std::max(desc.back_buffer_count,2u);
    desc.present_mode=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.color_space=api::color_space::scrgb;
    return true;
}
void onSwapchain(api::swapchain *chain,bool) {
    auto *s=chain->get_device()->get_private_data<Device>();
    wchar_t name[64]{};
    GetClassNameW(static_cast<HWND>(chain->get_hwnd()),name,64);
    if (!s || wcscmp(name,L"GxWindowClassD3d11") || s->chain) return;
    s->chain=chain;
    s->capture.init();
    auto desc=chain->get_device()->get_resource_desc(chain->get_back_buffer(0));
    s->width=desc.texture.width; s->height=desc.texture.height;
    auto *d=reinterpret_cast<ID3D11Device *>(chain->get_device()->get_native());
    if (FAILED(d->QueryInterface(IID_PPV_ARGS(&s->device)))) return;
    s->device->GetImmediateContext1(&s->context);
    s->nativeLights.init(d);
    wchar_t exe[32768];
    auto length=GetModuleFileNameW(nullptr,exe,32768);
    if (!length || length==32768) return;
    auto root=std::filesystem::path(exe).parent_path();
    if (GetPrivateProfileIntW(L"Renderer",L"SettingsOverlay",1,(root/L"northlight-renderer.ini").c_str()))
        s->overlay=std::make_unique<SettingsOverlay>(root);
    if (desc.texture.format==api::format::r16g16b16a16_float) {
        auto hdr=std::make_unique<Hdr>(); hdr->load(root); advancedOutput(static_cast<HWND>(chain->get_hwnd()),hdr->peak);
        if (hdr->init(d)) {
            s->hdr=std::move(hdr);
            s->textureIdentity.catalog.read(root/"northlight-emission.bin");
            ComPtr<IDXGISwapChain3> dxgi; UINT support=0;
            auto *native=reinterpret_cast<IDXGISwapChain *>(chain->get_native());
            const auto space=DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
            if (SUCCEEDED(native->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->CheckColorSpaceSupport(space,&support)) &&
                (support&DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) && SUCCEEDED(dxgi->SetColorSpace1(space)))
                log::message(log::level::info,"Northlight D3D11 FP16 scRGB presentation active");
            else log::message(log::level::error,"Northlight D3D11 FP16 output could not confirm the requested DXGI color space");
        } else log::message(log::level::error,"Northlight D3D11 HDR shader initialization failed");
    }
    const auto ini=root/L"northlight-quality.ini";
    std::istringstream qualityFile;
    try { qualityFile.str(NorthlightSettings::Document(NorthlightSettings::readImage(ini).raw).text()); }
    catch (const std::exception &e) { log::message(log::level::warning,e.what()); }
    std::vector<std::string> settingIssues;
    const auto appearanceQuality=NorthlightQuality::load(&qualityFile,nullptr,settingIssues);
    s->nightBrightness=appearanceQuality.nightBrightness;
    s->equipmentLights=appearanceQuality.equipmentLights!=0;
    auto setting=[&](const wchar_t *key,int fallback){
        const std::wstring_view wide(key);
        for (const auto &field:NorthlightQuality::Keys)
            if (std::equal(wide.begin(),wide.end(),field.name,field.name+std::strlen(field.name)))
                return field.get(appearanceQuality);
        return int(GetPrivateProfileIntW(L"Quality",key,fallback,ini.c_str()));
    };
    s->enabled=setting(L"Effects",1)!=0;
    if (s->enabled && appearanceQuality.celestialEffects && appearanceQuality.skyCloudCoverage && s->clouds.init(d)) {
        s->clouds.coverage=.01f*appearanceQuality.skyCloudCoverage;
        s->clouds.artwork=appearanceQuality.skyClouds!=0;
        s->clouds.forever=NorthlightQuality::foreverCelestial(appearanceQuality);
    }
    const bool autoBump=setting(L"AutoBump",1)!=0;
    const bool treeLight=NorthlightQuality::foreverCelestial(appearanceQuality) &&
        (appearanceQuality.treeCanopy || appearanceQuality.treeCrown);
    s->hideTerrainShadows=appearanceQuality.shadowProvider && appearanceQuality.disableOriginalTerrainShadows;
    s->nativeBlob.configure(appearanceQuality.blobShadows!=0,appearanceQuality.blobShadowStrength);
    if (s->enabled && (autoBump || treeLight || s->hideTerrainShadows)) {
        auto mats=std::make_unique<Materials>();
        if (mats->load(d,root/"northlight-materials-d3d11.bin")) {
            mats->modes[0]=setting(L"AutoBumpTerrain",2); mats->modes[1]=setting(L"AutoBumpWalls",2);
            mats->modes[2]=setting(L"AutoBumpGrass",1); mats->modes[3]=setting(L"AutoBumpModels",1);
            if (!autoBump) std::fill_n(mats->modes,4,0);
            mats->treeCanopy=treeLight && appearanceQuality.treeCanopy;
            mats->treeCrown=treeLight && appearanceQuality.treeCrown;
            mats->strength=.01f*std::clamp(setting(L"AutoBumpStrength",75),0,200);
            mats->distance=float(std::clamp(setting(L"AutoBumpDistance",48),0,256));
            mats->pom=.00018f*std::clamp(setting(L"AutoParallaxDepth",100),0,300);
            mats->reach=float(std::clamp(setting(L"AutoParallaxDistance",16),1,256));
            mats->steps=float(std::clamp(setting(L"AutoParallaxSteps",16),4,32));
            mats->shadow=setting(L"AutoParallaxShadows",1)?.01f*std::clamp(setting(L"AutoParallaxShadowStrength",70),0,100):0;
            mats->shadowSteps=float(std::clamp(setting(L"AutoParallaxShadowSteps",8),1,16));
            mats->cavity=appearanceQuality.autoCavity?.01f*appearanceQuality.autoCavityStrength:0;
            mats->occlusionDistance=float(appearanceQuality.autoMaterialOcclusionDistance);
            auto &geometry=mats->displacement.settings;
            geometry[0][0]=appearanceQuality.autoDisplacementStrength*.0012f;
            geometry[0][1]=float(appearanceQuality.autoDisplacementDistance);
            geometry[0][2]=float(appearanceQuality.autoDisplacementDetail);
            geometry[1][0]=appearanceQuality.autoModelDisplacementStrength*.0012f;
            geometry[1][1]=float(appearanceQuality.autoModelDisplacementDistance);
            geometry[1][2]=float(appearanceQuality.autoModelDisplacementDetail);
            s->materials=std::move(mats);
            log::message(log::level::info,"Northlight D3D11 native material cache ready");
        }
    }
    if (s->enabled) {
        if (appearanceQuality.celestialEffects) {
            s->planets=std::make_unique<Planets>(); s->planets->init(d,root);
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
            w.heading=appearanceQuality.weatherWindDirection; w.wind=appearanceQuality.weatherWindStrength;
            w.respond=appearanceQuality.weatherCameraMotion!=0;
            w.rivulets=setting(L"RainRivulets",1)!=0;
            w.frostStrength=setting(L"SnowFrost",1)?percent(L"SnowFrostStrength",70):0;
            if (!w.init(d)) s->weather.reset();
        }
        s->water=std::make_unique<Water>();
        s->water->foreverCelestial=NorthlightQuality::foreverCelestial(appearanceQuality);
        if (!s->water->init(d,(root/"water.ini").string())) {
            log::message(log::level::error,"Northlight D3D11 Tideglass initialization failed");
            s->water.reset();
        }
    }
    if (s->enabled) s->appearance=std::make_unique<Appearance>(root);
    NorthlightQuality::Settings quality;
    quality.giStrength=std::clamp(setting(L"GIStrength",quality.giStrength),0,240);
    quality.giBrightness=std::clamp(setting(L"GIBrightness",quality.giBrightness),-100,200);
    quality.giDistance=std::clamp(setting(L"GIDistance",quality.giDistance),36,156);
    quality.giThreads=std::clamp(setting(L"GIThreads",quality.giThreads),1,4);
    quality.giRays=std::clamp(setting(L"GIRays",quality.giRays),16,64);
    quality.giBounces=std::clamp(setting(L"GIBounces",quality.giBounces),1,3);
    quality.giChunkRadius=std::clamp(setting(L"GIChunkRadius",quality.giChunkRadius),1,3);
    quality.giFastBVH=setting(L"GIFastBVH",1)!=0;
    if (!setting(L"GI",1)) quality.giStrength=0;
    s->probeLighting=quality.giStrength>0;
    s->dynamicProbes=s->probeLighting && setting(L"GIDynamicProbes",1);
    if (s->enabled && (s->dynamicProbes || (s->water && s->water->wantsMirror()))) {
        auto capture=std::make_unique<ActorGeometry>();
        if (capture->init(d)) s->actorGeometry=std::move(capture);
    }
    if (s->enabled && (s->probeLighting || s->weather || (s->water && s->water->wantsMirror())))
        s->probes=std::make_unique<Probes>(root/"world-cache",quality);
    s->shadowStrength=std::clamp(setting(L"ShadowStrength",100),0,200)*.0085f;
    if (s->enabled && s->shadowStrength>0 && setting(L"WorldShadows",1)) {
        s->shadows=std::make_unique<StaticShadows>(NorthlightFiles::pathUtf8(root/"world-cache"));
        if (!s->shadows->init(d)) {
            log::message(log::level::error,"Northlight D3D11 static shadow initialization failed");
            s->shadows.reset();
        }
        if (s->shadows && setting(L"ActorShadows",1)) {
            s->actors=std::make_unique<ActorCasters>();
            s->actors->radius=float(std::clamp(setting(L"ActorShadowRadius",40),0,200));
            if (!s->actors->init(d,setting(L"ActorShadowDetail",1)!=0)) s->actors.reset();
        }
        if (s->shadows && setting(L"PointShadows",1) && s->shadows->initPoints(d)) {
            s->pointLimit=std::clamp(setting(L"PointShadowLimit",64),0,128);
            s->pointDistance=float(std::clamp(setting(L"PointShadowDistance",48),8,192));
        }
    }
    s->contactAO=setting(L"ContactAO",1)!=0;
    s->settings.strength=.6f*std::clamp(setting(L"AOStrength",100),0,200)/100;
    s->settings.radius=std::clamp(setting(L"AORadius",200),10,1000)*.01f;
    s->settings.debug=std::clamp(setting(L"D3D11DebugView",0),0,2);
    s->settings.masks=false;
    s->worldFog=setting(L"WorldFog",1)!=0;
    const bool spellEnabled=s->worldFog && appearanceQuality.spellLayer && appearanceQuality.spellFog;
    const bool particleEnabled=s->equipmentLights && setting(L"LocalLights",1) && setting(L"LocalLightLimit",64)>0;
    if (s->enabled && (spellEnabled || s->hdr || particleEnabled)) {
        auto fog=std::make_unique<SpellFog>();
        fog->classes=spellEnabled?appearanceQuality.spellLayerClasses:0;
        if (fog->load(root/"northlight-spell-fog-d3d11.bin") && fog->init(d)) {
            s->spellFog=std::move(fog);
            log::message(log::level::info,"Northlight D3D11 native SpellFog cache ready");
        }
    }
    if (s->enabled && particleEnabled && s->spellFog &&
        (s->textureIdentity.catalog.size() || s->textureIdentity.catalog.read(root/"northlight-emission.bin"))) {
        auto particles=std::make_unique<MovingParticleLights>();
        if (particles->init(d)) s->particleLights=std::move(particles);
    }
    s->godrays=setting(L"Godrays",1)!=0;
    if (s->enabled) s->environment=std::make_unique<Environment>(NorthlightFiles::pathUtf8(root/"world-cache"),
        setting(L"LocalLights",1)?std::clamp(setting(L"LocalLightLimit",64),0,128):0,s->worldFog);
    if (s->environment) s->environment->heatEnabled=s->weather && (s->weather->strength[1]>0 || s->weather->frostStrength>0);
    if (s->environment && s->worldFog) {
        s->environment->authoredFog=bool(s->sky);
        if (appearanceQuality.fogClouds) s->environment->bankDensity=appearanceQuality.fogCloudDensity;
    }
    s->haze={unsigned(std::clamp(setting(L"HorizonHaze",50),0,100)),unsigned(std::clamp(setting(L"HorizonHazeStart",75),50,95)),
             unsigned(std::clamp(setting(L"HorizonHazeBand",6),2,15)),unsigned(setting(L"HorizonHazeTerrain",1)!=0)};
    s->ready=s->context && s->contact.init(s->device.Get(),std::clamp(setting(L"AOMethod",0),0,4),
                                            std::clamp(setting(L"AOQuality",0),0,2));
    if (s->ready && s->enabled) s->prelitEnabled=s->prelit.init(s->device.Get());
    s->rigidPrelit=appearanceQuality.giPreserveRigidRoomLight!=0;
    log::message(s->ready ? log::level::info : log::level::error,
                 s->ready ? "Northlight D3D11 device ready" : "Northlight D3D11 pass initialization failed");
    if (s->ready && !s->enabled) log::message(log::level::info,"Northlight D3D11 Effects=0");
}
void endSwapchain(api::swapchain *chain,bool) {
    auto *s=chain->get_device()->get_private_data<Device>();
    if (s && s->chain==chain) {
        auto queries=std::move(s->particleQueries);
        *s=Device{};
        s->particleQueries=std::move(queries);
    }
}
void settingsOverlay(api::effect_runtime *runtime) {
    if (runtime->get_device()->get_api()!=api::device_api::d3d11) return;
    auto *s=runtime->get_device()->get_private_data<Device>();
    if (s && s->overlay && s->chain && s->chain->get_hwnd()==runtime->get_hwnd()) s->overlay->draw();
}

void pipeline(api::device *d,api::pipeline_layout,uint32_t count,const api::pipeline_subobject *subs,api::pipeline p) {
    if (d->get_api()!=api::device_api::d3d11 || !p.handle || count!=1 ||
        (subs->type!=api::pipeline_subobject_type::vertex_shader && subs->type!=api::pipeline_subobject_type::pixel_shader)) return;
    uint64_t hash=0;
    auto kind=classify(*static_cast<const api::shader_desc *>(subs->data),hash);
    if (subs->type==api::pipeline_subobject_type::vertex_shader && (kind==Shader::Actor || kind==Shader::Model)) {
        const auto &desc=*static_cast<const api::shader_desc *>(subs->data);
        const auto slots=NativeLighting::slots(desc.code,desc.code_size);
        if (slots) reinterpret_cast<ID3D11DeviceChild *>(p.handle)->SetPrivateData(shaderLights,sizeof slots,&slots);
    }
    if (subs->type==api::pipeline_subobject_type::vertex_shader) {
        const auto &shader=*static_cast<const api::shader_desc *>(subs->data);
        const bool compatible=materialVertexSignature(shader.code,shader.code_size);
        if (compatible) reinterpret_cast<ID3D11DeviceChild *>(p.handle)->SetPrivateData(materialVertexLayout,sizeof compatible,&compatible);
        const auto receiver=receiverKind(hash);
        if (receiver!=ReceiverKind::Ordinary)
            reinterpret_cast<ID3D11DeviceChild *>(p.handle)->SetPrivateData(receiverShader,sizeof receiver,&receiver);
    } else {
        const auto &shader=*static_cast<const api::shader_desc *>(subs->data);
        const bool compatible=hash && PrelitReceivers::replayable(shader.code,shader.code_size);
        if (compatible) reinterpret_cast<ID3D11DeviceChild *>(p.handle)->SetPrivateData(receiverPixel,sizeof compatible,&compatible);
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
Device *activeHud(api::command_list *cmd) {
    if (cmd->get_device()->get_api()!=api::device_api::d3d11) return nullptr;
    auto *s=cmd->get_device()->get_private_data<Device>();
    return s && s->hdr && s->hdr->hud.target &&
        reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()==D3D11_DEVICE_CONTEXT_IMMEDIATE?s:nullptr;
}
void finishHudCopy(api::command_list *cmd,api::resource source,api::resource dest) {
    if (auto *s=activeHud(cmd)) {
        auto held=reinterpret_cast<uintptr_t>(s->hdr->hud.resource.Get());
        if (held==source.handle || held==dest.handle) s->hdr->hud.finish(s->context.Get(),s->contact);
    }
}
void targetChanged(api::command_list *cmd,uint32_t count,const api::resource_view *views,api::resource_view) {
    if (auto *s=activeHud(cmd))
        if (count!=1 || views[0].handle!=reinterpret_cast<uintptr_t>(s->hdr->hud.target.Get()))
            s->hdr->hud.finish(s->context.Get(),s->contact);
}
bool clearTarget(api::command_list *cmd,api::resource_view view,const float *,uint32_t,const api::rect *) {
    if (auto *s=cmd->get_device()->get_private_data<Device>(); s && s->prelit.active &&
        reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()==D3D11_DEVICE_CONTEXT_IMMEDIATE &&
        view.handle==reinterpret_cast<uintptr_t>(s->frame.color.Get())) s->prelit.invalidate();
    if (auto *s=activeHud(cmd)) {
        const auto resource=cmd->get_device()->get_resource_from_view(view);
        if (resource.handle==reinterpret_cast<uintptr_t>(s->hdr->hud.resource.Get())) s->hdr->hud.finish(s->context.Get(),s->contact);
    }
    return false;
}
bool clearReceiverDepth(api::command_list *cmd,api::resource_view dsv,const float *depth,const uint8_t *,uint32_t,const api::rect *) {
    if (auto *s=cmd->get_device()->get_private_data<Device>(); depth && s && s->prelit.active &&
        reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()==D3D11_DEVICE_CONTEXT_IMMEDIATE &&
        dsv.handle==reinterpret_cast<uintptr_t>(s->frame.depth.Get())) s->prelit.invalidate();
    return false;
}
bool copyResource(api::command_list *cmd,api::resource source,api::resource dest) {
    finishHudCopy(cmd,source,dest);
    invalidateMaterial(cmd->get_device(),dest,0);return false;
}
bool copyTexture(api::command_list *cmd,api::resource source,uint32_t sourceSub,const api::subresource_box *from,api::resource dest,uint32_t sub,
                 const api::subresource_box *to,api::filter_mode) {
    finishHudCopy(cmd,source,dest);
    auto *d=cmd->get_device(); invalidateMaterial(d,dest,sub);
    auto *s=d->get_private_data<Device>();
    if (!s || !s->ready || !s->hdr || !s->chain || sourceSub || source!=s->chain->get_current_back_buffer() ||
        reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE ||
        d->get_resource_desc(dest).type!=api::resource_type::texture_2d || (to && to->front)) return false;
    D3D11_BOX box{};
    if (from) box={from->left,from->top,from->front,from->right,from->bottom,from->back};
    return s->hdr->copyLegacy(s->device.Get(),s->context.Get(),s->contact,reinterpret_cast<ID3D11Texture2D *>(source.handle),
        reinterpret_cast<ID3D11Texture2D *>(dest.handle),sub,from?&box:nullptr,to?to->left:0,to?to->top:0);
}
void viewCreated(api::device *d,api::resource res,api::resource_usage usage,const api::resource_view_desc &view,api::resource_view handle) {
    if (d->get_api()!=api::device_api::d3d11 || usage!=api::resource_usage::shader_resource || !handle.handle ||
        (view.format!=api::format::b8g8r8a8_unorm && view.format!=api::format::r8g8b8a8_unorm)) return;
    const auto desc=d->get_resource_desc(res);
    if (desc.type!=api::resource_type::texture_2d) return;
    auto kind=NorthlightWeatherDetect::classify(desc.texture.width,desc.texture.height,desc.texture.levels,NorthlightWeatherDetect::kFmtA8R8G8B8);
    if (kind!=NorthlightWeather::Kind::None) reinterpret_cast<ID3D11DeviceChild *>(handle.handle)->SetPrivateData(weatherTexture,sizeof kind,&kind);
}
void textures(api::command_list *cmd,api::shader_stage stage,api::pipeline_layout,uint32_t,const api::descriptor_table_update &update) {
    if (stage!=api::shader_stage::pixel || update.type!=api::descriptor_type::shader_resource_view ||
        update.binding || !update.count) return;
    auto *s=cmd->get_device()->get_private_data<Device>();
    if (!s || !s->weather || reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return;
    auto *view=reinterpret_cast<ID3D11DeviceChild *>(static_cast<const api::resource_view *>(update.descriptors)->handle);
    auto kind=NorthlightWeather::Kind::None; UINT size=sizeof kind;
    if (view) view->GetPrivateData(weatherTexture,&size,&kind);
    s->weather->bound=kind;
}
bool update(api::device *d,const void *data,api::resource res,uint64_t offset,uint64_t size) {
    if (d->get_api()!=api::device_api::d3d11 || offset!=0 || size<sizeof(Rows)) return false;
    auto *buffer=reinterpret_cast<ID3D11Buffer *>(res.handle);
    D3D11_BUFFER_DESC desc;
    buffer->GetDesc(&desc);
    if (desc.BindFlags==D3D11_BIND_CONSTANT_BUFFER && (desc.ByteWidth==256*16 || desc.ByteWidth==1024*16))
        buffer->SetPrivateData(bufferRows,sizeof(Rows),data);
    return false;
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
    if (s.water && frame.hasScene) s.water->observe(frame.scene.map,frame.scene.pose);
    if (frame.hasScene) {
        s.nativeLights.begin(frame.scene.map);
        if (s.weather) s.weather->setBackdrop(false);
    }
    if (frame.hasScene && s.skyEmission) s.skyEmission->angular.begin(s.context.Get(),frame.scene.map);
}
void selectWorldLights(Device &s,bool includeSky) {
    auto &frame=s.frame;
    const auto &env=*s.environment;
    const auto &resident=env.resident;
    const auto *eye=frame.scene.pose;
    const float night=NorthlightRegionalFog::nightFactor(frame.sky.dayFraction);
    auto sources=resident.lamps;
    if (s.equipmentLights) {
        if (!includeSky) s.nativeLights.tracker.publish(GetTickCount(),&resident.lamps);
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
    const auto picked=NorthlightLocalLightSelection::select(sources,eye,env.limit);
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
    std::memcpy(frame.lamps.position,picked.position.data(),picked.count*16);
    std::memcpy(frame.lamps.colour,picked.color.data(),picked.count*16);
    std::copy_n(picked.sources.begin(),picked.count,frame.pointLights.begin());
    if (s.pointLimit) {
        frame.pointPicks=NorthlightPointShadow::selectMany(frame.pointLights.data(),picked.count,eye,s.pointLimit,{},s.pointDistance);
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
    frame.world[52][0]=float(picked.count); frame.world[52][1]=.9f*NorthlightLocalLightSelection::nightGain(night);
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
    ctx->VSGetConstantBuffers(0,1,&vs); ctx->PSGetConstantBuffers(0,1,&ps);
    if (!s.reportedBuffer && vs) {
        D3D11_BUFFER_DESC cb{}; vs->GetDesc(&cb);
        char text[100]; std::snprintf(text,sizeof text,"Terrain vertex constants: %u bytes, flags %u",cb.ByteWidth,cb.BindFlags);
        log::message(log::level::info,text); s.reportedBuffer=true;
    }
    Rows v{},p{};
    UINT bytes=sizeof v;
    if (!vs || FAILED(vs->GetPrivateData(bufferRows,&bytes,&v))) return;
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
    if (frame.hasScene && s.environment && !s.settings.debug) {
        auto &env=*s.environment;
        const auto *eye=frame.scene.pose;
        env.update(s.device.Get(),frame.scene.map,eye);
        auto &resident=env.resident;
        const bool current=resident.map==frame.scene.map;
        if (s.water) s.water->zone=current?NorthlightRegionalFog::zoneAt(resident.areas,eye[0],eye[1]):0;
        if (s.sky && frame.hasSky && frame.camera) {
            const float storm=s.weather?NorthlightWeather::stormWeight(s.weather->tracker.state(),true):0;
            s.sky->update(frame.scene,frame.sky,frame.world[1],current?&resident.areas:nullptr,storm);
            if (s.sky->lighting.skyValid) {
                std::copy_n(s.sky->lighting.direct,3,frame.sky.direct); std::copy_n(s.sky->lighting.ambient,3,frame.sky.ambient);
            }
        }
        if (s.appearance->loaded) profile=current?
            NorthlightCelestialProfiles::sample(s.appearance->profiles,resident.areas,resident.map,eye[0],eye[1]):
            s.appearance->profiles.fallbackFor(frame.scene.map);
        const auto clock=NorthlightTone::clockWeights(frame.hasSky?frame.sky.dayFraction*24:-1);
        if (s.nightBrightness && frame.hasSky && frame.camera) {
            NorthlightCelestial::Context naturalSky;
            const bool valid=NorthlightCelestial::fromWorldClock(frame.sky.dayFraction,frame.scene.map,naturalSky);
            const float weight=NorthlightNightFloor::weight(valid,naturalSky.sun.direction[2]);
            NorthlightNightFloor::nightAmbient(s.nightBrightness,weight,frame.sky.ambient,frame.world[19]);
        }
        if (s.planets) s.planets->profile=profile;
        if (frame.hasSky && frame.camera && s.materials && s.materials->hasCanopy &&
            (s.materials->treeCanopy || s.materials->treeCrown)) {
            NorthlightCelestial::Context orbit;
            if (NorthlightCelestial::fromWorldClock(frame.sky.dayFraction,frame.scene.map,orbit)) {
                NorthlightCelestial::resolveRendererSky(orbit,frame.sky.direct,true,frame.scene.map);
                const bool moon=orbit.moonWeight>orbit.sunWeight;
                const auto &direction=moon?orbit.moon.direction:orbit.sun.direction;
                const auto &color=moon?orbit.moonColor:orbit.sunColor;
                const float gain=profile.foliageTransmission[moon]*(moon?orbit.moonWeight:orbit.sunWeight);
                for (int i=0;i<3;++i) {
                    frame.treeLight[1][i]=0;
                    for (int j=0;j<3;++j) frame.treeLight[1][i]+=frame.world[3+i][j]*direction[j];
                }
                frame.treeLight[1][2]*=s.projectionSign;
                if (s.materials->treeCrown)
                    frame.treeLight[0][0]=gain*(moon?1.f:std::clamp((.8f-direction[2])*2.2f,0.f,1.f))*
                        std::clamp(frame.treeLight[1][2],0.f,1.f)*.35f;
                const float transmission=s.weather?NorthlightWeatherEffects::derive(s.weather->tracker.state(),1,s.weather->rainFog).discGain():1.f;
                for (int i=0;i<3;++i) frame.treeLight[2][i]=color[i]*transmission;
                if (s.materials->treeCanopy) {frame.treeLight[1][3]=gain*.22f; frame.treeLight[2][3]=gain*(moon?.65f:.54f);}
            }
        }
        frame.graded=s.appearance->prepare(s.device.Get(),profile,clock,frame.gradeWeights);
        if (current && frame.camera && frame.hasSky) {
            std::copy_n(eye,3,frame.world[15]);
            std::copy_n(frame.sky.lightDirection,3,frame.world[16]);
            std::copy_n(frame.sky.direct,3,frame.world[17]); std::copy_n(frame.sky.ambient,3,frame.world[18]);
            float night=NorthlightRegionalFog::nightFactor(frame.sky.dayFraction);
            if (env.fogMap && resident.fog) {
                frame.fogField=env.fogMap;
                const float density=NorthlightCelestialProfiles::fogDensity(profile,night);
                const float height=NorthlightCelestialProfiles::fogHeightScale(profile,night);
                frame.world[21][0]=1; frame.world[21][1]=s.godrays?1.2f*profile.fogGain[0]:0; frame.world[21][2]=.38f; frame.world[21][3]=128;
                std::fill_n(frame.world[22],3,1.f); frame.world[22][3]=(.0035f+.0031f*night)*density;
                frame.world[27][0]=frame.world[27][3]=1;
                frame.world[31][0]=resident.fog->originX; frame.world[31][1]=resident.fog->originY;
                frame.world[31][2]=1.f/(NorthlightRegionalFog::N*NorthlightRegionalFog::Spacing); frame.world[31][3]=night;
                frame.world[32][0]=(.0055f+.0089f*night)*density; frame.world[32][1]=(.0037f+.00705f*night)*density;
                frame.world[32][2]=64*height; frame.world[32][3]=48*height;
                frame.world[58][0]=3.5f; frame.world[58][1]=1.f/12; frame.world[59][3]=.0017f*density;
                if (s.sky && s.sky->lighting.valid) {
                    frame.authoredFog=s.sky->lighting;
                    NorthlightCelestial::Context orbit;
                    const bool celestial=NorthlightCelestial::fromWorldClock(frame.sky.dayFraction,frame.scene.map,orbit);
                    const float sun=celestial?orbit.sunWeight:1.f,moon=celestial?orbit.moonWeight:0.f;
                    for (auto &layer:frame.authoredFog.layer) {
                        layer.p[1]*=density*(1+(std::max(layer.p[2],0.f)-1)*layer.flag[0]*(1-sun));
                        layer.p[3]/=height; layer.p[6]/=height;
                        if (layer.flag[1]>0) {layer.p[5]*=height; layer.p[7]*=height;}
                    }
                    const unsigned source=moon>sun;
                    const float weight=(source?moon*.06f:sun)*profile.fogGain[source]*profile.glowStrength[source];
                    const auto climate=s.weather?NorthlightWeatherEffects::derive(s.weather->tracker.state(),1,s.weather->rainFog):NorthlightWeatherEffects::Frame{};
                    float fogRows[38][4];
                    NorthlightForever::constants(frame.authoredFog,fogRows,std::clamp(screen.farZ,128.f,4000.f),s.godrays?weight*climate.discGain():0);
                    for (unsigned i=0;i<3;++i) {
                        fogRows[6][i]=NorthlightForever::fogAnisotropy(frame.authoredFog.layer[i].p[10],celestial && !source);
                        fogRows[9][i]*=climate.discGain();
                    }
                    const float *hue=profile.glow[source];
                    const auto luma=[](const float *rgb){return .2126f*rgb[0]+.7152f*rgb[1]+.0722f*rgb[2];};
                    const float mix=profile.glowMix[source];
                    if (mix>0) for (unsigned i=0;i<3;++i) {
                        auto *rgb=fogRows[12+i];
                        const float scale=luma(rgb)/std::max(luma(hue),.001f);
                        for (unsigned c=0;c<3;++c) rgb[c]+=(hue[c]*scale-rgb[c])*mix;
                    }
                    NorthlightForever::rainAmbient(fogRows,climate.rain);
                    fogRows[0][3]=NorthlightSpellFog::fieldAt(*resident.fog,eye[0],eye[1]).ground;
                    std::memcpy(frame.world[116],fogRows,sizeof fogRows);
                    frame.world[21][0]=2;
                }
            }
            if (!resident.lamps.empty() || s.particleLights || (s.equipmentLights && s.nativeLights.tracker.count))
                selectWorldLights(s,false);
        }
    }
    nlvk::Fog fog;
    bytes=sizeof p;
    if (ps && SUCCEEDED(ps->GetPrivateData(bufferRows,&bytes,&p))) nlvk::fogFromRows(v.c[terrain?12:30],p.c[2],fog);
    NorthlightEffectRegisters::contactRows(screen,s.contactAO?s.settings.strength:0,
        s.contactAO && !s.settings.debug?.12f:0,s.settings.radius,s.frame.rows);
    s.frame.rows[2][0]=s.settings.debug || s.hdr?0:.08f;
    s.frame.rows[2][2]=float(s.settings.debug);
    if (fog.on) {
        float rows[2][4]={{fog.x,fog.y,fog.power,1},{fog.r,fog.g,fog.b,0}};
        std::memcpy(s.frame.rows[5],rows,sizeof rows);
        std::memcpy(frame.world[25],rows,sizeof rows);
        if (frame.camera && s.worldFog && s.haze.strength && !s.settings.debug) {
            // Terrain c0..c2 rotate world axes into view space. The transposed rotation
            // takes the reconstructed camera ray back to world space for the horizon band.
            s.atmosphere.update(frame.hasScene?frame.scene.map:"",rows[0],rows[1],1,GetTickCount64()*.001);
            float night=frame.hasSky?NorthlightRegionalFog::nightFactor(frame.sky.dayFraction):0;
            auto haze=NorthlightHorizonHaze::constants(s.atmosphere,s.haze,screen.farZ,
                NorthlightCelestialProfiles::horizonHaze(profile,night),true,frame.hasSky,frame.sky.lightDirection,1-night);
            std::memcpy(s.frame.world[34],haze.haze,sizeof haze.haze);
            std::memcpy(s.frame.world[57]+1,haze.shape,sizeof haze.shape);
            std::memcpy(s.frame.world[35]+1,haze.lift,sizeof haze.lift);
            std::memcpy(s.frame.world[67]+2,haze.sun,sizeof haze.sun);
        }
    }
    if (s.weather) {
        const auto climate=NorthlightWeatherEffects::derive(s.weather->tracker.state(),1,s.weather->rainFog);
        frame.world[59][3]+=climate.airExtinction(); frame.world[21][1]*=climate.shaftGain();
        frame.world[34][3]*=climate.hazeTauScale(); frame.world[59][2]=climate.shadowSoften();
    }
    s.frame.color=std::move(color); s.frame.depth=std::move(depth);
    if (s.actorGeometry && frame.hasScene && frame.camera && !s.settings.debug)
        s.actorGeometry->startFrame(ctx,frame.scene.map,GetTickCount64());
}
void apply(Device &s) {
    if (!s.frame.color || s.frame.done) return;
    s.frame.done=true;
    s.capture.save(s.device.Get(),s.context.Get(),s.frame.color.Get(),"opaque.frame");
    auto &frame=s.frame;
    auto &light=frame.sky;
    if (s.skyEmission && frame.camera && frame.hasScene) {
        auto &emitter=*s.skyEmission;
        // The game can submit the sky after its first opaque world draw.
        emitter.angular.finish(s.context.Get(),frame.scene.pose);
        if (emitter.angular.flashes.outputCount && s.environment && s.environment->resident.map==frame.scene.map) {
            selectWorldLights(s,true);
            if (!(emitter.reported&8)) {
                log::message(log::level::info,"Northlight D3D11 native lightning world illumination");emitter.reported|=8;
            }
        }
    }
    if (s.actorGeometry) s.actorGeometry->finish(s.context.Get());
    ID3D11ShaderResourceView *fogNoise=nullptr;
    if (frame.fogField && s.environment && s.environment->resident.map==frame.scene.map) {
        if (frame.authoredFog.valid) {
            if (frame.world[150][0]>0 || frame.world[150][1]>0 || frame.world[150][2]>0)
                fogNoise=s.environment->noiseMap.Get();
        } else {
            const float wet=s.weather?NorthlightWeatherEffects::derive(s.weather->tracker.state(),1,s.weather->rainFog).fog:0;
            frame.fogBanks=s.environment->prepareBanks(frame.scene.pose,wet,frame.world);
            if (frame.fogBanks.active) fogNoise=s.environment->noiseMap.Get();
        }
    }
    const CloudLayer *clouds=nullptr;
    NorthlightCelestial::Context orbit;
    if (s.clouds.coverage>0 && frame.camera && frame.hasScene && frame.hasSky && !s.settings.debug &&
        NorthlightCelestial::fromWorldClock(light.dayFraction,frame.scene.map,orbit)) {
        NorthlightCelestial::resolveRendererSky(orbit,light.direct,s.clouds.forever,frame.scene.map);
        const bool moon=orbit.moonWeight>orbit.sunWeight;
        const double seconds=GetTickCount64()*.001;
        auto &c=frame.world;
        c[160][0]=s.clouds.coverage; c[160][1]=std::strcmp(frame.scene.map,"Northrend")==0?1050.f:520.f;
        c[160][2]=float(std::fmod(seconds*.0015,1.)); c[160][3]=float(std::fmod(seconds*.0007,1.));
        std::copy_n(orbit.moon.direction,3,c[161]); std::copy_n(orbit.sun.direction,3,c[165]);
        c[165][3]=orbit.sunWeight; c[16][3]=moon?1.f:0.f;
        std::copy_n(light.lightDirection,3,c[16]); std::copy_n(light.direct,3,c[17]); std::copy_n(light.ambient,3,c[18]);
        std::copy_n(moon?orbit.moonColor:orbit.sunColor,3,c[162]);
        clouds=&s.clouds;
    }
    const ComPtr<ID3D11ShaderResourceView> *probes=nullptr;
    if (s.probes && (s.probeLighting || (s.weather && s.weather->tracker.state().blend>0) ||
                     (s.water && s.water->lastWaterDraw && s.water->wantsMirror())) &&
        frame.hasScene && frame.camera && frame.hasSky && !s.settings.debug) {
        probes=s.probes->acquire(s.device.Get(),frame.scene.map,frame.scene.pose,light,
            s.skyEmission?s.skyEmission->angular.published:nullptr,frame.world,
            s.dynamicProbes && s.actorGeometry?s.actorGeometry->sceneFor(frame.scene.map):nullptr);
        std::copy_n(light.lightDirection,3,frame.world[16]);
        std::copy_n(light.direct,3,frame.world[17]); std::copy_n(light.ambient,3,frame.world[18]);
        if (probes) frame.rows[1][3]=0; // World probes own indirect light once resident.
        if (probes && s.skyEmission && s.probes->hasAurora() && !(s.skyEmission->reported&4)) {
            log::message(log::level::info,"Northlight D3D11 native aurora probe illumination");s.skyEmission->reported|=4;
        }
    }
    bool shadow=false;
    unsigned pointCount=0;
    ActorLighting actorLighting;
    ID3D11ShaderResourceView *nearMap=nullptr;
    if (s.shadows && frame.hasScene && frame.camera && !s.settings.debug &&
        (frame.pointPicks.count || light.direct[0]>0 || light.direct[1]>0 || light.direct[2]>0)) {
        StaticShadow::Request request;
        request.map=frame.scene.map;
        request.center={frame.scene.pose[0],frame.scene.pose[1],frame.scene.pose[2]};
        request.directions[0]={light.lightDirection[0],light.lightDirection[1],light.lightDirection[2]};
        ComPtr<ID3DDeviceContextState> previous;
        s.context->SwapDeviceContextState(s.contact.state.Get(),&previous); s.context->ClearState();
        shadow=s.shadows->render(s.device.Get(),s.context.Get(),request,frame.world);
        if (shadow) nearMap=frame.actorDraws?s.actors->combine(s.context.Get(),s.contact.vs.Get(),s.shadows->view(0)):s.shadows->view(0);
        if (shadow && frame.actorDraws && s.actors->fineActive) {
            actorLighting.depth=s.actors->fineMap.view.Get(); actorLighting.tiles=s.actors->tiles.srv.Get();
            actorLighting.visibility=&s.actors->visibility;
        }
        if (shadow && frame.pointPicks.count) {
            s.context->ClearState();
            pointCount=s.shadows->renderPoints(s.device.Get(),s.context.Get(),frame.pointLights.data(),frame.pointPicks,frame.lamps.cube);
        }
        s.context->ClearState(); s.context->SwapDeviceContextState(previous.Get(),nullptr);
        if (shadow) {
            std::copy_n(light.lightDirection,3,frame.world[16]);
            std::copy_n(light.direct,3,frame.world[17]); frame.world[17][3]=1;
            std::copy_n(light.ambient,3,frame.world[18]);
            frame.world[2][1]=NorthlightShadowCascades::NearRadius; frame.world[2][2]=request.farRadius;
            frame.world[2][3]=1.f/1024; frame.world[20][2]=std::min(s.shadowStrength,1.f);
            frame.world[24][0]=NorthlightWorldMath::ShadowBiasWorld*NorthlightWorldMath::InverseShadowDepth;
            frame.world[35][0]=NorthlightWorldMath::InverseShadowDepth;
            frame.world[52][2]=NorthlightLocalLightSelection::sunlitCut(1-NorthlightRegionalFog::nightFactor(light.dayFraction),frame.hasSky);
        }
    }
    frame.world[72][0]=actorLighting.visibility?1.f:0.f;
    if (frame.actorDraws && s.actors->cubeCount) {
        s.actors->bindPoints(frame.pointLights.data(),frame.pointPicks,frame.lamps.actorCube);
        actorLighting.cubes=s.actors->cubes.Get();
    }
    if (frame.authoredFog.valid) {
        if (!shadow || !s.godrays) std::fill_n(frame.world[125],3,0.f);
        if (!probes) {
            const auto now=GetTickCount64();
            frame.world[24][3]=s.probes?s.probes->secondsAt(now):float(now-s.startedAt)*.001f;
        }
    }
    auto *prelit=s.prelit.view();
    frame.world[255][0]=prelit?float(s.prelit.dims.SampleDesc.Count):0.f;
    if (s.contact.render(s.device.Get(),s.context.Get(),s.frame.color.Get(),s.frame.depth.Get(),s.frame.rows,s.frame.world,
                         s.frame.graded?s.appearance->volumes:nullptr,s.frame.gradeWeights,
                         nearMap,shadow?s.shadows->view(1):nullptr,probes,
                         frame.fogField.Get(),frame.world[52][0]>0?&frame.lamps:nullptr,
                         pointCount?s.shadows->points():nullptr,(pointCount || actorLighting.cubes)?s.shadows->pointSampler():nullptr,
                         clouds,fogNoise,&actorLighting,prelit)) {
        frame.worldRendered=true;
        if (s.contact.prelitSamples && !s.reportedPrelit) {
            s.reportedPrelit=true;
            char msg[128];std::snprintf(msg,sizeof msg,"Northlight D3D11 authored receiver protection samples=%llu",
                static_cast<unsigned long long>(s.contact.prelitSamples));
            log::message(log::level::info,msg);
        }
        if (s.planets && !s.settings.debug) {
            auto &planets=*s.planets;
            const float gain=s.weather?NorthlightWeatherEffects::derive(s.weather->tracker.state(),1,s.weather->rainFog).discGain():1;
            const float strength[]={gain*planets.profile.glowStrength[0],gain*planets.profile.glowStrength[1]};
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
        if (s.contact.fogRendered && frame.authoredFog.valid && !s.reportedAuthoredFog) {
            log::message(log::level::info,"Northlight D3D11 authored volumetric fog");
            s.reportedAuthoredFog=true;
        }
        if (s.contact.fogRendered && frame.fogBanks.active && !s.reportedBanks) {
            log::message(log::level::info,"Northlight D3D11 regional fog banks");
            s.reportedBanks=true;
        }
        s.capture.save(s.device.Get(),s.context.Get(),frame.color.Get(),"world.frame");
        const unsigned movingGI=probes?s.probes->movingProbeCount(frame.scene.map):0;
        if (++s.frames==1 || s.frames==60 || (probes && !s.reportedGI) || (pointCount && !s.reportedPoints) || (movingGI && !s.reportedMovingGI)) {
            if (clouds && s.frames==60) {
                char state[120];
                std::snprintf(state,sizeof state,"Northlight D3D11 cloud layer coverage=%.2f artwork=%u map=%s",
                              clouds->coverage,unsigned(clouds->artwork),frame.scene.map);
                log::message(log::level::info,state);
            }
            char msg[400];
            std::snprintf(msg,sizeof msg,"Northlight D3D11 world frame %u, %ux%u, MSAA x%u, AO=%u method=%u bounce=%u bloom=%u haze=%u grade=%u staticShadows=%u probeGI=%u regionalFog=%u lamps=%u pointCubes=%u actorDraws=%u materialDraws=%u map=%s sky=%u profiles=%u fineActor=%u actorCubes=%u movingProbes=%u",
                s.frames,s.width,s.height,s.contact.targets.samples.Count,unsigned(s.frame.rows[1][2]>0),s.contact.method,
                unsigned(s.frame.rows[1][3]>0),unsigned(s.frame.rows[2][0]>0),unsigned(s.frame.world[34][3]>0),unsigned(s.frame.graded),
                unsigned(shadow),unsigned(probes!=nullptr),unsigned(frame.fogField!=nullptr),unsigned(frame.world[52][0]),
                pointCount,frame.actorDraws,frame.materialDraws,frame.hasScene?frame.scene.map:"unknown",unsigned(frame.hasSky),unsigned(s.appearance && s.appearance->loaded),
                unsigned(actorLighting.visibility!=nullptr),actorLighting.cubes?s.actors->cubeCount:0,movingGI);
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
}
void viewports(api::command_list *cmd,uint32_t first,uint32_t count,const api::viewport *views) {
    if (first) return;
    auto *s=cmd->get_device()->get_private_data<Device>();
    if (s && s->planets && reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()==D3D11_DEVICE_CONTEXT_IMMEDIATE)
        s->planets->skyBand=count==1 && views[0].min_depth>=.999f && views[0].max_depth==1 &&
            views[0].width==s->width && views[0].height==s->height && views[0].x==0 && views[0].y==0;
}
bool beforeDraw(api::command_list *cmd,const DrawCall &call) {
    auto *s=cmd->get_device()->get_private_data<Device>();
    if (!s || !s->ready || !s->enabled ||
        reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
    auto &frame=s->frame;
    if (s->hdr && s->pixel!=Shader::UI) s->hdr->hud.finish(s->context.Get(),s->contact);
    if (s->water && s->vertex==Shader::RainSplash && !call.indexed && call.instances==1 && frame.camera && frame.hasScene &&
        s->water->settings.Get().rainRings>0 && !s->settings.debug) {
        ComPtr<ID3D11Buffer> cb;UINT size=sizeof(Rows);Rows rows{};
        s->context->VSGetConstantBuffers(0,1,&cb);
        if (cb && SUCCEEDED(cb->GetPrivateData(bufferRows,&size,&rows)) &&
            s->water->splashes.capture(s->device.Get(),s->context.Get(),call.first,call.count,rows.c[6][0],GetTickCount64()*.001) &&
            !s->water->reportedSplash) {
            log::message(log::level::info,"Northlight D3D11 received native rain splash packet");
            s->water->reportedSplash=true;
        }
    }
    if (s->planets && s->planets->skyBand && !frame.done) {
        observeScene(*s);
        if (s->skyEmission && frame.hasScene && frame.hasSky) {
            auto &emitter=*s->skyEmission;
            const auto style=NorthlightAurora::style(frame.scene.map,emitter.strength,true,frame.sky.dayFraction,emitter.forever);
            const unsigned family=emitter.kind(s->device.Get(),s->context.Get(),call);
            if (family && s->projectionSign) {
                ComPtr<ID3D11Buffer> buffer;UINT bytes=sizeof(Rows);Rows rows{};
                s->context->VSGetConstantBuffers(0,1,&buffer);
                nlvk::Projection projection;NorthlightWorldCamera::Camera camera;
                if (buffer && SUCCEEDED(buffer->GetPrivateData(bufferRows,&bytes,&rows)) && nlvk::projectionAt(rows.c[2],projection) &&
                    NorthlightWorldCamera::decodeBasis(frame.scene.pose,s->projectionSign,camera,nullptr)) {
                    const float p[]={projection.px,projection.py,s->projectionSign};
                    emitter.angular.observe(s->device.Get(),s->context.Get(),s->contact,call,family,emitter.batch,
                        frame.scene.map,style,p,camera.inverseView);
                }
            }
            if (emitter.render(s->device.Get(),s->context.Get(),s->contact,call,style,bool(s->hdr),family)) {
                if (!(emitter.reported&family)) log::message(log::level::info,family==1?
                    "Northlight D3D11 native aurora emission":"Northlight D3D11 native sky lightning emission");
                emitter.reported|=family; return true;
            }
        }
        const float gain=s->weather?NorthlightWeatherEffects::derive(s->weather->tracker.state(),1,s->weather->rainFog).discGain():1;
        int body=s->planets->draw(s->device.Get(),s->context.Get(),call,s->contact.constants.Get(),bool(s->hdr),gain);
        if (body>=0) {
            if (!(s->planets->reported & (1u<<body))) log::message(log::level::info,body?
                "Northlight D3D11 lunar surface":"Northlight D3D11 solar surface");
            s->planets->reported|=1u<<body;
            return true;
        }
        s->planets->glare.skyLayer(s->device.Get(),s->context.Get(),call);
    }
    if (s->sky && s->sky->draw(s->context.Get(),s->contact.constants.Get(),call,s->width,s->height)) {
        if (!s->sky->reported) log::message(log::level::info,"Northlight D3D11 native sky dome palette");
        s->sky->reported=true;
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
                if (color && depth && frame.backdropModel!=color) {
                    Rows rows{}; UINT bytes=sizeof rows;
                    ComPtr<ID3D11Buffer> buffer;
                    s->context->VSGetConstantBuffers(0,1,&buffer);
                    nlvk::Projection projection;
                    if (buffer && SUCCEEDED(buffer->GetPrivateData(bufferRows,&bytes,&rows)) &&
                        nlvk::projectionAt(rows.c[2],projection)) {
                        frame.backdropCamera={s->width,s->height,projection.px,projection.py,projection.nearZ,projection.farZ,0,1};
                        frame.backdropModel=std::move(color); frame.backdropDepth=std::move(depth);
                    }
                }
            }
        }
    }
    if (s->weather && frame.color && !frame.lensChecked && !call.indexed)
        s->weather->countSand(s->context.Get(),call,frame.depth.Get());
    if ((s->weather || s->contactAO) && !frame.color && !frame.lensChecked && s->pixel!=Shader::UI) {
        observeScene(*s);
        if (!frame.hasScene) {
            D3D11_VIEWPORT vp{}; UINT count=1; s->context->RSGetViewports(&count,&vp);
            if (count==1 && vp.TopLeftX==0 && vp.TopLeftY==0 && vp.Width==s->width && vp.Height==s->height) {
                ComPtr<ID3D11ShaderResourceView> texture; s->context->PSGetShaderResources(0,1,&texture);
                const auto identity=s->textureIdentity.identify(s->device.Get(),s->context.Get(),texture.Get());
                const auto kind=NorthlightMenu::backdropTexture(identity.hash,identity.format,identity.w,identity.h);
                if (kind!=NorthlightMenu::Texture::Other && vp.MinDepth==0 && vp.MaxDepth==1) {
                    ComPtr<ID3D11RenderTargetView> color;
                    ComPtr<ID3D11DepthStencilView> depth;
                    s->context->OMGetRenderTargets(1,&color,&depth);
                    if (color && color==frame.backdropModel && depth==frame.backdropDepth) frame.backdropProof=color;
                }
                if (kind==NorthlightMenu::Texture::Snow && s->weather) {
                    s->weather->setBackdrop(true);
                    s->context->OMGetRenderTargets(1,&frame.backdropColor,nullptr);
                    auto &climate=s->weather->observed;
                    climate.memory=true; climate.memoryKind=NorthlightWeather::Kind::Snow; climate.memoryIntensity=.3f;
                }
            }
        }
    }
    if (s->weather && !frame.lensChecked && s->weather->bound!=NorthlightWeather::Kind::None) {
        observeScene(*s);
        ComPtr<ID3D11DepthStencilView> z; s->context->OMGetRenderTargets(0,nullptr,&z);
        if (frame.color && z==frame.depth) s->weather->count(call.count,call.instances);
        else if (!frame.hasScene && s->pixel!=Shader::UI) {
            D3D11_VIEWPORT vp{}; UINT count=1; s->context->RSGetViewports(&count,&vp);
            if (count==1 && vp.TopLeftX==0 && vp.TopLeftY==0 && vp.Width==s->width && vp.Height==s->height) {
                s->weather->setBackdrop(true);
                s->context->OMGetRenderTargets(1,&frame.backdropColor,nullptr);
                s->weather->count(call.count,call.instances);
            }
        }
    }
    if (s->pixel==Shader::UI && frame.backdropColor && !frame.hasScene && !frame.lensChecked) {
        frame.lensChecked=true;
        ComPtr<ID3D11RenderTargetView> uiColor;
        s->context->OMGetRenderTargets(1,&uiColor,nullptr);
        if (frame.backdropDepth && frame.backdropProof==frame.backdropColor && uiColor==frame.backdropColor && !s->settings.debug &&
            (s->contactAO || !s->hdr)) {
            float rows[256][4]{};
            NorthlightEffectRegisters::contactRows(frame.backdropCamera,s->contactAO?s->settings.strength:0,
                s->contactAO?.12f:0,s->settings.radius,rows);
            rows[2][0]=s->hdr?0:.08f;
            if (!s->reportedBackdropContact)
                s->capture.save(s->device.Get(),s->context.Get(),frame.backdropColor.Get(),"menu-opaque.frame",true);
            if (s->contact.render(s->device.Get(),s->context.Get(),frame.backdropColor.Get(),frame.backdropDepth.Get(),rows) &&
                !s->reportedBackdropContact) {
                s->capture.save(s->device.Get(),s->context.Get(),frame.backdropColor.Get(),"menu-contact.frame",true);
                log::message(log::level::info,"Northlight D3D11 native backdrop contact composite");
                s->reportedBackdropContact=true;
            }
        }
        if (s->weather && s->weather->renderBackdrop(s->device.Get(),s->context.Get(),s->contact,frame.backdropColor.Get()) &&
            s->weather->tracker.state().blend>.8f && !s->reportedBackdrop) {
            log::message(log::level::info,"Northlight D3D11 native backdrop weather lens");
            s->capture.save(s->device.Get(),s->context.Get(),frame.backdropColor.Get(),"menu-weather.frame",true);
            s->reportedBackdrop=true;
        }
        if (s->hdr) {
            ComPtr<ID3D11Resource> resource; ComPtr<ID3D11Texture2D> texture;
            frame.backdropColor->GetResource(&resource);
            if (SUCCEEDED(resource.As(&texture))) {
                D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
                D3D11_RENDER_TARGET_VIEW_DESC view{}; frame.backdropColor->GetDesc(&view);
                auto depth=desc; depth.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;
                if (s->contact.targets.prepare(s->device.Get(),desc,view.Format,depth))
                    s->hdr->process(s->device.Get(),s->context.Get(),s->contact,frame.backdropColor.Get(),true);
            }
        }
    }
    LiquidSurface liquid=LiquidSurface::Unknown;
    if (frame.color && !frame.lensChecked) {
        if (s->pixel==Shader::Water) liquid=LiquidSurface::Water;
        else if (s->water && s->pixel==Shader::Magma && s->vertex==Shader::Magma)
            liquid=s->water->textures.identify(s->device.Get(),s->context.Get());
    }
    if (frame.waterDraws && !frame.waterFinished && s->water->material!=liquid && !s->water->submerged()) {
        const auto &cfg=s->water->settings.Get();
        const auto weather=s->weather?s->weather->tracker.state():NorthlightWeather::State{};
        const float rain=cfg.testRain>=0?cfg.testRain:(weather.kind==NorthlightWeather::Kind::Rain?weather.intensity:0.f);
        const bool surface=s->water->compose(s->device.Get(),s->context.Get(),s->contact,frame.color.Get(),frame.world,frame.sky,false,true,
                         s->probes?s->probes->sceneFor(frame.scene.map):nullptr,
                         s->sky && s->sky->map==frame.scene.map && s->sky->lighting.skyValid?s->sky->lighting.sky.color:nullptr,weather,
                         s->actorGeometry?s->actorGeometry->sceneFor(frame.scene.map):nullptr,&frame.lamps);
        const auto kind=s->water->material;
        const auto visible=s->water->coverage[unsigned(kind)].visible;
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
        if (kind==LiquidSurface::Water && (s->frames==1 || s->frames==60 || (!s->reportedWater && visible))) {
            char msg[160]; std::snprintf(msg,sizeof msg,"Northlight D3D11 Tideglass surface frame %u, liquid draws=%u, first visible samples=%llu",
                s->frames,frame.waterDraws,static_cast<unsigned long long>(visible));
            log::message(log::level::info,msg);
            s->reportedWater|=visible!=0;
        }
        frame.waterFinished=true;
    }
    if (liquid!=LiquidSurface::Unknown) {
        if (s->water) s->water->lastWaterDraw=GetTickCount64();
        apply(*s);
        if (s->water && frame.worldRendered && frame.camera && frame.hasSky && !s->settings.debug) {
            const bool first=!frame.waterDraws || frame.waterFinished || s->water->material!=liquid;
            s->water->material=liquid;
            if (s->water->capture(s->device.Get(),s->context.Get(),s->contact,frame.color.Get(),frame.depth.Get(),call,first)) {
                frame.waterFinished=false;
                ++frame.waterDraws;
            }
        }
        return false;
    }
    if (s->pixel==Shader::UI && frame.color && !frame.lensChecked) {
        apply(*s);
        frame.lensChecked=true;
        const auto weather=s->weather?s->weather->tracker.state():NorthlightWeather::State{};
        if (frame.worldRendered && frame.camera && frame.hasSky && frame.hasScene && s->water && s->water->submerged() &&
            !s->settings.debug && s->water->compose(s->device.Get(),s->context.Get(),s->contact,frame.color.Get(),
                frame.world,frame.sky,true,frame.waterDraws!=0,s->probes?s->probes->sceneFor(frame.scene.map):nullptr,nullptr,weather)) {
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
        }
        if (frame.worldRendered && frame.camera && frame.hasScene && s->weather && s->probes && !s->settings.debug &&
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
        if (s->hdr && frame.worldRendered) {
            const auto &t=s->contact.targets;
            s->hdr->process(s->device.Get(),s->context.Get(),s->contact,frame.color.Get(),true,
                            t.samples.Count>1?t.resolved.srv.Get():t.depth.srv.Get(),frame.rows[3]);
        }
        s->capture.save(s->device.Get(),s->context.Get(),frame.color.Get(),"pre-ui.frame");
    }
    if (s->hdr && s->pixel==Shader::UI) {
        auto *back=reinterpret_cast<ID3D11Resource *>(s->chain->get_current_back_buffer().handle);
        if (s->hdr->hud.draw(s->device.Get(),s->context.Get(),s->contact,
                            frame.color?frame.color.Get():frame.backdropColor.Get(),back,call)) {
            if (!s->reportedHud && frame.worldRendered) {
                s->reportedHud=true;
                log::message(log::level::info,"Northlight D3D11 linear HDR HUD blend");
            }
            return true;
        }
        s->hdr->hud.finish(s->context.Get(),s->contact);
    }
    const bool grass=s->boundMaterial && s->boundMaterial->kind==4 && !frame.lensChecked;
    if (!frame.done || grass) {
        if ((!frame.color && (s->vertex==Shader::Terrain || s->vertex==Shader::Model || s->vertex==Shader::Actor ||
                             s->receiver!=ReceiverKind::Ordinary)) ||
            (s->vertex==Shader::Terrain && !frame.terrain)) observeWorld(*s);
        else if (s->pixel==Shader::Boundary) apply(*s);
    }
    if (s->particleLights && s->particleQueries.empty() && s->spellGeometry && s->boundSpellFog && frame.camera && frame.hasScene && !frame.lensChecked &&
        !s->settings.debug && (!s->weather || s->weather->bound==NorthlightWeather::Kind::None))
        s->particleLights->capture(s->device.Get(),s->context.Get(),frame.color.Get(),frame.depth.Get(),call,
                                   frame.world,s->projectionSign,frame.scene.map,s->boundSpellFog->code,s->textureIdentity);
    SpellFog::Binding spell;
    if (s->boundSpellFog && s->spellGeometry && frame.camera && frame.fogField && frame.hasScene &&
        frame.hasSky && !frame.lensChecked && !s->settings.debug && call.count && call.instances==1 &&
        (!s->weather || s->weather->bound==NorthlightWeather::Kind::None)) {
        auto &fog=*s->spellFog;
        const auto mode=fog.admission(s->context.Get(),frame.color.Get(),frame.depth.Get(),frame.rows[3]);
        const bool early=mode && !frame.done && SpellPhase::currentEarlyDraw() &&
            fog.pixel(s->device.Get(),*s->boundSpellFog);
        if (early) apply(*s);
        if (mode && frame.worldRendered && s->contact.fogRendered && !fog.sampled) {
            const auto &region=s->environment->resident;
            fog.sample(*region.fog,frame.world,frame.scene.pose,frame.sky.ambient,frame.fogBanks,
                       fog.hasOpacity && region.noise?region.noise->voxels.data():nullptr,
                       frame.authoredFog.valid?&frame.authoredFog:nullptr);
        }
        if (frame.worldRendered && fog.bind(s->device.Get(),s->context.Get(),*s->boundSpellFog,mode,spell)) {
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
        if (!s->spellGeometry || !s->boundSpellFog || !s->spellFog->hasOpacity) return nullptr;
        return s->spellFog->pixel(s->device.Get(),*s->boundSpellFog);
    };
    bool nativeSquaredDraw=false;
    if (s->hdr && frame.hasScene && !frame.lensChecked && !s->settings.debug && call.count && call.instances &&
        s->hdr->emission.draw(s->device.Get(),s->context.Get(),s->contact,frame.color.Get(),frame.depth.Get(),s->textureIdentity,call,
                             opacity,&nativeSquaredDraw)) {
        if (!s->reportedHdrEmission) log::message(log::level::info,"Northlight D3D11 HDR world emission");
        if (nativeSquaredDraw && !s->reportedHdrSquaredEmission) {
            log::message(log::level::info,"Northlight D3D11 HDR native squared-alpha emission");
            s->reportedHdrSquaredEmission=true;
        }
        s->reportedHdrEmission=true;
        return true;
    }
    if (spell.context) {call.submit(s->context.Get()); return true;}
    if (frame.hasScene && !frame.lensChecked && !s->settings.debug &&
        s->nativeBlob.draw(s->device.Get(),s->context.Get(),call,frame.color.Get(),frame.depth.Get(),bool(s->actors))) {
        if (!s->nativeBlob.reported) {
            const auto strength=s->nativeBlob.level(bool(s->actors));
            char msg[120];std::snprintf(msg,sizeof msg,"Northlight D3D11 native round ground shadow control mode=%s strength=%u",
                                        strength?"attenuated":"disabled",strength);
            log::message(log::level::info,msg);
            s->nativeBlob.reported=true;
        }
        return true;
    }
    if (frame.done && !grass) return false;
    if (s->actorGeometry && !frame.done && frame.camera && frame.hasScene && s->vertex==Shader::Actor && !s->settings.debug) {
        const auto *material=s->boundMaterial;
        s->actorGeometry->capture(s->context.Get(),frame.color.Get(),frame.depth.Get(),call,frame.world,
            material?material->layout.uv[0]:0,!material || (material->layout.active&1));
    }
    if (s->actors && !frame.done && frame.camera && frame.hasScene && frame.hasSky && s->vertex==Shader::Actor && !s->settings.debug) {
        if (s->actors->capture(s->context.Get(),frame.color.Get(),frame.depth.Get(),call,frame.world,frame.scene.map,
                               frame.sky.lightDirection,frame.pointLights.data(),frame.pointPicks,!frame.actorDraws))
            ++frame.actorDraws;
    }
    struct ReceiverSubmission {Device *owner;bool authored;};
    ReceiverSubmission receiver{s,false};
    DrawCall finalCall=call;
    if (s->prelitEnabled && !s->prelit.invalid && !frame.done && frame.color && frame.depth && frame.hasScene && !s->settings.debug &&
        (s->prelit.active || s->receiver!=ReceiverKind::Ordinary)) {
        receiver.authored=s->receiver==ReceiverKind::BakedWmo;
        if (s->receiver==ReceiverKind::RigidRoom && s->rigidPrelit && frame.hasSky) {
            ComPtr<ID3D11Buffer> buffer;UINT first=0,count=0,bytes=sizeof(Rows);Rows rows{};
            s->context->VSGetConstantBuffers1(0,1,&buffer,&first,&count);
            if (buffer && !first && count>=12 && SUCCEEDED(buffer->GetPrivateData(bufferRows,&bytes,&rows))) {
                float ambient[3],direct[3];
                NorthlightWmoContext::rgb(frame.sky.packedAmbient,ambient);NorthlightWmoContext::rgb(frame.sky.packedDirect,direct);
                receiver.authored=NorthlightUnlitReceiver::lightingOverride(rows.c[10],ambient,direct,true);
            }
        }
        if (receiver.authored || s->prelit.active) {
            finalCall.observer=&receiver;
            finalCall.observe=[](void *data,ID3D11DeviceContext *ctx,const DrawCall &draw) {
                auto &record=*static_cast<ReceiverSubmission *>(data);auto &s=*record.owner;
                s.prelit.observe(s.device.Get(),ctx,draw,s.frame.color.Get(),s.frame.depth.Get(),record.authored,s.receiverReplay);
            };
        }
    }
    ComPtr<ID3D11Buffer> nativeRestore;
    UINT nativeFirst=0,nativeCount=0;
    if (s->equipmentLights && s->nativeSlots && frame.camera && frame.hasScene && !frame.done && !s->settings.debug) {
        ComPtr<ID3D11DepthStencilView> depth; ComPtr<ID3D11Buffer> buffer;
        UINT bytes=sizeof(Rows); Rows values{};
        s->context->OMGetRenderTargets(0,nullptr,&depth);
        s->context->VSGetConstantBuffers1(0,1,&buffer,&nativeFirst,&nativeCount);
        if (depth==frame.depth && buffer && nativeFirst==0 && SUCCEEDED(buffer->GetPrivateData(bufferRows,&bytes,&values))) {
            static const std::vector<NorthlightLocalLights::Light> empty;
            const auto &fixed=s->environment && s->environment->resident.map==frame.scene.map?s->environment->resident.lamps:empty;
            s->nativeLights.observe(values,s->nativeSlots,frame.world,fixed);
            nativeRestore=s->nativeLights.bind(s->device.Get(),s->context.Get(),buffer.Get(),values,s->nativeSlots,
                frame.world,frame.pointLights.data(),unsigned(frame.world[52][0]),nativeCount);
        }
    }
    bool materialDrawn=false;
    const bool suppressTerrain=s->hideTerrainShadows && frame.hasScene && s->vertex==Shader::Terrain &&
        s->boundMaterial && !s->boundMaterial->neutral.stock.empty();
    if (s->boundMaterial && frame.camera && (frame.hasSky || suppressTerrain) && (!frame.done || grass) && !s->settings.debug) {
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
            const auto added=s->materials->seen&~before;
            if (added&Materials::Layered) log::message(log::level::info,"Northlight D3D11 multi-layer materials active");
            if (added&Materials::Grass) log::message(log::level::info,"Northlight D3D11 vegetation materials active");
            if (added&Materials::Tessellated) log::message(log::level::info,"Northlight D3D11 tessellated displacement active");
            if (added&Materials::Canopy) log::message(log::level::info,"Northlight D3D11 native tree canopy lighting active");
        }
    }
    if (!materialDrawn && (nativeRestore || finalCall.observe)) finalCall.submit(s->context.Get());
    if (nativeRestore) {
        s->context->VSSetConstantBuffers1(0,1,nativeRestore.GetAddressOf(),&nativeFirst,&nativeCount);
        if (!s->nativeReports++) log::message(log::level::info,"Northlight D3D11 native local-light ownership active");
    }
    return materialDrawn || nativeRestore || finalCall.observe;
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
        if (s->actorGeometry) s->actorGeometry->finish(s->context.Get());
        if (s->particleLights) s->particleLights->finish(s->context.Get());
        if (s->hdr) s->hdr->hud.finish(s->context.Get(),s->contact);
        if ((s->hdr && s->ready) || s->capture.active) {
            auto *back=reinterpret_cast<ID3D11Resource *>(chain->get_current_back_buffer().handle);
            ComPtr<ID3D11RenderTargetView> view;
            if (back && SUCCEEDED(s->device->CreateRenderTargetView(back,nullptr,&view))) {
                if (s->hdr && s->ready) s->hdr->process(s->device.Get(),s->context.Get(),s->contact,view.Get(),false);
                s->capture.save(s->device.Get(),s->context.Get(),view.Get(),"present.frame");
            }
        }
        s->capture.advance();
        if (s->weather) s->weather->frame();
        if (s->planets) s->planets->glare.beginFrame();
        if (s->skyEmission) s->skyEmission->angular.nextFrame();
        if (s->spellFog) s->spellFog->frame();
        if (s->materials) s->materials->generated=0;
        s->prelit.frame();
        s->frame={};
        if (s->overlay && s->overlay->reload) {
            auto panel=std::move(s->overlay);
            panel->reload=false;
            endSwapchain(chain,false);
            onSwapchain(chain,false);
            s->overlay=std::move(panel);
        }
    }
}
bool resolve(api::command_list *cmd,api::resource source,uint32_t sub,const api::subresource_box *box,api::resource dest,
             uint32_t destSub,uint32_t x,uint32_t y,uint32_t z,api::format format) {
    finishHudCopy(cmd,source,dest);
    // The client keeps its original swap-chain format in its ResolveSubresource call.
    // Its actual MSAA render target inherits the promoted back buffer's FP16 format.
    auto *s=cmd->get_device()->get_private_data<Device>();
    if (!s || !s->hdr || !s->chain || box || x || y || z || sub || destSub || format==api::format::r16g16b16a16_float ||
        dest!=s->chain->get_current_back_buffer()) return false;
    const auto desc=cmd->get_device()->get_resource_desc(source);
    if (desc.type!=api::resource_type::texture_2d || desc.texture.samples<=1 || desc.texture.format!=api::format::r16g16b16a16_float) return false;
    reinterpret_cast<ID3D11DeviceContext *>(cmd->get_native())->ResolveSubresource(reinterpret_cast<ID3D11Resource *>(dest.handle),0,
        reinterpret_cast<ID3D11Resource *>(source.handle),0,DXGI_FORMAT_R16G16B16A16_FLOAT);
    return true;
}
}

extern "C" __declspec(dllexport) const char *NAME="Northlight D3D11";
extern "C" __declspec(dllexport) const char *DESCRIPTION="Northlight world lighting for WowClient64.";
BOOL WINAPI DllMain(HINSTANCE dll,DWORD reason,LPVOID) {
    if (reason==DLL_PROCESS_ATTACH) {
        if (!register_addon(dll)) return FALSE;
        register_overlay("Northlight",settingsOverlay);
        register_event<addon_event::init_device>(onDevice);
        register_event<addon_event::create_swapchain>(createChain);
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
        register_event<addon_event::bind_render_targets_and_depth_stencil>(targetChanged);
        register_event<addon_event::clear_render_target_view>(clearTarget);
        register_event<addon_event::clear_depth_stencil_view>(clearReceiverDepth);
        register_event<addon_event::update_texture_region>(updateTexture);
        register_event<addon_event::push_descriptors>(textures);
        register_event<addon_event::bind_pipeline>(bind);
        register_event<addon_event::bind_viewports>(viewports);
        register_event<addon_event::update_buffer_region>(update);
        register_event<addon_event::draw>(draw);
        register_event<addon_event::draw_indexed>(indexed);
        register_event<addon_event::begin_query>(beginParticleQuery);
        register_event<addon_event::end_query>(endParticleQuery);
        register_event<addon_event::destroy_query_heap>(destroyParticleQuery);
        register_event<addon_event::present>(present);
    } else if (reason==DLL_PROCESS_DETACH) unregister_addon(dll);
    return TRUE;
}
