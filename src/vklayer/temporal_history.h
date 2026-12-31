#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <new>
#include <vector>
#include <type_traits>
#include "../sky/atmosphere_froxels.h"
#include "shadow_handoff.h"

namespace nlvk {
// A single one-time primary can update the shared images. Other recordings
// resolve their own lighting without reading or overwriting these slots.
struct TemporalHistory {
    struct Distance {
        uint64_t frame=0;
        bool bottom=false;
        bool precedes(uint64_t next,bool wet)const{return frame&&frame+1==next&&bottom==wet;}
    };
    struct Light {
        uint64_t bank=0;
        unsigned next=0,produced=0;
        bool valid=false,contactShadows=false,logged=false;
        int logKey=-1;
        float view[16]{},camera[3]{};
        char map[64]{};
        Distance distance[2];
    };
    struct Fog {
        uint64_t bank=0;
        unsigned next=0;
        bool valid=false;
        uint64_t frame=0;
        unsigned budget=0;
        float view[16]{};
        char map[64]{};
    };
    struct Froxels {
        NorthlightAtmosphereFroxels::History admission;
        uint64_t bank=0;
        unsigned slot=0,variant=0;
    };
    struct Snapshot {
        Light light;Fog fog[2];Froxels froxels;
        // The two device-owned banks carry cascade matrices, input identities
        // and fade state. Publish only their index on successful submission.
        unsigned sunSlot=0;
        ShadowHandoff::Pending sunHandoff;
        // Only a successful submit makes this primary's lamp refreshes reusable.
        uint64_t lampRevision=0;
        // Only a completed pass in this recording can retain its images
        // across the gap between destroying and recreating world targets.
        uint64_t lastBank=0;
    };
    Snapshot submitted,recording;
    ShadowHandoff shadows;
    std::atomic<VkCommandBuffer> owner{};
    // Cached frames can outlive a recording, and distinct passes can use the
    // same views. Track the exact sources of this primary until submit or abort.
    struct Source {
        VkFramebuffer framebuffer;
        VkRenderPass pass;
        VkImageView color,depth;
        VkImage colorImage,depthImage;
        bool operator==(const Source& other)const{
            return framebuffer==other.framebuffer&&pass==other.pass&&color==other.color&&depth==other.depth&&
                   colorImage==other.colorImage&&depthImage==other.depthImage;
        }
    };
    Source source{};
    std::vector<Source> moreSources;
    std::atomic<bool> submitting{false};
    bool sourceLost=false; // Under hostLock. A failed submit cannot retry a destroyed source.
    bool uses(VkFramebuffer fb,VkRenderPass pass,VkImageView view,VkImage image)const{
        const auto matches=[&](const Source& s){
            return (fb&&fb==s.framebuffer)||(pass&&pass==s.pass)||(view&&(view==s.color||view==s.depth))||
                   (image&&(image==s.colorImage||image==s.depthImage));
        };
        return matches(source)||std::any_of(moreSources.begin(),moreSources.end(),matches);
    }
    bool supported=false,multipleQueues=false;
    VkSemaphore timeline{};
    VkQueue lastQueue{};
    uint64_t lastUse=0;
    // this many submits, all on one queue, before we trust the next one to go there too
    static constexpr unsigned SettledSubmits=8;
    unsigned submits=0;
    bool queueChanged=false,ahead=false,unordered=false;   // ahead: recording started while lastUse was still pending

    void configure(uint32_t graphicsFamilies,uint32_t graphicsQueues,bool timelineEnabled){
        multipleQueues=graphicsQueues>1;
        supported=graphicsFamilies==1&&(graphicsQueues==1||(multipleQueues&&timelineEnabled));
    }

    // Called with hostLock held. The application externally synchronizes the
    // owner's recording, submission and reset. Only that primary edits recording.
    template<class Device>
    Snapshot* begin(Device* dev,VkCommandBuffer cb,bool once,Source current={}){
        // Reset may already have released or recycled the command handle.
        // The returning submit still needs its unmodified recording snapshot.
        if(!once||!supported||submitting.load())return nullptr;
        if(const auto active=owner.load()){
            if(active!=cb)return nullptr;
            if(!(source==current)&&std::find(moreSources.begin(),moreSources.end(),current)==moreSources.end()){
                try{moreSources.push_back(current);}
                catch(const std::bad_alloc&){return nullptr;}
            }
            return &recording;
        }
        ahead=false;
        if(multipleQueues){
            // The next queue is unknown while recording. A pending producer
            // might itself be waiting for this application's next submission.
            // Never introduce an inter-queue wait for an unfinished point.
            // One settled queue needs no wait, submission order and the pass dependencies cover it.
            const auto counter=dev->GetSemaphoreCounterValue?dev->GetSemaphoreCounterValue:dev->GetSemaphoreCounterValueKHR;
            uint64_t completed=0;
            if(!counter||(lastUse&&counter(dev->handle,timeline,&completed)!=VK_SUCCESS))return nullptr;
            ahead=completed<lastUse;
            if(ahead&&(queueChanged||submits<SettledSubmits))return nullptr;
        }
        if(multipleQueues&&!timeline){
            VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
            type.semaphoreType=VK_SEMAPHORE_TYPE_TIMELINE;
            VkSemaphoreCreateInfo ci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,&type};
            VkSemaphore created{};
            if(dev->CreateSemaphore(dev->handle,&ci,nullptr,&created)!=VK_SUCCESS)return nullptr;
            timeline=created;
        }
        recording=submitted;
        recording.sunHandoff={};
        recording.lastBank=0;
        source=current;
        moreSources.clear();
        owner.store(cb);
        return &recording;
    }

