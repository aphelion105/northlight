#pragma once
#if defined(_M_X64)||defined(__x86_64__)
#include "gpu_static_world_data.h"
#include "ray_query_device.h"
#include <array>
#include <chrono>
#include <list>
#include <mutex>
#include <set>
#include <string_view>

namespace nlvk::static_world {
using Bytes=VkDeviceSize;
inline constexpr Bytes MiB=1024*1024;
inline constexpr unsigned GeometryPages=4;

struct Bounds {
    std::array<float,3> low{},high{};
    bool covers(const Bounds& b)const{
        for(unsigned i=0;i<3;++i)
            if(!(std::isfinite(low[i])&&std::isfinite(high[i])&&low[i]<=b.low[i]&&
                 b.low[i]<=b.high[i]&&b.high[i]<=high[i]))return false;
        return true;
    }
};

struct View {
    std::string map;
    Bounds bounds{};
    uint64_t revision=0,generation=0;
    bool complete=false;
    VkAccelerationStructureKHR top=VK_NULL_HANDLE;
    VkDescriptorBufferInfo placements{};
    std::array<VkDescriptorBufferInfo,GeometryPages> geometry{};
};

// CPU preparation only. Buffer copies and acceleration structure builds execute later on the GPU.
struct PrepareTimes {
    using Clock=std::chrono::steady_clock;
    Clock::time_point last{};
    double placements=0,lookup=0,resolve=0,scan=0,load=0,pack=0,reserve=0,copy=0,bottom=0,instances=0,top=0;
    void lap(double& ms){
        const auto now=Clock::now();
        ms+=std::chrono::duration<double,std::milli>(now-last).count();
        last=now;
    }
};

template<class Selection> struct Request {
    std::string_view map;
    Bounds bounds;
    uint64_t revision;
    const Selection& selection;
    bool complete;
    const Sources& sources;
    PrepareTimes* times=nullptr;
};

struct Ticket {
    uint64_t generation=0;
    // Borrowed until completion. For same-command-buffer use only after record().
    const View* pending=nullptr;
    std::string reason;
    uint32_t blasBuilds=0,blasReuses=0,instances=0;
    bool topBuilt=false,reused=false;
    uint64_t requestId=0; // Unique even when the published generation is reused.
    explicit operator bool()const{return pending!=nullptr;}
};

inline bool alignSize(Bytes value,Bytes alignment,Bytes& out){
    if(!alignment)return false;
    const Bytes pad=(alignment-value%alignment)%alignment;
    if(value>UINT64_MAX-pad)return false;
    out=value+pad;
    return true;
}

// The worker owns this ledger. Solve buffers use the same ledger and charge
// their VkMemoryRequirements before vkAllocateMemory, just like scene pages.
struct Budget {
    Bytes cap=0,used=0,peak=0;
    uint32_t maxAllocations=0,allocations=0;
    Budget(const VkPhysicalDeviceMemoryProperties& memory,uint32_t maxCount):maxAllocations(maxCount){
        for(uint32_t i=0;i<memory.memoryHeapCount;++i)
            if(memory.memoryHeaps[i].flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
                cap=std::max(cap,std::min(256*MiB,memory.memoryHeaps[i].size/8));
    }
    const char* refusal(Bytes bytes)const{
        if(!bytes||bytes>cap-used)return "Static world memory budget exceeded";
        if(allocations>=maxAllocations)return "Static world allocation limit reached";
        return nullptr;
    }
    bool charge(Bytes bytes){
        if(refusal(bytes))return false;
        used+=bytes;++allocations;peak=std::max(peak,used);
        return true;
    }
    void release(Bytes bytes){used-=bytes;--allocations;}
};

// Freeing a slice must not allocate, including during rollback on bad_alloc.
class Arena {
    struct Span {Bytes offset,size;bool free;};
    std::list<Span> spans_;
public:
    explicit Arena(Bytes size){spans_.push_back({0,size,true});}
    bool take(Bytes size,Bytes alignment,Bytes& offset){
        if(!size)return false;
        for(auto it=spans_.begin();it!=spans_.end();++it){
            Bytes start=0;
            if(!it->free||!alignSize(it->offset,alignment,start))continue;
            const Bytes end=it->offset+it->size;
            if(start>end||size>end-start)continue;
            if(start!=it->offset){
                spans_.insert(it,{it->offset,start-it->offset,true});
                *it={start,end-start,true};
            }
            if(size<it->size)spans_.insert(std::next(it),{start+size,it->size-size,true});
            *it={start,size,false};
            offset=start;
            return true;
        }
        return false;
    }
    void release(Bytes offset){
        auto it=std::find_if(spans_.begin(),spans_.end(),[&](auto s){return s.offset==offset;});
        it->free=true;
        if(auto next=std::next(it);next!=spans_.end()&&next->free){
            it->size+=next->size;
            spans_.erase(next);
        }
        if(it!=spans_.begin()&&std::prev(it)->free){
            std::prev(it)->size+=it->size;
            spans_.erase(it);
        }
    }
};

enum class Kind { Geometry, Index, Staging, Instances, Scratch };
template<class Device> struct Page {
    Device& dev;
    Budget& budget;
    Kind kind;
    Bytes size,required=0,charged=0;
    Arena arena;
    VkBuffer buffer=VK_NULL_HANDLE;
    VkDeviceMemory memory=VK_NULL_HANDLE;
    VkDeviceAddress address=0;
    void* mapped=nullptr;
    bool coherent=false;
    Page(Device& d,Budget& b,Kind k,Bytes n):dev(d),budget(b),kind(k),size(n),arena(n){}
    Page(const Page&)=delete;
    ~Page();
    const char* allocate();
};

template<class Device> struct Slice {
    std::shared_ptr<Page<Device>> page;
    Bytes offset=0,size=0;
    Slice()=default;
    Slice(const Slice&)=delete;
    ~Slice(){if(page)page->arena.release(offset);}
    bool take(const std::shared_ptr<Page<Device>>& p,Bytes bytes,Bytes alignment){
        if(!p->arena.take(bytes,alignment,offset))return false;
        page=p;size=bytes;
        return true;
    }
    VkDeviceAddress address()const{return page->address+offset;}
    uint8_t* mapped()const{return static_cast<uint8_t*>(page->mapped)+offset;}
};
}

namespace nlvk {
template<class Device> class GpuStaticWorldScene {
    using Bytes=VkDeviceSize;
    using Page=static_world::Page<Device>;
    using Slice=static_world::Slice<Device>;
    using Kind=static_world::Kind;
    using View=static_world::View;
    using Ticket=static_world::Ticket;
    struct Index {
        Slice storage;
        VkAccelerationStructureKHR handle=VK_NULL_HANDLE;
        VkDeviceAddress address=0;
        VkAccelerationStructureGeometryKHR geometry[2]{};
        uint32_t counts[2]{};
        VkAccelerationStructureBuildGeometryInfoKHR build{};
        Bytes scratch=0;
        ~Index(){
            if(handle){
                auto& d=storage.page->dev;
                d.rayQuery.DestroyAccelerationStructureKHR(d.handle,handle,nullptr);
            }
        }
    };
    struct Model {
        static_world::ModelKey key;
        Slice data;
        Index bottom;
        uint32_t vertices=0,solid=0,triangles=0,materials=0;
        Bytes materialOffset=0,indexOffset=0;
        uint64_t lastUse=0;
        bool ready=false;
    };
    struct InstanceRecord {
        std::shared_ptr<Model> model;
        uint32_t category=0;
        uint64_t uid=0;
        VkTransformMatrixKHR transform{};
    };
    struct Upload {Slice source;const Slice* destination=nullptr;};
    struct Generation {
        std::shared_ptr<View> view=std::make_shared<View>();
        std::vector<std::shared_ptr<Model>> models;
        std::vector<Model*> builds;
        std::vector<InstanceRecord> records;
        Slice instances;
        Index top;
        std::list<Upload> uploads;
        Bytes scratch=0;
        bool recorded=false,reused=false;
    };

public:
    using Lease=std::shared_ptr<const View>;
    explicit GpuStaticWorldScene(Device& d):dev_(d),budget_(d.memory,d.rayQuery.limits.maxMemoryAllocationCount){}
    static_world::Budget& budget(){return budget_;}
    // Only acquire is cross-thread. The device worker serializes the rest,
    // including completion after the submission fence and drain after idle.
    template<class Selection> Ticket prepare(const static_world::Request<Selection>& request);
    const char* record(VkCommandBuffer commandBuffer);
    void unrecord(const Ticket& ticket);
    bool complete(const Ticket& ticket,VkResult result,bool publish=true);
    Lease acquire()const{
        std::lock_guard lock(mutex_);
        return published_;
    }
    Lease acquire(uint64_t generation)const{
        auto v=acquire();
        return v&&v->generation==generation?v:Lease{};
    }
    Lease acquire(std::string_view map,const static_world::Bounds& bounds)const{
        auto v=acquire();
        return v&&v->complete&&v->map==map&&v->bounds.covers(bounds)?v:Lease{};
    }
    // Drop only this requester's obsolete publication. Existing leases keep
    // the generation alive until the worker collects it on the next prepare.
    void retire(uint64_t generation){
        std::lock_guard lock(mutex_);
        if(published_&&published_->generation==generation)published_.reset();
    }
    bool drain();

private:
    Device& dev_;
    static_world::Budget budget_;
    uint64_t serial_=0;
    mutable std::mutex mutex_;
    Lease published_;
    std::list<std::shared_ptr<Page>> pages_;
    std::shared_ptr<Page> scratch_;
    VkDeviceAddress scratchAddress_=0;
    std::list<std::shared_ptr<Model>> cache_;
    std::list<Generation> generations_;
    Generation* pending_=nullptr;
    void collect();
    bool evict();
    const char* reserve(Slice&,Kind,Bytes,Bytes);
    const char* reserveIndex(Index&,bool);
    const char* reserveScratch(Bytes);
    const char* upload(const Slice&,uint8_t*&);
    const char* storeModel(Model&,const static_world::PackedModel&,static_world::PrepareTimes*);
    template<class Selection> std::string populate(Generation&,const static_world::Request<Selection>&);
};
}
#include "gpu_static_world_scene.inl"
#endif
