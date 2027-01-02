#pragma once
#if defined(_M_X64)||defined(__x86_64__)
#include "gpu_probe_dispatch.h"
#include "gpu_static_world_scene.h"
#include "../gi/world_probe_cache.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace nlvk {

// Single-ticket GPU probe queue per device. The worker prepares, records, polls,
// decodes and destroys; submit hooks only atomically claim a ready ticket and
// append its prepared command buffer on a registered unprotected compute queue.
template<class Device> class GpuProbeQueue {
    friend Device;   // lets the test device hold queueMutex_
public:
    using Scene=GpuStaticWorldScene<Device>;
    using Lease=typename Scene::Lease;

    enum class State : uint8_t {
        Idle,
        Ready,
        Submitting,
        Pending,
        Completed,
        Consumed,
        Discarded
    };

    struct Counts {
        uint32_t builds=0,submitted=0,answered=0,discarded=0;
    };

    struct BatchRequest {
        uint64_t deviceGeneration=0;
        std::string map;
        uint64_t geometryRevision=0;
        uint64_t pass=0;
        NorthlightGI::ProbeRelightEpochs epochs{};
        const NorthlightGI::PreparedLighting* lighting=nullptr;
        std::vector<gpu_probe::Input> inputs;
        std::vector<NorthlightGI::ProbeGridKey> keys;
        uint32_t rays=0;
        float reach=0.f;
        bool angular=false;
        bool hasBuild=false;
        static_world::Ticket sceneTicket{};
        Lease sceneLease;
        const uint32_t* shaderCode=nullptr;
        size_t shaderBytes=0;
        VkPipelineCache pipelineCache=VK_NULL_HANDLE;
        uint64_t startNs=0;
    };

    struct PollResult {
        enum class Status { Waiting, Ready, Failed, Detached } status=Status::Waiting;
        std::vector<gpu_probe::Answer> answers;
        std::vector<NorthlightGI::ProbeGridKey> keys;
        NorthlightGI::ProbeRelightEpochs epochs{};
        uint32_t rays=0;
        float reach=0.f;
        uint64_t elapsedNs=0;
        uint64_t submitWaitNs=0,gpuWaitNs=0,decodeNs=0;
        std::string reason;
        bool permanentFault=false;
    };

    void addQueue(Device* dev,VkQueue queue,uint32_t family){
        if(!dev||!queue||!dev->rayQuery.supportsProbeSolve()||family!=dev->rayQuery.queueFamily)return;
        std::lock_guard<std::mutex> lock(queueMutex_);
        if(std::find(queues_.begin(),queues_.end(),queue)==queues_.end())queues_.push_back(queue);
        hasQueue_.store(true,std::memory_order_release);
    }

    bool hasQueue()const{return hasQueue_.load(std::memory_order_acquire);}
    bool faulted()const{return faulted_.load(std::memory_order_acquire);}
    bool closed()const{return closed_.load(std::memory_order_acquire);}
    // Why the queue faulted, for the log. Null until then.
    const char* faultReason()const{return faultReason_.load(std::memory_order_acquire);}
    bool deviceLost()const{return deviceLost_.load(std::memory_order_acquire);}
    State state()const{return state_.load(std::memory_order_acquire);}

    bool usable(const Device* dev)const{
        return dev&&dev->rayQuery.supportsProbeSolve()&&!faulted()&&!closed()&&hasQueue();
    }

    void closeAdmission(){
        closed_.store(true,std::memory_order_release);
        wake_.notify_all();
    }

    // Called from QueueSubmit / QueueSubmit2 after the game's submit succeeded.
    // Never waits, allocates, compiles or takes a blocking lock.
    void onSubmit(Device* dev,VkQueue queue,VkResult gameSubmitResult){
        if(gameSubmitResult!=VK_SUCCESS||!dev||!queue)return;
        if(closed_.load(std::memory_order_acquire)||faulted_.load(std::memory_order_acquire))return;
        if(state_.load(std::memory_order_acquire)!=State::Ready||probeFault("stalled-submit"))return;

        struct ActiveGuard {
            std::atomic<uint32_t>& count;
            ActiveGuard(std::atomic<uint32_t>& c):count(c){count.fetch_add(1,std::memory_order_acq_rel);}
            ~ActiveGuard(){count.fetch_sub(1,std::memory_order_acq_rel);}
        } active(activeSubmits_);

        if(closed_.load(std::memory_order_acquire)||faulted_.load(std::memory_order_acquire))return;

        const VkQueue locked=lockedQueue_.load(std::memory_order_acquire);
        if(locked){
            if(locked!=queue)return;
        }else{
            std::unique_lock<std::mutex> ql(queueMutex_,std::try_to_lock);
            if(!ql.owns_lock())return;
            if(std::find(queues_.begin(),queues_.end(),queue)==queues_.end())return;
        }

        State expected=State::Ready;
        if(!state_.compare_exchange_strong(expected,State::Submitting,
                                           std::memory_order_acq_rel,std::memory_order_acquire))
            return;

        VkSubmitInfo info{};
        info.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;
        info.commandBufferCount=1;
        info.pCommandBuffers=&cmd_;
        ticket_.submitNs=steadyNs();
        const VkResult sr=probeFault("submit")?VK_ERROR_OUT_OF_DEVICE_MEMORY:dev->QueueSubmit(queue,1,&info,fence_);
        submitResult_=sr;
        if(sr==VK_SUCCESS){
            if(!locked){
                VkQueue expectedQueue=VK_NULL_HANDLE;
                lockedQueue_.compare_exchange_strong(expectedQueue,queue,std::memory_order_release,std::memory_order_relaxed);
            }
            submittedCount_.fetch_add(1,std::memory_order_relaxed);
            if(ticket_.hasBuild&&ticket_.sceneTicket.topBuilt)
                buildsCount_.fetch_add(1,std::memory_order_relaxed);
            state_.store(State::Pending,std::memory_order_release);
        }else{
            if(sr==VK_ERROR_DEVICE_LOST)deviceLost_.store(true,std::memory_order_release);
            fault(sr==VK_ERROR_DEVICE_LOST?"Device lost during probe QueueSubmit":"Probe QueueSubmit failed");
            state_.store(State::Discarded,std::memory_order_release);
        }
        wake_.notify_one();
    }

    // Reclaim any detached or failed ticket if finished. Returns true when Idle.
    bool reclaim(Device* dev,Scene& scene,bool block=false,uint64_t waitTimeoutNs=0){
        for(;;){
            const State s=state_.load(std::memory_order_acquire);
            if(s==State::Idle)return true;
            if(s==State::Ready){
                State expected=State::Ready;
                if(state_.compare_exchange_strong(expected,State::Discarded,
                                                  std::memory_order_acq_rel,std::memory_order_acquire)){
                    if(ticket_.hasBuild)scene.complete(ticket_.sceneTicket,VK_ERROR_UNKNOWN,false);
                    if(dispatch_)dispatch_->discard(false);
                    ticket_={};
                    state_.store(State::Idle,std::memory_order_release);
                    return true;
                }
                continue;
            }
            if(s==State::Submitting){
                if(!block)return false;
                std::this_thread::yield();
                continue;
            }
            if(s==State::Pending){
                const VkResult wr=block?dev->WaitForFences(dev->handle,1,&fence_,VK_TRUE,UINT64_MAX):fenceStatus(dev,waitTimeoutNs);
                if(wr==VK_TIMEOUT)return false;
                if(wr==VK_SUCCESS){
                    resetCompletedFence(dev);
                    if(ticket_.hasBuild)scene.complete(ticket_.sceneTicket,VK_SUCCESS,false);
                    answeredCount_.fetch_add(1,std::memory_order_relaxed);
                    discardedCount_.fetch_add(1,std::memory_order_relaxed);
                    if(dispatch_)dispatch_->discard(false);
                    ticket_={};
                    state_.store(State::Idle,std::memory_order_release);
                    return true;
                }
                fault(wr==VK_ERROR_DEVICE_LOST?"Device lost while waiting for probe fence":"Probe fence wait failed");
                if(wr==VK_ERROR_DEVICE_LOST){
                    deviceLost_.store(true,std::memory_order_release);
                    if(ticket_.hasBuild)scene.complete(ticket_.sceneTicket,VK_ERROR_DEVICE_LOST,false);
                    if(dispatch_)dispatch_->discard();
                    ticket_={};
                    state_.store(State::Idle,std::memory_order_release);
                    return true;
                }
                uncertain_=true;
                return false;
            }
            if(s==State::Discarded){
                if(submitResult_==VK_ERROR_DEVICE_LOST){
                    deviceLost_.store(true,std::memory_order_release);
                    if(ticket_.hasBuild)scene.complete(ticket_.sceneTicket,VK_ERROR_DEVICE_LOST,false);
                    if(dispatch_)dispatch_->discard();
                    ticket_={};
                    state_.store(State::Idle,std::memory_order_release);
                    return true;
                }
                uncertain_=true;
                return false;
            }
            return false;
        }
    }

    // Worker-only: prepare and record a batch (optionally preceded by a scene build)
    // and publish it as Ready for the submit hook to claim.
    // buildRecordMs is the CPU time it took to record the scene build, 0 without one.
    bool enqueue(Device* dev,Scene& scene,BatchRequest&& req,uint32_t& acceptedCount,std::string& reason,
                 double* buildRecordMs=nullptr){
        acceptedCount=0;
        if(buildRecordMs)*buildRecordMs=0;
        const auto failBuild=[&]{
            if(req.hasBuild)scene.complete(req.sceneTicket,VK_ERROR_UNKNOWN,false);
        };
        if(!usable(dev)){
            failBuild();
            reason=closed()?"Device shutting down":faulted()?"GPU probe queue disabled after fault":"No compute queue registered";
            return false;
        }
        if(state_.load(std::memory_order_acquire)!=State::Idle&&!reclaim(dev,scene,false)){
            failBuild();
            reason="Previous GPU probe solve still in flight";
            return false;
        }
        // Reclaiming a detached batch can fault the queue during fence reset.
        if(faulted()){
            failBuild();
            reason=faultReason();
            return false;
        }
        if(!ensureCommands(dev)){
            failBuild();
            fault("Failed to create probe command resources");
            reason=faultReason();
            return false;
        }
        if(!dispatch_){
            try{dispatch_=std::make_unique<GpuProbeDispatch<Device>>(*dev,scene);}
            catch(const std::bad_alloc&){
                failBuild();
                reason="Out of memory";
                return false;
            }
        }
        if(req.inputs.empty()||req.keys.size()!=req.inputs.size()){
            failBuild();
            reason="Invalid GPU probe solve request";
            return false;
        }
        acceptedCount=dispatch_->prepare(req.shaderCode,req.shaderBytes,*req.lighting,req.inputs,
                                         req.rays,req.angular,req.pipelineCache);
        if(!acceptedCount){
            failBuild();
            reason="GPU probe dispatch prepare refused";
            return false;
        }
        VkCommandBufferBeginInfo begin{};
        begin.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if(dev->BeginCommandBuffer(cmd_,&begin)!=VK_SUCCESS){
            dispatch_->discard();
            failBuild();
            fault("BeginCommandBuffer failed");
            reason=faultReason();
            return false;
        }
        if(req.hasBuild){
            const char* err=nullptr;
            const auto recordStart=std::chrono::steady_clock::now();
            try{err=scene.record(cmd_);}
            catch(const std::bad_alloc&){err="Out of memory recording static scene";}
            if(buildRecordMs)
                *buildRecordMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-recordStart).count();
            if(err){
                dev->EndCommandBuffer(cmd_);
                dispatch_->discard();
                failBuild();
                reason=err;
                return false;
            }
        }
        const bool recorded=req.hasBuild?dispatch_->record(cmd_,req.sceneTicket):dispatch_->record(cmd_,req.sceneLease);
        if(!recorded){
            dev->EndCommandBuffer(cmd_);
            dispatch_->discard();
            failBuild();
            reason="GPU probe dispatch record failed";
            return false;
        }
        if(dev->EndCommandBuffer(cmd_)!=VK_SUCCESS){
            dispatch_->discard();
            failBuild();
            fault("EndCommandBuffer failed");
            reason=faultReason();
            return false;
        }

        ticket_={};
        ticket_.deviceGeneration=req.deviceGeneration;
        ticket_.map=std::move(req.map);
        ticket_.geometryRevision=req.geometryRevision;
        ticket_.sceneGeneration=req.hasBuild?req.sceneTicket.generation:req.sceneLease->generation;
        ticket_.requestSerial=++requestSerial_;
        ticket_.pass=req.pass;
        ticket_.epochs=req.epochs;
        req.inputs.resize(acceptedCount);
        req.keys.resize(acceptedCount);
        ticket_.inputs=std::move(req.inputs);
        ticket_.keys=std::move(req.keys);
        ticket_.rays=req.rays;
        ticket_.reach=req.reach;
        ticket_.angular=req.angular;
        ticket_.hasBuild=req.hasBuild;
        ticket_.sceneTicket=std::move(req.sceneTicket);
        ticket_.sceneLease=std::move(req.sceneLease);
        ticket_.startNs=req.startNs;
        ticket_.enqueueNs=steadyNs();
        ticket_.submitNs=0;
        ticket_.detached=false;

        state_.store(State::Ready,std::memory_order_release);
        return true;
    }

    // Worker-only: poll of the active ticket (optionally waiting up to waitTimeoutNs on the fence when Pending).
    PollResult poll(Device* dev,Scene& scene,uint64_t nowNs,uint64_t waitTimeoutNs=0){
        PollResult out;
        const State s=state_.load(std::memory_order_acquire);
        if(s==State::Ready||s==State::Submitting){
            out.status=PollResult::Status::Waiting;
            return out;
        }
        if(s==State::Discarded){
            out.status=PollResult::Status::Failed;
            out.reason=faultReason();
            out.permanentFault=true;
            reclaim(dev,scene,false);
            return out;
        }
        if(s!=State::Pending){
            out.status=PollResult::Status::Detached;
            return out;
        }
        const VkResult wr=fenceStatus(dev,waitTimeoutNs);
        if(wr==VK_TIMEOUT){
            out.status=PollResult::Status::Waiting;
            return out;
        }
        if(wr==VK_SUCCESS){
            const uint64_t fenceNs=steadyNs();
            state_.store(State::Completed,std::memory_order_release);
            answeredCount_.fetch_add(1,std::memory_order_relaxed);
            const bool reset=resetCompletedFence(dev);
            if(ticket_.detached||!reset){
                const bool detached=ticket_.detached;
                if(ticket_.hasBuild)scene.complete(ticket_.sceneTicket,VK_SUCCESS,false);
                discardedCount_.fetch_add(1,std::memory_order_relaxed);
                if(dispatch_)dispatch_->discard(!reset);
                ticket_={};
                state_.store(State::Idle,std::memory_order_release);
                out.status=detached?PollResult::Status::Detached:PollResult::Status::Failed;
                if(!detached){
                    out.permanentFault=true;
                    out.reason=faultReason();
                }
                return out;
            }
            std::vector<gpu_probe::Answer> answers;
            const bool decoded=dispatch_->decodeCompleted(answers);
            const uint64_t decodeEndNs=steadyNs();
            if(ticket_.hasBuild)scene.complete(ticket_.sceneTicket,VK_SUCCESS,decoded);
            out.keys=std::move(ticket_.keys);
            out.epochs=ticket_.epochs;
            out.rays=ticket_.rays;
            out.reach=ticket_.reach;
            out.elapsedNs=nowNs>=ticket_.startNs?(nowNs-ticket_.startNs):0;
            out.submitWaitNs=ticket_.submitNs>=ticket_.enqueueNs?(ticket_.submitNs-ticket_.enqueueNs):0;
            out.gpuWaitNs=ticket_.submitNs&&fenceNs>=ticket_.submitNs?(fenceNs-ticket_.submitNs):0;
            out.decodeNs=decodeEndNs>=fenceNs?(decodeEndNs-fenceNs):0;
            recordWait(submitWait_,out.submitWaitNs);
            recordWait(gpuWait_,out.gpuWaitNs);
            ticket_={};
            if(decoded){
                out.answers=std::move(answers);
                out.status=PollResult::Status::Ready;
                state_.store(State::Consumed,std::memory_order_release);
                state_.store(State::Idle,std::memory_order_release);
            }else{
                discardedCount_.fetch_add(1,std::memory_order_relaxed);
                out.status=PollResult::Status::Failed;
                out.reason="GPU probe decode failed";
                state_.store(State::Discarded,std::memory_order_release);
                state_.store(State::Idle,std::memory_order_release);
            }
            return out;
        }
        fault(wr==VK_ERROR_DEVICE_LOST?"Device lost while waiting for probe fence":"Probe fence wait failed");
        out.status=PollResult::Status::Failed;
        out.reason=faultReason();
        out.permanentFault=true;
        if(wr==VK_ERROR_DEVICE_LOST){
            deviceLost_.store(true,std::memory_order_release);
            if(ticket_.hasBuild)scene.complete(ticket_.sceneTicket,VK_ERROR_DEVICE_LOST,false);
            if(dispatch_)dispatch_->discard();
            ticket_={};
            state_.store(State::Idle,std::memory_order_release);
        }else{
            uncertain_=true;
        }
        return out;
    }

    // Worker-only: cancel an active ticket. Reclaims immediately only if proven unsubmitted;
    // otherwise detaches it so resources stay alive until fence completion or teardown.
    // When `rescuedScene` is provided and an unsubmitted build ticket is reclaimed, returns the
    // unrecorded scene ticket to the caller so the next pass on the same revision skips prepare().
    bool cancel(Device*,Scene& scene,static_world::Ticket* rescuedScene=nullptr){
        State expected=State::Ready;
        if(state_.compare_exchange_strong(expected,State::Discarded,
                                          std::memory_order_acq_rel,std::memory_order_acquire)){
            if(ticket_.hasBuild){
                if(rescuedScene){
                    scene.unrecord(ticket_.sceneTicket);
                    *rescuedScene=std::move(ticket_.sceneTicket);
                }else{
                    scene.complete(ticket_.sceneTicket,VK_ERROR_UNKNOWN,false);
                }
            }
            if(dispatch_)dispatch_->discard(false);
            ticket_={};
            state_.store(State::Idle,std::memory_order_release);
            return true;
        }
        if(state_.load(std::memory_order_acquire)!=State::Idle)ticket_.detached=true;
        return false;
    }

    void waitBriefly(std::chrono::milliseconds timeout){
        std::unique_lock<std::mutex> lk(wakeMutex_);
        const auto initial=state_.load(std::memory_order_acquire);
        wake_.wait_for(lk,timeout,[&]{
            return closed_.load(std::memory_order_acquire)||
                   state_.load(std::memory_order_acquire)!=initial;
        });
    }

    // Teardown: call after closing admission and joining the solver thread.
    // Synchronizes submit ownership, waits outstanding fences outside locks,
    // falls back to DeviceWaitIdle on indeterminate errors, and destroys all Vulkan objects.
    Counts drain(Device* dev,Scene* scene){
        closeAdmission();
        while(activeSubmits_.load(std::memory_order_acquire)!=0)std::this_thread::yield();

        const State s=state_.load(std::memory_order_acquire);
        if(dev&&dev->handle){
            if(s==State::Pending&&fence_){
                const VkResult wr=dev->WaitForFences(dev->handle,1,&fence_,VK_TRUE,UINT64_MAX);
                if(wr==VK_SUCCESS){
                    answeredCount_.fetch_add(1,std::memory_order_relaxed);
                    if(ticket_.detached)discardedCount_.fetch_add(1,std::memory_order_relaxed);
                }else if(wr==VK_ERROR_DEVICE_LOST){
                    deviceLost_.store(true,std::memory_order_release);
                }else{
                    dev->DeviceWaitIdle(dev->handle);
                }
                if(scene&&ticket_.hasBuild)scene->complete(ticket_.sceneTicket,wr==VK_SUCCESS?VK_SUCCESS:VK_ERROR_UNKNOWN,false);
            }else{
                if(uncertain_&&!deviceLost_.load(std::memory_order_acquire))
                    dev->DeviceWaitIdle(dev->handle);
                if(scene&&ticket_.hasBuild)scene->complete(ticket_.sceneTicket,VK_ERROR_UNKNOWN,false);
            }
        }
        ticket_={};
        if(dispatch_){
            dispatch_->drain();
            dispatch_.reset();
        }
        if(dev&&dev->handle)destroyCommands(dev);
        state_.store(State::Idle,std::memory_order_release);
        uncertain_=false;
        return {buildsCount_.load(std::memory_order_relaxed),
                submittedCount_.load(std::memory_order_relaxed),
                answeredCount_.load(std::memory_order_relaxed),
                discardedCount_.load(std::memory_order_relaxed)};
    }

    struct WaitStats {
        uint64_t count=0,sumNs=0,maxNs=0;
        std::array<uint32_t,6> buckets{}; // <1ms, 1-2ms, 2-5ms, 5-10ms, 10-20ms, >=20ms
        double avgMs()const{return count?(double(sumNs)/double(count)/1e6):0.0;}
        double maxMs()const{return double(maxNs)/1e6;}
    };
    struct QueueStats {
        uint32_t fetchedQueues=0,submitted=0,answered=0,discarded=0;
        WaitStats submitWait{},gpuWait{};
    };
    QueueStats queueStats(){
        QueueStats s{};
        {std::lock_guard<std::mutex> ql(queueMutex_);s.fetchedQueues=uint32_t(queues_.size());}
        s.submitted=submittedCount_.load(std::memory_order_relaxed);
        s.answered=answeredCount_.load(std::memory_order_relaxed);
        s.discarded=discardedCount_.load(std::memory_order_relaxed);
        s.submitWait=submitWait_;
        s.gpuWait=gpuWait_;
        return s;
    }