    // Call before the owner's submit, it can still go to another queue than expected.
    // Keep the wait bounded: the pending work may itself be waiting for this submit.
    template<class Device>
    void settle(Device* dev,VkQueue queue){
        unordered=false;
        if(!ahead||queue==lastQueue)return;
        const auto wait=dev->WaitSemaphores?dev->WaitSemaphores:dev->WaitSemaphoresKHR;
        VkSemaphoreWaitInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
        info.semaphoreCount=1;info.pSemaphores=&timeline;info.pValues=&lastUse;
        unordered=!wait||wait(dev->handle,&info,100'000'000)!=VK_SUCCESS;
    }

    void discard(uint32_t count,const VkCommandBuffer* list){
        const auto active=owner.load();
        if(active&&count&&std::find(list,list+count,active)!=list+count)owner.store(VK_NULL_HANDLE);
    }

    // Keep the application's batches, pNext chains and fence intact. On a
    // device with several graphics queues the same call also publishes a
    // timeline point. A change of queue acquires the already signalled point
    // for memory visibility. The single-queue path uses pass dependencies.
    template<class Batch,class Call>
    VkResult ordered(VkQueue queue,uint32_t count,const Batch* batches,const Call& call)const{
        if(!timeline)return call(count,batches);
        const uint32_t wait=lastQueue&&lastQueue!=queue&&!unordered?1u:0u;
        if(count>UINT32_MAX-1-wait)return VK_ERROR_OUT_OF_HOST_MEMORY;
        const uint32_t size=count+wait+1;
        std::array<Batch,8> local;
        std::vector<Batch> many;
        if(size>local.size()){
            try{many.resize(size);}
            catch(const std::bad_alloc&){return VK_ERROR_OUT_OF_HOST_MEMORY;}
        }
        auto* all=many.empty()?local.data():many.data();
        std::copy_n(batches,count,all+wait);
        const uint64_t nextUse=lastUse+1;
        const VkPipelineStageFlags stages=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkTimelineSemaphoreSubmitInfo before{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
        VkTimelineSemaphoreSubmitInfo after{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
        VkSemaphoreSubmitInfo acquire{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        VkSemaphoreSubmitInfo release{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        auto& signal=all[size-1];
        if constexpr(std::is_same_v<Batch,VkSubmitInfo>){
            if(wait){
                before.waitSemaphoreValueCount=1;before.pWaitSemaphoreValues=&lastUse;
                all[0]={VK_STRUCTURE_TYPE_SUBMIT_INFO,&before};
                all[0].waitSemaphoreCount=1;all[0].pWaitSemaphores=&timeline;all[0].pWaitDstStageMask=&stages;
            }
            after.signalSemaphoreValueCount=1;after.pSignalSemaphoreValues=&nextUse;
            signal={VK_STRUCTURE_TYPE_SUBMIT_INFO,&after};
            signal.signalSemaphoreCount=1;signal.pSignalSemaphores=&timeline;
        }else{
            if(wait){
                acquire.semaphore=timeline;acquire.value=lastUse;acquire.stageMask=VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
                all[0]={VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
                all[0].waitSemaphoreInfoCount=1;all[0].pWaitSemaphoreInfos=&acquire;
            }
            release.semaphore=timeline;release.value=nextUse;release.stageMask=VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            signal={VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
            signal.signalSemaphoreInfoCount=1;signal.pSignalSemaphoreInfos=&release;
        }
        return call(size,all);
    }

    template<class Batch,class HasCommand,class Call,class Retire,class Abandon>
    VkResult submit(std::mutex& lock,VkQueue queue,uint32_t count,const Batch* batches,
                    const HasCommand& hasCommand,const Call& call,const Retire& retire,const Abandon& abandon){
        const auto active=owner.load();
        if(!active||!hasCommand(active))return call(count,batches);
        // A fence can signal on another thread before the driver call returns.
        // Pin the snapshot independently of the resettable handle. A reused
        // handle has no temporal work while this submission is outstanding.
        submitting.store(true);
        const auto result=ordered(queue,count,batches,call);
        std::lock_guard<std::mutex> guard(lock);
        submitting.store(false);
        // A failed submission normally leaves an executable primary. Keep
        // its reservation unless a reset or source teardown ruled out retry.
        if(result==VK_SUCCESS){
            const auto prior=submitted.lastBank;
            submitted=recording;
            shadows.publish(submitted.sunHandoff);
            if(prior&&prior!=submitted.lastBank)retire(submitted.lastBank);
            queueChanged|=lastQueue&&lastQueue!=queue;
            lastQueue=queue;
            ++lastUse;
            submits=std::min(submits+1,SettledSubmits);
            owner.store(VK_NULL_HANDLE);
        }else if(sourceLost||!owner.load()){
            // An explicit reset already dropped the old pins. A recycled
            // handle may own new timer and readback slots by now.
            if(const auto lost=owner.exchange(VK_NULL_HANDLE))abandon(lost);
            if(recording.lastBank&&recording.lastBank!=submitted.lastBank)retire(submitted.lastBank);
        }
        sourceLost=false;
        return result;
    }
};
}
