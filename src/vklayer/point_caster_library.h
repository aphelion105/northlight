#pragma once
// Point-light caster uploads kept by lamp, not by cube slot. A lamp that leaves the screen loses its
// slot; when it returns, in any slot, it reuses its upload instead of reloading tiles and uploading
// again, so its shadow is back on the next refresh rather than after a rebuild.
// Over the byte budget, the least recently used uploads that no slot holds are released.
#include "../lights/point_shadow_tags.h"
#include <cstdint>
#include <memory>
#include <vector>

namespace nlvk {
inline uint64_t casterTag(uint64_t source){return source;}
template<class Key,class Arena> struct PointCasterLibrary {
    explicit PointCasterLibrary(uint64_t byteBudget):budget(byteBudget){}
    std::shared_ptr<const Arena> find(const Key& key){
        auto* entry=lookup(key);
        if(!entry)return {};
        entry->used=++clock;
        return entry->arena;
    }
    void keep(const Key& key,std::shared_ptr<const Arena> arena,uint64_t bytes){
        Entry* entry=lookup(key);
        if(!entry){
            tags.push_back(casterTag(key));
            try{entries.push_back({key,{},0,0});}
            catch(...){tags.pop_back();throw;}
            entry=&entries.back();
        }
        total=total-entry->bytes+bytes;
        entry->arena=std::move(arena);entry->bytes=bytes;entry->used=++clock;
        trim();
    }
    bool has(const Key& key){return lookup(key)!=nullptr;}
    // Past this, loading lamps nobody sees yet could push out one that is about to return.
    bool roomAhead()const{return total<budget/4*3;}
    void clear(){entries.clear();tags.clear();total=0;}
private:
    struct Entry {Key key;std::shared_ptr<const Arena> arena;uint64_t bytes=0,used=0;};
    uint64_t budget;
    std::vector<Entry> entries;
    std::vector<uint64_t> tags;
    Entry* lookup(const Key& key){
        const auto index=NorthlightPointShadow::findTagged(tags.data(),tags.size(),casterTag(key),
            [&](size_t i){return entries[i].key==key;});
        return index<entries.size()?&entries[index]:nullptr;
    }
    uint64_t clock=0,total=0;
    void trim(){
        while(total>budget){
            auto oldest=entries.end();
            for(auto e=entries.begin();e!=entries.end();++e)
                if(e->arena.use_count()==1&&(oldest==entries.end()||e->used<oldest->used))oldest=e;
            if(oldest==entries.end())return;   // every remaining upload is in a slot
            tags.erase(tags.begin()+(oldest-entries.begin()));
            total-=oldest->bytes;entries.erase(oldest);
        }
    }
};
}
