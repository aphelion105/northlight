// Real pack thread, CPU atlas writers and upload path. The fake device records which
// texels a copy would transfer, and allows a recording to be abandoned deterministically.
#define VK_USE_64_BIT_PTR_DEFINES 0
#include <vulkan/vulkan_core.h>
#include "frame_pacing.h"
#include "probe_gi_state.h"
#include <cassert>
#include <cstdio>
#include <set>
#include <system_error>

// Catch heap work on the recording thread after the driver's first copy.
static thread_local bool failAlloc=false;
void* operator new(std::size_t n){
    if(failAlloc)throw std::bad_alloc();
    if(void* p=std::malloc(n?n:1))return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept{std::free(p);}

namespace nlvk {enum class Family{Gi};}
namespace {
using GI=nlvk::ProbeGi;
std::atomic<uint64_t> presents{};
struct Device {
    GI probeGi;
    VkDevice handle{};
    std::vector<std::vector<uint8_t>> buffers;
    std::vector<std::vector<uint8_t>> mirror;
    unsigned regions=0;
    size_t bytes=0;
    std::set<VkBuffer> liveBuffers;
    std::set<VkEvent> liveEvents;
    VkEvent next=0,signaled=0;
    bool failEvent=false,denyAfterCopy=false;
    unsigned failImage=0;
    unsigned copies=0;
    float red=0,green=0;
    VkResult CreateEvent(VkDevice,const VkEventCreateInfo*,const VkAllocationCallbacks*,VkEvent* event){
        if(failEvent)return VK_ERROR_OUT_OF_HOST_MEMORY;
        *event=++next;
        liveEvents.insert(*event);
        return VK_SUCCESS;
    }
    VkResult GetEventStatus(VkDevice,VkEvent event){return event==signaled?VK_EVENT_SET:VK_EVENT_RESET;}
    void DestroyEvent(VkDevice,VkEvent event,const VkAllocationCallbacks*){assert(liveEvents.erase(event)==1);}
    void DestroyBuffer(VkDevice,VkBuffer buffer,const VkAllocationCallbacks*){assert(liveBuffers.erase(buffer)==1);}
    void DestroyImageView(VkDevice,VkImageView,const VkAllocationCallbacks*){}
    void DestroyImage(VkDevice,VkImage,const VkAllocationCallbacks*){}
    void FreeMemory(VkDevice,VkDeviceMemory,const VkAllocationCallbacks*){}
    void UnmapMemory(VkDevice,VkDeviceMemory){}
    void CmdSetEvent(VkCommandBuffer,VkEvent,VkPipelineStageFlags){}
    void CmdPipelineBarrier(VkCommandBuffer,VkPipelineStageFlags,VkPipelineStageFlags,VkDependencyFlags,
                            uint32_t,const VkMemoryBarrier*,uint32_t,const VkBufferMemoryBarrier*,
                            uint32_t,const VkImageMemoryBarrier*){}
    void CmdCopyBufferToImage(VkCommandBuffer,VkBuffer src,VkImage,VkImageLayout,uint32_t count,const VkBufferImageCopy* copiesIn){
        ++copies;
        if(denyAfterCopy)failAlloc=true;
        const auto& a=probeGi.atlas;
        if(src==a.channel[0].staging)std::memcpy(&red,a.channel[0].mapped,sizeof red);
        if(src==a.channel[1].staging)std::memcpy(&green,a.channel[1].mapped,sizeof green);
        if(mirror.empty())return;
        const unsigned stride=src==a.local.staging||src==a.detail.staging?8:16;
        const auto& source=buffers.at(src-1);
        auto& target=mirror.at(src-1);
        for(unsigned i=0;i<count;++i){
            const auto& copy=copiesIn[i];
            const auto& extent=copy.imageExtent;
            const size_t pitch=copy.bufferRowLength*stride,width=extent.width*stride;
            const size_t start=size_t(copy.imageOffset.y)*pitch+copy.imageOffset.x*stride;
            assert(copy.imageOffset.x>=0&&copy.imageOffset.y>=0&&copy.imageOffset.x+extent.width<=copy.bufferRowLength);
            assert(extent.width&&extent.height&&extent.depth==1&&copy.bufferOffset==start);
            for(unsigned row=0;row<extent.height;++row){
                const size_t offset=start+row*pitch;
                assert(offset+width<=target.size());
                std::memcpy(target.data()+offset,source.data()+offset,width);
            }
            ++regions;bytes+=width*extent.height;
        }
    }
};
bool probeGiImage(Device* dev,GI::Image& image,uint32_t width,uint32_t height,VkFormat format,uint32_t stride){
    if(dev->failImage&&!--dev->failImage)return false;
    image.width=width;image.height=height;image.format=format;
    dev->buffers.emplace_back(size_t(width)*height*stride);
    image.mapped=dev->buffers.back().data();
    image.staging=dev->buffers.size();
    dev->liveBuffers.insert(image.staging);
    return true;
}
struct HostStage {HostStage(Device*,VkCommandBuffer,const char*,nlvk::Family){}};
void logf(const char*,...){}
bool failLaunch=true;
std::thread probeGiPackThread(void (*run)(GI*),GI* gi){
    if(failLaunch)throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
    return std::thread(run,gi);
}

#include "probe_gi_upload.inl"

std::shared_ptr<GI::Snapshot> snapshot(const char* map,bool red){
    auto s=std::make_shared<GI::Snapshot>();
    s->map=map;
    s->atlas.resize(NorthlightGI::probeLayout().atlasSize());
    s->atlas[0].occupied=s->atlas[0].probe.valid=true;
    s->atlas[0].probe.sh[0]=red?GI::V{1,0,0}:GI::V{0,1,0};
    s->valid=1;
    return s;
}
}

// The GPU is often a few frames behind. Once the copy is on the queue every
// later frame may read the atlas, so the light must not drop out until the event signals.
static void drawsWhileCopyRuns(){
    Device dev;
    auto& atlas=dev.probeGi.atlas;
    auto& pack=dev.probeGi.pack;
    const auto writer=reinterpret_cast<VkCommandBuffer>(uintptr_t(1));
    const auto other=reinterpret_cast<VkCommandBuffer>(uintptr_t(2));
    const auto upload=[&](VkCommandBuffer cb,const auto& s,uint64_t serial){return probeGiUpload(&dev,cb,s,serial,1.f);};
    const auto finish=[&]{
        std::unique_lock<std::mutex> lock(pack.mutex);
        assert(pack.finished.wait_for(lock,std::chrono::seconds(5),[&]{return pack.done;}));
    };
    const auto submit=[&](VkCommandBuffer cb,bool oneQueue=true){atlas.onSubmit([cb](auto c){return c==cb;},oneQueue);};
    const auto a=snapshot("A",true),b=snapshot("B",false),newer=snapshot("A",false);
    assert(!upload(writer,a,1));
    finish();
    assert(upload(writer,a,1)&&atlas.publication.pending);
    assert(!upload(other,a,1));
    submit(other);
    assert(!upload(other,a,1));
    submit(writer);
    const auto copies=dev.copies;
    for(unsigned frame=0;frame<3;++frame)if(!upload(other,newer,2)){
        std::fprintf(stderr,"GI missing %u frames after its atlas was submitted\n",frame+1);
        std::exit(1);
    }
    assert(!pack.inFlight&&dev.copies==copies);   // the staging buffers are still being read
    assert(!upload(other,b,2));
    dev.signaled=dev.next;
    assert(upload(other,newer,2)&&pack.inFlight);
    finish();
    assert(upload(other,newer,2)&&atlas.publication.pending);
    assert(!upload(writer,newer,2));   // the new copy needs its own submission
    submit(other,false);
    assert(!upload(writer,newer,2));   // frames on several queues have no order
    dev.signaled=dev.next;
    assert(upload(writer,newer,2));
    probeGiFree(&dev);
}

int main(){
    assert(NorthlightGI::configureProbeLayout({2,2,4}));
    Device dev;
    auto& pack=dev.probeGi.pack;
    const auto first=reinterpret_cast<VkCommandBuffer>(uintptr_t(1));
    const auto second=reinterpret_cast<VkCommandBuffer>(uintptr_t(2));
    auto owner=first;
    float now=1.f;
    const auto upload=[&](const auto& s,uint64_t serial){return probeGiUpload(&dev,owner,s,serial,now);};
    const auto finish=[&]{
        std::unique_lock<std::mutex> lock(pack.mutex);
        assert(pack.inFlight);
        assert(pack.finished.wait_for(lock,std::chrono::seconds(5),[&]{return pack.done;}));
    };
    const auto a=snapshot("A",true),b=snapshot("B",false);
    try{assert(!upload(a,1));}
    catch(const std::system_error&){assert(false&&"pack launch failure escaped recording");}
    assert(!pack.inFlight&&!pack.queued&&!pack.job.snapshot&&dev.liveEvents.empty());
    failLaunch=false;
    drawsWhileCopyRuns();

    // Drop a complete pack on a map switch. Neither cascade of the returning
    // map may start its fade at the time, or from the colour, of that pack.
    const auto stale=snapshot("A",false);
    stale->coarse=std::make_shared<GI::Atlas>(stale->atlas);
    a->coarse=std::make_shared<GI::Atlas>(a->atlas);
    assert(!upload(stale,1));
    finish();
    assert(!upload(b,2)&&!dev.copies);
    now=2.f;
    assert(!upload(a,3));
    finish();
    assert(upload(a,3)&&dev.red==1&&dev.green==0); // Ordered read in the writer's recording.
    auto& atlas=dev.probeGi.atlas;
    for(unsigned level=0;level<GI::Layers;++level){
        const auto texel=[&](const GI::Image& image,unsigned component){
            float value=0;
            const size_t base=size_t(level)*image.width*(image.height/GI::Layers)*16;
            std::memcpy(&value,image.mapped+base+component*sizeof(float),sizeof value);
            return value;
        };
        const auto& mirror=level?atlas.coarseBlend:atlas.blend;
        const auto red=texel(atlas.previous,0),born=texel(atlas.channel[4],3);
        if(red!=1||born!=now||mirror.start(0)!=NorthlightProbeBlend::None)
            std::fprintf(stderr,"Discarded pack leaked to layer %u: previous R %g, activation %g, blend start %g\n",level,red,born,mirror.start(0));
        assert(red==1&&born==now&&mirror.start(0)==NorthlightProbeBlend::None);
    }
    dev.signaled=dev.next;
    assert(upload(a,3));
    owner=second;
    assert(!upload(b,2)); // The first B pack is queued. A must never be exposed as B.
    finish();
    assert(upload(b,2)&&dev.red==0&&dev.green==1);
    assert(!upload(a,3)); // Transfer not signaled.
    assert(!upload(b,2)); // A separate recording cannot rely on its predecessor executing.
    dev.signaled=dev.next;
    assert(upload(b,2));
    dev.failEvent=true;
    assert(!upload(a,3));
    assert(upload(b,3)); // Same-map last good result survives event allocation failure.
    dev.failEvent=false;
    assert(!upload(a,3));
    finish();
    assert(!upload(b,4)); // Drop an obsolete pack after a second switch.
    assert(!upload(b,4));
    finish();
    assert(upload(b,4)&&dev.red==0&&dev.green==1);
    dev.signaled=dev.next;
    const auto unchanged=snapshot("B",false);
    unchanged->delta.baseSerial=4;
    const auto before=dev.copies;
    assert(upload(unchanged,5));
    finish();
    assert(upload(unchanged,5)&&dev.copies==before); // Confirmed same-map delta.

    // Abandon an A transfer, then ask for an empty delta against it. Even if the
    // retired event fires later, only the replacement's own event can authorize reuse.
    assert(!upload(a,6));
    finish();
    assert(upload(a,6)&&dev.red==1&&dev.green==0);
    const auto abandoned=dev.next;
    const auto oldBuffer=dev.probeGi.atlas.channel[0].staging;
    const auto retry=snapshot("A",true);
    retry->delta.baseSerial=6;
    presents=300;
    assert(!upload(retry,7)&&!pack.inFlight);
    presents=301;
    dev.failImage=2;
    assert(!upload(retry,7)&&!pack.inFlight);
    assert(dev.liveBuffers.count(oldBuffer)&&dev.liveEvents.count(abandoned));
    dev.signaled=0;
    const auto copies=dev.copies;
    assert(!upload(retry,7));
    finish();
    assert(upload(retry,7)&&dev.copies==copies+GI::Channels+2);
    assert(dev.probeGi.atlas.channel[0].staging!=oldBuffer);
    assert(!upload(retry,7));
    const auto allocated=dev.buffers.size();
    presents=602;
    assert(!upload(retry,7)&&!pack.inFlight&&dev.buffers.size()==allocated);
    // The first set finally completed. Its storage is safe to reuse, but the
    // old serial is not a valid delta base for the replacement recording.
    dev.signaled=abandoned;
    const auto full=dev.copies;
    assert(!upload(retry,7)&&pack.inFlight&&dev.buffers.size()==allocated);
    finish();
    assert(upload(retry,7)&&dev.copies==full+GI::Channels+2);
    assert(dev.probeGi.atlas.channel[0].staging==oldBuffer);
    assert(!upload(retry,7));
    dev.signaled=dev.next;
    assert(upload(retry,7));
    owner=first;
    const auto longMap=snapshot("A map name too long for the small string buffer",false);
    assert(!upload(longMap,8));
    finish();
    dev.denyAfterCopy=true;
    bool accepted=false;
    try{accepted=upload(longMap,8);}catch(const std::bad_alloc&){}
    failAlloc=false;dev.denyAfterCopy=false;
    assert(accepted&&atlas.publication.pending&&atlas.publication.matches(longMap->map));
    // The retired recording was reset. It is safe to reuse its storage after
    // a timeout, without ever treating its contents as a delta base.
    assert(atlas.writer==first&&atlas.retired->writer==second);
    atlas.forgetRecordings(1,&second);
    assert(!upload(a,9)&&!pack.inFlight);
    presents+=301;
    owner=second;
    assert(!upload(a,9)&&pack.inFlight);
    finish();
    assert(upload(a,9)&&dev.red==1&&dev.green==0&&dev.buffers.size()==allocated);
    atlas.forgetRecordings(1,&first);
    assert(!upload(b,10)&&!pack.inFlight);
    atlas.forgetRecordings(1,&second);
    assert(!upload(b,10)&&pack.inFlight); // Active reset needs no timeout.
    finish();
    assert(upload(b,10)&&dev.red==0&&dev.green==1);
    dev.signaled=dev.next;
    atlas.forgetRecordings(1,&second);
    assert(upload(b,10)&&!pack.inFlight); // Completion survived a later reset.
    // Do not reserve detail storage without data. A transient failure
    // must allow the unchanged window to arrive later, independently.
    assert(!atlas.detailAvailable&&!atlas.detail.staging);
    using namespace NorthlightGI;
    const auto detailed=snapshot("B",false);
    auto volume=std::make_shared<DetailProbeVolume>(ProbeGridKey{4,5,6},1,ProbeGridKey{});
    volume->pixels.front()[1]=87;
    detailed->detail=volume;
    detailed->delta.baseSerial=10;
    dev.failImage=1;
    const auto beforeDetail=dev.copies;
    assert(upload(detailed,11)&&pack.inFlight);
    finish();
    assert(upload(detailed,11)&&!atlas.detailReady&&!atlas.detailAvailable&&!dev.failImage);
    assert(upload(detailed,11)&&!pack.inFlight&&dev.copies==beforeDetail);
    presents+=30;
    dev.failEvent=true;
    assert(upload(detailed,11)&&atlas.detailAvailable&&!pack.inFlight);
    dev.failEvent=false;
    assert(upload(detailed,11)&&pack.inFlight);
    finish();
    assert(upload(detailed,11)&&atlas.detailReady&&dev.copies==beforeDetail+1);
    assert(atlas.detailWindow==volume->window(now)&&!std::memcmp(atlas.detail.mapped,volume->pixels.data(),DetailProbeVolume::Bytes));
    dev.signaled=dev.next;
    assert(upload(detailed,11)&&!pack.inFlight);

    // An isolated visibility change must reach the texture even without a
    // coarse bank. Both insertion and removal leave the radiance untouched.
    const auto visible=std::make_shared<GI::Snapshot>(*detailed);
    auto tile=std::make_shared<ProbeLocalVisibility>();
    tile->planes[0][0]=0x3c00;
    visible->atlas[0].probe.localVisibility=tile;
    const auto visibility=[&](const auto& from,const auto& to,uint64_t serial,uint16_t expected){
        to->delta.compare(serial-1,from->map,from->atlas,nullptr,to->map,to->atlas,nullptr);
        assert(to->delta.empty()&&to->delta.sparseVisibility(to->atlas.size()));
        const auto before=dev.copies;
        assert(upload(to,serial)&&pack.inFlight);
        finish();
        assert(upload(to,serial)&&dev.copies==before+1);
        ProbeLocalVisibility::Texel first{};
        std::memcpy(first.data(),atlas.local.mapped,sizeof first);
        assert(first[0]==expected);
        dev.signaled=dev.next;
        assert(upload(to,serial)&&!pack.inFlight);
    };
    visibility(detailed,visible,12,0x3c00);
    const auto removed=std::make_shared<GI::Snapshot>(*detailed);
    visibility(visible,removed,13,0);
    // Apply the actual image copies to independent storage, including all
    // six moment planes, the three history planes and the visibility tiles.
    dev.mirror=dev.buffers;
    const auto scattered=std::make_shared<GI::Snapshot>(*removed);
    const auto last=unsigned(scattered->atlas.size()-1);
    for(unsigned i:{1u,2u,last}){
        auto& e=scattered->atlas[i];
        e.occupied=e.probe.valid=true;
        e.probe.sh[0]=GI::V{float(i),2,3};
        e.probe.localVisibility=tile;
    }
    const auto transfer=[&](const auto& from,const auto& to,uint64_t serial){
        to->delta.compare(serial-1,from->map,from->atlas,from->coarse.get(),to->map,to->atlas,to->coarse.get());
        dev.bytes=dev.regions=0;
        const auto copies=dev.copies;
        assert(upload(to,serial)&&pack.inFlight);
        finish();
        dev.denyAfterCopy=true;
        assert(upload(to,serial));
        failAlloc=false;dev.denyAfterCopy=false;
        const bool full=!to->delta.matches(serial-1);
        assert(dev.copies==copies+GI::Channels+2+full&&dev.mirror==dev.buffers);
        dev.signaled=dev.next;
        assert(upload(to,serial)&&!pack.inFlight);
    };
    transfer(removed,scattered,14);
    std::fprintf(stderr,"Three probes, %u regions, %zu bytes\n",dev.regions,dev.bytes);
    constexpr size_t tileBytes=ProbeLocalVisibility::Side*ProbeLocalVisibility::Side*8;
    assert(dev.bytes==3*(13*16+tileBytes)&&dev.regions==2*(13+1));
    // More than 16 separate moment rows must still update every changed texel.
    const auto spread=std::make_shared<GI::Snapshot>(*scattered);
    for(unsigned i=0;i<16;++i)spread->atlas[4*i]=scattered->atlas[2];
    transfer(scattered,spread,15);
    assert(dev.regions<=16*(GI::Channels+2));
    const auto coarse=std::make_shared<GI::Snapshot>(*spread);
    coarse->coarse=std::make_shared<GI::Atlas>(coarse->atlas.size());
    transfer(spread,coarse,16);
    assert(!coarse->delta.matches(15)&&dev.regions==GI::Channels+3);
    const auto both=std::make_shared<GI::Snapshot>(*coarse);
    auto other=std::make_shared<GI::Atlas>(*coarse->coarse);
    (*other)[last]=spread->atlas[1];
    both->coarse=other;
    both->atlas[0]={};
    transfer(coarse,both,17);
    assert(dev.bytes==2*(13*16+tileBytes)&&dev.regions==2*(13+1));
    probeGiFree(&dev);
    assert(dev.liveBuffers.empty()&&dev.liveEvents.empty());
    std::puts("PASS asynchronous Vulkan probe atlas publication");
}
