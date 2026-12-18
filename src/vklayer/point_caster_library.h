#pragma once
// Point-light caster uploads kept by lamp, not by cube slot. A lamp that leaves the screen loses its
// slot; when it returns, in any slot, it reuses its upload instead of reloading tiles and uploading
// again, so its shadow is back on the next refresh rather than after a rebuild.
// Over the byte budget, the least recently used uploads that no slot holds are released.
#include <cstdint>
#include <memory>
#include <vector>

namespace nlvk {
template<class Key,class Arena> struct PointCasterLibrary {
    explicit PointCasterLibrary(uint64_t byteBudget):budget(byteBudget){}
    std::shared_ptr<const Arena> find(const Key& key){
        for(auto& e:entries)if(e.key==key){e.used=++clock;return e.arena;}
        return {};
    }
    void keep(const Key& key,std::shared_ptr<const Arena> arena,uint64_t bytes){
        Entry* entry=nullptr;
        for(auto& e:entries)if(e.key==key){entry=&e;break;}
        if(!entry){entries.push_back({key,{},0,0});entry=&entries.back();}
        total=total-entry->bytes+bytes;
        entry->arena=std::move(arena);entry->bytes=bytes;entry->used=++clock;
        trim();
    }
    void clear(){entries.clear();total=0;}
private:
    struct Entry {Key key;std::shared_ptr<const Arena> arena;uint64_t bytes=0,used=0;};
    uint64_t budget;
    std::vector<Entry> entries;
    uint64_t clock=0,total=0;
    void trim(){
        while(total>budget){
            auto oldest=entries.end();
            for(auto e=entries.begin();e!=entries.end();++e)
                if(e->arena.use_count()==1&&(oldest==entries.end()||e->used<oldest->used))oldest=e;
            if(oldest==entries.end())return;   // every remaining upload is in a slot
            total-=oldest->bytes;entries.erase(oldest);
        }
    }
};
}
