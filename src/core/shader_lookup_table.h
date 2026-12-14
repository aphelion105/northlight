#pragma once
#include <cstdint>
#include <type_traits>
#include <unordered_map>

namespace NorthlightShaderLookup {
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
    static unsigned index(Key key){
        return (std::uint32_t(reinterpret_cast<std::uintptr_t>(key))*2654435761u)>>23;
    }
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

template<class Key,class Value>
using Table=std::conditional_t<sizeof(void*)==4,Indexed<Key,Value>,std::unordered_map<Key,Value>>;
}
