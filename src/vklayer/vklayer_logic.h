// Pure helpers of the Vulkan layer (vk_layer_northlight.cpp), kept free of Vulkan and Windows so
// tests/vklayer_logic.cpp can build and check them on their own.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace nlvk {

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

// Contact AO settings. strength is the shader value: 0.6 at 100 percent. hideClasses (a DrawClass bit
// mask) drops those draws from the frame, to check the classification by eye.
struct AoSettings {float nearZ=.2f,farZ=2500.f,fov=92.2f,depthMax=.94f,radius=2.f,strength=.6f;int debug=0;bool live=true;uint32_t hideClasses=0;};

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
    else if(key=="debug")s.debug=std::clamp(int(v),0,5);
    else if(key=="live")s.live=v!=0.f;
    else return false;
    return true;
}

// The 16 push-constant floats of the contact AO shaders (the Push block in contact_ao_common.glsl).
inline void aoPushConstants(const AoSettings& s,const Projection& p,float width,float height,float out[16]){
    const float push[16]={1.f/width,1.f/height,p.nearZ,p.farZ,
                          p.px,p.py,s.strength,0.f,
                          0.f,s.radius,float(s.debug),0.f,
                          0.f,1.f/s.depthMax,0.f,0.f};
    std::copy(push,push+16,out);
}

} // namespace nlvk
