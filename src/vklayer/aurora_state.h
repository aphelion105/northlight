#pragma once

#include "../sky/aurora_source.h"
#include "sky_readback_fence.h"
#include <array>
#include <memory>
#include <string>

namespace nlvk::aurora {
// Authored ribbon and mask materials at the full BC1 or BC3 32×16 mip.
inline constexpr uint64_t textures[]={
    0x13d7cc176f264193ull,0x82f41a6a52913d56ull,0x988b099eeeba3717ull,
    0xd6ed76479860b6a7ull,0x5f9b4767929f6573ull,0xfe2083297d18be30ull,
    0, // Slot 7 is reserved for the repaired mask.
    0x93559ac73d26da1cull,0x1f2327669af1b93dull,0xe4af98a83b21b892ull,0xef49a7fc4797edccull
};
inline constexpr unsigned slotLimit=28;
inline constexpr unsigned fallbackMask=7;
inline constexpr VkShaderStageFlags stages=VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT;
inline constexpr unsigned pushBytes=128;
inline constexpr uint64_t stockVertex=0x54ef4453a9e4ad90ull,stockFragment=0xb6da4e7d8433321eull;

// Stock Diffuse_T1 and single-texture Combiners_Mod variants verified
// against the native 160-byte draw record layout. The shader pair by itself
// never proves emission. The sampled diffuse must also be a star material.
inline constexpr uint64_t starVertex=0x11a9665afcc65ab8ull,starVertexStatic=0xaf308df8c131bb96ull;
inline constexpr uint64_t starFragment=0xc9cc426dc6d7b5ebull;
inline constexpr uint64_t dualStarVertex=0xb79ab0315f45d13aull,dualStarVertexLit=0x3cbe2375fbcb440eull;
inline constexpr uint64_t dualStarFragment=0x242b910ddf400fb2ull;
// 1 = Mod, 2 = Mod_Mod, 3 = Mod_Mod2x. Some two-texture sky materials
// share the Aurora shader pair. Only their primary texture proves a star.
inline constexpr unsigned starCombiner(uint64_t vs,uint64_t ps){
    if((vs==starVertex||vs==starVertexStatic)&&ps==starFragment)return 1;
    if(vs==dualStarVertex&&ps==dualStarFragment)return 2;
    if((vs==stockVertex||vs==dualStarVertexLit)&&ps==stockFragment)return 3;
    return 0;
}
inline unsigned blockBytes(VkFormat format){
    if(format==VK_FORMAT_BC1_RGB_UNORM_BLOCK||format==VK_FORMAT_BC1_RGB_SRGB_BLOCK||
       format==VK_FORMAT_BC1_RGBA_UNORM_BLOCK||format==VK_FORMAT_BC1_RGBA_SRGB_BLOCK)return 8;
    return format==VK_FORMAT_BC3_UNORM_BLOCK||format==VK_FORMAT_BC3_SRGB_BLOCK?16:0;
}
inline constexpr unsigned material(uint64_t hash,unsigned bytes){
    for(unsigned i=0;i<std::size(textures);++i)
        if(hash&&hash==textures[i]&&bytes==(i>=7&&i<=9?8u:16u))return i+1;
    return 0;
}
inline constexpr bool pair(unsigned ribbon,unsigned mask){
    if(ribbon>=8&&ribbon<=10)return mask==11||(ribbon==8&&mask==6);
    return ribbon>=1&&ribbon<=4&&(mask==5||(ribbon==4&&mask==6));
}
static_assert(material(0x93559ac73d26da1cull,8)==8&&material(0x93559ac73d26da1cull,16)==0);
static_assert(material(0xef49a7fc4797edccull,16)==11&&material(0,16)==0);
static_assert(pair(8,6)&&pair(10,11)&&pair(4,5)&&!pair(9,6)&&!pair(7,11)&&!pair(1,11));
inline bool skyViewport(const VkViewport& view){
    return view.minDepth>=1.f-1.f/1024.f&&view.maxDepth==1.f;
}

struct Push {
    float style[4]{};
    uint32_t slots[slotLimit]{};
};
static_assert(sizeof(Push)==pushBytes);

struct Indirect {
    VkBuffer args{},count{};
    VkDeviceSize argsOffset=0,countOffset=0;
    uint32_t max=0,stride=0;
    VkDescriptorSet records{};
    bool khr=false;
};
struct Witness {
    Indirect call;
    Push push;
    VkDescriptorSet bindless{};
    bool styled=false;
};
struct Layout {
    std::array<VkDescriptorSetLayout,4> sets{};
    VkPipelineLayoutCreateFlags flags=0;
    VkPipelineLayout repaired{};
    VkPipelineLayout angular{};
};
struct Variant {
    VkPipeline original{},styled{},repaired{},angularStyled{},angularRepaired{},screen{},screenRepaired{},stars{},starTransmission{};
    VkPipelineLayout layout{},repairedLayout{},angularLayout{};
    unsigned combiner=0;
};
struct Draw {
    VkPipeline original{},styled{},angular{},screen{};
    VkPipelineLayout originalLayout{},styledLayout{},angularLayout{};
    VkDescriptorSet mask{};
    uint16_t screenFallback=0;  // material tags for set 0 bindings 0 and 1
    Push push;
    std::array<uint8_t,pushBytes> previous{};
};
struct Recording {
    VkPipeline pipeline{};
    VkDescriptorSet bindless{};
    VkPipelineLayout bindlessLayout{},pushLayout{};
    std::array<uint8_t,pushBytes> nativePush{};
    VkViewport viewport{};
    Witness witness;
    Draw late;
    Indirect lateCall;
    size_t lateStateEnd=0;
    Draw angularDraw;
    Indirect angularCall;
    size_t angularStateEnd=0;
};

struct Texture {uint32_t mip=0;unsigned material=0;uint64_t proofHash=0;unsigned bytes=0;};
struct ImageShape {VkExtent3D extent{};VkFormat format{};uint64_t hash=0;};
inline bool failedTextureShape(const ImageShape& image){
    return image.format==VK_FORMAT_B8G8R8A8_UNORM&&image.extent.width==8&&image.extent.height==8;
}
inline bool failedTexture(const ImageShape& image){
    return failedTextureShape(image)&&image.hash==0xc07782b19c579525ull;
}
struct Upload {
    VkBuffer source{};
    VkImage image{};
    VkDeviceSize offset=0;
    uint32_t pitch=0,width=0,height=0,mip=0;
    uint32_t rowBytes=0,rows=0;
};
struct Readback {
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    VkEvent done{};
    void* mapped=nullptr;
    VkCommandBuffer owner{};
    VkDeviceSize argsBytes=0;
    Witness witness;
    std::vector<uint8_t> records;
    bool reported=false;
};
struct Mask {
    VkDescriptorSetLayout layout{};
    VkDescriptorPool pool{};
    VkDescriptorSet descriptor{};
    VkImage image{};
    VkDeviceMemory memory{};
    VkImageView view{};
    VkSampler sampler{};
    VkBuffer staging{};
    VkDeviceMemory stagingMemory{};
    VkEvent uploaded{};
    VkSemaphore visible{};
    VkCommandBuffer owner{};
    bool submitted=false,signaled=false;
    std::vector<VkQueue> queues;
    std::array<VkBufferImageCopy,10> mips{};
    bool tried=false;
};
struct AngularCapture : SkyReadbackFence {
    static constexpr uint32_t Size=32;
    VkRenderPass renderPass{};
    VkDescriptorSetLayout setLayout{};
    VkDescriptorPool pool{};
    VkDescriptorSet descriptor{};
    VkBuffer cameraBuffer{};
    VkDeviceMemory cameraMemory{};
    void* cameraMapped=nullptr;
    VkImage image{};
    VkDeviceMemory memory{};
    VkImageView view{};
    VkFramebuffer framebuffer{};
    VkBuffer staging{};
    VkDeviceMemory stagingMemory{};
    void* stagingMapped=nullptr;
    VkCommandPool recordedPool{};
    bool maskBound=false,logged=false;
    uint64_t nextCaptureMs=0,capturedMs=0,sampledMs=0,selection=1,revision=0,capturedSelection=0;
    unsigned strength=0;
    bool forever=false;
    std::string map,capturedMap;
};
struct State {
    std::unordered_map<VkShaderModule,uint64_t> shaders;
    std::unordered_map<VkPipelineLayout,Layout> layouts;
    std::vector<VkPipelineLayout> retiredLayouts;
    std::unordered_map<VkPipeline,Variant> variants;
    VkShaderModule fragment{},repairedFragment{},angularGeom{},angularFragment{},angularRepairedFragment{};
    VkShaderModule screenFragment{},screenRepairedFragment{},starFragment{},dualStarFragment{};
    std::mutex pipelineLock;
    std::unordered_map<VkImage,Texture> images;
    std::unordered_map<VkImage,ImageShape> shapes;
    std::unordered_map<VkImageView,VkImage> views;
    std::unordered_map<VkDescriptorSet,std::unordered_map<uint32_t,VkImageView>> descriptors;
    std::unordered_map<VkDescriptorSet,std::unordered_map<uint32_t,VkImageView>> allDescriptors;
    std::unordered_map<VkCommandBuffer,std::vector<Upload>> uploads;
    std::unordered_map<VkCommandBuffer,VkCommandPool> commandPools;
    float style[4]{0.f,0.f,0.f,1.f};
    bool enabled=false,readyLogged=false,geometryShader=false;
    std::atomic<bool> angularEnabled{false};
    unsigned probeDraws=0,probeUploads=0;
    Readback read;
    Mask mask;
    AngularCapture angular;
    std::shared_ptr<const NorthlightAuroraSource::Snapshot> giSource;
    std::atomic<bool> maskResident{false};
    bool maskSupported=false;
};
}