private:
    static void recordWait(WaitStats& w,uint64_t ns){
        ++w.count;
        w.sumNs+=ns;
        if(ns>w.maxNs)w.maxNs=ns;
        const uint64_t ms=ns/1000000ull;
        const size_t b=ms<1?0:ms<2?1:ms<5?2:ms<10?3:ms<20?4:5;
        ++w.buckets[b];
    }
    struct Ticket {
        uint64_t deviceGeneration=0;
        std::string map;
        uint64_t geometryRevision=0;
        uint64_t sceneGeneration=0;
        uint64_t requestSerial=0;
        uint64_t pass=0;
        NorthlightGI::ProbeRelightEpochs epochs{};
        std::vector<gpu_probe::Input> inputs;
        std::vector<NorthlightGI::ProbeGridKey> keys;
        uint32_t rays=0;
        float reach=0.f;
        bool angular=false;
        bool hasBuild=false;
        static_world::Ticket sceneTicket{};
        Lease sceneLease;
        uint64_t startNs=0;
        uint64_t enqueueNs=0,submitNs=0;
        bool detached=false;
    };

    static uint64_t steadyNs(){
        return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    }

    VkResult fenceStatus(Device* dev,uint64_t timeoutNs=0){
        if(probeFault("pending-fence"))return VK_TIMEOUT;
        if(probeFault("fence-error"))return VK_ERROR_OUT_OF_HOST_MEMORY;
        return dev->WaitForFences(dev->handle,1,&fence_,VK_TRUE,timeoutNs);
    }

    bool resetCompletedFence(Device* dev){
        if(dev->ResetFences(dev->handle,1,&fence_)==VK_SUCCESS)return true;
        fault("Probe fence reset failed");
        return false;
    }

    void fault(const char* reason){
        const char* none=nullptr;
        faultReason_.compare_exchange_strong(none,reason,std::memory_order_release,std::memory_order_relaxed);
        faulted_.store(true,std::memory_order_release);
    }

    bool ensureCommands(Device* dev){
        if(pool_&&cmd_&&fence_)return true;
        if(!dev||!dev->handle||!dev->rayQuery.supportsProbeSolve()||probeFault("setup"))return false;
        const VkDevice vk=dev->handle;
        VkCommandPoolCreateInfo poolInfo{};
        poolInfo.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        poolInfo.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex=dev->rayQuery.queueFamily;
        if(dev->CreateCommandPool(vk,&poolInfo,nullptr,&pool_)!=VK_SUCCESS){
            pool_=VK_NULL_HANDLE;
            return false;
        }
        VkCommandBufferAllocateInfo allocInfo{};
        allocInfo.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocInfo.commandPool=pool_;
        allocInfo.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount=1;
        if(dev->AllocateCommandBuffers(vk,&allocInfo,&cmd_)!=VK_SUCCESS){
            cmd_=VK_NULL_HANDLE;
            destroyCommands(dev);
            return false;
        }
        if(dev->setDeviceLoaderData){
            if(dev->setDeviceLoaderData(vk,cmd_)!=VK_SUCCESS){
                destroyCommands(dev);
                return false;
            }
        }else{
            *reinterpret_cast<void**>(cmd_)=*reinterpret_cast<void**>(vk);
        }
        VkFenceCreateInfo fenceInfo{};
        fenceInfo.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        if(dev->CreateFence(vk,&fenceInfo,nullptr,&fence_)!=VK_SUCCESS){
            fence_=VK_NULL_HANDLE;
            destroyCommands(dev);
            return false;
        }
        return true;
    }

    void destroyCommands(Device* dev){
        if(fence_){dev->DestroyFence(dev->handle,fence_,nullptr);fence_=VK_NULL_HANDLE;}
        if(pool_){dev->DestroyCommandPool(dev->handle,pool_,nullptr);pool_=VK_NULL_HANDLE;cmd_=VK_NULL_HANDLE;}
    }

    std::mutex queueMutex_;
    std::vector<VkQueue> queues_;
    std::atomic<VkQueue> lockedQueue_{VK_NULL_HANDLE};
    std::atomic<bool> hasQueue_{false};

    std::atomic<State> state_{State::Idle};
    std::atomic<bool> closed_{false};
    std::atomic<bool> faulted_{false};
    std::atomic<const char*> faultReason_{nullptr};
    std::atomic<bool> deviceLost_{false};
    std::atomic<uint32_t> activeSubmits_{0};
    VkResult submitResult_=VK_SUCCESS;
    bool uncertain_=false;

    std::mutex wakeMutex_;
    std::condition_variable wake_;

    VkCommandPool pool_=VK_NULL_HANDLE;
    VkCommandBuffer cmd_=VK_NULL_HANDLE;
    VkFence fence_=VK_NULL_HANDLE;
    std::unique_ptr<GpuProbeDispatch<Device>> dispatch_;
    Ticket ticket_{};
    uint64_t requestSerial_=0;

    std::atomic<uint32_t> buildsCount_{0};
    std::atomic<uint32_t> submittedCount_{0};
    std::atomic<uint32_t> answeredCount_{0};
    std::atomic<uint32_t> discardedCount_{0};
    WaitStats submitWait_{};
    WaitStats gpuWait_{};
};

}
#endif
