#pragma once
#include "point_light_shadow.h"
#include "windows_worker_policy.h"
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
#include "parallel_ranges.h"
#endif
#include <vector>

namespace NorthlightPointShadow {
// Owns the validated boxes for one ordered list of captured casters. Each
// light retains its own sphere and face projection in FaceClip.
class ReplayCasters {
    struct Caster {
        FaceClip::PreparedBounds bounds;
        size_t index;
        bool known,skinned;
    };
    std::vector<Caster> casters_;
    std::vector<FaceClip::PreparedBounds> groups_;
    bool ready_=false;

public:
    struct Source {size_t index;const float (&low)[3];const float (&high)[3];bool valid,skinned;};
    struct Counts {unsigned culled=0,unboundedSkinned=0,unboundedRigid=0;};

    void invalidate(){ready_=false;}
    void release(){
        std::vector<Caster>().swap(casters_);
        std::vector<FaceClip::PreparedBounds>().swap(groups_);
        invalidate();
    }

    template<class Read> void prepare(size_t count,Read read){
        prepare(count,read,[](Source source){return source;});
    }
    // The sample for the group heuristic must never spend the actual
    // refinement budget. Refine once and copy the result before the next read.
    template<class Read,class Refine> void prepare(size_t count,Read read,Refine refine){
        if(ready_&&casters_.size()==count)return;
        invalidate();
        casters_.clear();
        groups_.clear();
        casters_.reserve(count);
        const bool grouped=ReplayGroup::useful(count,read);
        if(grouped)groups_.reserve((count+ReplayGroup::Width-1)/ReplayGroup::Width);
        for(size_t first=0;first<count;first+=ReplayGroup::Width){
            const size_t end=std::min(first+ReplayGroup::Width,count);
            ReplayGroup group;
            for(size_t n=first;n<end;++n){
                const Source source=refine(read(n));
                casters_.push_back({FaceClip::PreparedBounds(source.low,source.high,source.valid),
                                    source.index,source.valid,source.skinned});
                if(grouped)group.include(source.low,source.high,source.valid,n==first);
            }
            if(grouped)groups_.emplace_back(group.low,group.high,group.valid);
        }
        ready_=true;
    }

    template<class Append> Counts classify(const FaceClip& clip,unsigned faces,Append append)const{
        Counts counts;
        const unsigned faceCount=unsigned(__builtin_popcount(faces));
        for(size_t first=0;first<casters_.size();first+=ReplayGroup::Width){
            const size_t end=std::min(first+ReplayGroup::Width,casters_.size());
            const unsigned groupFaces=groups_.empty()?faces:clip.mask(groups_[first/ReplayGroup::Width],faces);
            if(!groupFaces){counts.culled+=unsigned(end-first)*faceCount;continue;}
            for(size_t i=first;i<end;++i){
                const auto& caster=casters_[i];
                const unsigned mask=clip.mask(caster.bounds,groupFaces);
                if(!mask){counts.culled+=faceCount;continue;}
                if(!caster.known)(caster.skinned?counts.unboundedSkinned:counts.unboundedRigid)+=unsigned(__builtin_popcount(mask));
                append(caster.index,mask);
            }
        }
        return counts;
    }
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
    template<class Append> Counts classify(const FaceClip& clip,unsigned faces,NorthlightJobs::System* pool,Append append)const{
        constexpr size_t capacity=4096,width=ReplayGroup::Width;
        const size_t count=casters_.size();
        // Preparing spatial groups already removes many per-packet plane
        // tests. Amortize the dispatch over a larger batch in that case.
        const size_t minimum=groups_.empty()?2048:3072;
        if(!pool||!pool->workers()||faces!=63||count<minimum||count>capacity)
            return classify(clip,faces,append);
        // Sphere misses and unknown boxes need very little clipping. Sample
        // dispersed entries to estimate the work before waking any workers.
        // This only chooses a schedule. Both paths test every packet group.
        constexpr size_t probes=16;
        const size_t minVisible=count<3072?probes/2:probes/4;
        size_t visible=0;
        for(size_t n=0;n<probes&&visible<minVisible;++n){
            const auto& caster=casters_[n*count/probes+n];
            visible+=caster.known&&clip.mask(caster.bounds,faces)!=0;
        }
        if(visible<minVisible)return classify(clip,faces,append);
        // The capture limit bounds this scratch array even under pressure.
        // Keep each 16-packet rejection group intact. Only the owner may
        // change the lamp shell cache or append packets to the face lists.
        unsigned char masks[capacity];
        NorthlightJobs::parallelFloatRanges(*pool,(count+width-1)/width,16,[&](size_t begin,size_t end){
            for(size_t group=begin;group<end;++group){
                const size_t first=group*width,last=std::min(count,first+width);
                const unsigned groupFaces=groups_.empty()?faces:clip.mask(groups_[group],faces);
                if(!groupFaces){std::fill(masks+first,masks+last,0);continue;}
                for(size_t i=first;i<last;++i)masks[i]=static_cast<unsigned char>(clip.mask(casters_[i].bounds,groupFaces));
            }
        });
        Counts counts;
        const unsigned faceCount=unsigned(__builtin_popcount(faces));
        for(size_t i=0;i<count;++i){
            const unsigned mask=masks[i];
            if(!mask){counts.culled+=faceCount;continue;}
            const auto& caster=casters_[i];
            if(!caster.known)(caster.skinned?counts.unboundedSkinned:counts.unboundedRigid)+=unsigned(__builtin_popcount(mask));
            append(caster.index,mask);
        }
        return counts;
    }
#endif
};
}
