#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>

namespace NorthlightPointShadow {
// A stationary camera is only an admission hint. The face owner still
// verifies the complete projection, caster set and destination identity.
class ReplayAdmission {
    float previous_[16]{};
    bool seen_=false,stationary_=false,baking_=false;
    unsigned splits_=0;
public:
    static constexpr std::size_t FaceLimit=64,PacketLimit=256;
    void begin(const float* inverseView){
        splits_=0;
        baking_=false;
        stationary_=seen_&&!std::memcmp(previous_,inverseView,sizeof previous_);
        std::memcpy(previous_,inverseView,sizeof previous_);
        seen_=true;
    }
    bool allowed(bool lightChanged,std::size_t packets)const{
        return stationary_&&!lightChanged&&packets<PacketLimit;
    }
    bool canSplit()const{return splits_<FaceLimit;}
    void recordSplit(){++splits_;}
    // Count attempts, including failed allocations or empty submissions.
    bool tryBake(){
        if(baking_)return false;
        baking_=true;
        return true;
    }
};

// A base-image hit proves the projection, light, static geometry and rigid
// casters. This additional proof covers the ordered draws over that base.
// It owns no mesh, program or GPU resource. Limit it to small opaque lists.
class SingleBoneFace {
public:
    struct Packet {
        std::weak_ptr<const void> mesh,program;
        const void* geometry=nullptr;
        const void* shader=nullptr;
        std::array<unsigned,9> draw{};
        std::array<float,12> transform{};
        struct Range {unsigned first=0,count=0;};
        std::array<Range,4> ranges{};
        unsigned rangeCount=0;
        bool same(const Packet& other)const{
            if(rangeCount>ranges.size()||geometry!=other.geometry||shader!=other.shader||draw!=other.draw||rangeCount!=other.rangeCount||
               mesh.owner_before(other.mesh)||other.mesh.owner_before(mesh)||
               program.owner_before(other.program)||other.program.owner_before(program)||
               std::memcmp(transform.data(),other.transform.data(),12*sizeof(float)))return false;
            for(unsigned i=0;i<rangeCount;++i)
                if(ranges[i].first!=other.ranges[i].first||ranges[i].count!=other.ranges[i].count)return false;
            return true;
        }
    };
    void invalidate(){packets_.clear();}
    template<class List,class Read> bool matches(const List& list,const Read& read)const{
        if(list.empty()||list.size()!=packets_.size())return false;
        std::size_t n=0;
        for(auto index:list){
            Packet packet;
            if(!read(index,packet)||!packets_[n++].same(packet))return false;
        }
        return true;
    }
    template<class List,class Read> void record(const List& list,const Read& read){
        invalidate();
        if(list.size()>MaxPackets)return;
        try{
            for(auto index:list){
                Packet packet;
                if(!read(index,packet)){invalidate();return;}
                packets_.push_back(std::move(packet));
            }
        }catch(const std::bad_alloc&){invalidate();}
    }
private:
    static constexpr std::size_t MaxPackets=16;
    std::vector<Packet> packets_;
};
}
