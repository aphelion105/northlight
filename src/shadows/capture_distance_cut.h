#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace NorthlightCaptureAdmission {
struct Charge {float distance;std::size_t bytes;};

// Select the first distance whose cumulative charge exceeds the budget.
// Positive finite float bits sort in numeric order. Four stable read-only
// scans leave the original sequence available for an exact sorting fallback.
inline bool selectDistance(const Charge* data,std::size_t count,double target,float minimum,float& result){
    if(!count||!(target>=0&&target<double(UINT32_MAX)))return false;
    const auto bits=[](float d){
        std::uint32_t key;
        static_assert(sizeof(key)==sizeof(d));
        std::memcpy(&key,&d,sizeof key);
        return key;
    };
    auto remaining=static_cast<std::uint32_t>(target);
    std::uint32_t prefix=0,mask=0;
    for(int shift=24;shift>=0;shift-=8){
        std::uint32_t weight[256]{};
        if(!mask){
            std::uint32_t total=0;
            for(std::size_t i=0;i<count;++i){
                const auto& r=data[i];
                const auto key=bits(r.distance);
                if(key>=0x7f800000u||r.bytes>UINT32_MAX-total)return false;
                total+=std::uint32_t(r.bytes);
                weight[key>>24]+=std::uint32_t(r.bytes);
            }
            if(remaining>=total)return false;
        }else{
            for(std::size_t i=0;i<count;++i){
                const auto key=bits(data[i].distance);
                if((key&mask)==prefix)weight[(key>>shift)&255]+=std::uint32_t(data[i].bytes);
            }
        }
        unsigned digit=0;
        while(digit<256&&weight[digit]<=remaining)remaining-=weight[digit++];
        if(digit==256)return false;
        prefix|=digit<<shift;mask|=255u<<shift;
    }
    // std::sort does not specify the first item in a tie. If that could
    // change the predecessor at the crossing, sort the untouched input.
    std::uint32_t previous=0,smallest=UINT32_MAX,largest=0;
    bool lower=false;
    for(std::size_t i=0;i<count;++i){
        const auto key=bits(data[i].distance);
        if(key<prefix){lower=true;previous=std::max(previous,key);}
        else if(key==prefix){
            const auto charge=std::uint32_t(data[i].bytes);
            smallest=std::min(smallest,charge);largest=std::max(largest,charge);
        }
    }
    if(remaining>=largest)previous=prefix;
    else if(remaining>=smallest)return false;
    else if(!lower){result=minimum;return true;}
    float a,b;
    std::memcpy(&a,&previous,sizeof a);std::memcpy(&b,&prefix,sizeof b);
    result=std::max(.5f*(a+b),minimum);
    return true;
}
}
