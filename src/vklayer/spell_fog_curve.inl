#include "AtmosphereVolumeSpellCurve_frag.h"
#include "AtmosphereVolumeSpellCurveTerrain_frag.h"
#include "AtmosphereVolumeSpellCurveNoise_frag.h"
#include "AtmosphereVolumeSpellCurveTerrainNoise_frag.h"
#include "AtmosphereVolumeEarlySpellCurve_frag.h"
#include "AtmosphereVolumeEarlySpellCurveTerrain_frag.h"
#include "AtmosphereVolumeEarlySpellCurveNoise_frag.h"
#include "AtmosphereVolumeEarlySpellCurveTerrainNoise_frag.h"
#include "RegionalFogSpellCurve_frag.h"
#include "RegionalFogEarlySpellCurve_frag.h"
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
#include "spell_fog_curve_view_frag.h"
#endif

int spellFogCurveMode(){
    static const int mode = [] {
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        const char* text = std::getenv("NORTHLIGHT_TEST_SPELL_FOG_CURVE");
        return text ? std::atoi(text) : 0;
#else
        return 0;
#endif
    }();
    return mode;
}

bool spellFogEarlyWanted(){return spellFogCurveMode()>=3||spellFogConsumerEnabled();}

bool fogVolumeBank(const NorthlightForever::Frame& profile,const nlvk::FrameState& state,float (&bank)[38][4]){
    NorthlightForever::constants(profile,bank,std::clamp(state.projection.farZ,128.f,4000.f),1.f);
    bank[0][3]=state.fogGround;
    return std::any_of(bank[0],bank[0]+3,[](float density){return density>0.f;});
}

// fogParity: the imported-fog bank of the profile medium for one light source (D3D9 world_atmospheric_fog.inl:159-185).
// `cloud` is the camera estimate of the sky-cloud shadow on that source, which the layer's GLSL cannot sample per point.
bool fogVolumeBankMedium(const NorthlightForever::Frame& scaled,const nlvk::FogFrame& fog,const nlvk::SkyFrame& sky,
                         const nlvk::FrameState& state,const nlvk::AoSettings& s,const NorthlightWeatherEffects::Frame& climate,
                         unsigned source,float underwaterScale,float cloud,float (&bank)[38][4]){
    nlvk::fogImportedBank(fog,sky,scaled,source,state.projection.farZ,climate.rain,state.fogGround,
                          s.godrays?1.f-climate.shadowSoften():0.f,s.fogNoise,s.godrays,underwaterScale,cloud,bank,climate.discGain());
    return std::any_of(bank[0],bank[0]+3,[](float density){return density>0.f;});
}

void fogVolumeCamera(const HostFrame& frame,const nlvk::FrameState& state,float depthMax,float (&rows)[112][4]){
    const auto& p=state.projection;
    NorthlightEffectRegisters::cameraRows({frame.world.key.w,frame.world.key.h,p.px,p.py,p.nearZ,p.farZ,0.f,depthMax},
                                          state.inverseView,rows);
    std::copy_n(state.position,3,rows[6]);
    rows[7][3]=nlvk::fogStepsRegister(gpuBudgetLevel.load(std::memory_order_relaxed));
    std::copy_n(state.lightDirection,3,rows[16]);
    rows[111][2]=1.f; // FogStrength on the ground term; drawWorldFog overrides it under fogParity
}

void fogVolumeTerrain(const NorthlightRegionalFog::Field& terrain,const nlvk::FrameState& state,
                      float (&bank)[38][4],float (&rows)[112][4]){
    const auto ground=NorthlightSpellFog::fieldAt(terrain,state.position[0],state.position[1]);
    if(ground.coverage>0.f)bank[0][3]=ground.ground;
    rows[7][1]=1.f;
    rows[31][0]=terrain.originX;rows[31][1]=terrain.originY;rows[31][2]=NorthlightRegionalFog::Spacing;
}

// The RegionalFog.frag rows shared by the regional volume pass and the regional spell-fog curve; returns the medium
// whose fog strength the lamp fog follows. `fog` null or invalid is the unscaled medium.
NorthlightImportedFog::Medium regionalFogRows(uint32_t w,uint32_t h,const nlvk::FrameState& state,const nlvk::AoSettings& s,
                                              const NorthlightRegionalFog::Field& terrain,const NorthlightWeatherEffects::Frame& climate,
                                              const nlvk::FogFrame* fog,float (&rows)[112][4]){
    const auto& p=state.projection;
    NorthlightEffectRegisters::cameraRows({w,h,p.px,p.py,p.nearZ,p.farZ,0.f,s.depthMax},state.inverseView,rows);
    std::copy_n(state.position,3,rows[6]);
    rows[7][3]=nlvk::fogStepsRegister(gpuBudgetLevel.load(std::memory_order_relaxed));
    std::copy_n(state.ambient,3,rows[18]);
    const float night=NorthlightRegionalFog::nightFactor(state.dayFraction);
    rows[31][0]=terrain.originX;rows[31][1]=terrain.originY;rows[31][2]=NorthlightRegionalFog::Spacing;rows[31][3]=night;
    const bool medium=fog&&fog->valid;
    const auto air=medium?fog->medium:NorthlightImportedFog::Medium{1.f,1.f,1.f};
    rows[59][3]=NorthlightAtmosphere::air(night,air.airDensity,air.heightScale,rows[32],rows[111][0],
                                          climate.airExtinction()*(medium?fog->denseDamp:1.f));
    rows[111][2]=air.fogStrength; // RegionalField.glsl scales the ground term by it
    const auto height=NorthlightRegionalFog::globalHeightBounds(terrain);
    rows[65][0]=height[0]-.25f;rows[65][1]=height[1]+std::max(height[2],rows[32][2])+.25f;
    return air;
}

