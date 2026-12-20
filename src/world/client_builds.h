#pragma once
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>
// The x64 client builds whose code and globals have been proven, stored as JSON beside the module and keyed by the SHA-256
// of the client executable:
//   {"builds":{"<sha256 of WowClient64.exe>":{
//     "quality":"0x..","dirty":"0x..","cvar":"0x..","proofs":[{"rva":"0x..","size":72,"hash":"0x.."}],
//     "frame":{"open":"0x..","serial":"0x..","proofs":[..]},
//     "precipitation":{"weatherSlot":"0x..","updateTick":"0x..","quarter":"0x..","fourThirds":"0x..","proofs":[..]},
//     "sky":{"info":"0x..","proofs":[..]}}}}
// Addresses and hashes are hex strings (JSON has no hex numbers). rva values are image-relative, hash is FNV-1a 64 of the code bytes.
// The shadow fields are required. A missing or malformed frame, precipitation or sky section stays empty and leaves only that
// consumer unverified.
namespace NorthlightClientBuilds {
struct Proof {std::uintptr_t rva=0;unsigned size=0;std::uint64_t hash=0;};
using Proofs=std::vector<Proof>;
struct Shadow {std::uintptr_t quality=0,dirty=0,cvar=0;Proofs proofs;};
struct Frame {std::uintptr_t open=0,serial=0;Proofs proofs;};
struct Precipitation {std::uintptr_t weatherSlot=0,updateTick=0,quarter=0,fourThirds=0;Proofs proofs;};
struct Sky {std::uintptr_t info=0;Proofs proofs;};
struct Build {Shadow shadow;Frame frame;Precipitation precipitation;Sky sky;};
namespace detail {
struct Json {
    enum Kind {Other,Text,List,Map} kind=Other;
    std::string text; // strings, and numbers as written
    std::vector<Json> list;
    std::vector<std::pair<std::string,Json>> map;
    const Json* find(const char* key)const{for(const auto& e:map)if(e.first==key)return &e.second;return nullptr;}
};
class JsonReader {
    const std::string& s_;size_t at_=0;
    void space(){while(at_<s_.size()&&(s_[at_]==' '||s_[at_]=='\t'||s_[at_]=='\r'||s_[at_]=='\n'))++at_;}
    bool text(std::string& out){
        if(at_>=s_.size()||s_[at_]!='"')return false;
        for(++at_;at_<s_.size();++at_){
            const char c=s_[at_];
            if(c=='"'){++at_;return true;}
            if(c=='\\'){if(++at_>=s_.size()||s_[at_]=='u')return false;out+=s_[at_]=='n'?'\n':s_[at_]=='t'?'\t':s_[at_];}
            else if(static_cast<unsigned char>(c)<0x20)return false;
            else out+=c;
        }
        return false;
    }
    bool value(Json& out,unsigned depth){
        if(depth>8)return false;
        space();if(at_>=s_.size())return false;
        const char c=s_[at_];
        if(c=='"'){out.kind=Json::Text;return text(out.text);}
        if(c=='{'||c=='['){
            const char close=c=='{'?'}':']';out.kind=c=='{'?Json::Map:Json::List;++at_;space();
            if(at_<s_.size()&&s_[at_]==close){++at_;return true;}
            for(;;){
                std::string key;Json item;space();
                if(c=='{'){if(!text(key))return false;space();if(at_>=s_.size()||s_[at_++]!=':')return false;}
                if(!value(item,depth+1))return false;
                if(c=='{')out.map.emplace_back(std::move(key),std::move(item));else out.list.push_back(std::move(item));
                space();if(at_>=s_.size())return false;
                if(s_[at_]==close){++at_;return true;}
                if(s_[at_++]!=',')return false;
            }
        }
        const size_t begin=at_;
        while(at_<s_.size()&&s_[at_]!=','&&s_[at_]!='}'&&s_[at_]!=']'&&s_[at_]!=' '&&s_[at_]!='\n'&&s_[at_]!='\r'&&s_[at_]!='\t')++at_;
        if(at_==begin)return false;
        out.kind=Json::Other;out.text=s_.substr(begin,at_-begin);return true;
    }
public:
    explicit JsonReader(const std::string& s):s_(s){}
    bool parse(Json& out){if(!value(out,0))return false;space();return at_==s_.size();}
};
inline bool number(const Json* j,std::uint64_t& out){
    if(!j||(j->kind!=Json::Text&&j->kind!=Json::Other)||j->text.empty())return false;
    char* end=nullptr;out=std::strtoull(j->text.c_str(),&end,0);return end&&!*end;
}
inline bool address(const Json* parent,const char* key,std::uintptr_t& out){
    std::uint64_t value=0;
    if(!parent||!number(parent->find(key),value)||!value)return false;
    out=std::uintptr_t(value);return true;
}
inline bool proofs(const Json* parent,Proofs& out){
    const auto* list=parent?parent->find("proofs"):nullptr;
    if(!list||list->kind!=Json::List||list->list.empty())return false;
    Proofs parsed;
    for(const auto& p:list->list){
        std::uint64_t rva=0,size=0,hash=0;
        // verifyStockCode and verifyCode read each proof into an 80 byte buffer.
        if(p.kind!=Json::Map||!number(p.find("rva"),rva)||!number(p.find("size"),size)||!number(p.find("hash"),hash)||
           !rva||!size||size>80)return false;
        parsed.push_back({std::uintptr_t(rva),unsigned(size),hash});
    }
    out=std::move(parsed);return true;
}
inline const Json* section(const Json& entry,const char* key){
    const auto* s=entry.find(key);return s&&s->kind==Json::Map?s:nullptr;
}
inline bool shadow(const Json& entry,Shadow& out){
    return address(&entry,"quality",out.quality)&&address(&entry,"dirty",out.dirty)&&address(&entry,"cvar",out.cvar)&&proofs(&entry,out.proofs);
}
inline bool frame(const Json* s,Frame& out){
    Frame v;
    if(!address(s,"open",v.open)||!address(s,"serial",v.serial)||!proofs(s,v.proofs))return false;
    out=std::move(v);return true;
}
inline bool precipitation(const Json* s,Precipitation& out){
    Precipitation v;
    if(!address(s,"weatherSlot",v.weatherSlot)||!address(s,"updateTick",v.updateTick)||!address(s,"quarter",v.quarter)||
       !address(s,"fourThirds",v.fourThirds)||!proofs(s,v.proofs))return false;
    out=std::move(v);return true;
}
inline bool sky(const Json* s,Sky& out){
    Sky v;
    if(!address(s,"info",v.info)||!proofs(s,v.proofs))return false;
    out=std::move(v);return true;
}
} // namespace detail
// The entry for `sha256` (lower-case hex), or false when the text is malformed, has no such build, or its shadow fields are incomplete.
inline bool findBuild(const std::string& jsonText,const std::string& sha256,Build& out){
    detail::Json root;
    if(!detail::JsonReader(jsonText).parse(root)||root.kind!=detail::Json::Map)return false;
    const auto* builds=root.find("builds");
    if(!builds||builds->kind!=detail::Json::Map)return false;
    const auto* entry=builds->find(sha256.c_str());
    if(!entry||entry->kind!=detail::Json::Map)return false;
    Build build;
    if(!detail::shadow(*entry,build.shadow))return false;
    detail::frame(detail::section(*entry,"frame"),build.frame);
    detail::precipitation(detail::section(*entry,"precipitation"),build.precipitation);
    detail::sky(detail::section(*entry,"sky"),build.sky);
    out=std::move(build);return true;
}
} // namespace NorthlightClientBuilds
