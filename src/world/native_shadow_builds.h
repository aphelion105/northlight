#pragma once
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

// The x64 client builds whose extShadowQuality fields have been proven, stored as JSON beside the module and keyed by the
// SHA-256 of the client executable:
//   {"builds":{"<sha256 of WowClient64.exe>":{"quality":"0x..","dirty":"0x..","cvar":"0x..",
//     "proofs":[{"rva":"0x..","size":72,"hash":"0x.."}]}}}
// Addresses and hashes are hex strings (JSON has no hex numbers). rva values are image-relative, hash is FNV-1a 64 of the code bytes.
namespace NorthlightNativeShadowControl {
struct BuildProof {std::uintptr_t rva=0;unsigned size=0;std::uint64_t hash=0;};
struct BuildFields {std::uintptr_t quality=0,dirty=0,cvar=0;std::vector<BuildProof> proofs;};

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
} // namespace detail

// The entry for `sha256` (lower-case hex), or false when the text is malformed, has no such build, or the entry is incomplete.
inline bool findBuild(const std::string& jsonText,const std::string& sha256,BuildFields& out){
    detail::Json root;
    if(!detail::JsonReader(jsonText).parse(root)||root.kind!=detail::Json::Map)return false;
    const auto* builds=root.find("builds");
    if(!builds||builds->kind!=detail::Json::Map)return false;
    const auto* entry=builds->find(sha256.c_str());
    if(!entry||entry->kind!=detail::Json::Map)return false;
    BuildFields fields;std::uint64_t quality=0,dirty=0,cvar=0;
    if(!detail::number(entry->find("quality"),quality)||!detail::number(entry->find("dirty"),dirty)||!detail::number(entry->find("cvar"),cvar)||
       !quality||!dirty||!cvar)return false;
    const auto* proofs=entry->find("proofs");
    if(!proofs||proofs->kind!=detail::Json::List||proofs->list.empty())return false;
    for(const auto& p:proofs->list){
        std::uint64_t rva=0,size=0,hash=0;
        // verifyCode reads each proof into an 80 byte buffer.
        if(p.kind!=detail::Json::Map||!detail::number(p.find("rva"),rva)||!detail::number(p.find("size"),size)||!detail::number(p.find("hash"),hash)||
           !rva||!size||size>80)return false;
        fields.proofs.push_back({std::uintptr_t(rva),unsigned(size),hash});
    }
    fields.quality=std::uintptr_t(quality);fields.dirty=std::uintptr_t(dirty);fields.cvar=std::uintptr_t(cvar);
    out=std::move(fields);return true;
}
} // namespace NorthlightNativeShadowControl
