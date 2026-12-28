#pragma once
#include "effect_gpu_costs.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace NorthlightPerformance {
// A recording name can belong to a short-lived command buffer. Keep the
// published label and its two independent measurements in the snapshot.
struct EffectDetail {
    Family family;
    char name[72];
    double cpuMs,gpuMs;
};

class EffectDetails {
public:
    static constexpr unsigned Capacity=128;
    unsigned count=0;
    bool partial=false;
    EffectDetail rows[Capacity];

    EffectDetails() noexcept {}
    EffectDetails(const EffectDetails& other) noexcept {*this=other;}
    EffectDetails& operator=(const EffectDetails& other) noexcept {
        if(this!=&other){
            count=other.count;partial=other.partial;
            std::copy_n(other.rows,count,rows);
        }
        return *this;
    }
    void clear(){count=0;partial=false;}
    static bool valid(double ms){return ms>=0&&std::isfinite(ms);}
    const EffectDetail* find(Family family,const char* name)const{
        if(!name)return nullptr;
        for(unsigned i=0;i<count;++i)
            if(rows[i].family==family&&!std::strcmp(rows[i].name,name))return &rows[i];
        return nullptr;
    }
    // Sum repeated invocations (e.g. cascades). The two clocks may arrive
    // separately, including a delayed GPU result for an earlier submission.
    void add(Family family,const char* name,double cpuMs=-1,double gpuMs=-1){
        if(!name||!*name||(!valid(cpuMs)&&!valid(gpuMs)))return;
        if(unsigned(family)>=FamilyCostCount||std::strlen(name)>=sizeof(EffectDetail::name)){partial=true;return;}
        const auto* existing=find(family,name);
        if(!existing&&count==Capacity){partial=true;return;}
        auto& row=rows[existing?unsigned(existing-rows):count++];
        if(!existing){
            row={family,{},-1,-1};
            std::memcpy(row.name,name,std::strlen(name)+1);
        }
        if(valid(cpuMs))row.cpuMs=std::max(row.cpuMs,0.)+cpuMs;
        if(valid(gpuMs))row.gpuMs=std::max(row.gpuMs,0.)+gpuMs;
    }
    void merge(const EffectDetails& other){
        partial|=other.partial;
        for(unsigned i=0;i<other.count;++i){
            const auto& row=other.rows[i];
            add(row.family,row.name,row.cpuMs,row.gpuMs);
        }
    }
};
}
