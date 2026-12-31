// Pure helpers of the Vulkan layer (vk_layer_northlight.cpp), kept free of Vulkan and Windows so
// tests/vklayer_logic.cpp can build and check them on their own.
#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include "../core/heat_shimmer_settings.h"
#include <string>
#include <unordered_map>
#include <vector>
#include "../core/effect_registers.h"
#include "../core/effect_cpu_costs.h"
#include "../core/effect_gpu_costs.h"
#include "../core/name_blend.h"
#include "../core/foreground_blend.h"
#include "../sky/stock_weather_art.h"
#include "../lights/world_local_lights.h"
#include "../world/receiver_light_bank.h"

namespace NorthlightCelestialProfiles {struct Table;}
namespace NorthlightQuality {struct Settings;}

namespace nlvk {

enum class LiquidSurface {Unknown,Water,Magma};
inline LiquidSurface stockLiquidSurface(uint64_t vertex,uint64_t fragment){
    // vsLiquidWater:0 to :3, the client picks one by its shadow quality
    const bool water=vertex==UINT64_C(0x23f463580601f21d)||vertex==UINT64_C(0xc84b081848c50865)||
                     vertex==UINT64_C(0x0ea51784c6d86f73)||vertex==UINT64_C(0x63bd9980ce641197);
    if(water&&fragment==UINT64_C(0xa93f9a1a58f20e26))return LiquidSurface::Water;
    if(vertex==UINT64_C(0x5bb2e262dd748726)&&fragment==UINT64_C(0x484a65c5de9728c7))return LiquidSurface::Magma;
    return LiquidSurface::Unknown;
}
// All aliases of a shared module must identify the same liquid and stage.
inline LiquidSurface liquidModule(const std::string& stage,const std::vector<std::string>& names){
    if(names.empty()||(stage!="vertex"&&stage!="pixel"))return LiquidSurface::Unknown;
    const bool vertex=stage=="vertex";
    auto result=LiquidSurface::Unknown;
    for(const auto& name:names){
        const auto role=name.substr(0,name.find_first_of(":@"));
        LiquidSurface kind;
        if(role==(vertex?"vsLiquidWater":"psLiquidWater")||role==(vertex?"vsLiquidWaterNoSpec":"psLiquidWaterNoSpec"))
            kind=LiquidSurface::Water;
        else if(role==(vertex?"vsLiquidMagma":"psLiquidMagma"))kind=LiquidSurface::Magma;
        else return LiquidSurface::Unknown;
        if(result!=LiquidSurface::Unknown&&result!=kind)return LiquidSurface::Unknown;
        result=kind;
    }
    return result;
}
inline LiquidSurface stockLiquidSurface(LiquidSurface vertex,LiquidSurface fragment){
    return vertex==fragment?vertex:LiquidSurface::Unknown;
}

// The stock client's built-in world-name program (plain names drawn inside the world pass), by the module hashes the layer
// logs for unlisted shaders (`unmatched:<hash>/<size>`): vertex 3172 bytes, fragment 7112 bytes.
inline bool stockNameProgram(uint64_t vertex,uint64_t fragment){
    return vertex==UINT64_C(0xe120ca3e3ec4864a)&&fragment==UINT64_C(0xdc13e2c02ff42deb);
}

// A D3D-style camera projection, row-major: [px 0 0 0 | 0 py 0 0 | 0 0 A B | 0 0 1 0] with
// A = f/(f-n), B = -n f/(f-n). projectionAt accepts only that pattern with plausible values.
struct Projection {float px=0,py=0,nearZ=0,farZ=0;};
inline bool projectionAt(const float* p,Projection& out){
    if(!(p[0]>.3f&&p[0]<10.f&&p[5]>.3f&&p[5]<10.f))return false;
    if(p[1]!=0.f||p[2]!=0.f||p[3]!=0.f||p[4]!=0.f||p[6]!=0.f||p[7]!=0.f||p[8]!=0.f||p[9]!=0.f)return false;
    if(p[12]!=0.f||p[13]!=0.f||p[14]!=1.f||p[15]!=0.f)return false;
    const float a=p[10],b=p[11];
    if(!std::isfinite(a)||!std::isfinite(b)||!(a>1.f)||!(b<0.f))return false;
    const float n=-b/a,f=b/(1.f-a);
    if(!(n>1e-4f&&n<10.f&&f>n*10.f&&f<1e7f))return false;
    out={p[0],p[5],n,f};
    return true;
}

// The projection used when the live read fails: near, far and a diagonal field of view in degrees.
inline Projection fallbackProjection(float fovDegrees,float aspect,float nearZ,float farZ){
    const float tanDiag=std::tan(fovDegrees*.5f*3.14159265f/180.f),diag=std::sqrt(1.f+aspect*aspect);
    return {diag/(tanDiag*aspect),diag/tanDiag,nearZ,farZ};
}

// Readable bytes of a mapping: the client maps with VK_WHOLE_SIZE (~0), so bound by the allocation.
inline uint64_t mappedBytes(uint64_t mapOffset,uint64_t size,uint64_t allocation){
    return size==~uint64_t(0)?(allocation>mapOffset?allocation-mapOffset:0):size;
}

// ---- draw classes -------------------------------------------------------------------------------
// What a draw renders, from the manifest names of its pipeline's shaders. The M2 families follow
// src/gamedata/m2_shader_families.h (the D3D9 proxy's table): CDiffuse_T1 particles, Color_T1 unlit
// particles, *_Proj_Proj projected textures, the other Diffuse_* vertex shaders models. Shaders missing
// from the manifest are the client's own fixed-function programs.
enum class DrawClass:uint8_t {Unknown,Terrain,Wmo,Model,Particle,ParticleUnlit,Projected,Liquid,Ripples,Detail,Weather,
                              Shadow,PostFx,UI,FixedFunction,Count};
constexpr unsigned DrawClassCount=unsigned(DrawClass::Count);
inline const char* drawClassName(DrawClass c){
    static const char* const names[]={"unknown","terrain","wmo","model","particle","particleunlit","projected","liquid",
                                      "ripples","detail","weather","shadow","postfx","ui","fixedfunction"};
    return unsigned(c)<DrawClassCount?names[unsigned(c)]:"?";
}
inline uint32_t drawClassBit(DrawClass c){return 1u<<unsigned(c);}

// One manifest name ("Family:permutation" or "Family"); Unknown when the family is not listed.
inline DrawClass shaderNameClass(const std::string& name){
    const std::string f=name.substr(0,name.find(':'));
    const std::string base=f.substr(0,f.find('@'));
    auto starts=[&](const char* p){return f.rfind(p,0)==0;};
    auto ends=[&](const char* s){const size_t n=std::char_traits<char>::length(s);return f.size()>=n&&f.compare(f.size()-n,n,s)==0;};
    if(starts("ShadowMap"))return DrawClass::Shadow;
    if(starts("Terrain"))return DrawClass::Terrain;
    if(starts("MapObj"))return DrawClass::Wmo;
    if(starts("vsLiquid")||starts("psLiquid"))return DrawClass::Liquid;
    if(f=="WaterRipples")return DrawClass::Ripples;
    if(f=="DetailDoodad")return DrawClass::Detail;
    if(base=="rain"||base=="sand"||base=="snowpoint"||base=="patter")return DrawClass::Weather;
    if(starts("FFX")||f=="Desaturate")return DrawClass::PostFx;
    if(f=="UI")return DrawClass::UI;
    if(f=="CDiffuse_T1")return DrawClass::Particle;
    if(f=="Color_T1")return DrawClass::ParticleUnlit;
    if(ends("_Proj_Proj"))return DrawClass::Projected;
    if(starts("Diffuse_")||starts("Combiners_"))return DrawClass::Model;
    return DrawClass::Unknown;
}
// One shader record, which lists every engine name sharing its bytes. The vs_1_1 programs that
// CDiffuse_T1 and Color_T1 share count as particles, as in the proxy; any other mix is Unknown.
template<class Names> DrawClass shaderRecordClass(const Names& names){
    auto particle=[](DrawClass k){return k==DrawClass::Particle||k==DrawClass::ParticleUnlit;};
    DrawClass c=DrawClass::Unknown;bool first=true;
    for(const auto& n:names){
        const DrawClass k=shaderNameClass(n);
        if(first){c=k;first=false;}
        else if(particle(k)&&particle(c)){if(k!=c)c=DrawClass::Particle;}
        else if(k!=c)return DrawClass::Unknown;
    }
    return c;
}
// A one-bone (rigid) M2 pipeline reads bone indices (location 7) and no blend weights (location 6), as D3D9's
// oneBoneTemplate requires BLENDINDICES without BLENDWEIGHT. Locations as captured from the client (plan task 4.3).
inline bool rigidVertexInputs(const uint32_t* locations,size_t count){
    bool indices=false,weights=false;
    for(size_t i=0;locations&&i<count;++i){indices=indices||locations[i]==7;weights=weights||locations[i]==6;}
    return indices&&!weights;
}
// A pipeline from its stages: the vertex shader decides (the M2 families are vertex shaders), then the
// pixel shader; a pipeline whose shaders are all missing from the manifest is fixed-function.
inline DrawClass pipelineClass(DrawClass vertex,bool vertexListed,DrawClass pixel,bool pixelListed){
    if(vertex!=DrawClass::Unknown)return vertex;
    if(pixel!=DrawClass::Unknown)return pixel;
    return !vertexListed&&!pixelListed?DrawClass::FixedFunction:DrawClass::Unknown;
}
// SpellFog: the SpellLayerClasses bit a folded draw belongs to (1 additive, 2 alpha, 4 modulate and mod2x) from the
// pipeline's class and its blend (2 alpha, 3 additive, 4 modulate, 5 mod2x); 0 when the layer never folds it. A blended
// model takes only alpha and additive: its modulate blends get no effect mask, so the world composites would fog them again.
inline unsigned spellFogClassBit(DrawClass cls,unsigned blend){
    const bool particle=cls==DrawClass::Particle||cls==DrawClass::ParticleUnlit||cls==DrawClass::Projected;
    if(blend<2||blend>5||(!particle&&cls!=DrawClass::Model)||(cls==DrawClass::Model&&blend>3))return 0;
    return blend==3?1u:blend==2?2u:4u;
}
// SpellTrace: the layer logs `frames` world frames from the first one at or after frame `start` (1800; the GPU fixture moves it;
// `first` remembers it, 0 until then).
inline bool spellTraceActive(unsigned frames,uint64_t& first,uint64_t frame,uint64_t start=300){
    if(!frames||frame<start)return false;
    if(!first)first=frame;
    return frame-first<frames;
}
// "liquid, particle" -> a bit mask of classes; "none" or nothing -> 0. False on an unknown name.
inline bool parseDrawClasses(const char* text,uint32_t& mask){
    uint32_t m=0;std::string word;
    for(const char* p=text;;++p){
        const char ch=*p;
        if(ch>='a'&&ch<='z'){word+=ch;continue;}
        if(ch>='A'&&ch<='Z'){word+=char(ch-'A'+'a');continue;}
        if(!word.empty()&&word!="none"){
            unsigned i=0;
            while(i<DrawClassCount&&word!=drawClassName(DrawClass(i)))++i;
            if(i==DrawClassCount)return false;
            m|=1u<<i;
        }
        word.clear();
        if(ch==0||ch=='\n'||ch=='\r'||ch=='#')break;
        if(ch!=','&&ch!=' '&&ch!='\t')return false;
    }
    mask=m;
    return true;
}

// ---- masks --------------------------------------------------------------------------------------
// After the world pass the layer replays these classes' draws into two masks (see the mask replay section
// of vk_layer_northlight.cpp): water from liquid surfaces, effect coverage from ripples, particles, projected
// textures, weather and the client's built-in programs (name plates and other overlays).
// WaterRipples is a blended overlay drawn after the liquid batch with depth writes off.
constexpr uint32_t WaterMaskClasses=(1u<<unsigned(DrawClass::Liquid));
constexpr uint32_t EffectMaskClasses=(1u<<unsigned(DrawClass::Particle))|(1u<<unsigned(DrawClass::ParticleUnlit))|
    (1u<<unsigned(DrawClass::Ripples))|(1u<<unsigned(DrawClass::Projected))|(1u<<unsigned(DrawClass::Weather))|(1u<<unsigned(DrawClass::FixedFunction));

// Whether a draw is replayed into the water and effect masks: its class, or a model drawn as an overlay
// (modelEffect). Not in the sky band (skyBand: viewport depth 1..1, the skybox models' clouds and stars): those lie
// behind the whole world and cover no world pixel. The celestial passes discard every effect-marked pixel, so their
// marks hid the moon wherever a skybox cloud crossed it (Dalaran at night). Most skybox draws are indirect, so the
// sky-layer capture (skyDrawAction, direct draws only) never sees them: this rule is what keeps them out.
inline bool maskDraw(DrawClass c,bool modelEffect,bool skyBand){
    return !skyBand&&(((WaterMaskClasses|EffectMaskClasses)&drawClassBit(c))!=0||(c==DrawClass::Model&&modelEffect));
}

// VkBlendFactor and VkBlendOp values, mirrored so this header stays free of Vulkan (the layer checks them).
namespace blend {
inline constexpr uint32_t Zero=0,One=1,SrcColor=2,OneMinusSrcColor=3,DstColor=4,OneMinusDstColor=5,SrcAlpha=6,OneMinusSrcAlpha=7;
inline constexpr uint32_t Add=0;
}
// One colour attachment's blend state (VkPipelineColorBlendAttachmentState without the Vulkan types).
struct Blend {bool enable=false;uint32_t srcColor=blend::One,dstColor=blend::Zero,colorOp=blend::Add,
                                    srcAlpha=blend::One,dstAlpha=blend::Zero,alphaOp=blend::Add,writeMask=0xf;};

inline NorthlightForeground::Blend foregroundBlend(const Blend& n){
    constexpr NorthlightForeground::Factors factors{blend::One,blend::SrcAlpha,blend::OneMinusSrcAlpha};
    return factors.classify(n.enable,n.colorOp==blend::Add,n.srcColor,n.dstColor);
}

inline bool blendRain(Blend& state){
    using namespace blend;
    namespace SW=NorthlightStockWeather;
    if(!state.enable)return false;
    const auto color=[](uint32_t f){return f==DstColor?SW::Factor::DestColor:f==SrcColor?SW::Factor::SrcColor:
        f==SrcAlpha?SW::Factor::SrcAlpha:f==OneMinusSrcAlpha?SW::Factor::InvSrcAlpha:SW::Factor::Other;};
    // The coupled alpha pair is DstColor/SrcColor; a DstAlpha/SrcAlpha pair stays unchanged.
    const auto alpha=[](uint32_t f){return f==DstColor?SW::Factor::DestAlpha:f==SrcColor?SW::Factor::SrcAlpha:SW::Factor::Other;};
    const auto op=[](uint32_t o){return o==Add?SW::Op::Add:SW::Op::Other;};
    const SW::Blend in{color(state.srcColor),color(state.dstColor),op(state.colorOp),alpha(state.srcAlpha),alpha(state.dstAlpha),op(state.alphaOp)};
    SW::Blend out;
    if(!SW::rainBlend(in,out))return false;
    state.srcColor=SrcAlpha;state.dstColor=OneMinusSrcAlpha;
    if(out.srcAlpha!=in.srcAlpha||out.dstAlpha!=in.dstAlpha){state.srcAlpha=SrcAlpha;state.dstAlpha=OneMinusSrcAlpha;}
    return true;
}

// The effect mask's blend for a native effect draw, after NorthlightEffectCoverage::classify in the D3D9
// proxy (src/proxy/effect_coverage.h). The mask keeps rgb = the additive light the draw left in the
// frame and a = the coverage of alpha layers, so the composite can keep both from AO:
//   alpha or opaque layer without depth write: a = src.a + (1 - src.a) a, rgb *= 1 - src.a
//   the same with depth write (it hides what was under it): a and rgb *= 1 - src.a (opaque: both 0)
//   additive (one or srcalpha, one): rgb gets the native blend, a is kept
//   modulate (dstcolor,zero / zero,srccolor / dstcolor,srccolor): rgb gets the native blend, a is kept
// False when the draw leaves no mark (other blends, or colour writes off).
inline bool effectBlend(const Blend& n,bool depthWrite,Blend& out){
    using namespace blend;
    if((n.writeMask&7)!=7)return false;
    out=Blend{};out.enable=true;out.writeMask=0xf;
    const bool opaque=!n.enable||(n.srcColor==One&&n.dstColor==Zero&&n.colorOp==Add);
    const auto foreground=foregroundBlend(n);
    const bool alpha=foreground==NorthlightForeground::Blend::Straight||foreground==NorthlightForeground::Blend::Premultiplied;
    if(opaque||alpha){
        const uint32_t keep=opaque?Zero:OneMinusSrcAlpha;
        out.srcColor=Zero;out.dstColor=keep;
        out.srcAlpha=depthWrite?Zero:One;out.dstAlpha=keep;
        return true;
    }
    const bool additive=foreground==NorthlightForeground::Blend::Additive;
    const bool modulate=n.colorOp==Add&&((n.srcColor==DstColor&&n.dstColor==Zero)||(n.srcColor==Zero&&n.dstColor==SrcColor)||
                                         (n.srcColor==DstColor&&n.dstColor==SrcColor));
    if(!(additive&&!depthWrite)&&!modulate)return false;
    out.srcColor=n.srcColor;out.dstColor=n.dstColor;
    out.srcAlpha=Zero;out.dstAlpha=One;
    return true;
}

// The blend that collects a liquid's own colour over a target cleared to (0,0,0,1): rgb = the colour it adds, a = the share of the
// scene behind it that stays visible. False when the liquid's blend has no such split.
inline bool stockLiquidBlend(const Blend& n,Blend& out){
    using namespace blend;
    if((n.writeMask&7)!=7)return false;
    out=Blend{};out.enable=true;out.srcAlpha=Zero;
    if(!n.enable||(n.srcColor==One&&n.dstColor==Zero&&n.colorOp==Add)){out.srcColor=One;out.dstColor=out.dstAlpha=Zero;return true;}
    const auto foreground=foregroundBlend(n);
    if(foreground==NorthlightForeground::Blend::Other)return false;
    out.srcColor=n.srcColor;out.dstColor=n.dstColor;
    out.dstAlpha=foreground==NorthlightForeground::Blend::Additive?One:OneMinusSrcAlpha;
    return true;
}

// Only alpha and additive draws contribute a visible foreground on a clear mask.
inline bool modelOverlay(const Blend& n,bool depthWrite){
    const auto blendMode=foregroundBlend(n);
    if(depthWrite)return NorthlightForeground::fadedModel(true,n.writeMask,blendMode);
    return (n.writeMask&7)==7&&blendMode!=NorthlightForeground::Blend::Other;
}

// The client's own M2 model programs that the manifest does not list, by the module hashes the layer logs for unlisted shaders
// (`unmatched:<hash>/<size>`): fragment 12180 and 13124 bytes. Their opaque variants write depth; the blended ones draw
// translucent world models such as cobwebs. The spell-fog rewriter does not know them, so it cannot fold fog into them.
inline bool unlistedModelProgram(uint64_t fragment){
    return fragment==UINT64_C(0xadbf56eea6e0bccb)||fragment==UINT64_C(0xccbaf1a7aaafd4e0);
}

// An unlisted model program that alpha blends or modulates over depth without writing it. An effect mark would hide it from world fog and
// nothing else would fog it, so it leaves no mark and the world pass fogs its pixels. Additive blends keep theirs:
// those marks already compose with fog.
inline bool worldAlphaUnfolded(DrawClass cls,uint64_t fragment,const Blend& n,bool depthTest,bool depthWrite,bool stencil){
    if(cls!=DrawClass::FixedFunction||!unlistedModelProgram(fragment)||!depthTest||depthWrite||stencil||(n.writeMask&7)!=7)return false;
    const auto foreground=foregroundBlend(n);
    const bool modulate=n.colorOp==blend::Add&&((n.srcColor==blend::DstColor&&n.dstColor==blend::Zero)||
                                                (n.srcColor==blend::Zero&&n.dstColor==blend::SrcColor)||
                                                (n.srcColor==blend::DstColor&&n.dstColor==blend::SrcColor));
    return foreground==NorthlightForeground::Blend::Straight||foreground==NorthlightForeground::Blend::Premultiplied||modulate;
}

// A draw that writes neither colour nor depth (the client's occlusion query boxes) changes nothing the effect
// mask could hold. The replay skips it; reporting it as a missing variant marks the mask incomplete, which
// turns static shadows and every fog pass off for the frame. writeMask is the OR over all colour attachments.
inline bool maskInert(const Blend& n,bool depthWrite){return !(n.writeMask&0xf)&&!depthWrite;}

// The depthWrite to give effectBlend. Built-in (fixed-function) programs that blend are overlays even when
// they write depth: plain NPC names (text without a health bar) are drawn in the world pass with alpha
// blending and depth writes, and AO must stay off them.
inline bool effectSurface(DrawClass cls,const Blend& n,bool depthWrite){
    if(cls==DrawClass::Model&&modelOverlay(n,depthWrite))return false;
    return depthWrite&&!(cls==DrawClass::FixedFunction&&n.enable);
}

// D3D9's world-name blend test (src/core/name_blend.h) on colour attachment 0's recorded blend.
inline bool nameBlend(const Blend& n){
    using F=NorthlightNameBlend::Factor;
    const auto map=[](uint32_t f){return f==blend::Zero?F::Zero:f==blend::SrcColor?F::SrcColor:f==blend::SrcAlpha?F::SrcAlpha:F::Other;};
    return NorthlightNameBlend::name((n.writeMask&7u)!=0,n.enable,map(n.srcColor),map(n.dstColor));
}

// A negative fixed time follows the clock, which wraps like D3D9's: a larger value loses the float steps fast waves need.
inline float liquidSeconds(float fixed,uint64_t milliseconds){return fixed>=0.f?fixed:float(std::fmod(double(milliseconds)*.001,3600.));}

// Effect families of the D3D9 parity tracker. A family that is not accepted keeps its gated features off for
// players; NORTHLIGHT_VKLAYER_EVIDENCE=1 turns them on. Each family plan flips its own entry below.
using NorthlightPerformance::Family;
using NorthlightPerformance::CpuFamilyScope;
using NorthlightPerformance::familyName;
inline constexpr bool familyAccepted[unsigned(Family::Count)]={true,true,true,true,true,true,false,true,true};
// The families whose evidence gate is open (NORTHLIGHT_VKLAYER_EVIDENCE): a struct so a bool never converts into a mask.
struct Evidence{
    unsigned families=0;
    unsigned closed=0;   // accepted families that a test runs as if they were not; players never set it
    static Evidence all(){return {(1u<<unsigned(Family::Count))-1};}
    bool has(Family f) const {return (families>>unsigned(f))&1u;}
};
inline bool familyOn(Family f,Evidence evidence){return (familyAccepted[unsigned(f)]&&!((evidence.closed>>unsigned(f))&1u))||evidence.has(f);}
// The scRGB path has its own output capability checks and a restart setting.
// Its availability does not imply a visual parity sign-off on every display.
inline bool hdrAvailable(Evidence evidence){
    return !(evidence.closed&(1u<<unsigned(Family::Hdr)))||evidence.has(Family::Hdr);
}
// "1" = every family, "0"/""/null = none, else comma separated Family enumerator names (case-insensitive).
// Unknown tokens are ignored and returned comma-joined in *unknown.
inline const char* familyToken(Family f){
    static const char* const tokens[]={"AoBloom","Sky","Fog","Shadows","Lights","Gi","Materials","ScreenWeather","Tideglass","Hdr","Settings"};
    static_assert(sizeof tokens/sizeof*tokens==unsigned(Family::Count),"token table out of sync with Family");
    return tokens[unsigned(f)];
}
inline Evidence parseEvidence(const char* value,std::string* unknown){
    Evidence e;
    const std::string v=value?value:"";
    if(v=="1")return Evidence::all();
    for(size_t pos=0;pos<=v.size();){
        size_t end=v.find(',',pos);if(end==std::string::npos)end=v.size();
        size_t a=pos,b=end;
        while(a<b&&isspace((unsigned char)v[a]))++a;
        while(b>a&&isspace((unsigned char)v[b-1]))--b;
        const std::string t=v.substr(a,b-a);pos=end+1;
        if(t.empty()||t=="0")continue;
        bool known=false;
        for(unsigned i=0;i<unsigned(Family::Count)&&!known;++i){
            const std::string n=familyToken(Family(i));
            known=n.size()==t.size()&&std::equal(t.begin(),t.end(),n.begin(),[](char x,char y){return tolower((unsigned char)x)==tolower((unsigned char)y);});
            if(known)e.families|=1u<<i;
        }
        if(!known&&unknown)*unknown+=(unknown->empty()?"":",")+t;
    }
    return e;
}

// Contact AO settings. strength is the shader value: 0.6 at 100 percent. hideClasses (a DrawClass bit
// mask) drops those draws from the frame, to check the classification by eye. masks: replay the water and
// effect masks (0 leaves them empty, for comparison).
struct WaterFrame;   // water_frame_settings.h
struct AoSettings {float nearZ=.2f,farZ=2500.f,fov=92.2f,depthMax=.94f,radius=2.f,strength=.6f;int debug=0;bool live=true;uint32_t hideClasses=0;bool masks=true;bool fog=true;unsigned haze=50;
                   bool tideglassUnderwater=false,tideglassSurface=false,tideglassReflections=false,tideglassStaticMirror=false,tideglassActorMirror=false,tideglassWakes=false;
    bool tideglassSlime=false,tideglassSlimeReflections=false,tideglassSlimeMirror=false,tideglassRipples=false,tideglassGround=false,tideglassUnderwaterScenery=false;
    bool tideglassWetness=false;   // follows the rain with Puddles at 0 too, so they fit the weather once they're turned on
    std::shared_ptr<const WaterFrame> water;   // the water.ini values these switches came from
    std::shared_ptr<const NorthlightCelestialProfiles::Table> celestial;
    unsigned method=0,quality=0,nightBrightness=50,aurora=0;
    bool contactShadows=false;
    unsigned staticShadows=0,staticShadowSoftness=50,staticShadowContactRadius=100;
    bool staticShadowFar=true;
    bool actorShadows=false,lampActorShadows=false,grassShadows=false;
    bool replayShadowCasters()const{return (actorShadows&&staticShadows)||lampActorShadows;}
    // Directional shadow keys beyond the three above; every field is disabled (zero) until applySharedQuality sets it
    // behind the Shadows gate.
    struct ShadowSettings {
        bool provider=false,soft=false,pivotCorrection=false,actorDetail=false,blobShadows=false,disableOriginalTerrain=false;
        unsigned directionSteps=0,cacheSlices=0,farInterval=0,nearInterval=0;
        unsigned actorRadius=0,actorBudgetMiB=0,actorCpuMs=0,minSkinnedTriangles=0,blobStrength=0;
    } shadow;
    NorthlightHeat::Options shimmer;
    std::shared_ptr<const NorthlightHeat::Models> shimmerModels;
    bool tideglassMagma=false,tideglassMagmaShade=false,tideglassMagmaGlow=false,tideglassMagmaBracket=false;
    bool wantsMagmaReceiver() const {return tideglassMagma||tideglassMagmaShade||tideglassMagmaGlow;}
    // The client draws slime with the magma shaders.
    bool wantsMagmaShaders() const {return wantsMagmaReceiver()||tideglassSlime;}
    bool wantsLiquidSurface() const {return tideglassSurface||wantsMagmaShaders();}
    // The view from below also needs the scene as it was before the liquid.
    bool wantsWaterScene() const {return wantsLiquidSurface()||tideglassUnderwater;}
    bool wantsStaticMirror() const {return tideglassStaticMirror||tideglassSlimeMirror||tideglassUnderwaterScenery;}
    bool wmoCavity=false;
    std::shared_ptr<const NorthlightQuality::Settings> materials;
    bool catalogueLamps=false;
    bool catalogueFog=false;
    bool equipmentFog=false;
    bool equipmentFogTrace=false;
    // Lights and GI gate keys; every field stays at its disabling value until applySharedQuality sets it behind the gate.
    struct LightSettings {
        bool on=false,equipment=false,attachedShadows=false,pointShadows=false,adaptiveRefresh=false;
        unsigned limit=0,attachedInner=0,shadowLimit=0,shadowDistance=0,refreshMs=0,facesPerFrame=0,refreshCpuMs=0;
        unsigned casterWorkers=0;
    } lights;
    // The actor-replay light banks are captured for equipment lights (Lights) and for equipment lamp fog.
    bool wantsEquipmentBanks() const {return equipmentFog||(lights.on&&lights.equipment);}
    struct GiSettings {
        bool on=false,fastBvh=false,dynamicProbes=false,preserveRigidRoomLight=false;
        unsigned strength=0,rays=0,bounces=0,distance=0,chunkRadius=0,moveStep=0,ahead=0,threads=0,prelitMix=0,roomLightRetention=20;
        unsigned geometryBuildLanes=0;
        int brightness=0;
    } gi;
    unsigned hazeStart=75,hazeBand=6,rainFog=1,fogCloudDensity=100,pointLightFogScatter=100;
    bool hazeTerrain=true,hazeEdge=true,hazeSolar=true;
    bool skyClouds=false,skyCloudVolume=false,foreverCelestial=false;
    bool celestialEffects=false;
    bool skyParity=false;
    bool fogParity=false;
    unsigned spellClasses=15,spellTrace=0;
    unsigned skyCloudCoverage=32;
    bool wideBloom=false;
    float bloomStrength=1.f;
    bool bloom=true,worldFog=true,regionalFog=false,fogTerrain=true,fogNoise=true,fogClouds=true,rainLens=true,rainRivulets=true;
    bool snowLens=true,snowFrost=true,sandLens=true,weatherMemory=true,weather=false;   // weather: Weather with Effects (the rain mist skip)
    float rainLensStrength=.60f,rainLensSize=1.f,snowLensStrength=.60f,snowFrostStrength=.70f,sandLensStrength=.60f;
    float snowLensSize=1.f,sandLensSize=1.f;
    float rainDropSize=1.f,snowFlakeSize=1.f;bool menuWeatherPerformance=false;
    unsigned weatherWindDirection=0,weatherWindStrength=100;
    bool weatherCameraMotion=true,godrays=true;
    bool nameMask=false,nameMaskDebug=false;
    bool noBloom=false;};   // diagnostic only (NORTHLIGHT_VKLAYER_NO_BLOOM); applySharedQuality leaves it alone

// The highest debug view: 1 the AO term, 2 depth, 3 normals, 4/5 AO texels, 6 the masks, 7 the fog share,
// 8 the effect host's scene copy check (AO as usual, then the scene copied before it is put back: the frame
// shows no AO when the copy works), 9 the actor ownership mask, 10 active local lights only, 11 active shadows.
constexpr int DebugViews=11,SceneCopyView=8,ActorMaskView=9,ActiveLightsView=10,ActiveShadowsView=11;
struct ActiveLightsBreakdown {
    unsigned total=0,world=0,m2=0,authored=0,attached=0,particle=0,flash=0;
    unsigned nightOnly=0,pulsing=0,moonwell=0;
};
inline ActiveLightsBreakdown classifyActiveLights(const NorthlightLocalLights::Light* lights,unsigned count){
    ActiveLightsBreakdown out;
    out.total=count;
    for(unsigned i=0;i<count;++i){
        const auto& l=lights[i];
        if(l.flags&NorthlightLocalLights::Attached)++out.attached;
        else if(l.flags&NorthlightLocalLights::NativeSceneEmitter)++out.particle;
        else if(l.flags&NorthlightLocalLights::Flash)++out.flash;
        else if(l.kind==1)++out.world;
        else if(l.kind==3)++out.authored;
        else ++out.m2;
        if(l.flags&NorthlightLocalLights::NightOnly)++out.nightOnly;
        if(l.flags&(NorthlightLocalLights::FirePulse|NorthlightLocalLights::CandlePulse))++out.pulsing;
        if(l.flags&NorthlightLocalLights::Moonwell)++out.moonwell;
    }
    return out;
}
struct ActiveShadowsBreakdown {
    unsigned active=0,total=0;
    unsigned sun=0,moon=0;
    unsigned pointActive=0,pointTotal=0,pointLimit=0;
    unsigned pointWorld=0,pointM2=0,pointAuthored=0,pointAttached=0;
};
inline ActiveShadowsBreakdown classifyActiveShadows(bool sunActive,bool moonActive,
                                                    bool sunRequired,bool moonRequired,
                                                    const NorthlightLocalLights::Light* pointActiveLights,unsigned pointActiveCount,
                                                    const NorthlightLocalLights::Light* allLights,unsigned allLightCount,
                                                    unsigned pointLimit){
    ActiveShadowsBreakdown out;
    out.sun=sunActive?1u:0u;
    out.moon=moonActive?1u:0u;
    out.pointActive=pointActiveCount;
    out.pointLimit=pointLimit;
    for(unsigned i=0;i<pointActiveCount;++i){
        const auto& l=pointActiveLights[i];
        if(l.flags&NorthlightLocalLights::Attached)++out.pointAttached;
        else if(l.kind==1)++out.pointWorld;
        else if(l.kind==3)++out.pointAuthored;
        else ++out.pointM2;
    }
    unsigned pointEligible=0;
    for(unsigned i=0;i<allLightCount;++i){
        if(allLights[i].flags&NorthlightLocalLights::CastShadow)++pointEligible;
    }
    out.pointTotal=std::max(pointEligible,pointActiveCount);
    out.active=out.sun+out.moon+out.pointActive;
    const unsigned dirTotal=(sunRequired||sunActive?1u:0u)+(moonRequired||moonActive?1u:0u);
    out.total=dirTotal+out.pointTotal;
    return out;
}
// Ctrl+Shift+F12: the next debug view, wrapping from the last back to 0 (off); an out-of-range value restarts at 0.
inline int nextDebugView(int view){return view<0||view>=DebugViews?0:view+1;}
// The panel session exists only with [Renderer] SettingsOverlay on and a settings service (the window is known by then).
inline bool panelWanted(bool settingsOverlay,bool haveService){return settingsOverlay&&haveService;}
// A swapchain recreate creates the new swapchain before it destroys the old one: the panel session of a window goes
// only when no remaining swapchain (`windows`, one entry per swapchain, 0 = none) still shows that window.
inline bool windowStillShown(const std::vector<std::uintptr_t>& windows,std::uintptr_t window){
    return window&&std::find(windows.begin(),windows.end(),window)!=windows.end();
}
// The layer GPU time to show: the last reading while it is under a second old (`at`/`now` in ms, 0 = never measured),
// else -1. Effects off or a loading screen run no layer pass, so an old reading must not look current.
inline float freshGpuMs(float ms,unsigned long long at,unsigned long long now){
    return ms>=0&&at&&now>=at&&now-at<1000?ms:-1.f;
}

// northlight.debug.ini keys that remain: diagnostics only.
inline bool diagnosticAoKey(const std::string& key){
    for(const char* k:{"near","far","fov","depthmax","live","debug","masks","hide","equipmentfogtrace","tideglassmagmabracket"})
        if(key==k)return true;
    return false;
}

// One northlight.debug.ini line ("key = value"; "hide = liquid, particle" takes class names). northlight.debug.ini holds diagnostics only
// (features come from the shared settings files). Returns false for a malformed line or any other key.
inline bool applyAoLine(AoSettings& s,const char* line){
    char k[64]={};float v=0;
    int at=0;
    if(std::sscanf(line," hide =%n",&at)==0&&at>0){
        uint32_t mask;
        if(!parseDrawClasses(line+at,mask))return false;
        s.hideClasses=mask;
        return true;
    }
    if(std::sscanf(line," %63[a-z] = %f",k,&v)!=2||!std::isfinite(v))return false;
    const std::string key=k;
    if(key=="near")s.nearZ=std::clamp(v,.001f,10.f);
    else if(key=="far")s.farZ=std::clamp(v,50.f,100000.f);
    else if(key=="fov")s.fov=std::clamp(v,20.f,160.f);
    else if(key=="depthmax")s.depthMax=std::clamp(v,.1f,1.f);
    else if(key=="debug")s.debug=std::clamp(int(v),0,DebugViews);
    else if(key=="equipmentfogtrace")s.equipmentFogTrace=v!=0.f;
    else if(key=="tideglassmagmabracket")s.tideglassMagmaBracket=v!=0.f;
    else if(key=="live")s.live=v!=0.f;
    else if(key=="masks")s.masks=v!=0.f;
    else return false;
    return true;
}

// The game's fog for one frame, as its M2 shaders apply it: visibility T(z) = min(pow(max(z x + y, 0), p), 1)
// at view depth z (vertex c30 = x, y, p), and the colour mixed in, lerp(colour, lit, T) (pixel c2).
// on is false when no fog was read; AO then treats the whole colour as lit.
struct Fog {float x=0,y=1,power=1,r=0,g=0,b=0;bool on=false;};
// Accepts the two rows of an M2 draw: a finite, falling ramp (x < 0) with a power in (0, 64], or a flat one
// (x = 0, y >= 1: the game's fog is off, T = 1), and a colour in [0, 1]. Anything else leaves out unchanged.
// Some draws keep a position or a direction in c30, so a ramp must also span a yard or more and end a yard or more ahead.
inline bool fogFromRows(const float vs30[4],const float ps2[4],Fog& out){
    for(int i=0;i<3;++i)if(!std::isfinite(vs30[i])||!std::isfinite(ps2[i]))return false;
    if(!(vs30[2]>0.f&&vs30[2]<=64.f))return false;
    const bool flat=vs30[0]==0.f&&vs30[1]>=1.f;
    if(!flat&&!(vs30[0]<0.f&&vs30[0]>=-1.f&&vs30[1]>=-vs30[0]))return false;
    for(int i=0;i<3;++i)if(ps2[i]<0.f||ps2[i]>1.f)return false;
    out=Fog{vs30[0],vs30[1],vs30[2],ps2[0],ps2[1],ps2[2],!flat};
    return true;
}
// Additive models carry the world's ramp with a black colour. last: the reading held so far.
inline bool blackModelFog(const Fog& f,const Fog& last){
    const auto black=[](const Fog& v){return v.r==0.f&&v.g==0.f&&v.b==0.f;};
    return f.on&&last.on&&black(f)&&!black(last)&&f.x==last.x&&f.y==last.y&&f.power==last.power;
}
// The visibility the game's fog leaves at view depth z (1: no fog).
inline float fogVisibility(const Fog& f,float z){
    if(!f.on)return 1.f;
    const float base=std::max(z*f.x+f.y,0.f);
    return base==0.f?0.f:std::min(std::pow(base,f.power),1.f);
}

// The projection, fog and projection rows read from one opaque model draw.
struct HazeInputs {Projection projection;Fog fog;float rows[16]={};};
// A frame whose world passes draw no usable model (nothing in view, or only draws whose rows are rejected) reads no
// haze inputs, and that would turn off every effect gated on them. This holds the last reading while the map is unchanged
// and the camera and sky are read: for HoldFrames anywhere, and with no time limit while the camera stays within
// HoldRange of where it was read, since a camera left on the sky never draws a model.
class HazeInputsHold {
public:
    static constexpr unsigned long long HoldFrames=1800;
    static constexpr float HoldRange=40.f;
    // candidate: this pass's reading or null. world: the camera and sky were read this pass. Returns the inputs to
    // use for this pass (valid until the next call), or null.
    const HazeInputs* use(const HazeInputs* candidate,bool world,const char* map,const float (&position)[3],unsigned long long serial){
        if(!world){valid_=false;return nullptr;}
        if(valid_&&std::strncmp(map_,map,sizeof map_)!=0)valid_=false;
        if(candidate){
            held_=*candidate;seen_=serial;valid_=true;
            std::copy_n(position,3,position_);
            std::strncpy(map_,map,sizeof map_-1);map_[sizeof map_-1]=0;
        }else if(valid_&&serial-seen_>HoldFrames){
            float away=0;
            for(unsigned i=0;i<3;++i){const float d=position[i]-position_[i];away+=d*d;}
            valid_=away<=HoldRange*HoldRange;
        }
        return valid_?&held_:nullptr;
    }
private:
    HazeInputs held_;
    unsigned long long seen_=0;
    float position_[3]={};
    char map_[64]={};
    bool valid_=false;
};

// The world framebuffer is drawn by two render passes a frame: one that clears it and draws terrain and WMOs inline
// (and the models too, the player and doodads, when the client does not split them across worker secondaries), then
// the learned world pass (it loads), after which the layer's effects run. The first pass is journaled like the world
// pass, and its journal is carried to that injection so the haze search, the masks and the actor replay see its draws.
// Handles are passed as integers so this stays free of Vulkan.
inline bool worldFramebuffer(const std::vector<std::uintptr_t>& world,std::uintptr_t framebuffer){
    return framebuffer&&std::find(world.begin(),world.end(),framebuffer)!=world.end();
}
// A pass on the world framebuffer that is not a learned world pair counts as world when it drew the models inline (no
// worker secondaries); one that drew only terrain and WMOs leaves them to the world passes after it.
// Draws that make an inline pass on the world framebuffer part of the world (its inline tail) rather than an overlay
// (the client's glow composite and UI draw only post-process and fixed-function quads).
inline bool sceneDrawClass(DrawClass c){
    return c==DrawClass::Terrain||c==DrawClass::Wmo||c==DrawClass::Model||c==DrawClass::Particle||
           c==DrawClass::ParticleUnlit||c==DrawClass::Liquid;
}
// Draws that only the world makes: menu scenes and portraits are models.
inline bool worldSurfaceClass(DrawClass c){return c==DrawClass::Terrain||c==DrawClass::Wmo;}

// Cursor into the current primary journal, evaluated before recording each draw.
struct WorldBoundary {
    enum class Command {Other,Indexed,IndexedCount};
    enum class Event {None,ClassUI,ShaderPair,ScreenDraw,LaterScene,LaterSky,MissedUI,RejectedPair,Unresolved,JournalGap,Ambiguous};
    Event event=Event::None;
    const char* eventName() const {
        switch(event){
        case Event::ClassUI:return "proposal-ui-class";
        case Event::ShaderPair:return "proposal-shader-pair";
        case Event::ScreenDraw:return "proposal-screen-draw";
        case Event::Ambiguous:return "ambiguous-screen-draw";
        case Event::LaterScene:return "later-scene";
        case Event::LaterSky:return "later-sky";
        case Event::MissedUI:return "missed-ui-class";
        case Event::RejectedPair:return "rejected-shader-pair";
        case Event::Unresolved:return "unresolved-state";
        case Event::JournalGap:return "journal-gap";
        default:return "none";
        }
    }
    struct Draw {
        DrawClass cls;
        uint64_t vertex,pixel;
        float minDepth,maxDepth;
        bool fullViewport,resolved,depthTest,depthWrite,stencilTest;
        Command command=Command::Other;
        bool sky() const {return fullViewport&&(minDepth==1||minDepth==.9990234375f)&&maxDepth==1;}
    };
    static bool isMenuUiDraw(const Draw& d){
        if(!d.fullViewport||!d.resolved||d.depthTest||d.depthWrite||d.stencilTest||d.minDepth!=0||d.maxDepth!=1)
            return false;
        if(d.cls==DrawClass::UI)return true;
        return (d.vertex==0xe120ca3e3ec4864aull&&d.pixel==0xdc13e2c02ff42debull)||
               (d.vertex==0xf79e2d00f771063bull&&d.pixel==0xfa615b14d14ee601ull);
    }
    bool collecting=false,world=false,uncertain=false,proposed=false;
    unsigned draws=0,worldDraws=0;
    size_t end=0,requiredEnd=0;
    Draw candidate{},observed{};

