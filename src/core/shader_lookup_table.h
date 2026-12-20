#pragma once
#include <cstdint>
#include <type_traits>
#include <memory>
#include <utility>
#include <new>
#include <unordered_map>

namespace NorthlightShaderLookup {
template<class Key> inline unsigned pointerSlot(Key key){
    return (std::uint32_t(reinterpret_cast<std::uintptr_t>(key))*2654435761u)>>23;
}

// The renderer registers each program once and looks up its metadata at
// many draws. Populate the index only on registration or erasure. No
// mutation on lookup, including negative queries. A collision uses the
// authoritative table, whose node addresses survive rehashing.
template<class Key,class Value> class Indexed {
    using Map=std::unordered_map<Key,Value>;
    using Node=typename Map::value_type;
    struct Slot {Key key=nullptr;const Node* node=nullptr;};
    Map table;
    Slot slots[512]{};
    static unsigned index(Key key){return pointerSlot(key);}
public:
    Indexed()=default;
    Indexed(const Indexed&)=delete;
    Indexed& operator=(const Indexed&)=delete;
    const Node* find(Key key)const{
        const auto& slot=slots[index(key)];
        if(slot.key==key)return slot.node;
        const auto it=table.find(key);
        return it==table.end()?nullptr:&*it;
    }
    const Node* end()const{return nullptr;}
    std::size_t count(Key key)const{return find(key)!=end();}
    std::size_t size()const{return table.size();}
    const Value& at(Key key)const{
        if(const auto* n=find(key))return n->second;
        return table.at(key);
    }
    Value& operator[](Key key){
        auto it=table.try_emplace(key).first;
        slots[index(key)]={key,&*it};
        return it->second;
    }
    void clear(){
        for(auto& slot:slots)slot={};
        table.clear();
    }
    void erase(Key key){
        slots[index(key)]={key,nullptr};
        table.erase(key);
    }
};

// Material passes also need mutable metadata and enumeration for COM cleanup.
// Only the replay owner accesses these maps. The index borrows iterators from
// the authoritative map. Rebuild it on every rehash, forget before erasure,
// and always check the whole shader pointer before using a slot.
template<class Key,class Value> class MaterialRegistry {
    using Map=std::unordered_map<Key,Value>;
    using Iterator=typename Map::iterator;
    struct Slot {Key key=nullptr;Iterator it{};bool missing=false;};
    struct Index {
        Slot slots[512]{};
        unsigned hits=0,probes=0;
        bool active=false;
        Slot& at(Key key){return slots[pointerSlot(key)];}
    };
    Map table;
    std::unique_ptr<Index> index;
    void rebuild(){
        for(auto& slot:index->slots)slot={};
        for(auto it=table.begin();it!=table.end();++it)index->at(it->first)={it->first,it};
    }
    template<class Self> static auto lookup(Self& self,Key key)->decltype(self.table.find(key)){
        if(key&&self.index&&self.index->active){
            auto& slot=self.index->at(key);
            ++self.index->probes;
            if(slot.key==key){
                ++self.index->hits;
                if(slot.missing)return self.table.end();
                return slot.it;
            }
            // Non-material programs also recur across draws. Cache absence
            // explicitly, never a borrowed end iterator. emplace() replaces
            // that slot even when the index is temporarily disabled.
            const auto it=self.table.find(key);
            if(it==self.table.end())slot={key,{},true};
            else if constexpr(!std::is_const_v<Self>)slot={key,it};
            return it;
        }
        return self.table.find(key);
    }
public:
    void enableIndex(bool active,unsigned& probes,unsigned& hits){
        if(!index&&active){
            index.reset(new(std::nothrow) Index);
            if(index)rebuild();
        }
        if(!index)return;
        probes+=index->probes;hits+=index->hits;
        index->hits=index->probes=0;index->active=active;
    }
    auto find(Key key){return lookup(*this,key);}
    auto find(Key key)const{return lookup(*this,key);}
    auto begin(){return table.begin();}
    auto end(){return table.end();}
    auto begin()const{return table.begin();}
    auto end()const{return table.end();}
    std::size_t size()const{return table.size();}
    Value& at(Key key){return table.at(key);}
    const Value& at(Key key)const{return table.at(key);}
    template<class... Args>auto emplace(Key key,Args&&... args){
        const auto buckets=table.bucket_count();
        auto result=table.try_emplace(key,std::forward<Args>(args)...);
        if(index){
            if(buckets!=table.bucket_count())rebuild();
            else index->at(key)={key,result.first};
        }
        return result;
    }
    auto try_emplace(Key key){return emplace(key);}
    Value& operator[](Key key){return try_emplace(key).first->second;}
    bool empty()const{return table.empty();}
    void erase(Iterator it){
        if(index&&index->at(it->first).key==it->first)index->at(it->first)={};
        table.erase(it);
    }
    void erase(Key key){auto it=table.find(key);if(it!=table.end())erase(it);}
};

#if defined(_WIN32) && defined(__i386__) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_DEVICE_MIRROR_TEST_API) && !defined(NORTHLIGHT_PROFILE_BUILD)
template<class Key,class Value>using MaterialTable=MaterialRegistry<Key,Value>;
#else
template<class Key,class Value>using MaterialTable=std::unordered_map<Key,Value>;
#endif

template<class Key,class Value>
using Table=std::conditional_t<sizeof(void*)==4,Indexed<Key,Value>,std::unordered_map<Key,Value>>;
}
