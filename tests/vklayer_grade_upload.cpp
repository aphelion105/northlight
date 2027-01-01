// Record the actual Vulkan grade path. Recording alone must never validate an image.
#define VK_USE_64_BIT_PTR_DEFINES 0
#include <vulkan/vulkan_core.h>
#include "grade_lut_binding.h"
#include "screen_neutral.h"
#include <mutex>
#include <cassert>
#include <cstring>
#include <optional>
#include "grade_upload_state.inc"

namespace nlvk {enum class Family {Sky};}
struct Device {
    VkDevice handle{};
    struct {struct {bool multipleQueues=false;} temporal;} host;
    HostTarget images[NorthlightScreenNeutral::Count]{};
    unsigned clears=0,lookups=0;
    struct {unsigned uploads=0;} appearance;
    unsigned creates=0,destroys=0,copies=0,barriers=0,checks=0,stages=0;
    bool failCreate=false,failReset=false;
    std::array<bool,16> signaled{};
    std::vector<VkEvent> recorded;
    VkResult CreateEvent(VkDevice,const VkEventCreateInfo*,const void*,VkEvent* event){
        if(failCreate){*event=99;return VK_ERROR_OUT_OF_DEVICE_MEMORY;}
        *event=++creates;
        return VK_SUCCESS;
    }
    void DestroyEvent(VkDevice,VkEvent event,const void*){assert(event&&event<=creates);++destroys;}
    VkResult GetEventStatus(VkDevice,VkEvent event){
        ++checks;
        return signaled.at(event)?VK_EVENT_SET:VK_EVENT_RESET;
    }
    VkResult ResetEvent(VkDevice,VkEvent event){
        if(failReset)return VK_ERROR_DEVICE_LOST;
        signaled.at(event)=false;
        return VK_SUCCESS;
    }
    void CmdSetEvent(VkCommandBuffer,VkEvent event,VkPipelineStageFlags stage){
        assert(event&&event<=creates&&stage==VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        recorded.push_back(event);
    }
    void submit(){
        for(auto event:recorded)signaled.at(event)=true;
        recorded.clear();
    }
    void CmdPipelineBarrier(VkCommandBuffer,VkPipelineStageFlags,VkPipelineStageFlags,VkDependencyFlags,
                            unsigned,const void*,unsigned,const void*,unsigned n,const VkImageMemoryBarrier* image){
        assert(n==1);
        assert(image->newLayout==((barriers%2)?VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL));
        ++barriers;
    }
    void CmdCopyBufferToImage(VkCommandBuffer,VkBuffer,VkImage image,VkImageLayout layout,unsigned n,const VkBufferImageCopy* copy){
        assert(layout==VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL&&n==1);
        assert(copy->bufferOffset==(image-1)*AppearanceLutBytes);
        assert(copy->imageExtent.width==32&&copy->imageExtent.height==32&&copy->imageExtent.depth==32);
        ++copies;
    }
    void CmdClearColorImage(VkCommandBuffer,VkImage image,VkImageLayout layout,const VkClearColorValue* color,
                            unsigned count,const VkImageSubresourceRange* range){
        assert(layout==VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL&&count==1&&range->levelCount==1&&range->layerCount==1);
        assert(image>=1&&image<=3);
        for(unsigned i=0;i<4;++i)assert(color->float32[i]==float(image==2||(image==3&&i==3)));
        ++clears;
    }
    void UnmapMemory(VkDevice,VkDeviceMemory){}
    void DestroyBuffer(VkDevice,VkBuffer,const void*){}
    void FreeMemory(VkDevice,VkDeviceMemory,const void*){}
};
struct HostPass {HostTexture textures[4]{};};
struct HostStage {HostStage(Device* dev,VkCommandBuffer,const char*,nlvk::Family){++dev->stages;}};
void hostFreeImage(Device*,HostTarget&){}
std::mutex hostLock;
const HostTarget* hostTarget(Device* dev,HostFrame&,const char* name,uint32_t w,uint32_t h,VkFormat format,VkImageUsageFlags flags){
    assert(w==1&&h==1&&format==VK_FORMAT_R8G8B8A8_UNORM&&flags==VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    unsigned i=!std::strcmp(name,"world lighting zero")?0:!std::strcmp(name,"world lighting white")?1:2;
    auto& image=dev->images[i];
    ++dev->lookups;
    image.image=i+1;
    return &image;
}
#include "grade_upload_code.inc"

static void lightingTexels(){
    using namespace NorthlightScreenNeutral;
    static_assert(texels[Zero].argb()==0&&texels[White].argb()==0xffffffff&&texels[Ambient].argb()==0xff000000);
    Device d;
    HostFrame frame;
    const auto cb=reinterpret_cast<VkCommandBuffer>(uintptr_t(1));
    frame.world.key.owner=cb;
    const auto use=[&]{
        for(auto kind:{Zero,White,Ambient})
            assert(worldLightingTexel(&d,cb,frame,kind)==&d.images[kind]);
    };
    use();
    d.recorded.clear();
    use();
    assert(d.clears==6&&d.creates==3);
    d.submit();
    use();
    const auto checks=d.checks;
    for(unsigned i=0;i<100;++i)use();
    assert(d.clears==6&&d.checks==checks&&d.barriers==12&&d.lookups==3);
    assert(!worldLightingTexel(&d,reinterpret_cast<VkCommandBuffer>(uintptr_t(2)),frame,Zero));
    for(auto& slot:frame.neutral)slot.completion.destroy(&d);
    frame.world.key.owner={};
    use();
    frame.world.key.owner=cb;
    d.host.temporal.multipleQueues=true;
    use();
    d.host.temporal.multipleQueues=false;
    d.failCreate=true;
    use();use();
    assert(d.creates==d.destroys&&d.recorded.empty()&&d.clears==18&&d.barriers==36);
}

int main(){
    lightingTexels();
    using namespace NorthlightGradeLut;
    static_assert(AppearanceLutBytes==262144);
    Device device;
    auto grades=std::make_shared<Result>();
    StockAppearanceLook look{grades};
    auto set=[&](unsigned i,unsigned key){
        auto volume=std::make_shared<Volume>();
        volume->key.strength=uint16_t(key);
        volume->rgba.assign(VolumeWords,uint16_t(key+1));
        grades->volumes[i]=volume;
    };
    set(0,51);set(1,63);
    std::vector<unsigned char> bytes(3*AppearanceLutBytes);
    HostFrame frame;
    auto& upload=frame.appearance;
    auto init=[&]{
        upload.mapped=bytes.data();
        for(unsigned i=0;i<upload.images.size();++i){
            upload.images[i].image=i+1;
            upload.images[i].view=i+5;
        }
    };
    init();
    auto record=[&](unsigned expected,bool blend=true){
        const auto before=device.copies;
        HostPass draw{};
        float weights[4]={blend?0.5f:1.f,blend?0.5f:0.f,0.f,0.f};
        uploadStockAppearance(&device,{},upload,look,draw,weights);
        assert(device.copies-before==expected);
        assert(device.barriers==2*device.copies);
        const bool distinct=blend&&grades->volumes[1]->key!=grades->volumes[0]->key;
        assert(draw.textures[1].view==5&&draw.textures[2].view==(distinct?6u:5u)&&draw.textures[3].view==5);
        for(unsigned i=0;i<(distinct?2u:1u);++i)
            assert(!std::memcmp(upload.mapped+i*AppearanceLutBytes,grades->volumes[i]->rgba.data(),AppearanceLutBytes));
    };
    record(2);
    device.recorded.clear(); // Discard the first recording.
    record(2);
    device.submit();
    record(0);
    const auto checks=device.checks;
    const auto stages=device.stages;
    for(unsigned i=0;i<100;++i)record(0,i%2);
    assert(device.checks==checks&&device.stages==stages);
    // Two clock weights with identical colour curves need only one physical cube.
    set(1,51);
    record(0);
    set(1,63);
    record(0); // Aliasing must not invalidate a previously resident dusk cube.
    set(0,51); // A different payload object with the same full bake key.
    set(1,69);
    record(0,false);
    record(1);
    device.recorded.clear();
    record(1); // The earlier signaled event belongs to the old key.
    device.submit();
    record(0);
    device.failReset=true;
    set(0,81);
    record(1);
    device.submit();
    record(1);
    device.failReset=false;
    device.recorded.clear();
    freeStockAppearanceUpload(&device,upload);
    assert(device.creates==2&&device.destroys==device.creates);
    init();
    device.failCreate=true;
    record(2);
    device.submit();
    record(2);
    freeStockAppearanceUpload(&device,upload);
    assert(device.creates==device.destroys);
}
