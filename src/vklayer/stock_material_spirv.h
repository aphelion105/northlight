#pragma once
#include "fragment_donor_spirv.h"
#include "stock_texture_spirv.h"
#include <algorithm>
#include <charconv>
#include <string_view>

namespace nlvk::stock_material {
enum Kind : unsigned { Terrain,Wall,Grass,Model,Unknown };
struct Source {
    Kind kind=Unknown;
    unsigned mask=0;
    unsigned blendBank=0;
    explicit operator bool()const{return mask&&kind<Unknown;}
    bool operator==(const Source&)const=default;
};

// Match the diffuse slots used by the source-linked translator. Atlas,
// baked-shadow, projected, modulate-add and environment maps are not albedo.
inline Source classify(std::string_view name){
    const auto split=name.find(':');
    const auto family=name.substr(0,split);
    unsigned permutation=0;
    if(split!=name.npos){
        name.remove_prefix(split+1);
        const auto parsed=std::from_chars(name.data(),name.data()+name.size(),permutation);
        if(parsed.ec!=std::errc{}||parsed.ptr!=name.data()+name.size())return {};
    }
    if(family=="Terrain0"||family=="Terrain0_env")return {Terrain,1};
    if(family=="Terrain1"||family=="Terrain2"||family=="Terrain2_pcf"||family=="Terrain3"||family=="Terrain3_pcf")
        return {Terrain,(1u<<(1+(permutation%8)/2))-1u,(permutation/(family.starts_with("Terrain3")?24u:8u))&1u};
    if(family=="MapObjOpaque"||family=="MapObjDiffuse")return {Wall,1};
    if(family=="MapObjComposite")return {Wall,3};
    if(family=="DetailDoodad")return {Grass,1};
    if(!family.starts_with("Combiners_"))return {};
    const auto layers=family.substr(10);
    const auto sep=layers.find('_');
    const auto first=layers.substr(0,sep);
    if(first!="Opaque"&&first!="Mod"&&first!="Mod2x"&&first!="Decal"&&first!="Fade")return {};
    if(sep!=layers.npos){
        const auto second=layers.substr(sep+1);
        if(second=="Opaque"||second=="Mod"||second=="Mod2x"||second=="Mod2xNA")return {Model,3};
    }
    return {Model,1};
}

inline Source manifest(const std::vector<std::string>& names){
    Source candidate;
    for(const auto& name:names){
        const auto current=classify(name);
        if(!current)return {};
        if(!candidate)candidate=current;
        if(candidate.kind!=current.kind||(candidate.kind==Terrain&&candidate.mask!=current.mask))return {};
        if(candidate.blendBank!=current.blendBank)candidate.blendBank=2; // Relief only.
        candidate.mask&=current.mask;
    }
    return candidate;
}

// A matching Location is insufficient. Every forwarded varying must have
// the scalar width, shape and interpolation the generated stage declares.
inline unsigned varyings(const actor_spirv::Module& m,uint32_t storage){
    using namespace actor_spirv;
    unsigned mask=0;
    if(!m.entry(storage==Input?4u:0u))return 0;
    for(const auto* v:m.instructions){
        if(opcode(v)!=Variable||length(v)<4||v[3]!=storage)continue;
        const auto* loc=m.decoration(v[2],Location,4);
        if(!loc)continue;
        const auto index=loc[3];
        if(index>11||index==9||(mask&(1u<<index))||m.decoration(v[2],31,4))return 0;
        const auto* ptr=m.definition(TypePointer,v[1],4);
        if(!ptr||ptr[2]!=storage)return 0;
        if(index==11){
            const auto* i=m.definition(TypeInt,ptr[3],4);
            if(!i||i[2]!=32||i[3]!=0||!m.decoration(v[2],Flat,3))return 0;
        }else{
            if(m.decoration(v[2],Flat,3)||m.decoration(v[2],13,3))return 0;
            const auto* vec=m.definition(23,ptr[3],4);
            if(index!=10&&(!vec||vec[3]!=4))return 0;
            const auto* scalar=m.definition(22,index==10?ptr[3]:vec[2],3);
            if(!scalar||scalar[2]!=32)return 0;
        }
        mask|=1u<<index;
    }
    return mask;
}

struct Geometry {
    unsigned mask=0,layers=0,blendBank=0,uvRoutes=0,terrain=0;
    explicit operator bool()const{return mask!=0;}
};
inline Geometry geometry(const stock_texture_spirv::Routes& routes,Source source,unsigned inputs){
    if(!source||source.blendBank>1)return {};
    const unsigned layers=source.kind==Model?1u:source.mask==15?4u:source.mask==7?3u:source.mask==3?2u:1u;
    const unsigned mask=routes.translated&source.mask&((1u<<layers)-1u);
    if(!mask||(source.kind!=Terrain&&mask!=((1u<<layers)-1u)))return {};
    const unsigned blend=source.kind==Terrain&&layers>1?(1u<<layers):0u;
    if(blend&&!(routes.translated&blend))return {};
    if(source.kind==Wall&&layers>1&&!(inputs&2u))return {};
    for(unsigned i=0;i<5;++i){
        if(!((mask|blend)&(1u<<i)))continue;
        const unsigned location=(routes.uvRoutes>>(i*4))&7u;
        if(location<2||location>6||!(inputs&(1u<<location)))return {};
    }
    return {mask,layers,source.blendBank,routes.uvRoutes,unsigned(source.kind==Terrain)};
}

template<size_t N>
bool fold(const uint32_t* code,size_t words,const uint32_t (&donor)[N],Source source,std::vector<uint32_t>& out){
    using namespace fragment_donor_spirv;
    out.clear();
    if(!source||source.mask>15||!code)return false;
    const actor_spirv::Module stock(code,words);
    if(!stock.entry(Fragment)||stock.find(OpDecorate,4,[](const auto* d){
        return d[2]==actor_spirv::DescriptorSet&&d[3]>=4;
    }))return false;
    const auto routes=stock_texture_spirv::analyze(stock);
    // Terrain slot zero can be a cubemap. Only proven 2D layers participate.
    source.mask&=routes.translated;
    if(!source||routes.direct||(!(source.mask&1)&&source.kind!=Terrain))return false;
    return fragment_donor_spirv::link(code,words,donor,N,"nlStockSurface(u1;vf2;s21;u1;u1;u1;",out,[&](Patch& patch){
        const uint32_t uintType=patch.intern(inst(21,{0,32,0}),1);
        const auto u=[&](uint32_t value){return patch.intern(inst(Constant,{uintType,0,value}),2);};
        const auto kind=u(source.kind),mask=u(source.mask),zero=u(0);
        // Keep the original result IDs. Both branches retain the game's UVs,
        // stage selection, texture indirection and all downstream combiners.
        for(const auto& sample:routes.samples){
            if(!sample.instruction||sample.instruction[1]!=patch.vec4)return false;
            const size_t at=sample.instruction-code;
            const auto found=std::lower_bound(patch.stock.begin(),patch.stock.end(),at,
                                              [](const Inst& i,size_t target){return i.at<target;});
            if(found==patch.stock.end()||found->at!=at)return false;
            patch.patched[found-patch.stock.begin()]=inst(OpFunctionCall,
                {patch.vec4,sample.instruction[2],patch.callee,sample.slot,sample.uv,sample.sampler,
                 kind,mask,sample.index?sample.index:zero});
        }
        return true;
    });
}
}
