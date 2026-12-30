#pragma once
// Static probe rays for the GPU to trace, one batch at a time. The solver thread picks probes it will reach later and
// goes on by itself wherever the answers aren't there in time. Kept free of Vulkan.
#include "probe_first_hit.h"
#include "world_probe_progress.h"
#include <memory>
#include <mutex>
#include <new>

namespace nlvk {
inline constexpr uint32_t ProbeBatchProbes=512,ProbeBatchRays=ProbeBatchProbes*64;   // the most one batch may hold
inline constexpr uint32_t ProbeBatchMinimum=392;   // the smallest batch that was always faster, see docs/x64-vulkan-layer.md

// Never changes once it is in the mailbox.
template<class Index> struct ProbeBatch {
    struct Entry {NorthlightGI::Vec3 position;uint32_t seed;unsigned at;};   // `at`: place in the solve order
    uint64_t request=0,geometry=0;
    unsigned rays=0;
    float reach=0;
    std::vector<Entry> probes;
    std::vector<ProbeHitRay> input;   // `rays` per probe, in the same order
    std::shared_ptr<Index> index;
};

// One slot between the solver thread and the queue owner. No call waits for the other side.
template<class Index> class ProbeBatchMailbox {
public:
    using Batch=ProbeBatch<Index>;
    using Results=std::vector<ProbeHitResult>;

    // Solver thread.
    bool idle()const{std::lock_guard<std::mutex> lock(mutex_);return state_==State::Idle;}
    bool offer(std::shared_ptr<const Batch> batch){
        std::lock_guard<std::mutex> lock(mutex_);
        if(state_!=State::Idle)return false;
        batch_=std::move(batch);state_=State::Queued;
        return true;
    }
    // Null until finish() was called.
    std::shared_ptr<const Batch> collect(Results& results){
        std::lock_guard<std::mutex> lock(mutex_);
        if(state_!=State::Done)return nullptr;
        results=std::move(results_);results_.clear();state_=State::Idle;
        return std::move(batch_);
    }
    // The solver no longer wants the batch. One the queue owner already took keeps the slot until finish().
    void withdraw(){
        std::shared_ptr<const Batch> old;   // freed after the lock
        Results unused;
        std::lock_guard<std::mutex> lock(mutex_);
        if(state_==State::Taken){abandoned_=true;return;}
        old=std::move(batch_);unused=std::move(results_);results_.clear();
        state_=State::Idle;
    }

    // Queue owner.
    std::shared_ptr<const Batch> take(){
        std::lock_guard<std::mutex> lock(mutex_);
        if(state_!=State::Queued)return nullptr;
        state_=State::Taken;
        return batch_;
    }
    // One result per input ray, or none when the batch failed.
    void finish(Results results){
        std::shared_ptr<const Batch> old;
        std::lock_guard<std::mutex> lock(mutex_);
        if(state_!=State::Taken)return;
        if(abandoned_){old=std::move(batch_);abandoned_=false;state_=State::Idle;return;}
        results_=std::move(results);state_=State::Done;
    }

private:
    enum class State{Idle,Queued,Taken,Done};
    mutable std::mutex mutex_;
    State state_=State::Idle;
    bool abandoned_=false;
    std::shared_ptr<const Batch> batch_;
    Results results_;
};

// The solver thread's side for one static pass. Lives as long as the pass and takes its batch back at the end.
template<class Index> class ProbeBatchSchedule {
public:
    using Mailbox=ProbeBatchMailbox<Index>;
    struct Pass {
        uint64_t request,geometry;
        const NorthlightGI::BVH& bvh;
        const NorthlightGI::ProbeCache& cache;
        const NorthlightGI::ProbeRelightCache& relight;
        NorthlightGI::Vec3 origin;
        const std::vector<unsigned>& order;
        unsigned rays;
        float reach;
    };
    struct Counts {unsigned batches=0,probes=0,supplied=0,discarded=0;};

    ProbeBatchSchedule(Mailbox& mailbox,const Pass& pass):mailbox_(mailbox),pass_(pass){}
    ~ProbeBatchSchedule(){mailbox_.withdraw();}
    ProbeBatchSchedule(const ProbeBatchSchedule&)=delete;
    ProbeBatchSchedule& operator=(const ProbeBatchSchedule&)=delete;

    // Whether enough probes are left after the group at the cursor to be worth an index.
    bool wants(unsigned cursor){
        if(exhausted_||pass_.rays<6||pass_.rays>64)return false;
        unsigned left=0;
        for(unsigned at=std::max(cursor+8,offeredEnd_);at<pass_.order.size()&&left<ProbeBatchMinimum;++at){
            Candidate probe;
            left+=untraced(at,probe);
        }
        exhausted_=left<ProbeBatchMinimum;   // a pass never gets more of them
        return !exhausted_;
    }

    // Before each group of eight. Changes `hits`, so no probe may be solving. Without an index nothing is offered.
    void advance(unsigned cursor,const std::shared_ptr<Index>& index){
        hits.probes.clear();
        if(held_&&cursor>=heldEnd_)held_.reset();
        if(waiting_&&cursor>=offeredEnd_){mailbox_.withdraw();waiting_=false;++counts.discarded;}
        if(waiting_&&!held_)collect();
        try{
            // Never the group about to be solved, so the nearest one always stays on the CPU.
            if(index&&!waiting_&&mailbox_.idle()&&wants(cursor))offer(std::max(cursor+8,offeredEnd_),index);
            if(held_)supply(cursor);
        }catch(const std::bad_alloc&){hits.probes.clear();}
    }

    NorthlightGI::ProbeFirstHitBatch hits;   // for the group at the cursor
    Counts counts;

private:
    struct Candidate {NorthlightGI::Vec3 position;uint32_t seed;};
    // Neither cached nor relightable, so it has to be traced.
    bool untraced(unsigned at,Candidate& probe)const{
        using namespace NorthlightGI;
        probe.position=probeWindowPosition(pass_.origin,pass_.order[at]);
        ProbeGridKey key;
        if(!probeGridKey(probe.position,key)||pass_.cache.contains(key))return false;
        probe.seed=probeSeed(key);
        return !pass_.relight.reusable(key,probe.position,pass_.rays,probe.seed,pass_.reach);
    }
    void collect(){
        auto batch=mailbox_.collect(results_);
        if(!batch)return;
        waiting_=false;
        if(batch->request!=pass_.request||batch->geometry!=pass_.geometry||results_.size()!=batch->input.size()){
            ++counts.discarded;
            return;
        }
        held_=std::move(batch);heldEnd_=offeredEnd_;next_=0;
    }
    void offer(unsigned from,const std::shared_ptr<Index>& index){
        const auto& order=pass_.order;
                auto batch=std::make_shared<ProbeBatch<Index>>();
        unsigned at=from;
        for(;at<order.size();++at){
            if(at%8==0&&batch->probes.size()+8>ProbeBatchProbes)break;   // whole groups only
            Candidate probe;
            if(!untraced(at,probe))continue;
            const size_t used=batch->input.size();
            batch->input.resize(used+pass_.rays);
            if(!packProbeHitRays(index->scene,probe.position,probe.seed,pass_.rays,pass_.reach,batch->input.data()+used)){batch->input.resize(used);continue;}
            batch->probes.push_back({probe.position,probe.seed,at});
        }
        offeredEnd_=at;
        if(batch->probes.empty())return;
        batch->request=pass_.request;batch->geometry=pass_.geometry;
        batch->rays=pass_.rays;batch->reach=pass_.reach;batch->index=index;
        const unsigned count=unsigned(batch->probes.size());
        waiting_=mailbox_.offer(std::move(batch));
        if(waiting_){++counts.batches;counts.probes+=count;}
    }
    void supply(unsigned cursor){
        const auto& probes=held_->probes;
        while(next_<probes.size()&&probes[next_].at<cursor)++next_;
        hits.request=held_->request;hits.geometry=held_->geometry;
        for(;next_<probes.size()&&probes[next_].at<cursor+8;++next_){
            const auto& probe=probes[next_];
            hits.probes.push_back(readProbeHits(pass_.bvh,held_->index->scene,probe.position,probe.seed,held_->rays,held_->reach,
                                                results_.data()+size_t(next_)*held_->rays));
            ++counts.supplied;
        }
    }

    Mailbox& mailbox_;
    Pass pass_;
    std::shared_ptr<const ProbeBatch<Index>> held_;   // its answers are in results_
    std::vector<ProbeHitResult> results_;
    unsigned heldEnd_=0,offeredEnd_=0,next_=0;
    bool waiting_=false,exhausted_=false;
};
}
