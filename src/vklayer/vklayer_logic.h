// Pure helpers of the Vulkan layer (vk_layer_northlight.cpp), kept free of Vulkan and Windows so
// tests/vklayer_logic.cpp can build and check them on their own.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include "../core/effect_registers.h"

namespace nlvk {

enum class LiquidSurface {Unknown,Water,Magma};
inline LiquidSurface stockLiquidSurface(uint64_t vertex,uint64_t fragment){
    if(vertex==UINT64_C(0x63bd9980ce641197)&&fragment==UINT64_C(0xa93f9a1a58f20e26))return LiquidSurface::Water;
    if(vertex==UINT64_C(0x5bb2e262dd748726)&&fragment==UINT64_C(0x484a65c5de9728c7))return LiquidSurface::Magma;
    return LiquidSurface::Unknown;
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
// A pipeline from its stages: the vertex shader decides (the M2 families are vertex shaders), then the
// pixel shader; a pipeline whose shaders are all missing from the manifest is fixed-function.
inline DrawClass pipelineClass(DrawClass vertex,bool vertexListed,DrawClass pixel,bool pixelListed){
    if(vertex!=DrawClass::Unknown)return vertex;
    if(pixel!=DrawClass::Unknown)return pixel;
    return !vertexListed&&!pixelListed?DrawClass::FixedFunction:DrawClass::Unknown;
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
// of vk_layer_northlight.cpp): water from liquid surfaces, effect coverage from particles, projected
// textures, weather and the client's built-in programs (name plates and other overlays).
constexpr uint32_t WaterMaskClasses=(1u<<unsigned(DrawClass::Liquid))|(1u<<unsigned(DrawClass::Ripples));
constexpr uint32_t EffectMaskClasses=(1u<<unsigned(DrawClass::Particle))|(1u<<unsigned(DrawClass::ParticleUnlit))|
    (1u<<unsigned(DrawClass::Projected))|(1u<<unsigned(DrawClass::Weather))|(1u<<unsigned(DrawClass::FixedFunction));

// VkBlendFactor and VkBlendOp values, mirrored so this header stays free of Vulkan (the layer checks them).
namespace blend {
enum : uint32_t {Zero=0,One=1,SrcColor=2,OneMinusSrcColor=3,DstColor=4,OneMinusDstColor=5,SrcAlpha=6,OneMinusSrcAlpha=7};
enum : uint32_t {Add=0};
}
// One colour attachment's blend state (VkPipelineColorBlendAttachmentState without the Vulkan types).
struct Blend {bool enable=false;uint32_t srcColor=blend::One,dstColor=blend::Zero,colorOp=blend::Add,
                                    srcAlpha=blend::One,dstAlpha=blend::Zero,alphaOp=blend::Add,writeMask=0xf;};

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
    const bool alpha=n.enable&&n.colorOp==Add&&n.dstColor==OneMinusSrcAlpha&&(n.srcColor==SrcAlpha||n.srcColor==One);
    if(opaque||alpha){
        const uint32_t keep=opaque?Zero:OneMinusSrcAlpha;
        out.srcColor=Zero;out.dstColor=keep;
        out.srcAlpha=depthWrite?Zero:One;out.dstAlpha=keep;
        return true;
    }
    const bool additive=n.colorOp==Add&&n.dstColor==One&&(n.srcColor==One||n.srcColor==SrcAlpha);
    const bool modulate=n.colorOp==Add&&((n.srcColor==DstColor&&n.dstColor==Zero)||(n.srcColor==Zero&&n.dstColor==SrcColor)||
                                         (n.srcColor==DstColor&&n.dstColor==SrcColor));
    if(!(additive&&!depthWrite)&&!modulate)return false;
    out.srcColor=n.srcColor;out.dstColor=n.dstColor;
    out.srcAlpha=Zero;out.dstAlpha=One;
    return true;
}

// The depthWrite to give effectBlend. Built-in (fixed-function) programs that blend are overlays even when
// they write depth: plain NPC names (text without a health bar) are drawn in the world pass with alpha
// blending and depth writes, and AO must stay off them.
inline bool effectSurface(DrawClass cls,const Blend& n,bool depthWrite){
    return depthWrite&&!(cls==DrawClass::FixedFunction&&n.enable);
}

// Effect families of the D3D9 parity tracker. A family that is not accepted keeps its gated features off for
// players; NORTHLIGHT_VKLAYER_EVIDENCE=1 turns them on. Each family plan flips its own entry below.
enum class Family : unsigned {AoBloom,Sky,Fog,Shadows,LightsGi,Materials,ScreenWeather,Tideglass,Hdr,Settings,Count};
inline constexpr bool familyAccepted[unsigned(Family::Count)]={};
inline const char* familyName(Family f){
    static const char* const names[unsigned(Family::Count)]={"AO and bloom","Sky, haze, celestial and colour","Fog and atmosphere",
        "Directional shadows","Local lights and GI","Materials and surface weather","Screen weather","Tideglass",
        "HDR and presentation","Settings, overlay and diagnostics"};
    return names[unsigned(f)];
}
inline bool familyOn(Family f,bool evidence){return familyAccepted[unsigned(f)]||evidence;}

// Contact AO settings. strength is the shader value: 0.6 at 100 percent. hideClasses (a DrawClass bit
// mask) drops those draws from the frame, to check the classification by eye. masks: replay the water and
// effect masks (0 leaves them empty, for comparison).
struct AoSettings {float nearZ=.2f,farZ=2500.f,fov=92.2f,depthMax=.94f,radius=2.f,strength=.6f;int debug=0;bool live=true;uint32_t hideClasses=0;bool masks=true;bool fog=true;unsigned haze=50;
                   bool tideglassUnderwater=false,tideglassSurface=false,tideglassReflections=false,tideglassStaticMirror=false,tideglassActorMirror=false,tideglassWakes=false;
    unsigned method=0,quality=0,nightBrightness=50,aurora=0;
    unsigned staticShadows=0,staticShadowSoftness=50,staticShadowContactRadius=100;
    bool staticShadowFar=true;
    bool actorShadows=false;
    bool tideglassMagma=false,tideglassMagmaShade=false,tideglassMagmaGlow=false,tideglassMagmaBracket=false;
    bool wantsMagmaReceiver() const {return tideglassMagma||tideglassMagmaShade||tideglassMagmaGlow||tideglassMagmaBracket;}
    bool wmoCavity=false;
    bool catalogueLamps=false;
    bool catalogueFog=false;
    bool equipmentFog=false;
    bool equipmentFogTrace=false;
    bool cataloguePointShadows=false;
    unsigned cataloguePointShadowDistance=48;
    unsigned catalogueLampLimit=32;
    bool probeGi=false,probeGiFast=true;
    unsigned probeGiStrength=120,probeGiRays=32,probeGiBounces=2;
    unsigned hazeStart=75,hazeBand=6,rainFog=1,fogCloudDensity=100;
    bool hazeTerrain=true,hazeEdge=true,hazeSolar=true;
    bool skyClouds=false,skyCloudVolume=false,foreverCelestial=false;
    bool celestialEffects=false;
    unsigned skyCloudCoverage=32;
    bool bloom=true,worldFog=true,regionalFog=false,fogTerrain=true,fogNoise=true,fogClouds=true,rainLens=true,rainRivulets=true;
    bool snowLens=true,snowFrost=true,sandLens=true,actorAo=true;
    float rainLensStrength=.60f,rainLensSize=1.f,snowLensStrength=.60f,snowFrostStrength=.70f,sandLensStrength=.60f;
    float snowLensSize=1.f,sandLensSize=1.f;
    unsigned weatherWindDirection=0,weatherWindStrength=100;
    bool weatherCameraMotion=true,godrays=true;};

// The highest debug view: 1 the AO term, 2 depth, 3 normals, 4/5 AO texels, 6 the masks, 7 the fog share,
// 8 the effect host's scene copy check (AO as usual, then the scene copied before it is put back: the frame
// shows no AO when the copy works), 9 the actor ownership mask.
constexpr int DebugViews=9,SceneCopyView=8,ActorMaskView=9;

// One ao.ini line ("key = value"; "hide = liquid, particle" takes class names). Returns false for a
// malformed line or an unknown key.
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
    else if(key=="radius")s.radius=std::clamp(v,.1f,10.f);
    else if(key=="strength")s.strength=.6f*std::clamp(v,0.f,200.f)/100.f;
    else if(key=="debug")s.debug=std::clamp(int(v),0,DebugViews);
    else if(key=="aomethod")s.method=unsigned(std::clamp(v,0.f,4.f));
    else if(key=="aoactor")s.actorAo=v!=0.f;
    else if(key=="aoquality")s.quality=unsigned(std::clamp(v,0.f,2.f));
    else if(key=="nightbrightness")s.nightBrightness=unsigned(std::clamp(v,0.f,100.f));
    else if(key=="aurora")s.aurora=unsigned(std::clamp(v,0.f,200.f));
    else if(key=="staticshadows")s.staticShadows=unsigned(std::clamp(v,0.f,200.f));
    else if(key=="staticshadowfar")s.staticShadowFar=v!=0.f;
    else if(key=="actorshadows")s.actorShadows=v!=0.f;
    else if(key=="wmocavity")s.wmoCavity=v==1.f;
    else if(key=="shadowsoftness")s.staticShadowSoftness=unsigned(std::clamp(v,0.f,200.f));
    else if(key=="shadowcontactradius")s.staticShadowContactRadius=unsigned(std::clamp(v,50.f,250.f));
    else if(key=="cataloguelamps")s.catalogueLamps=v!=0.f;
    else if(key=="cataloguefog")s.catalogueFog=v!=0.f;
    else if(key=="equipmentfog")s.equipmentFog=v!=0.f;
    else if(key=="equipmentfogtrace")s.equipmentFogTrace=v!=0.f;
    else if(key=="cataloguepointshadows")s.cataloguePointShadows=v!=0.f;
    else if(key=="cataloguelamplimit")s.catalogueLampLimit=unsigned(std::clamp(v,0.f,64.f));
    else if(key=="probegi")s.probeGi=v!=0.f;
    else if(key=="probegistrength")s.probeGiStrength=unsigned(std::clamp(v,0.f,240.f));
    else if(key=="tideglassunderwater")s.tideglassUnderwater=v!=0.f;
    else if(key=="tideglasssurface")s.tideglassSurface=v!=0.f;
    else if(key=="tideglassreflections")s.tideglassReflections=v!=0.f;
    else if(key=="staticmirror")s.tideglassStaticMirror=v!=0.f;
    else if(key=="tideglassactormirror")s.tideglassActorMirror=v!=0.f;
    else if(key=="tideglassmagma")s.tideglassMagma=v!=0.f;
    else if(key=="tideglassmagmashade")s.tideglassMagmaShade=v!=0.f;
    else if(key=="tideglassmagmaglow")s.tideglassMagmaGlow=v!=0.f;
    else if(key=="tideglassmagmabracket")s.tideglassMagmaBracket=v!=0.f;
    else if(key=="tideglasswakes")s.tideglassWakes=v!=0.f;
    else if(key=="live")s.live=v!=0.f;
    else if(key=="masks")s.masks=v!=0.f;
    else if(key=="fog")s.fog=v!=0.f;
    else if(key=="haze")s.haze=unsigned(std::clamp(v,0.f,100.f));
    else if(key=="hazestart")s.hazeStart=unsigned(std::clamp(v,50.f,95.f));
    else if(key=="hazeband")s.hazeBand=unsigned(std::clamp(v,2.f,15.f));
    else if(key=="hazeterrain")s.hazeTerrain=v!=0.f;
    else if(key=="hazeedge")s.hazeEdge=v!=0.f;
    else if(key=="hazesolar")s.hazeSolar=v!=0.f;
    else if(key=="rainfog")s.rainFog=unsigned(std::clamp(v,0.f,2.f));
    else if(key=="bloom")s.bloom=v!=0;
    else if(key=="worldfog")s.worldFog=v!=0;
    else if(key=="regionalfog")s.regionalFog=v!=0;
    else if(key=="fogterrain")s.fogTerrain=v!=0;
    else if(key=="fognoise")s.fogNoise=v!=0;
    else if(key=="fogclouds")s.fogClouds=v!=0;
    else if(key=="fogclouddensity")s.fogCloudDensity=unsigned(std::clamp(v,0.f,200.f));
    else if(key=="skyclouds")s.skyClouds=v!=0.f;
    else if(key=="skycloudvolume")s.skyCloudVolume=v!=0.f;
    else if(key=="skycloudcoverage")s.skyCloudCoverage=unsigned(std::clamp(v,0.f,100.f));
    else if(key=="celestialstyle")s.foreverCelestial=v>=1.f;
    else if(key=="celestialeffects")s.celestialEffects=v!=0.f;
    else if(key=="rainlens")s.rainLens=v!=0;
    else if(key=="rainlensstrength")s.rainLensStrength=.01f*std::clamp(v,0.f,100.f);
    else if(key=="rainlenssize")s.rainLensSize=.01f*std::clamp(v,25.f,300.f);
    else if(key=="rainrivulets")s.rainRivulets=v!=0;
    else if(key=="snowlens")s.snowLens=v!=0;
    else if(key=="snowfrost")s.snowFrost=v!=0;
    else if(key=="sandlens")s.sandLens=v!=0;
    else if(key=="snowlensstrength")s.snowLensStrength=.01f*std::clamp(v,0.f,100.f);
    else if(key=="snowfroststrength")s.snowFrostStrength=.01f*std::clamp(v,0.f,100.f);
    else if(key=="sandlensstrength")s.sandLensStrength=.01f*std::clamp(v,0.f,100.f);
    else if(key=="snowlenssize")s.snowLensSize=.01f*std::clamp(v,25.f,300.f);
    else if(key=="sandlenssize")s.sandLensSize=.01f*std::clamp(v,25.f,300.f);
    else if(key=="weatherwinddirection")s.weatherWindDirection=unsigned(std::clamp(v,0.f,359.f));
    else if(key=="weatherwindstrength")s.weatherWindStrength=unsigned(std::clamp(v,0.f,300.f));
    else if(key=="weathercameramotion")s.weatherCameraMotion=v!=0;
    else if(key=="godrays")s.godrays=v!=0;
    else return false;
    return true;
}

// The game's fog for one frame, as its M2 shaders apply it: visibility T(z) = min(pow(max(z x + y, 0), p), 1)
// at view depth z (vertex c30 = x, y, p), and the colour mixed in, lerp(colour, lit, T) (pixel c2).
// on is false when no fog was read; AO then treats the whole colour as lit.
struct Fog {float x=0,y=1,power=1,r=0,g=0,b=0;bool on=false;};
// Accepts the two rows of an M2 draw: a finite, falling ramp (x < 0) with a power in (0, 64], or a flat one
// (x = 0, y >= 1: the game's fog is off, T = 1), and a colour in [0, 1]. Anything else leaves out unchanged.
inline bool fogFromRows(const float vs30[4],const float ps2[4],Fog& out){
    for(int i=0;i<3;++i)if(!std::isfinite(vs30[i])||!std::isfinite(ps2[i]))return false;
    if(!(vs30[2]>0.f&&vs30[2]<=64.f))return false;
    const bool flat=vs30[0]==0.f&&vs30[1]>=1.f;
    if(!flat&&!(vs30[0]<0.f))return false;
    for(int i=0;i<3;++i)if(ps2[i]<0.f||ps2[i]>1.f)return false;
    out=Fog{vs30[0],vs30[1],vs30[2],ps2[0],ps2[1],ps2[2],!flat};
    return true;
}
// The visibility the game's fog leaves at view depth z (1: no fog).
inline float fogVisibility(const Fog& f,float z){
    if(!f.on)return 1.f;
    const float base=std::max(z*f.x+f.y,0.f);
    return base==0.f?0.f:std::min(std::pow(base,f.power),1.f);
}

// The contact AO shaders' Regs rows (contact_ao_common.glsl): src/core/effect_registers.h's contact rows for
// the live or fallback projection over the viewport's depth range [0, depthMax], the debug view in c2.z, the
// water mask's presence in c4.x and the game's fog in c5 and c6 (c5.w = 0: no fog).
constexpr unsigned AoRows=7;
inline void aoRows(const AoSettings& s,const Projection& p,const Fog& fog,unsigned width,unsigned height,float (*c)[4]){
    namespace R=NorthlightEffectRegisters;
    for(unsigned i=0;i<AoRows;++i)c[i][0]=c[i][1]=c[i][2]=c[i][3]=0.f;
    R::contactRows({width,height,p.px,p.py,p.nearZ,p.farZ,0.f,s.depthMax},s.strength,0.f,s.radius,c);
    c[R::Options][2]=float(s.debug);
    c[R::WaterInfo][0]=s.masks?1.f:0.f;
    const bool useFog=s.fog&&fog.on;
    const float fogRow[4]={fog.x,fog.y,fog.power,useFog?1.f:0.f},colour[4]={fog.r,fog.g,fog.b,0.f};
    std::copy(fogRow,fogRow+4,c[R::LegacyFog]);
    std::copy(colour,colour+4,c[R::LegacyFogColor]);
}

} // namespace nlvk