    template<class Op>
    void begin(bool evidence,bool complete,std::vector<Op>& ops,const std::vector<Op>& state,bool active){
        *this={};
        collecting=true;
        world=evidence;
        uncertain=!complete;
        if(!active)ops=state;
    }
    void beforeDraw(const Draw& d,size_t cursor){
        event=Event::None;
        if(!collecting)return;
        observed=d;
        if(cursor<requiredEnd){uncertain=true;event=Event::JournalGap;}
        const bool sky=d.sky();
        const bool scene=sceneDrawClass(d.cls);
        if(proposed){
            if(scene||sky){uncertain=true;event=sky?Event::LaterSky:Event::LaterScene;}
            return;
        }
        if(!d.resolved||!d.vertex||!d.pixel){uncertain=true;event=Event::Unresolved;}
        if(worldSurfaceClass(d.cls)&&d.fullViewport&&d.minDepth==0&&d.maxDepth<1&&d.maxDepth>0)
            world=true;
        // The observed shader pair is a clue, never sufficient evidence by itself.
        const bool pair=d.vertex==0xf79e2d00f771063bull&&d.pixel==0xfa615b14d14ee601ull;
        // The hidden HUD still uses the pair for direct draws. In combat the
        // indexed screen draw can precede the first counted batch.
        const bool batch=pair&&d.command==Command::IndexedCount;
        const bool screen=d.vertex==0xe120ca3e3ec4864aull&&d.pixel==0xdc13e2c02ff42debull&&
                          d.command==Command::Indexed;
        const bool overlay=world&&!scene&&d.fullViewport&&d.minDepth==0&&d.maxDepth==1&&
                           d.resolved&&!d.depthTest&&!d.depthWrite&&!d.stencilTest;
        if(overlay&&(d.cls==DrawClass::UI||batch||screen)){
            proposed=true;
            event=d.cls==DrawClass::UI?Event::ClassUI:screen?Event::ScreenDraw:Event::ShaderPair;
            candidate=d;
            end=cursor;
            worldDraws=draws;
            return;
        }
        if(d.cls==DrawClass::UI){uncertain=true;event=Event::MissedUI;}
        else if(overlay){uncertain=true;event=Event::Ambiguous;}
        else if(pair&&event==Event::None)event=Event::RejectedPair;
        if(scene||sky)requiredEnd=cursor+1;
        ++draws;
    }
    void skipDraw(size_t cursor){
        if(!collecting||proposed)return;
        if(requiredEnd==cursor+1)requiredEnd=cursor;
        if(draws)--draws;
    }
    bool usable() const {return world&&!uncertain;}
    // Only snapshot the live list before the proposed UI command enters it.
    bool atUI(size_t cursor) const {return collecting&&usable()&&proposed&&cursor==end;}
    template<class Op>
    void finish(std::vector<Op>& ops,bool complete,bool active){
        collecting=false;
        uncertain|=!complete||ops.size()<requiredEnd;
        if(!proposed){end=ops.size();worldDraws=draws;}
        if(!usable()){end=0;worldDraws=0;}
        if(!active)ops.clear();
    }
};
// How sure the layer is that a pass is the world, weakest first. fullTarget: it covers a whole SDR colour + sampled depth
// framebuffer (shadow maps use another colour format).
enum class WorldProof:uint8_t {None,Surfaces,Secondaries,Proven};
inline WorldProof worldProof(unsigned executes,bool fullTarget,unsigned surfaceDraws){
    if(executes>=4)return WorldProof::Proven;
    if(!fullTarget)return WorldProof::None;
    return executes?WorldProof::Secondaries:surfaceDraws?WorldProof::Surfaces:WorldProof::None;
}
// strongest: the best proof among the pairs already learned. A learned pass replaces every weaker one.
inline bool learnsWorldPass(WorldProof proof,WorldProof strongest){return proof==WorldProof::Proven||proof>strongest;}
inline bool prepassInjects(unsigned executes,unsigned models,unsigned actors){return !executes&&(models||actors);}
// A pass of a few worker secondaries on the world framebuffer, when a stronger proof already learned another render pass.
// inWorld: it drew terrain, WMOs or water, or follows a world pass of its frame. Models alone can be a menu scene.
inline bool scenePassInjects(unsigned executes,bool fullTarget,unsigned sceneDraws,bool inWorld){return executes&&fullTarget&&sceneDraws&&inWorld;}

// Bitmask of DescriptorSet indices statically referenced via OpDecorate in a SPIR-V module.
// Returns ~0u if the SPIR-V header is malformed so callers fall back conservatively.
inline uint32_t spirvDescriptorSets(const uint32_t* words,size_t wordCount){
    if(!words||wordCount<5||words[0]!=0x07230203u)return ~0u;
    uint32_t mask=0;
    for(size_t i=5;i<wordCount;){
        const uint32_t op=words[i]&0xffffu,len=words[i]>>16;
        if(!len||i+len>wordCount)return ~0u;
        if(op==71u&&len>=4&&words[i+2]==34u){
            const uint32_t set=words[i+3];
            if(set<32)mask|=1u<<set;
        }
        i+=len;
    }
    return mask;
}
// WoW's Full-Screen Glow blits the full world colour target into a smaller sampled colour attachment
// (e.g. 2560x1440 -> 640x360) before running FFXBox4/FFXGauss4/FFXGlow and UI.
inline bool isGlowDownsampleBlit(uint32_t worldW,uint32_t worldH,uint32_t dstW,uint32_t dstH,bool dstColorSampled,
                                 int32_t src0x,int32_t src0y,int32_t src1x,int32_t src1y,
                                 int32_t dst0x,int32_t dst0y,int32_t dst1x,int32_t dst1y){
    if(!dstColorSampled||!worldW||!worldH||!dstW||!dstH)return false;
    if(dstW>worldW||dstH>worldH)return false;
    return src0x==0&&src0y==0&&src1x==int32_t(worldW)&&src1y==int32_t(worldH)&&
           dst0x==0&&dst0y==0&&dst1x==int32_t(dstW)&&dst1y==int32_t(dstH);
}
// An inline-contents pass on or after a pending world must be verified by WorldBoundary.
// An empty secondary-contents pass (VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS with 0
// vkCmdExecuteCommands, e.g. camera inside a WMO with no terrain secondaries) cannot draw
// inline and must not suppress pending world passes.
inline bool suppressUnverifiedInlinePass(bool secondaryContents,unsigned executes,bool pending,
                                         bool confirmed,bool uncertain,bool proposed){
    if(executes||secondaryContents)return false;
    return (pending||confirmed)&&(!confirmed||uncertain||proposed);
}
// Only the current recording may authorize an interruption. Keep the old
// ordinal predictor isolated so diagnostics can compare timing without acting on it.
class FrameWorldPasses {
public:
    enum class Action {None,Flush,Defer,Reinject};
    struct Merge {
        static constexpr unsigned MaxInlineCopies=3;
        unsigned passes=0,copies=0;
        unsigned nextSlot()const{return copies<MaxInlineCopies?copies+1:0;}
    };
    // A failed copy or restore invalidates the whole recording, including later world passes.
    void reject(std::uintptr_t primary){
        decisions_[primary]=Decision::Suppressed;
    }
    bool mergePass(std::uintptr_t primary,Merge& merge,bool inlineContents,bool copied){
        if(closed(primary))return false;
        if(inlineContents&&(!copied||!merge.nextSlot())){
            reject(primary);
            return false;
        }
        ++merge.passes;
        if(copied)++merge.copies;
        return true;
    }
    // A separate UI pass contributes neither state nor a copy slot to the pending world.
    template<class Pass>
    bool collect(std::uintptr_t primary,Merge& merge,Pass& held,Pass& current,
                 bool inlineContents,const WorldBoundary* boundary=nullptr){
        if(boundary&&!boundary->worldDraws)return merge.passes!=0;
        if(!mergePass(primary,merge,inlineContents,inlineContents&&!current.secondaries.empty()))return false;
        if(merge.passes==1)held=std::move(current);
        else held.secondaries.insert(held.secondaries.end(),current.secondaries.begin(),current.secondaries.end());
        return true;
    }
    // Upload-only primaries never claim the world. A second world recording
    // cannot consume a partial merge or repeat an already completed injection.
    bool claim(uint64_t frame,std::uintptr_t primary,std::uintptr_t target=0){
        if(!owner_||frame!=frame_){owner_=primary;frame_=frame;target_=target;}
        if(owner_==primary)return !closed(primary);
        if(!closed(owner_))reject(owner_);
        reject(primary);
        return false;
    }
    void destroyed(std::uintptr_t target){
        if(owner_&&target_==target)forget(owner_);
    }
    bool closed(std::uintptr_t primary)const{
        const auto i=decisions_.find(primary);
        return i!=decisions_.end()&&i->second!=Decision::Pending;
    }
    Action begin(std::uintptr_t primary,bool target,bool inlined){
        comparison=prediction_.begin(primary,target,inlined);
        if(!target&&decisions_.count(primary)&&!closed(primary))reject(primary);
        return Action::None;
    }
    Action end(std::uintptr_t primary,bool target,bool world,bool inlined,unsigned scene,unsigned sky){
        comparison=prediction_.end(primary,target,world,inlined,scene,sky);
        if(closed(primary)||!target||(!world&&!(inlined&&(scene||sky)&&decisions_.count(primary))))return Action::None;
        decisions_[primary]=Decision::Pending;
        return Action::Defer;
    }
    Action ui(std::uintptr_t primary){
        if(closed(primary))return Action::None;
        decisions_[primary]=Decision::Complete;
        return Action::Flush;
    }
    Action glow(std::uintptr_t primary){
        if(closed(primary))return Action::None;
        decisions_[primary]=Decision::Complete;
        return Action::Flush;
    }
    Action transfer(std::uintptr_t primary){
        comparison=prediction_.transfer(primary);
        if(!closed(primary))reject(primary);
        return Action::None;
    }
    Action finish(std::uintptr_t primary){
        comparison=prediction_.finish(primary);
        decisions_.erase(primary);
        return Action::None;
    }
    void forget(std::uintptr_t primary){
        if(owner_==primary)owner_=0;
        prediction_.forget(primary);
        decisions_.erase(primary);
    }
    Action comparison=Action::None;
private:
    uint64_t frame_=0;
    std::uintptr_t owner_=0,target_=0;
    enum class Decision {Pending,Complete,Suppressed};
    std::unordered_map<std::uintptr_t,Decision> decisions_;
    class Prediction {
    public:
    // A render pass begins in primary. worldFramebuffer: on the world framebuffer. inlineContents: begun inline.
    Action begin(std::uintptr_t primary,bool worldFramebuffer,bool inlineContents){
        const auto p=primaries_.find(primary);
        if(p==primaries_.end()||!p->second.pending)return Action::None;
        if(!worldFramebuffer)return flush(p->second);
        if(!inlineContents)return Action::None;
        p->second.probe=true;
        const auto place=p->second.probes++;
        if(place<inlineTails_.size()&&inlineTails_[place]){p->second.heldInline=true;return Action::None;}
        return flush(p->second);
    }
    // A render pass ended. world: the layer classes it as a world pass (learned pair, pre-pass or proven).
    // sceneDraws, skyDraws: the scene (sceneDrawClass) and sky-layer draws an inline pass recorded.
    Action end(std::uintptr_t primary,bool worldFramebuffer,bool world,bool inlineContents,unsigned sceneDraws,unsigned skyDraws){
        if(!worldFramebuffer)return Action::None;
        auto& p=primaries_[primary];
        if(p.probe){
            p.probe=false;
            if(inlineTails_.size()<p.probes)inlineTails_.resize(p.probes);
            inlineTails_[p.probes-1]=sceneDraws!=0;
            if(p.heldInline){
                p.heldInline=false;
                if(!sceneDraws)return flush(p);
                p.pending=true;
                return Action::Defer;
            }
            return skyDraws?Action::Reinject:Action::None;
        }
        if(p.flushed&&inlineContents)return skyDraws?Action::Reinject:Action::None;
        if(!world)return Action::None;
        p.pending=true;
        return Action::Defer;
    }
    // A barrier or copy takes a world image out of its pass layout.
    Action transfer(std::uintptr_t primary){
        const auto p=primaries_.find(primary);
        return p!=primaries_.end()&&p->second.pending?flush(p->second):Action::None;
    }
    // The primary ends: nothing can follow its world passes.
    Action finish(std::uintptr_t primary){
        const auto p=primaries_.find(primary);
        if(p==primaries_.end())return Action::None;
        const bool pending=p->second.pending;
        primaries_.erase(p);
        return pending?Action::Flush:Action::None;
    }
    // The primary is begun again, reset or freed.
    void forget(std::uintptr_t primary){primaries_.erase(primary);}
private:
    // probe: an inline pass on the world framebuffer begun with passes held; heldInline: it was held, not flushed.
    // probes: how many of them this primary has begun.
    struct Primary {bool pending=false,flushed=false,probe=false,heldInline=false;std::size_t probes=0;};
    static Action flush(Primary& p){p.pending=false;p.flushed=true;return Action::Flush;}
    std::unordered_map<std::uintptr_t,Primary> primaries_;
    // Whether the nth probe drew scene last time (all primaries draw the same frames). Keep one entry per place: the UI
    // can follow the tail directly, and a shared one would flip every frame.
    std::vector<bool> inlineTails_;
    } prediction_;
};
// Whether a barrier to newLayout takes a world attachment out of its pass layout: the client moves the world colour to
// COLOR_ATTACHMENT_OPTIMAL (2) and back to its final layout before every Begin on the world framebuffer, also between two
// world passes, which must not flush; DEPTH_STENCIL_ATTACHMENT_OPTIMAL (3) likewise for the depth. Layouts as integers.
inline bool leavesWorldLayout(std::uint32_t newLayout,std::uint32_t finalLayout){
    return newLayout!=finalLayout&&newLayout!=2&&newLayout!=3;
}

// The static mirror (the near sun casters, built over a 160-unit crop): past Rebuild units from where it was built the camera needs a
// new one, but until that one is ready the old one keeps serving out to Serve units instead of the sun shadows going out.
struct StaticMirrorRange {
    static constexpr float Rebuild=48.f,Serve=96.f;
    static bool covers(float distanceSquared){return distanceSquared<Rebuild*Rebuild;}
    static bool serves(float distanceSquared){return distanceSquared<Serve*Serve;}
};

// The contact AO shaders' Regs rows (shaders/effects.hlsl): src/core/effect_registers.h's contact rows for
// the live or fallback projection over the viewport's depth range [0, depthMax], the debug view in c2.z, the
// water mask's presence in c4.x and the game's fog in c5 and c6 (c5.w = 0: no fog).
constexpr unsigned AoRows=7;
// The colour bounce (Lighting.w): D3D9 uses .12 only without a ready world; the layer's analogue is no verified world.
inline float aoIndirect(const AoSettings&,bool noVerifiedWorld){return noVerifiedWorld?NorthlightEffectRegisters::ContactBounce:0.f;}
// D3D9's light-history accept rule (NorthlightWorldLightHistory::accepts): a published history of the same kind (`lighting_`),
// on the same map, with the camera at most 40 yards from the published one, and no debug view. TemporalInfo c57.x is .75 when
// it is accepted and 0 after a reset (TemporalLight then returns before accumulating; world_frame_constants.inl:26).
inline bool lightHistoryAccepts(bool valid,bool historyLighting,bool lighting,bool sameMap,const float (&previous)[3],const float (&camera)[3],int debug){
    const float dx=camera[0]-previous[0],dy=camera[1]-previous[1],dz=camera[2]-previous[2];
    return valid&&historyLighting==lighting&&sameMap&&!(dx*dx+dy*dy+dz*dz>40.f*40.f)&&debug==0;
}
inline float lightHistoryWeight(bool accepted){return accepted?.75f:0.f;}
// D3D9's fog temporal rule (world_fog_screen.h resolveHistory): the previous result is used only when it was written by the
// pass just before this one, at this size, on this map and GPU budget level, with the froxel atlas not drawn (it has its own
// history) and the previous frame's distance present. FogTemporalInfo.y is .85 then and 0 (pass-through) otherwise; D3D9's .5
// is for fog clouds that share the history, which the layer does not accumulate.
inline bool fogHistoryAccepts(bool valid,uint64_t previousFrame,uint64_t frame,bool sameSize,bool sameMap,bool sameBudget,
                              bool atlasDrawn,bool previousDistance){
    return valid&&previousFrame+1==frame&&sameSize&&sameMap&&sameBudget&&!atlasDrawn&&previousDistance;
}
inline float fogHistoryWeight(bool accepted){return accepted?.85f:0.f;}
inline void legacyFogRows(const Fog& fog,float (&range)[4],float (&colour)[4]){
    range[0]=fog.x;range[1]=fog.y;range[2]=fog.power;range[3]=fog.on?1.f:0.f;
    colour[0]=fog.r;colour[1]=fog.g;colour[2]=fog.b;colour[3]=0.f;
}
inline void aoRows(const AoSettings& s,const Projection& p,const Fog& fog,unsigned width,unsigned height,float indirect,float (*c)[4]){
    namespace R=NorthlightEffectRegisters;
    for(unsigned i=0;i<AoRows;++i)c[i][0]=c[i][1]=c[i][2]=c[i][3]=0.f;
    R::contactRows({width,height,p.px,p.py,p.nearZ,p.farZ,0.f,s.depthMax},s.strength,indirect,s.radius,c);
    c[R::Options][2]=float(s.debug);
    c[R::WaterInfo][0]=s.masks?1.f:0.f;
    legacyFogRows(fog,c[R::LegacyFog],c[R::LegacyFogColor]);
    if(!s.fog)c[R::LegacyFog][3]=0.f;
}

// ---- receiver classification (lights-gi step 9 Part B) -----------------------------------------------------------
// CM2Scene::ComputeElementShaders and CM2SceneRender use bit zero of a
// stock Diffuse vertex permutation for local lighting on opaque surfaces.
// Unlit programs leave c10-c12 stale. They need the unlit pass without
// a bank read. Never infer unlit from missing or ambiguous metadata.
enum class ModelLighting : uint8_t {Unknown,Lit,Unlit};
inline ModelLighting modelVertexLighting(const std::vector<std::string>& names){
    using M=ModelLighting;
    M result=M::Unknown;
    for(const auto& name:names){
        const auto colon=name.find(':');
        const auto family=name.substr(0,colon);
        // Vertex families used by the stock M2 material combiner.
        if(family!="Diffuse_T1"&&family!="Diffuse_T2"&&family!="Diffuse_Env"&&family!="Diffuse_T1_Env"&&
           family!="Diffuse_T1_T2"&&family!="Diffuse_Env_T2"&&family!="Diffuse_Env_Env")return M::Unknown;
        if(colon==std::string::npos){
            // The manifest also lists a bare family alongside its zero record.
            if(std::find(names.begin(),names.end(),name+":0")==names.end())return M::Unknown;
            continue;
        }
        // Stock permutations span 3 shadow modes, 3 bone modes, 5 light counts and 2 lighting modes (0..89).
        const auto perm=name.substr(colon+1);
        if(perm.empty()||perm.size()>2||perm.find_first_not_of("0123456789")!=std::string::npos||
           (perm.size()==2&&(perm.front()=='0'||perm.front()>'8')))return M::Unknown;
        const M mode=((perm.back()-'0')&1)?M::Lit:M::Unlit;
        if(result!=M::Unknown&&result!=mode)return M::Unknown;
        result=mode;
    }
    return result;
}
// WMO (Approximation versus D3D9, user decision): the override is the ambient row only, row 27 = c10 against the frame ambient
// at D3D9's .02 threshold. D3D9 also compares the direct row and requires a bytecode proof of authored lighting; the layer
// has neither, and the direct test fires on stock draws with direct = (0,0,0,.5). A frame with ambient (0,0,0) never marks.
inline bool wmoAmbientOverride(const float* bank,const float* ambient){
    if(ambient[0]==0.f&&ambient[1]==0.f&&ambient[2]==0.f)return false;
    float difference=0.f;
    for(unsigned i=0;i<3;++i){
        const float a=bank[i],b=ambient[i];
        if(!std::isfinite(a)||!std::isfinite(b)||a<0.f||a>8.f||b<0.f||b>8.f)return false;
        difference=std::max(difference,std::fabs(a-b));
    }
    return difference>.02f;
}
inline unsigned receiverKind(DrawClass cls,const float* bank,const float* ambient,const float* direct,bool menu,bool skinned,
                             bool preserveRigidRoomLight,bool unlit=false,
                             const NorthlightUnlitReceiver::OutdoorLightHistory* history=nullptr,
                             const float* direction=nullptr,const float* inverseView=nullptr,const float* sun=nullptr){
    namespace R=NorthlightUnlitReceiver;
    if(cls!=DrawClass::Wmo&&cls!=DrawClass::Model)return 0;
    if(unlit)return R::receiverMaskKind(false,false,0);
    if(cls==DrawClass::Wmo)return wmoAmbientOverride(bank,ambient)?R::receiverMaskKind(true,true,0):0;
    const int level=R::modelRoomReceiver(bank,ambient,direct,menu,skinned,preserveRigidRoomLight,history,direction,inverseView,sun);
    return level<0?0:R::receiverMaskKind(false,true,unsigned(level));
}
inline int receiverRoomLevel(DrawClass cls,unsigned kind){
    namespace R=NorthlightUnlitReceiver;
    if(kind<4)return -1;
    // Kind 4 denotes both WMO prelighting and M2 level 3. Only WMO gets room retention here.
    const unsigned level=kind==4?(cls==DrawClass::Wmo?R::authoredLevel(true):3u):kind-5;
    return level<R::RoomLevelCount?int(level):-1;
}

} // namespace nlvk
