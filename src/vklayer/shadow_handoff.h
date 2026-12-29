#pragma once

#include <atomic>
#include <cstdint>

namespace nlvk {
// The client draws terrain and decals before the layer can resolve this
// world's lighting. Explicit user choices apply immediately. A replacement
// may affect later draws only after a successful submit of this observation.
class ShadowHandoff {
public:
    static constexpr unsigned Native=255;
    struct Policy {
        bool hideTerrain=false;
        unsigned blob=Native;
        bool operator!=(const Policy& other)const{return hideTerrain!=other.hideTerrain||blob!=other.blob;}
    };
    struct Pending {
        uint64_t expected=0;
        Policy replacement;
        void keepTerrainPolicy(){replacement.hideTerrain=(expected&Terrain)!=0;}
        void keepActorPolicy(){replacement.blob=unsigned(expected&255u);}
    };
    Pending begin(Policy baseline,Policy replacement){
        // A newer world, including a failed or non-publishing one, supersedes
        // earlier decisions. Publish both settings in one atomic operation.
        uint64_t old=current_.load(std::memory_order_relaxed),next;
        do{
            next=((old&~Mask)+Mask+1)|encode(baseline);
        }while(!current_.compare_exchange_weak(old,next,std::memory_order_relaxed));
        return {next,replacement};
    }
    void publish(Pending p){
        if(!p.expected)return;
        const uint64_t active=(p.expected&~Mask)|encode(p.replacement);
        current_.compare_exchange_strong(p.expected,active,std::memory_order_relaxed);
    }
    unsigned blob()const{return unsigned(current_.load(std::memory_order_relaxed)&255u);}
    bool hideTerrain()const{return (current_.load(std::memory_order_relaxed)&Terrain)!=0;}
private:
    static constexpr uint64_t Terrain=1u<<8,Mask=Terrain|255u;
    static uint64_t encode(Policy p){return (p.hideTerrain?Terrain:0u)|(p.blob&255u);}
    std::atomic<uint64_t> current_{Native};
};
}
