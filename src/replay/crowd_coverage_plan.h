#pragma once
#include "crowd_camera_bounds.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

namespace NorthlightCrowdCamera {
// A common palette translation is a grouping hint, never a proof of
// character identity. Equality of animated sections is not required.
struct Root {
    std::array<std::uint32_t,3> xyz{};
    bool known=false;
    static Root read(const float* rows){
        Root r;
        if(rows){
            for(unsigned k=0;k<3;++k)std::memcpy(&r.xyz[k],rows+4*k+3,sizeof(float));
            r.known=true;
        }
        return r;
    }
};

// CPU depth coverage within one query. A rectangle is redundant only when
// nearer rectangles already cover the entire region. Require overlap at
// internal seams. The GPU still tests all surviving rectangles this frame.
inline bool covered(const Box& box,const Box* emitted,unsigned count){
    if(!box.valid())return false;
    for(unsigned i=0;i<count;++i)if(emitted[i].contains(box))return true;
    for(unsigned i=0;i<count;++i){
        const auto& a=emitted[i];
        if(!a.valid()||a.z>box.z||a.left>box.left||a.top>box.top)continue;
        for(unsigned j=0;j<count;++j){
            const auto& b=emitted[j];
            if(!b.valid()||b.z>box.z||b.right<box.right||b.bottom<box.bottom)continue;
            if(a.bottom>=box.bottom&&b.top<=box.top&&a.right>=b.left+2)return true;
            if(a.right>=box.right&&b.left<=box.left&&a.bottom>=b.top+2)return true;
        }
    }
    return false;
}

template<unsigned Batch,unsigned Group> struct CoverageBatch {
    static_assert(Group<=8&&Batch%Group==0);
    struct Input {Box box;Root root;unsigned index;unsigned retry=0;};
    // One visible rectangle can mask seven occluded neighbors. Keep proven
    // cohorts together and give failed groups new neighbors on the next try.
    // A previous result controls ordering only, never admission.
    static unsigned retryOrder(unsigned index,unsigned frame){
        std::uint32_t key=index+frame*0x9e3779b9u;
        key^=key>>16;key*=0x7feb352du;key^=key>>15;
        return key|1u;
    }
    std::array<Input,Batch> entries;
    std::array<unsigned,Batch> order{};
    std::array<bool,Batch> emit{};
    unsigned size=0,shared=0,removed=0;
    void build(){
        shared=removed=0;
        for(unsigned n=0;n<size;++n)order[n]=n;
        // Keep related sections in the same query. Never change scene order.
        std::sort(order.begin(),order.begin()+size,[&](unsigned x,unsigned y){
            const auto& a=entries[x];const auto& b=entries[y];
            if(a.retry!=b.retry)return a.retry<b.retry;
            if(a.root.known!=b.root.known)return a.root.known;
            if(a.root.xyz!=b.root.xyz)return a.root.xyz<b.root.xyz;
            return a.index<b.index;
        });
        for(unsigned start=0;start<size;start+=Group){
            const unsigned last=std::min(start+Group,size);
            for(unsigned i=start+1;i<last;++i){
                const auto& root=entries[order[i]].root;
                shared+=root.known&&root.xyz==entries[order[i-1]].root.xyz;
            }
            std::sort(order.begin()+start,order.begin()+last,[&](unsigned x,unsigned y){
                const auto& a=entries[x].box;const auto& b=entries[y].box;
                if(a.z!=b.z)return a.z<b.z;
                const auto area=[](const Box& v){return (v.right-v.left)*(v.bottom-v.top);};
                return area(a)>area(b);
            });
            Box emitted[Group];unsigned used=0;
            for(unsigned i=start;i<last;++i){
                const auto& box=entries[order[i]].box;
                emit[i]=!covered(box,emitted,used);
                if(emit[i])emitted[used++]=box;else ++removed;
            }
        }
    }
};
}
