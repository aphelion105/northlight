#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace NorthlightQuestMarker {
enum Tone : unsigned { None, Native, GrayBody, GrayGlow };
enum class Blend { Opaque, Alpha, Additive, Other };
struct Proof {
    std::uint64_t mesh;
    unsigned vertices,first,count;
    std::uint64_t texture;
    unsigned width,height,format,blend,tone;
    std::uint64_t indices,modelAsset,artAsset;
};
struct Upload {std::uint64_t mesh;unsigned stride,offset,instances;};
inline constexpr Proof proofs[]={
#include "quest_marker_draws.inl"
};

// Source-linked clients can identify the original M2 and material paths.
// The renderer sees the same mesh as .mdx before loading and .m2 afterwards.
inline std::uint64_t assetKey(std::string_view path){
    std::uint64_t hash=14695981039346656037ull;
    for(unsigned char c:path){
        if(!c)break;
        if(c>='A'&&c<='Z')c+='a'-'A';
        if(c=='/')c='\\';
        hash=(hash^c)*1099511628211ull;
    }
    return hash;
}
inline Tone authoredTone(std::string_view model,std::string_view art,unsigned first,unsigned count,unsigned blend){
    if(model.empty()||(model.front()!='I'&&model.front()!='i'))return None;
    const auto dot=model.rfind('.');
    if(dot==std::string_view::npos)return None;
    const auto suffix=assetKey(model.substr(dot));
    if(suffix!=assetKey(".m2")&&suffix!=assetKey(".mdx"))return None;
    const auto key=assetKey(model.substr(0,dot)),texture=assetKey(art);
    for(const auto& p:proofs)
        if(p.modelAsset==key&&p.artAsset==texture&&p.first==first&&p.count==count&&p.blend==blend)
            return Tone(p.tone);
    return None;
}
inline std::uint64_t hashPositions(const unsigned char* data,unsigned stride,unsigned vertices){
    std::uint64_t hash=14695981039346656037ull;
    for(unsigned v=0;v<vertices;++v)
        for(unsigned i=0;i<12;++i)hash=(hash^data[std::size_t(v)*stride+i])*1099511628211ull;
    return hash;
}
// Hash the index pattern relative to its first element. A common rebase
// preserves it, while a different submesh using the same atlas does not.
inline std::uint64_t hashIndices(const unsigned char* data,unsigned count){
    if(!data||!count)return 0;
    const auto index=[&](unsigned i){return unsigned(data[2*i])|(unsigned(data[2*i+1])<<8);};
    const auto origin=index(0);
    std::uint64_t hash=14695981039346656037ull;
    for(unsigned i=0;i<count;++i){
        const auto relative=(index(i)-origin)&65535u;
        hash=(hash^(relative&255u))*1099511628211ull;
        hash=(hash^(relative>>8))*1099511628211ull;
    }
    return hash;
}
inline bool blendMatches(unsigned mode,Blend blend){
    // Native fading passes also submit opaque and keyed materials with straight alpha.
    return (mode<=1&&blend==Blend::Opaque)||(mode<=2&&blend==Blend::Alpha)||(mode==4&&blend==Blend::Additive);
}
inline bool batch(const Proof& p,const Upload& upload,unsigned first,unsigned count){
    return upload.instances&&p.mesh==upload.mesh&&std::uint64_t(p.first)*upload.instances==first&&p.count==count;
}
template<class Identity> bool texture(const Proof& p,const Identity& image){
    return image.hash==p.texture&&image.w==p.width&&image.h==p.height&&image.format==p.format;
}
template<class Identity> bool matches(const Proof& p,const Upload& upload,unsigned first,unsigned count,const Identity& image){
    return batch(p,upload,first,count)&&texture(p,image);
}
inline bool possibleCount(unsigned count){
    static constexpr auto counts=[]{
        std::array<bool,4609> result{};
        for(const auto& p:proofs)result[p.count]=true;
        return result;
    }();
    return count<counts.size()&&counts[count];
}
}
