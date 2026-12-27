#pragma once
#include "shadow_terrain.h"
#include "world_mesh_pages.h"
#include "windows_worker_policy.h"
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
#include "shadow_bounds.h"
#include "parallel_ranges.h"
#endif

// The committed mesh and fixed-chunk set are immutable until the cache
// worker settles. Both redraw and its cost estimate consume this order.
class NorthlightDirectionalCacheMesh {
    using Batch=NorthlightWorldMeshPages::Batch;
    using Chunks=std::set<std::pair<int,int>>;
    using Bits=NorthlightShadowTerrain::FixedChunkBits;
    static constexpr size_t MaxBatches=65536;
    std::vector<uint32_t> indices_;
    const Chunks* fixed_=nullptr;
    uint64_t generation_=0;
    size_t count_=0;

#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
    // Retained only by the published mesh. At most four 128 KiB arrays.
    // The detached plan worker is the sole writer until its per-frame join.
    struct Projection {
        static constexpr uint16_t Rejected=65535,Unknown=65534;
        struct Box {uint16_t l,t,r,b;};
        std::vector<Box> boxes;
        float matrix[16]={};
        long size=0,margin=0;
        NorthlightJobs::FloatMode control{};
    } projections_[4];
    const Batch* publishedData_=nullptr;
#endif

    static bool eligible(const Batch& batch,const Chunks& fixed,const Bits& bits,bool useBits){
        if(batch.pointOnly)return false;
        const auto chunk=std::make_pair(batch.chunkX,batch.chunkY);
        return !batch.terrain||(useBits?bits.contains(chunk):fixed.count(chunk)!=0);
    }

public:
    void invalidate(){
        indices_.clear();fixed_=nullptr;
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
        publishedData_=nullptr;releaseDirtyProjections();
#endif
    }
    bool published()const{return fixed_!=nullptr;}
    size_t retained()const{return indices_.size();}
    void publish(const std::vector<Batch>& batches,uint64_t generation,const Chunks& fixed,const Bits& bits){
        invalidate();
        if(batches.size()>MaxBatches)return;
        try{indices_.reserve(batches.size());}catch(const std::bad_alloc&){return;}
        const bool useBits=bits.source()==&fixed;
        for(size_t i=0;i<batches.size();++i)
            if(eligible(batches[i],fixed,bits,useBits))indices_.push_back(uint32_t(i));
        count_=batches.size();generation_=generation;fixed_=&fixed;
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
        publishedData_=batches.data();
#endif
    }

#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
    void releaseDirtyProjections()noexcept{
        for(auto& p:projections_){p.size=0;std::vector<Projection::Box>().swap(p.boxes);}
    }
    // Below 512 batches the scalar scan is small enough to skip the allocation.
    // Require two complete 1024-batch ranges before waking a helper so the
    // dispatch cost is amortized across thousands of AABB tests.
    bool countDirty(unsigned slot,const std::vector<Batch>& batches,uint64_t generation,const Chunks& fixed,
                    const float* matrix,long size,long margin,const std::vector<NorthlightShadowBounds::TexelRect>& dirty,
                    const std::vector<NorthlightShadowBounds::TexelRect>& bounding,std::vector<size_t>& costs,
                    NorthlightJobs::System* jobs){
        using namespace NorthlightShadowBounds;
        if(!jobs||!jobs->started()||slot>=4||costs.size()!=3||bounding.size()>1||
           generation_!=generation||count_!=batches.size()||publishedData_!=batches.data()||fixed_!=&fixed||
           indices_.size()<512||indices_.size()>16384||size<=0||size>=Projection::Unknown||margin<0||
           !affineLightMatrix(matrix))return false;
        auto& p=projections_[slot];
        // Match the exact projection controls, including x87 on x86.
        const auto control=NorthlightJobs::FloatMode::current();
        if(p.size!=size||p.margin!=margin||p.control!=control||std::memcmp(p.matrix,matrix,sizeof p.matrix)){
            p.size=0;
            try{
                if(p.boxes.capacity()<indices_.size())std::vector<Projection::Box>(indices_.size()).swap(p.boxes);
                else p.boxes.resize(indices_.size());
            }catch(const std::bad_alloc&){return false;}
            const auto project=[&](size_t first,size_t end){
                for(size_t i=first;i<end;++i){
                    const auto& b=batches[indices_[i]];TexelRect f;
                    if(directionalClipRejectAffine(b.boundsLow,b.boundsHigh,matrix))p.boxes[i]={Projection::Rejected,0,0,0};
                    else if(!texelFootprint(b.boundsLow,b.boundsHigh,matrix,size,margin,f))p.boxes[i]={Projection::Unknown,0,0,0};
                    else p.boxes[i]={uint16_t(f.left),uint16_t(f.top),uint16_t(f.right),uint16_t(f.bottom)};
                }
            };
            NorthlightJobs::parallelFloatRanges(*jobs,indices_.size(),1024,project);
            p.size=size;p.margin=margin;p.control=control;std::memcpy(p.matrix,matrix,sizeof p.matrix);
        }
        // Unknowns count once per dirty rectangle. If there is no separate
        // bounding candidate, its draw count duplicates the dirty set.
        size_t full=0,partial=0,combined=0;
        for(const auto& b:p.boxes){
            if(b.l==Projection::Rejected)continue;
            ++full;
            if(b.l==Projection::Unknown){partial+=dirty.size();combined+=bounding.size();continue;}
            const TexelRect f={b.l,b.t,b.r,b.b};
            for(const auto& r:dirty)partial+=intersects(f,r);
            if(!bounding.empty())combined+=intersects(f,bounding[0]);
        }
        costs[0]+=full;costs[1]+=partial;costs[2]+=bounding.empty()?partial:combined;
        return true;
    }
#endif

    template<class Visit>
    bool visit(const std::vector<Batch>& batches,uint64_t generation,const Chunks& fixed,const Bits& bits,Visit&& visitor)const{
        if(generation_==generation&&count_==batches.size()&&fixed_==&fixed){
            for(uint32_t index:indices_)if(!visitor(batches[index]))return false;
        }else{
            const bool useBits=bits.source()==&fixed;
            for(const auto& batch:batches)
                if(eligible(batch,fixed,bits,useBits)&&!visitor(batch))return false;
        }
        return true;
    }
};
