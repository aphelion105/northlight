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
#include <list>
#include <memory>
#include <mutex>
#include <new>
#include <unordered_map>
#include <unordered_set>
#include <vector>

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
bool hdrWsiGraphicsQueue(Device*,VkQueue){return true;}
VkResult hdrWsiRecord(Device* dev,HdrWsiImage&,float,uint64_t generation){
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
        try{result=hdrWsiPresent(this,VK_NULL_HANDLE,batch);}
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
    return waitStorage()&&early&&remaining&&withResults&&withoutResults&&isolated?0:1;
}
