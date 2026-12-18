#pragma once
#include "point_shadow_clip.h"
#include <array>
#include <new>
#include <map>
#include <vector>

namespace NorthlightPointShadow {
// A bank shared with directional shadows cannot reorder its vertex stream
// for each lamp. Bound consecutive whole triangles once on the geometry
// worker. The render thread only reads the immutable boxes.
class CasterBlocks {
    std::vector<FaceClip::PreparedBounds> boxes;
    uint32_t count=0;
    struct Range {uint32_t first,count;};
    std::map<uint64_t,std::vector<Range>> emitters;
public:
    // Called in packed triangle order, independently of the optional face bounds.
    void tagEmitter(uint64_t owner,uint32_t first){
        if(!owner)return;
        auto& ranges=emitters[owner];
        if(!ranges.empty()&&ranges.back().first+ranges.back().count==first)ranges.back().count+=3;
        else ranges.push_back({first,3});
    }

    // Subtract after culling so the bounded span merger cannot fill the holes.
    // A null input denotes the whole bank. Zero output runs mean clear only.
    template<class Span>
    bool excludeEmitter(uint64_t source,uint32_t vertices,const Span* input,uint32_t used,
                        std::vector<Span>& output)const{
        auto entry=emitters.find(source);
        if(entry==emitters.end()||!ownEmitter(source,entry->first))return false;
        output.clear();
        const Span full{0,vertices};
        if(!input){input=&full;used=1;}
        const auto& ranges=entry->second;
        output.reserve(used+ranges.size());
        auto r=ranges.begin();
        for(uint32_t i=0;i<used;++i){
            auto first=input[i].first;
            const auto end=first+input[i].count;
            while(r!=ranges.end()&&r->first<end){
                if(r->first>first)output.push_back({first,r->first-first});
                first=std::max(first,r->first+r->count);
                if(first>=end)break;
                ++r;
            }
            if(first<end)output.push_back({first,end-first});
        }
        return true;
    }
    static constexpr uint32_t BlockVertices=64*3;
    template<class Position>
    void build(uint32_t vertices,Position position){
        count=0;
        boxes.clear();
        if(vertices<=BlockVertices||vertices%3||vertices>INT32_MAX)return;
        try{
            boxes.reserve((vertices+BlockVertices-1)/BlockVertices);
            for(uint32_t first=0;first<vertices;first+=BlockVertices){
                const auto end=std::min(first+BlockVertices,vertices);
                float lo[3]{},hi[3]{};
                bool known=true;
                for(uint32_t i=first;i<end;++i){
                    const auto& p=position(i);
                    for(unsigned k=0;k<3;++k){
                        known=known&&std::isfinite(p[k]);
                        lo[k]=i==first?p[k]:std::min(lo[k],p[k]);
                        hi[k]=i==first?p[k]:std::max(hi[k],p[k]);
                    }
                }
                boxes.emplace_back(lo,hi,known);
            }
            count=vertices;
        }catch(const std::bad_alloc&){boxes.clear();}
    }

    // Keep source order and a bounded draw count. If the list fills up,
    // draw across the shortest gap. Unknown boxes always survive.
    template<class Span,size_t N>
    bool select(uint32_t vertices,const FaceClip& clip,unsigned face,
                std::array<Span,N>& spans,uint32_t& used)const{
        static_assert(N>0);
        used=0;
        if(!count||vertices!=count||boxes.empty()||face>=6)return false;
        auto gap=[&](uint32_t i,uint32_t next){
            return next-(spans[i].first+spans[i].count);
        };
        uint32_t first=0;
        for(const auto& box:boxes){
            const auto start=first;
            first=std::min(first+BlockVertices,count);
            if(!clip.mask(box,1u<<face))continue;
            if(used){
                uint32_t shortest=gap(used-1,start);
                if(!shortest){spans[used-1].count+=first-start;continue;}
                if(used==N){
                    uint32_t merge=used-1;
                    for(uint32_t i=0;i+1<used;++i){
                        const auto skipped=gap(i,spans[i+1].first);
                        if(skipped<shortest){shortest=skipped;merge=i;}
                    }
                    if(merge==used-1){spans[merge].count=first-spans[merge].first;continue;}
                    spans[merge].count+=shortest+spans[merge+1].count;
                    for(uint32_t i=merge+1;i+1<used;++i)spans[i]=spans[i+1];
                    --used;
                }
            }
            spans[used++]={start,first-start};
        }
        return true;
    }
};
}
