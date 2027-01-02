#pragma once
#include "gi_solve_pool.h"

namespace NorthlightGI {
// The dynamic pass runs between static solve groups on the GI owner thread.
// Each helper works on one probe. Only the owner touches the maps, accounting
// and atlas, in the same order as the serial solve.
class MovingProbeGroup {
    const BVH& world_;
    const BVH* moving_;
    const PreparedLighting& lighting_;
    unsigned rays_;
    uint64_t generation_;
    MovingSolveStats& totals_;
    SolvePool* pool_;

    struct alignas(64) Job {
        ProbeGridKey key;
        Vec3 position;
        StaticPathRecord fresh;
        StaticPathRecord* record=nullptr;
        bool usesFresh=false;
        MovingSolveStats stats{};
        Probe result;
    };
    static constexpr size_t MaxBatchJobs=16;
    static constexpr size_t MaxScanCandidates=64;
    std::array<Job,MaxBatchJobs> jobs_;
    unsigned count_=0,next_=0,dispatches_=0,dispatchedJobs_=0;
    Probe solve(ProbeGridKey key,Vec3 p,StaticPathRecord* record,MovingSolveStats& stats)const{
        if(record&&moving_)return solveProbeMoving(world_,p,lighting_,rays_,probeSeed(key),*moving_,*record,generation_,&stats);
        return solveProbePrepared(world_,p,lighting_,rays_,probeSeed(key),moving_);
    }
public:
    MovingProbeGroup(const BVH& world,const BVH* moving,const PreparedLighting& lighting,unsigned rays,
                     uint64_t generation,MovingSolveStats& stats,SolvePool* pool)
        :world_(world),moving_(moving),lighting_(lighting),rays_(rays),generation_(generation),totals_(stats),pool_(pool){}
    MovingProbeGroup(const MovingProbeGroup&)=delete;
    bool hasPrepared()const{return next_<count_;}
    unsigned dispatches()const{return dispatches_;}
    unsigned dispatchedJobs()const{return dispatchedJobs_;}

    template<class Candidate,class Lookup>
    void prepare(const Candidate* first,size_t remaining,bool admit,const Lookup& lookup){
        count_=next_=0;
        if(!pool_||!moving_||remaining<2)return;
        const size_t scanLimit=std::min(remaining,MaxScanCandidates);
        const unsigned batchCap=std::min<unsigned>(unsigned(jobs_.size()),std::max<unsigned>(8u,(pool_->helpers()+1u)*2u));
        unsigned n=0;
        for(size_t j=0;j<scanLimit&&n<batchCap;++j)if(first[j].chosen){
            const ProbeGridKey key=first[j].entry->key;
            bool dup=false;
            for(unsigned k=0;k<n;++k)if(jobs_[k].key==key){dup=true;break;}
            if(dup)break;
            auto& job=jobs_[n++];
            job.key=key;
            job.position=first[j].entry->probe.position;
            job.stats={};
            job.usesFresh=false;
            job.fresh={};
            job.record=lookup(job.key);
            // solveProbeMoving reads a matching path without mutating it.
            // New and stale records use independent private storage so one
            // mismatch cannot serialize the group; owner commits in order.
            if(job.record){
                if(!job.record->matches(world_,job.position,rays_,probeSeed(job.key),generation_)){
                    job.record=&job.fresh;
                    job.usesFresh=true;
                }
            }else if(admit){
                job.record=&job.fresh;
                job.usesFresh=true;
            }
        }
        if(n<2)return;
        ++dispatches_;dispatchedJobs_+=n;
        pool_->run(n,[&](size_t i){
            auto& job=jobs_[i];
            job.result=solve(job.key,job.position,job.record,job.stats);
        });
        count_=n;
    }

    Probe operator()(ProbeGridKey key,Vec3 p,StaticPathRecord* record){
        if(next_<count_){
            auto& job=jobs_[next_++];
            // A preceding insertion may have crossed the byte ceiling.
            // solvePath makes the final admission decision in serial order.
            if(key==job.key&&(job.usesFresh?record!=nullptr:record==job.record)){
                if(job.usesFresh)*record=std::move(job.fresh);
                totals_.recorded+=job.stats.recorded;
                totals_.replayed+=job.stats.replayed;
                totals_.retraced+=job.stats.retraced;
                return std::move(job.result);
            }
            job.fresh={};
        }
        return solve(key,p,record,totals_);
    }
};
}
