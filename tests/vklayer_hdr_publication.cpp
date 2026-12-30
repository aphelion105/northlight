// Real WSI publication and exposure ownership. The fake driver records the
// conversion dependency chain and returns independent outcomes for each image.
#define VK_USE_64_BIT_PTR_DEFINES 0
#include <vulkan/vulkan_core.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <set>
#include <list>
#include <memory>
#include <mutex>
#include <new>
#include <unordered_map>
#include <unordered_set>
#include <vector>

constexpr uint64_t Ms=1000000;
static uint64_t fakeNs=Ms;
#include "hdr_pacing_clock.inc"

// Arm only around hdrWsiPresent, after the batch result storage is ready.
// The fake driver does no allocation while the conversion chain is running.
static unsigned failAllocation=0;
void* operator new(std::size_t bytes){
    if(failAllocation&&!--failAllocation)throw std::bad_alloc();
    if(void* p=std::malloc(bytes?bytes:1))return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept{std::free(p);}

namespace {
using ULONGLONG=uint64_t;
using HWND=void*;
struct Device;
nlvk::FramePacing framePacing;
struct HostTarget {};
struct HostFrame {};
namespace NorthlightPerformance {struct EffectDetails {};}
namespace NorthlightHdrPipeline {
constexpr float ReferenceGrey=.18f;
struct CameraHistory {unsigned marker=0;};
}
#include "hdr_publication_state.inc"

constexpr VkSwapchainKHR Old=11,Current=22,Other=33;
constexpr VkSemaphore Available=5;
constexpr auto Outdated=VK_ERROR_OUT_OF_DATE_KHR;
enum class Writes {All,OldOnly,None};
struct Device {
    VkDevice handle{};
    OverlayDevice* overlay=nullptr;
    OverlayDrawFn panelDraw;
    unsigned panelMs=0,fenceMs=0,recordMs=0,submitMs=0,driverMs=0,orderMs=0;
    VkResult WaitForFences(VkDevice,uint32_t,const VkFence*,VkBool32,uint64_t){fakeNs+=fenceMs*Ms;return VK_SUCCESS;}
    VkResult ResetCommandBuffer(VkCommandBuffer,VkCommandBufferResetFlags){return VK_SUCCESS;}
    VkResult BeginCommandBuffer(VkCommandBuffer,const VkCommandBufferBeginInfo*){return VK_SUCCESS;}
    VkResult EndCommandBuffer(VkCommandBuffer){return VK_SUCCESS;}
    void CmdEndRenderPass(VkCommandBuffer){}
    std::mutex presentationLock;
    HdrWsiState hdrWsi;
    StockHdrState hdrWorld;
    VkSwapchainKHR failRecord=0,failSubmit=0;
    VkSemaphore wait=Available;
    VkResult oldResult=VK_SUCCESS,currentResult=VK_SUCCESS,aggregate=VK_SUCCESS;
    Writes writes=Writes::All;
    bool replace=false;
    unsigned presents=0,consumed=0,captures=0,records=0,submits=0;
    unsigned failWaitAllocation=0;
    bool escaped=false;
    std::unordered_map<VkSwapchainKHR,VkResult> shown;
    const VkPresentInfoKHR* original=nullptr;

    Device(){
        hdrWsi.hasProxies=true;
        hdrWsi.current=Current;hdrWsi.generation=Current;
        hdrWsi.timeline=7;
        for(auto chain:{Old,Current}){
            auto& swap=hdrWsi.swaps[chain];
            swap=std::make_unique<HdrWsiSwap>();
            swap->generation=chain;
            swap->images.emplace_back();
            swap->images[0].done=chain;
        }
        hdrWorld.used=true;
        hdrWorld.sizes.emplace_back();
        hdrWorld.submitted.images=&hdrWorld.sizes.front();
        hdrWorld.submitted.camera.marker=2;
        hdrWorld.submitted.generation=Current;
        hdrWorld.previous.marker=1;
        hdrWorld.updated=100;hdrWorld.exposureGeneration=Current;
    }
    VkResult ResetFences(VkDevice,uint32_t,const VkFence*){return VK_SUCCESS;}
    void verifyWaits(uint32_t count,const VkSemaphore* waits)const{
        if(wait!=Available){assert(count==1&&waits[0]==wait);return;}
        assert(count==original->waitSemaphoreCount);
        for(uint32_t i=0;i<count;++i)assert(waits[i]==original->pWaitSemaphores[i]);
    }
    VkResult QueueSubmit(VkQueue,uint32_t n,const VkSubmitInfo* submit,VkFence){
        assert(n==1);++submits;
        if(!submit->commandBufferCount&&submit->pNext){
            fakeNs+=orderMs*Ms;
            return VK_SUCCESS;
        }
        fakeNs+=submitMs*Ms;
        verifyWaits(submit->waitSemaphoreCount,submit->pWaitSemaphores);
        for(uint32_t i=0;i<submit->waitSemaphoreCount;++i)
            assert(submit->pWaitDstStageMask[i]==VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        if(!submit->commandBufferCount){
            assert(!submit->signalSemaphoreCount);
            ++consumed;
            return VK_SUCCESS;
        }
        const auto signal=submit->pSignalSemaphores[0];
        if(signal==failSubmit)return VK_ERROR_OUT_OF_DEVICE_MEMORY;
        wait=signal;
        return VK_SUCCESS;
    }
    VkResult QueuePresentKHR(VkQueue,const VkPresentInfoKHR* info){
        fakeNs+=driverMs*Ms;
        ++presents;
        assert(info->pNext==original->pNext&&info->swapchainCount==original->swapchainCount);
        verifyWaits(info->waitSemaphoreCount,info->pWaitSemaphores);
        for(unsigned i=0;i<info->swapchainCount;++i){
            const auto chain=info->pSwapchains[i];
            assert(chain==original->pSwapchains[i]&&info->pImageIndices[i]==original->pImageIndices[i]);
            if(!info->pResults||writes==Writes::None||(writes==Writes::OldOnly&&chain!=Old))continue;
            info->pResults[i]=chain==Old?oldResult:chain==Current?currentResult:VK_SUCCESS;
        }
        if(replace){
            // Swapchain state can change while the driver owns the call.
            std::lock_guard<std::mutex> guard(presentationLock);
            hdrWsi.current=Other;
            ++hdrWsi.generation;
        }
        return aggregate;
    }
    VkResult present(std::initializer_list<VkSwapchainKHR> chains,VkResult* results=nullptr,uint32_t waitCount=1);
};
void logf(const char*,...){}
void overlayDisable(Device*,const char*,VkResult){assert(false);}
void overlayFreeBuffer(Device*,OverlayBuffer&){assert(false);}
bool overlayDeviceReady(Device*){return false;}
bool overlayTargetBuild(Device*,OverlayTarget&,const std::vector<VkImage>&){return false;}
bool hdrWsiProxy(Device*,VkSwapchainKHR){return true;}
VkResult GetSwapchainImagesKHR(VkDevice,VkSwapchainKHR,uint32_t*,VkImage*){return VK_ERROR_INITIALIZATION_FAILED;}
bool hdrWsiGraphicsQueue(Device*,VkQueue){return true;}
VkResult hdrWsiRecord(Device* dev,HdrWsiImage&,float,uint64_t generation,nlvk::PresentTiming&,const HdrCalibrationBatch*){
    fakeNs+=dev->recordMs*Ms;
    ++dev->records;
    auto& hdr=dev->hdrWorld;
    std::lock_guard<std::mutex> guard(hdr.lock);
    if(generation==dev->hdrWsi.generation.load()){
        hdr.pending=0;
        if(hdr.submitted.images&&hdr.submitted.generation==generation){
            ++dev->captures;
            hdr.pending=200;
        }
    }
    return generation==dev->failRecord?VK_ERROR_INITIALIZATION_FAILED:VK_SUCCESS;
}
#include "hdr_publication_paths.inc"

VkResult dispatch(Device* dev,VkQueue queue,const VkPresentInfoKHR* batch,const OverlayDrawFn& panelDraw){
#include "hdr_dispatch.inc"
}

VkResult Device::present(std::initializer_list<VkSwapchainKHR> chains,VkResult* results,uint32_t waitCount){
    uint32_t indices[5]{};
    const VkSemaphore incoming[]={Available,6,8,9,10,12,13};
    assert(chains.size()<=std::size(indices)&&waitCount<=std::size(incoming));
    wait=Available;
    VkPresentIdKHR ids{VK_STRUCTURE_TYPE_PRESENT_ID_KHR};
    VkPresentInfoKHR info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,&ids,waitCount,waitCount?incoming:nullptr,
                          uint32_t(chains.size()),chains.begin(),indices,results};
    original=&info;
    shown.clear();
    const auto status=presentBatch(info,[&](const VkPresentInfoKHR* batch){
        failAllocation=failWaitAllocation;
        VkResult result;
        try{result=dispatch(this,VK_NULL_HANDLE,batch,panelDraw);}
        catch(const std::bad_alloc&){escaped=true;result=VK_ERROR_OUT_OF_HOST_MEMORY;}
        failAllocation=0;
        return result;
    },[&](VkSwapchainKHR chain,VkResult result){
        assert(shown.emplace(chain,result).second);
    });
    original=nullptr;
    assert(!hdrWsi.busy&&info.pResults==results&&info.pWaitSemaphores==(waitCount?incoming:nullptr));
    return status;
}
bool presentTimings(){
    Device dev;
    OverlayDevice overlay;
    dev.overlay=&overlay;
    auto& swap=overlay.swaps[Current];
    swap=std::make_unique<OverlaySwap>();
    overlay.queueFamily[VK_NULL_HANDLE]=0;
    swap->built=true;
    swap->target.slots.resize(1);
    dev.panelDraw=[&](HWND,uint32_t,uint32_t){fakeNs+=dev.panelMs*Ms;};
    framePacing.pause();
    framePacing.present(fakeNs,1,-1);
    framePacing.present(fakeNs+=10*Ms,2,-1);
    unsigned long long frame=2;
    const auto sample=[&](VkResult status,const char* total,const char* parts){
        const auto start=fakeNs;
        assert(dev.present({Current})==status);
        assert(fakeNs-start<=100*Ms);
        fakeNs=start+100*Ms;
        auto spike=framePacing.present(fakeNs,++frame,-1).spike;
        if(spike.find(total)==std::string::npos||spike.find(parts)==std::string::npos||
           spike.find("[overlap]")!=std::string::npos){
            std::fprintf(stderr,"Unexpected WSI timing: %s\n",spike.c_str());
            return false;
        }
        return true;
    };
    NorthlightDiagnostics::configure(true);
    dev.panelMs=11;
    dev.fenceMs=7;swap->target.slots.front().submitted=true;
    dev.recordMs=17;dev.submitMs=5;dev.driverMs=19;
    dev.hdrWsi.lastUse=1;dev.hdrWsi.lastQueue=reinterpret_cast<VkQueue>(&dev);dev.orderMs=3;
    bool ok=sample(VK_SUCCESS,"call 62.00 ms","present stages: panel 11.00 order 3.00 fences 7.00 HDR record 17.00 submit 5.00 driver 19.00 other 0.00");
    dev.panelMs=0;
    dev.failRecord=Current;
    ok&=sample(Outdated,"call 22.00 ms","present stages: panel 0.00 order 0.00 fences 0.00 HDR record 17.00 submit 5.00 driver 0.00 other 0.00");
    dev.hdrWsi.hasProxies=false;
    dev.panelDraw={};
    ok&=sample(VK_SUCCESS,"call 19.00 ms","present stages: panel 0.00 order 0.00 fences 0.00 HDR record 0.00 submit 0.00 driver 19.00 other 0.00");
    NorthlightDiagnostics::configure(false);
    ok&=sample(VK_SUCCESS,"call 0.00 ms","present stages: panel 0.00 order 0.00 fences 0.00 HDR record 0.00 submit 0.00 driver 0.00 other 0.00");
    NorthlightDiagnostics::configure(true);
    // A concurrent present sees neither half of a call still in progress.
    // The following present consumes both halves and their inclusive total.
    {
        nlvk::PresentTiming spanning(framePacing);
        spanning.next(nlvk::PresentTiming::Panel);
        fakeNs+=100*Ms;
        spanning.next(nlvk::PresentTiming::Driver);
        const auto spike=framePacing.present(fakeNs,++frame,-1).spike;
        ok&=spike.find("call 0.00 ms")!=std::string::npos&&spike.find("[spans present]")!=std::string::npos&&
            spike.find("present stages: panel 0.00")!=std::string::npos;
        fakeNs+=100*Ms;
    }
    const auto returned=framePacing.present(fakeNs,++frame,-1).spike;
    ok&=returned.find("call 200.00 ms")!=std::string::npos&&returned.find("panel 100.00")!=std::string::npos&&
        returned.find("driver 100.00 other 0.00")!=std::string::npos;
    framePacing.pause();
    framePacing.present(fakeNs,++frame,-1);
    std::string summary;
    for(unsigned i=0;i<nlvk::FramePacing::SummaryFrames;++i){
        assert(dev.present({Current})==VK_SUCCESS);
        summary=framePacing.present(fakeNs,++frame,-1).summary;
    }
    ok&=summary.find("call 19.000")!=std::string::npos&&summary.find("driver 19.000 other 0.000")!=std::string::npos;
    return ok;
}
bool ended(const Device& dev,bool advanced){
    const auto& hdr=dev.hdrWorld;
    return !hdr.pending&&!hdr.submitted.images&&!hdr.submitted.generation&&hdr.index==unsigned(advanced)&&
           hdr.updated==(advanced?200u:0u)&&hdr.previous.marker==(advanced?2u:1u);
}
bool aborted(bool oldFirst,bool submit,bool failCurrent){
    Device dev;
    (submit?dev.failSubmit:dev.failRecord)=failCurrent?Current:Old;
    VkResult results[2]={VK_SUCCESS,VK_SUCCESS};
    const auto status=oldFirst?dev.present({Old,Current},results):dev.present({Current,Old},results);
    assert(status==Outdated&&results[0]==Outdated&&results[1]==Outdated&&!dev.presents&&dev.consumed==1&&dev.shown.empty());
    const bool discarded=ended(dev,false);
    const auto before=dev.captures;
    dev.failRecord=dev.failSubmit=0;
    assert(dev.present({Current})==VK_SUCCESS);
    // No new world submission. This present must not consume the failed batch's image.
    return discarded&&dev.captures==before&&ended(dev,false);
}
bool mixed(bool oldFirst,bool output,bool success,VkResult ready){
    Device dev;
    dev.aggregate=Outdated;
    dev.oldResult=success?Outdated:ready;
    dev.currentResult=success?ready:Outdated;
    VkResult results[3]={VK_NOT_READY,VK_NOT_READY,VK_NOT_READY};
    auto* out=output?results:nullptr;
    const auto status=oldFirst?dev.present({Old,Other,Current},out):dev.present({Current,Other,Old},out);
    assert(status==Outdated&&dev.presents==1&&!dev.consumed&&dev.captures==1);
    assert(dev.shown.size()==2&&dev.shown.at(Other)==VK_SUCCESS&&dev.shown.at(success?Current:Old)==ready);
    if(output)assert(results[oldFirst?0:2]==dev.oldResult&&results[1]==VK_SUCCESS&&results[oldFirst?2:0]==dev.currentResult);
    return ended(dev,success);
}
bool controls(){
    Device old;
    old.failRecord=Old;
    assert(old.present({Old,Other})==Outdated);
    assert(old.hdrWorld.submitted.images&&old.hdrWorld.updated==100&&!old.captures);
    old.failRecord=0;
    assert(old.present({Old})==VK_SUCCESS&&old.hdrWorld.submitted.images);
    assert(old.present({Current})==VK_SUCCESS&&ended(old,true)&&old.captures==1);
    assert(old.present({Current})==VK_SUCCESS&&old.hdrWorld.index==1&&old.captures==1);
    Device replaced;
    replaced.replace=true;
    assert(replaced.present({Current,Old})==VK_SUCCESS);
    if(replaced.hdrWorld.index||replaced.hdrWorld.updated!=100||replaced.hdrWorld.previous.marker!=1)return false;
    for(auto writes:{Writes::None,Writes::OldOnly})for(bool output:{true,false}){
        Device dev;
        dev.writes=writes;
        dev.aggregate=writes==Writes::None?VK_ERROR_DEVICE_LOST:Outdated;
        VkResult stale[2]={VK_SUCCESS,VK_SUBOPTIMAL_KHR};
        assert(dev.present({Old,Current},output?stale:nullptr)==dev.aggregate);
        assert(!dev.shown.count(Current));
        if(output)assert(stale[1]==dev.aggregate);
        if(!ended(dev,false))return false;
    }
    return true;
}
bool waitStorage(){
    constexpr auto oom=VK_ERROR_OUT_OF_HOST_MEMORY;
    bool safe=true;
    // Five entries force private result storage. After the first conversion
    // every remaining conversion waits on exactly one completion semaphore.
    for(unsigned count:{0u,1u,4u,7u})for(bool output:{true,false}){
        Device dev;
        dev.aggregate=dev.oldResult=Outdated;dev.currentResult=VK_SUBOPTIMAL_KHR;
        dev.failWaitAllocation=count<=4?1:2;
        VkResult results[5]{};
        const auto status=dev.present({Old,Other,44,55,Current},output?results:nullptr,count);
        if(dev.escaped||status!=Outdated||dev.submits!=2||dev.presents!=1){
            std::fprintf(stderr,"Wait count=%u exception=%d submits=%u presents=%u\n",count,dev.escaped,dev.submits,dev.presents);
            safe=false;continue;
        }
        assert(ended(dev,true)&&dev.shown.size()==4&&dev.shown.at(Current)==VK_SUBOPTIMAL_KHR);
        if(output)assert(results[0]==Outdated&&results[1]==VK_SUCCESS&&results[4]==VK_SUBOPTIMAL_KHR);
    }
    for(bool current:{true,false}){
        Device dev;
        dev.failWaitAllocation=1;
        VkResult results[2]{};
        const auto status=dev.present({Old,current?Current:Other},results,7);
        assert(!dev.records&&!dev.submits&&!dev.presents&&!dev.consumed&&!dev.hdrWsi.failed&&dev.shown.empty());
        const bool kept=dev.hdrWorld.submitted.images&&dev.hdrWorld.updated==100;
        if(dev.escaped||status!=oom||results[0]!=oom||results[1]!=oom||!(current?ended(dev,false):kept)){
            std::fprintf(stderr,"Initial wait OOM current=%d exception=%d capture retained=%d\n",current,dev.escaped,kept);
            safe=false;continue;
        }
        dev.failWaitAllocation=0;
        assert(dev.present({Current})==VK_SUCCESS&&ended(dev,!current));
    }
    // Unrelated swapchains must not need HDR wait storage.
    for(bool active:{false,true}){
        Device dev;
        dev.hdrWsi.hasProxies=active;
        dev.failWaitAllocation=1;
        assert(dev.present({active?Other:Current},nullptr,7)==VK_SUCCESS);
        assert(!dev.escaped&&!dev.records&&!dev.submits&&dev.presents==1&&dev.hdrWorld.submitted.images);
    }
    return safe;
}
}
int main(){
    bool early=true,remaining=true,withResults=true,withoutResults=true;
    for(bool submit:{false,true}){
        early&=aborted(true,submit,false);
        remaining&=aborted(false,submit,false);
        for(bool oldFirst:{true,false})remaining&=aborted(oldFirst,submit,true);
    }
    for(bool oldFirst:{true,false})for(bool success:{true,false})for(auto ready:{VK_SUCCESS,VK_SUBOPTIMAL_KHR}){
        withResults&=mixed(oldFirst,true,success,ready);
        withoutResults&=mixed(oldFirst,false,success,ready);
    }
    const bool isolated=controls();
    std::printf("HDR publication early abort=%d remaining aborts=%d caller results=%d private results=%d controls=%d\n",
                early,remaining,withResults,withoutResults,isolated);
    return waitStorage()&&early&&remaining&&withResults&&withoutResults&&isolated&&presentTimings()?0:1;
}