float fogVolumeNoiseWeight(const float (&bank)[38][4]){
    float weight=0.f;
    for(unsigned i=0;i<3;++i)if(bank[0][i]>0.f)weight=std::max(weight,bank[34][i]);
    return weight;
}

float fogVolumeNoiseSeconds(){
    const auto now=GetTickCount64();
    static const auto epoch=now;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* pose=getenv("NORTHLIGHT_TEST_HAZE_SCENE"))return nlvk::gpuAtmosphereSeconds(pose);
#endif
    return float(now-epoch)*.001f;
}

// The early variant has no descriptor for world depth or the
// later light/shadow maps, and the primary owns both the sampled curve and rows.
const HostTarget* recordSpellFogCurve(Device* dev, VkCommandBuffer cb, HostFrame& frame,
                         HostPass pass, bool terrain, bool noise, const nlvk::FrameState& state,bool early=false,
                         bool regional=false) {
    const int mode=spellFogCurveMode();
    if(early?!spellFogEarlyWanted():mode<=0||mode>=3)return nullptr;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        pass.target = hostTarget(dev, frame, early?"early spell fog curve":"spell fog curve", 64, early?SpellFogConsumerState::Rows+1:1,
                                 VK_FORMAT_R16G16B16A16_SFLOAT,early?VK_IMAGE_USAGE_TRANSFER_SRC_BIT:0);
    }
    if (!pass.target) return nullptr;
    struct Shader {const uint32_t* code;size_t bytes;};
#define NL_SPELL_CURVE(shader) Shader{shader##_frag_spv,sizeof shader##_frag_spv}
    constexpr Shader programs[][4]={
        {NL_SPELL_CURVE(AtmosphereVolumeSpellCurve),NL_SPELL_CURVE(AtmosphereVolumeSpellCurveTerrain),
         NL_SPELL_CURVE(AtmosphereVolumeSpellCurveNoise),NL_SPELL_CURVE(AtmosphereVolumeSpellCurveTerrainNoise)},
        {NL_SPELL_CURVE(AtmosphereVolumeEarlySpellCurve),NL_SPELL_CURVE(AtmosphereVolumeEarlySpellCurveTerrain),
         NL_SPELL_CURVE(AtmosphereVolumeEarlySpellCurveNoise),NL_SPELL_CURVE(AtmosphereVolumeEarlySpellCurveTerrainNoise)}
    };
    // The regional curve is always over a terrain field and has no noise variant.
    const auto shader=regional?(early?NL_SPELL_CURVE(RegionalFogEarlySpellCurve):NL_SPELL_CURVE(RegionalFogSpellCurve))
                              :programs[early][unsigned(terrain)+2u*unsigned(noise)];
#undef NL_SPELL_CURVE
    pass.name=early?"early spell fog curve":"spell fog curve";
    pass.code=shader.code;pass.bytes=shader.bytes;
    if(!early)fogShadowPlaceholders(frame,pass);
    if (!hostDraw(dev, cb, frame, pass,nlvk::Family::Fog)) return nullptr;
    if (!dev->spellFogCurveRecorded.exchange(true))
        logf("SPELLFOG %scurve recorded map=%s frame=%llu texels=64 terrain=%d noise=%d consumer=%s",
             early?"early ":"",state.map,state.serial,int(terrain),int(noise),early&&spellFogConsumerEnabled()?"opt-in":"disabled");
    record(cb, early?"NORTHLIGHT_EARLY_SPELL_FOG_CURVE":"NORTHLIGHT_SPELL_FOG_CURVE");
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if (mode == 2 || mode == 4) {
        HostPass view;
        view.name = early?"early spell fog curve alpha":"spell fog curve alpha";
        view.code = spell_fog_curve_view_frag_spv;
        view.bytes = sizeof spell_fog_curve_view_frag_spv;
        view.textures[0] = {pass.target->view, true};
        view.blend.colorWriteMask = 0x7;
        hostDraw(dev, cb, frame, view,nlvk::Family::Fog);
    }
#endif
    return pass.target;
}
