#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <new>
#include <string_view>
#include <tuple>
#include <vector>

namespace NorthlightEmission {
inline constexpr unsigned Glow=1,Lightning=2,SkyLightning=4;
inline bool worldGlow(unsigned kind){return (kind&Glow)&&!(kind&SkyLightning);}
// Native sky models expose their asset paths. Keep their lexical admission in
// step with the stock sky classification used to build the proxy catalog.
inline bool skyModelPath(const char* path){
    if(!path)return false;
    constexpr std::string_view prefix="environments\\stars\\";
    for(char match:prefix){
        char c=*path;
        if(!c)return false;
        ++path;
        if(c>='A'&&c<='Z')c=char(c-'A'+'a');
        if(c=='/')c='\\';
        if(c!=match)return false;
    }
    return *path!=0;
}
inline bool skyFlashTexture(const char* path){
    if(!path||!*path)return false;
    const std::string_view name(path);
    const auto find=[&](std::string_view part, std::string_view::const_iterator start){
        return std::search(start,name.end(),part.begin(),part.end(),[](char c,char match){
            return (c>='A'&&c<='Z'?char(c-'A'+'a'):c)==match;
        });
    };
    for(std::string_view token:{"lightning","thunderbolt","thunderstrike","thunderflash","stormflash","electricarc"})
        if(find(token,name.begin())!=name.end())return true;
    const auto meteor=find("meteor",name.begin());
    return meteor!=name.end()&&find("flash",meteor+6)!=name.end();
}
struct Entry {
    std::uint64_t hash;std::uint32_t width,height,format,kind;
    auto key()const{return std::make_tuple(hash,width,height,format);}
};
static_assert(sizeof(Entry)==24,"NLE1 record");
class Catalog {
    std::vector<Entry> entries_;
    // NLE1 is sorted by the full key with hash first. The high bits give a
    // short exact range. Keep pathological buckets on the bounded binary search.
    static constexpr unsigned Bits=10,Size=1u<<Bits;
    static constexpr unsigned bucket(std::uint64_t hash){return unsigned(hash>>(64-Bits));}
    std::vector<unsigned> offsets_;
public:
    static constexpr bool validSize(unsigned w,unsigned h){return w&&h&&w<=32&&h<=32;}
    unsigned size()const{return unsigned(entries_.size());}
    bool read(const std::filesystem::path& path){
        offsets_.clear();entries_.clear();std::ifstream file(path,std::ios::binary|std::ios::ate);if(!file)return false;
        const auto size=file.tellg();if(size<16||size>16+65536*24)return false;file.seekg(0);
        char magic[4];std::uint32_t h[3];file.read(magic,4);file.read(reinterpret_cast<char*>(h),12);
        if(!file||std::memcmp(magic,"NLE1",4)||h[0]!=1||h[1]!=24||h[2]>65536||static_cast<std::uint64_t>(size)!=16+std::uint64_t(h[2])*24)return false;
        std::vector<Entry> next(h[2]);file.read(reinterpret_cast<char*>(next.data()),next.size()*24);
        if(!file)return false;
        for(unsigned i=0;i<next.size();++i){const auto& e=next[i];
            if(!validSize(e.width,e.height)||!(e.kind&Glow)||(e.kind&~7u)||
               (e.format!=0&&e.format!=21&&e.format!=0x31545844&&e.format!=0x33545844&&e.format!=0x35545844)||
               (i&&!(next[i-1].key()<e.key())))return false;}
        entries_.swap(next);return true;
    }
    // Build on the owner before publication. No mutable lookup state and
    // no retained pointers to textures or to entries from an earlier read.
    bool prepareIndex(){
        if(entries_.empty())return false;
        try{offsets_.resize(Size+1);}catch(const std::bad_alloc&){return false;}
        unsigned position=0;
        for(unsigned i=0;i<Size;++i){
            offsets_[i]=position;
            while(position<entries_.size()&&bucket(entries_[position].hash)==i)++position;
        }
        offsets_[Size]=position;
        return true;
    }
    unsigned lookup(std::uint64_t hash,unsigned w,unsigned h,unsigned format)const{
        if(!validSize(w,h)||entries_.empty())return 0;
        if(offsets_.empty())return identify(hash,w,h,format);
        const auto i=bucket(hash);
        const auto first=offsets_[i],end=offsets_[i+1];
        if(end-first>8)return identify(hash,w,h,format);
        for(unsigned j=first;j<end;++j){
            const auto& e=entries_[j];
            if(e.hash==hash&&e.width==w&&e.height==h&&e.format==format)return e.kind;
        }
        return 0;
    }
    unsigned identify(std::uint64_t hash,unsigned w,unsigned h,unsigned format)const{
        const auto key=std::make_tuple(hash,w,h,format);
        const auto at=std::lower_bound(entries_.begin(),entries_.end(),key,[](const Entry& e,const auto& k){return e.key()<k;});
        return at!=entries_.end()&&at->key()==key?at->kind:0;
    }
};
}
