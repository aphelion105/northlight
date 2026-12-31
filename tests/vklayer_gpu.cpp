// Drives the Northlight Vulkan layer (src/vklayer) without the game: creates an instance and device
// through the system loader with VK_LAYER_NORTHLIGHT enabled (by VK_LOADER_LAYERS_ENABLE or the version.dll stub), records a pass shaped like the stock
// client's world pass (B8G8R8A8 colour ending in SHADER_READ_ONLY, D32S8 depth ending in
// DEPTH_STENCIL_ATTACHMENT, five secondaries), submits it and writes the colour target to a file.
// Built and checked by tests/test_vklayer_gpu.py, which sets the loader and layer environment.
//
//   vklayer-gpu.exe <out.bgra> [<shader dir>]
//
// Scene, in raw depth (the client's world viewport ends at .94): white colour everywhere; a background
// plane at .9 (about 4.6 yards with near .2, far 2500); a box at .886 (about 3.5 yards) in the centre;
// sky (depth 1) in the top quarter. With a shader dir (quad.vert.spv, quad.frag.spv, liquid.frag.spv) two
// more secondaries draw white quads in front of everything below the sky, without depth writes: an
// alpha-blended effect quad over the left half and a liquid quad over the right half, for the layer's
// masks. Exit codes: 0 written, 2 no usable Vulkan device, 1 any other failure.
#define VK_NO_PROTOTYPES
#include <windows.h>
#include <vulkan/vulkan.h>
#include <algorithm>
#include "../src/core/camera_pipeline_vulkan.h"
#include "../src/vklayer/spell_fog_admission.h"
#include "../src/core/hdr_pipeline.h"
#include "../src/shadows/shadow_blob_model.h"
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <future>
#include <iterator>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

constexpr uint32_t W=320,H=180;
constexpr float Background=.9f,Box=.886f,Sky=1.f;
constexpr float LiquidPrefixDepth=.8f;

#define FAIL(...) do{std::fprintf(stderr,__VA_ARGS__);std::fprintf(stderr,"\n");return 1;}while(0)
#define VKCHECK(call) do{const VkResult r_=(call);if(r_!=VK_SUCCESS)FAIL("%s failed: %d",#call,int(r_));}while(0)

PFN_vkGetInstanceProcAddr gipa;
#define INSTANCE_FUNCS(X) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceQueueFamilyProperties) X(GetPhysicalDeviceProperties) X(GetPhysicalDeviceFeatures2) \
    X(GetPhysicalDeviceMemoryProperties) X(GetPhysicalDeviceFormatProperties) X(CreateDevice) X(GetDeviceProcAddr) X(DestroyInstance)
#define DEVICE_FUNCS(X) X(GetDeviceQueue) X(CreateImage) X(GetImageMemoryRequirements) X(AllocateMemory) X(BindImageMemory) \
    X(CreateImageView) X(CreateRenderPass) X(CreateFramebuffer) X(CreateCommandPool) X(AllocateCommandBuffers) \
    X(BeginCommandBuffer) X(EndCommandBuffer) X(CmdBeginRenderPass) X(CmdEndRenderPass) X(CmdExecuteCommands) \
    X(CmdClearAttachments) X(CmdPipelineBarrier) X(CmdCopyImageToBuffer) X(CreateBuffer) X(GetBufferMemoryRequirements) \
    X(BindBufferMemory) X(MapMemory) X(QueueSubmit) X(QueueWaitIdle) X(DeviceWaitIdle) X(DestroyDevice)     X(CreateShaderModule) X(CreatePipelineLayout) X(CreateGraphicsPipelines) X(CmdBindPipeline) X(CmdPushConstants)     X(CmdSetViewport) X(CmdSetScissor) X(CmdDraw) X(DestroyFramebuffer) X(DestroyImageView) X(DestroyImage) \
    X(DestroyCommandPool) X(ResetCommandPool) X(DestroyBuffer) X(UnmapMemory) X(FreeMemory) X(DestroyRenderPass) \
    X(DestroyShaderModule) X(DestroyPipelineLayout) X(DestroyPipeline) X(CreateSampler) X(DestroySampler) X(CmdCopyBufferToImage) X(CmdClearColorImage) \
    X(CreateQueryPool) X(DestroyQueryPool) X(CmdResetQueryPool) X(CmdBeginQuery) X(CmdEndQuery)
#define MODEL_FUNCS(X) X(CreateDescriptorPool) X(DestroyDescriptorPool) X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) \
    X(AllocateDescriptorSets) X(UpdateDescriptorSets) X(CmdBindDescriptorSets) X(CmdBindIndexBuffer) X(CmdDrawIndexed) \
    X(CmdDrawIndexedIndirectCount) X(CmdDrawIndirect) X(CmdUpdateBuffer) X(CmdBindVertexBuffers)
#define DECLARE(fn) PFN_vk##fn vk##fn;
INSTANCE_FUNCS(DECLARE)
DECLARE(CreateInstance)
DEVICE_FUNCS(DECLARE)
MODEL_FUNCS(DECLARE)
#define DYNAMIC_DEPTH_FUNCS(X) X(CmdSetCullModeEXT) X(CmdSetPrimitiveTopologyEXT) \
    X(CmdSetDepthTestEnableEXT) X(CmdSetDepthWriteEnableEXT) X(CmdSetDepthCompareOpEXT) \
    X(CmdSetDepthBias) X(CmdSetBlendConstants) X(CmdSetStencilTestEnableEXT)
DYNAMIC_DEPTH_FUNCS(DECLARE)

bool dynamicDepthFixture(){
    const char* enabled=std::getenv("NORTHLIGHT_TEST_DYNAMIC_DEPTH");
    return enabled&&std::strcmp(enabled,"1")==0;
}

// Capturing the menu pose requires a known triangle list. Keep the fixture's
// depth state dynamic without overriding that list with the quad strip.
bool menuGeometryFixture(){
    return std::getenv("NORTHLIGHT_TEST_BLOB_DECAL")&&std::getenv("NORTHLIGHT_TEST_BACKDROP_GEOMETRY");
}

// NORTHLIGHT_TEST_ACTOR_CULL: the side the actor pipeline culls, "front" or "back".
VkCullModeFlags actorCull(){
    const char* side=std::getenv("NORTHLIGHT_TEST_ACTOR_CULL");
    return !side?VK_CULL_MODE_NONE:std::strcmp(side,"front")?VK_CULL_MODE_BACK_BIT:VK_CULL_MODE_FRONT_BIT;
}
void setFixtureDepth(VkCommandBuffer cb,VkBool32 write,VkCompareOp compare=VK_COMPARE_OP_LESS,VkBool32 test=VK_TRUE,bool dynamicTopology=true){
    if(!dynamicDepthFixture())return;
    const float constants[4]={};
    vkCmdSetDepthBias(cb,0,0,0);
    vkCmdSetBlendConstants(cb,constants);
    vkCmdSetCullModeEXT(cb,VK_CULL_MODE_NONE);
    if(dynamicTopology)vkCmdSetPrimitiveTopologyEXT(cb,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP);
    vkCmdSetDepthTestEnableEXT(cb,test);
    vkCmdSetDepthWriteEnableEXT(cb,write);
    vkCmdSetDepthCompareOpEXT(cb,compare);
}

VkPhysicalDeviceMemoryProperties memoryProperties;
uint32_t memoryType(uint32_t bits,VkMemoryPropertyFlags want){
    for(uint32_t i=0;i<memoryProperties.memoryTypeCount;++i)
        if((bits&(1u<<i))&&(memoryProperties.memoryTypes[i].propertyFlags&want)==want)return i;
    return ~0u;
}

// Model record 1 and its register block use the stock set-3 ABI. Keep them mapped
// until submission so the layer reads the same storage bound by the executed draw.
struct ModelData {
    // NORTHLIGHT_TEST_RECEIVER_FIXTURE=batch draws the receiver from an indirect batch, batch-culled from one that the GPU fills.
    static bool receiverBatch(){const char* name=std::getenv("NORTHLIGHT_TEST_RECEIVER_FIXTURE");return name&&!std::strncmp(name,"batch",5);}
    static bool receiverCulled(){return receiverBatch()&&std::strstr(std::getenv("NORTHLIGHT_TEST_RECEIVER_FIXTURE"),"-culled");}
    // NORTHLIGHT_TEST_ACTOR_RANGE=<first>,<count>: one draw of these instances replaces the actor draws.
    // Instance 2 has no bones in a batch and shares those of instance 1 in a direct draw.
    static bool actorRange(uint32_t& first,uint32_t& count){
        const char* range=std::getenv("NORTHLIGHT_TEST_ACTOR_RANGE");
        return range&&std::sscanf(range,"%u,%u",&first,&count)==2;
    }
    using IndexedBatch=std::array<VkDrawIndexedIndirectCommand,4>;
    static IndexedBatch indexedBatch(uint32_t valid){
        uint32_t first=0,count=0;
        if(actorRange(first,count))return {{{4,count,0,0,first}}};
        return {{{valid,1,0,0,1},{4,1,0,0,2},{4,1,0,0,0},{4,1,0,0,3}}};
    }
    unsigned char* hostCount=nullptr;
    VkPipeline pipeline{},cover{};VkPipelineLayout layout{};
    VkDescriptorSetLayout emptyLayout{},dataLayout{};VkDescriptorPool pool{};VkDescriptorSet set{};
    VkBuffer buffer{};VkDeviceMemory memory{};
    static constexpr VkDeviceSize RowOffset=768,IndexOffset=1664,IndirectOffset=1728,CountOffset=1824,CullOffset=2048;
    VkDescriptorSetLayout cullLayout{};VkDescriptorPool cullPool{};

    // The bindings of the game's culling shader: 0 the draws, 1 the commands, 2 the counts.
    int createCullSet(VkDevice device){
        VkDescriptorSetLayoutBinding bindings[3]{};
        for(uint32_t i=0;i<3;++i)bindings[i]={i,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo sl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        sl.bindingCount=3;sl.pBindings=bindings;
        VKCHECK(vkCreateDescriptorSetLayout(device,&sl,nullptr,&cullLayout));
        const VkDescriptorPoolSize buffers{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,3};
        VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pc.maxSets=1;pc.poolSizeCount=1;pc.pPoolSizes=&buffers;
        VKCHECK(vkCreateDescriptorPool(device,&pc,nullptr,&cullPool));
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool=cullPool;ai.descriptorSetCount=1;ai.pSetLayouts=&cullLayout;
        VkDescriptorSet cull;VKCHECK(vkAllocateDescriptorSets(device,&ai,&cull));
        const bool oldTorch=std::getenv("NORTHLIGHT_TEST_OLD_TORCH")!=nullptr;
        const bool shortOutput=std::getenv("NORTHLIGHT_TEST_SHORT_TORCH_OUTPUT")!=nullptr;
        const VkDescriptorBufferInfo ranges[3]={{buffer,CullOffset,oldTorch?64:VK_WHOLE_SIZE},
            {buffer,IndirectOffset,shortOutput?sizeof(VkDrawIndexedIndirectCommand)-1:80},{buffer,CountOffset,4}};
        VkWriteDescriptorSet writes[3]{};
        for(uint32_t i=0;i<3;++i){
            writes[i].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet=cull;writes[i].dstBinding=i;writes[i].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[i].descriptorCount=1;writes[i].pBufferInfo=&ranges[i];
        }
        vkUpdateDescriptorSets(device,3,writes,0,nullptr);
        return 0;
    }
    int create(VkDevice device,bool actor,bool indirect,int mirrorPose=0,bool indirectShadow=false){
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size=4096;bi.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT|VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
        if(indirect)bi.usage|=VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VKCHECK(vkCreateBuffer(device,&bi,nullptr,&buffer));
        VkMemoryRequirements req;vkGetBufferMemoryRequirements(device,buffer,&req);
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize=req.size;alloc.memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if(alloc.memoryTypeIndex==~0u)FAIL("no mapped model storage");
        VKCHECK(vkAllocateMemory(device,&alloc,nullptr,&memory));
        VKCHECK(vkBindBufferMemory(device,buffer,memory,0));
        void* mapped;VKCHECK(vkMapMemory(device,memory,0,VK_WHOLE_SIZE,0,&mapped));
        auto* bytes=static_cast<unsigned char*>(mapped);std::memset(bytes,0,size_t(bi.size));
        const uint32_t block=1;
        if(actor){
            // Instance zero uses inline registers even when record zero contains stale data.
            std::memcpy(bytes+148,&block,sizeof block);
            std::memcpy(bytes+160+148,&block,sizeof block);
            uint32_t first=0,count=0;
            if(!indirectShadow&&actorRange(first,count))for(const size_t field:{148,152})std::memcpy(bytes+320+field,&block,sizeof block);
        }
        if(indirect){
            const float actorRect[]={.415f,0.f,.465f,.55f},rigidRect[]={-.725f,0.f,-.675f,.55f},
                        extraRect[]={.725f,0.f,.775f,.55f},mirrorLeft[]={-.55f,-.5f,-.25f,-.25f},
                        mirrorRight[]={.25f,-.5f,.55f,-.25f};
            const float directShadow[]={-.55f,-.5f,-.25f,-.25f};
            std::memcpy(bytes+160,mirrorPose==2?mirrorRight:mirrorPose?mirrorLeft:indirectShadow?directShadow:actorRect,sizeof actorRect);
            // NORTHLIGHT_TEST_ACTOR_RECT=<x0>,<y0>,<x1>,<y1> moves the actor of instance one.
            if(const char* moved=std::getenv("NORTHLIGHT_TEST_ACTOR_RECT")){
                float rect[4]{};std::sscanf(moved,"%f,%f,%f,%f",rect,rect+1,rect+2,rect+3);
                std::memcpy(bytes+160,rect,sizeof rect);
            }
            std::memcpy(bytes+320,rigidRect,sizeof rigidRect);
            std::memcpy(bytes+480,extraRect,sizeof extraRect);
            std::memcpy(bytes+480+148,&block,sizeof block);
        }
        std::memcpy(bytes+160+152,&block,sizeof block);
        const float scale=2500.f/(2500.f-.2f);
        const float projection[16]={1.1f,0,0,0, 0,1.96f,0,0, 0,0,scale,-.2f*scale, 0,0,1,0};
        // NORTHLIGHT_TEST_ACTOR_IN_DETAIL: bone 0's view depth (row block+2, .w) becomes the shadow pivot distance (12), which
        // puts the actor's palette root inside the actor detail map; otherwise it is 1 yard from the camera.
        // The fog starts at 100 yards and ends at 300. NORTHLIGHT_TEST_FOG_END=<yards> moves both.
        const char* fogEnd=std::getenv("NORTHLIGHT_TEST_FOG_END");
        const float fog[]={fogEnd?-1.5f/float(std::atof(fogEnd)):-.005f,1.5f,1.f,0},rgb[]={.2f,.4f,.65f,std::getenv("NORTHLIGHT_TEST_ACTOR_IN_DETAIL")?12.f:1.f};
        static_assert(RowOffset+16*(block+47)+sizeof fog<=IndexOffset);
        std::memcpy(bytes+RowOffset+16*(block+19),projection,sizeof projection);
        std::memcpy(bytes+RowOffset+16*(block+47),fog,sizeof fog);
        std::memcpy(bytes+RowOffset+16*(block+2),rgb,sizeof rgb);
        if(const char* root=std::getenv("NORTHLIGHT_TEST_ACTOR_ROOT")){
            // Bone 0's origin in view space (right, up, forward), the .w of the palette's first three rows.
            float at[3]={};std::sscanf(root,"%f,%f,%f",at,at+1,at+2);
            for(unsigned row=0;row<3;++row)std::memcpy(bytes+RowOffset+16*(block+row)+12,at+row,sizeof at[row]);
            if(const char* turned=std::getenv("NORTHLIGHT_TEST_ACTOR_TURNED")){
                // Along the world axes, or turned. Both without negative terms: the fog colour shares the third row.
                const float axes[2][3][3]={{{0,1,0},{0,0,1},{1,0,0}},{{1,0,0},{0,1,0},{0,0,1}}};
                for(unsigned row=0;row<3;++row)std::memcpy(bytes+RowOffset+16*(block+row),axes[*turned=='1'][row],sizeof axes[0][row]);
            }
        }
        if(const char* models=std::getenv("NORTHLIGHT_TEST_SCENERY")){
            // Instances 2 and 3 show two more models along the world axes, at "right,up,forward;right,up,forward".
            float at[2][3]={};
            std::sscanf(models,"%f,%f,%f;%f,%f,%f",at[0],at[0]+1,at[0]+2,at[1],at[1]+1,at[1]+2);
            for(uint32_t i=0;i<2;++i){
                const uint32_t bones=49+3*i;
                const float palette[3][4]={{0,1,0,at[i][0]},{0,0,1,at[i][1]},{1,0,0,at[i][2]}};
                static_assert(RowOffset+16*55<=IndexOffset);
                std::memcpy(bytes+RowOffset+16*bones,palette,sizeof palette);
                std::memcpy(bytes+160*(2+i)+148,&bones,sizeof bones);
            }
        }
        if(std::getenv("NORTHLIGHT_TEST_BUILDING")){
            // A building has no bones. Its c31 to c33 hold world x view, here along the world axes.
            // Draw 2 keeps bones: the batched scenes also draw it directly, and only the batch may show a building.
            const uint32_t bones[]={0,1,0};
            for(unsigned draw=1;draw<4;++draw)std::memcpy(bytes+160*draw+148,&bones[draw-1],sizeof bones[0]);
            const float rows[3][4]={{0,1,0,5},{0,0,1,-3},{1,0,0,40}};
            std::memcpy(bytes+RowOffset+16*(block+17+31),rows,sizeof rows);
        }
        if(const char* bank=std::getenv("NORTHLIGHT_TEST_RECEIVER_MARKS")){
            // The WMO bank of draw 1: row 27 = native ambient rgb (the test's value), row 28 = the direct row, always (0,0,0,.5) like stock draws.
            // The M2 fixture supplies both rows in the opposite order, direct then ambient.
            float first[4]={},second[4]={0,0,0,.5f};
            std::sscanf(bank,"%f,%f,%f,%f,%f,%f",first,first+1,first+2,second,second+1,second+2);
            std::memcpy(bytes+RowOffset+16*(block+27),first,sizeof first);
            std::memcpy(bytes+RowOffset+16*(block+28),second,sizeof second);
        }
        if(const char* equipment=std::getenv("NORTHLIGHT_TEST_EQUIPMENT_FOG_BANK")){
            // Fixture view is +world X with right +Y and up +Z.
            const float color[]={1.f,.25f,.1f,std::strcmp(equipment,"invalid")?1.f:0.f};
            float point[]={std::strcmp(equipment,"duplicate")?-11.f:0.f,-4.f,24.f,1.f};
            if(const char* at=std::getenv("NORTHLIGHT_TEST_EQUIPMENT_POINT"))std::sscanf(at,"%f,%f,%f",point,point+1,point+2);
            if(const char* walk=std::getenv("NORTHLIGHT_TEST_EQUIPMENT_WALK")){
                // Yards per frame along world X. The last extra frame ends at the place of a light that never moved.
                static int left=std::atoi(std::getenv("NORTHLIGHT_TEST_EXTRA_FRAMES"));
                point[2]+=float(std::atof(walk))*float(left--);
            }
            // "second": the light is the shader's second one. "indirect": only the actor of the indirect batch has it.
            const uint32_t slot=std::strcmp(equipment,"second")?0:1;
            uint32_t lit=block;
            if(!std::strcmp(equipment,"indirect")){
                lit=8;
                std::memcpy(bytes+160+152,&lit,sizeof lit);
                std::memcpy(bytes+RowOffset+16*(lit+19),projection,sizeof projection);
            }
            float falloff[12]{};falloff[slot]=.5f;falloff[4+slot]=.7f;falloff[8+slot]=.03f;
            std::memcpy(bytes+RowOffset+16*(lit+34+slot),color,sizeof color);
            std::memcpy(bytes+RowOffset+16*(lit+38+slot),point,sizeof point);
            std::memcpy(bytes+RowOffset+16*(lit+42),falloff,sizeof falloff);
        }
        if(indirectShadow){
            const uint32_t foreignBlock=12;
            float foreign[16];std::memcpy(foreign,projection,sizeof foreign);
            foreign[0]=1.72f;
            std::memcpy(bytes+320+152,&block,sizeof block);
            std::memcpy(bytes+480+152,&foreignBlock,sizeof foreignBlock);
            std::memcpy(bytes+RowOffset+16*(foreignBlock+19),foreign,sizeof foreign);
        }
        if(indirectShadow){
            // The same commands the recording uploads with vkCmdUpdateBuffer, mapped here as well: the layer reads indirect commands on the
            // host while recording its passes, before the GPU upload has run (the game's command buffers are written by the CPU).
            const char* scene=std::getenv("NORTHLIGHT_TEST_HAZE_SCENE");
            const uint32_t valid=std::strstr(scene,"-rejected")?0:4,count=4;
            if(std::strstr(scene,"-culled")){
                // The game's compute culling writes the commands and the count on the GPU. On the host the count stays zero, and the
                // draws are only in the culling input, between leftovers of older frames.
                uint32_t items[][8]={{0,1,0,0,2,0,0,0},{4,1,0,0,1,0,0,0},{4,1,0,0,2,0,0,0},{4,1,0,0,0,0,0,0},{4,1,0,0,3,0,0,0},{4,1,0,0,2,0,0,0}};
                uint32_t first=0,instances=0;
                if(actorRange(first,instances)){std::memset(items,0,sizeof items);items[1][0]=4;items[1][1]=instances;items[1][4]=first;}
                for(size_t i=0;i<std::size(items);++i)std::memcpy(bytes+CullOffset+64*i+32,items[i],sizeof items[i]);
                // NORTHLIGHT_TEST_CULL_BOXES=<x,y,z;...>: the centres of the boxes from the second item on. Without it they are empty.
                if(const char* boxes=std::getenv("NORTHLIGHT_TEST_CULL_BOXES"))for(size_t i=1;boxes&&i<std::size(items);++i){
                    float at[3];
                    if(std::sscanf(boxes,"%f,%f,%f",at,at+1,at+2)!=3)break;
                    const float box[8]={at[0]-1,at[1]-1,at[2]-1,3,at[0]+1,at[1]+1,at[2]+1,0};
                    std::memcpy(bytes+CullOffset+64*i,box,sizeof box);
                    if((boxes=std::strchr(boxes,';')))++boxes;
                }
                if(createCullSet(device))return 1;
            }else if(std::strstr(scene,"-nonindexed")){
                const VkDrawIndirectCommand draws[]={{valid,1,0,1},{4,1,0,2},{4,1,0,0},{4,1,0,3}};
                std::memcpy(bytes+IndirectOffset,draws,sizeof draws);
            }else{
                const auto draws=indexedBatch(valid);
                std::memcpy(bytes+IndirectOffset,draws.data(),sizeof draws);
            }
            if(!std::strstr(scene,"-culled"))std::memcpy(bytes+CountOffset,&count,sizeof count);
        }
        if(receiverBatch()){
            const VkDrawIndexedIndirectCommand room{4,1,0,0,1};
            const uint32_t count=1,item[]={4,1,0,0,1,0,0,0};
            if(receiverCulled()){
                std::memcpy(bytes+CullOffset+32,item,sizeof item);
                hostCount=bytes+CountOffset;
                if(createCullSet(device))return 1;
            }else{
                std::memcpy(bytes+IndirectOffset,&room,sizeof room);
                std::memcpy(bytes+CountOffset,&count,sizeof count);
            }
        }
        const uint16_t indices[]={0,1,2,3};
        std::memcpy(bytes+IndexOffset,indices,sizeof indices);

        VkDescriptorSetLayoutCreateInfo sl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        VKCHECK(vkCreateDescriptorSetLayout(device,&sl,nullptr,&emptyLayout));
        VkDescriptorSetLayoutBinding bindings[2]{};
        for(uint32_t i=0;i<2;++i)bindings[i]={i,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT,nullptr};
        if(indirect)bindings[0].stageFlags|=VK_SHADER_STAGE_FRAGMENT_BIT;
        sl.bindingCount=2;sl.pBindings=bindings;
        VKCHECK(vkCreateDescriptorSetLayout(device,&sl,nullptr,&dataLayout));
        const VkDescriptorPoolSize buffers{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,2};
        VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pc.maxSets=1;pc.poolSizeCount=1;pc.pPoolSizes=&buffers;
        VKCHECK(vkCreateDescriptorPool(device,&pc,nullptr,&pool));
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool=pool;ai.descriptorSetCount=1;ai.pSetLayouts=&dataLayout;
        VKCHECK(vkAllocateDescriptorSets(device,&ai,&set));
        VkDescriptorBufferInfo ranges[2]={{buffer,0,indirect?640u:320u},{buffer,RowOffset,IndexOffset-RowOffset}};
        VkWriteDescriptorSet writes[2]{};
        for(uint32_t i=0;i<2;++i){
            writes[i].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet=set;writes[i].dstBinding=i;writes[i].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[i].descriptorCount=1;writes[i].pBufferInfo=&ranges[i];
        }
        vkUpdateDescriptorSets(device,2,writes,0,nullptr);
        return 0;
    }

    void destroy(VkDevice device){
        vkDestroyPipeline(device,cover,nullptr);
        vkDestroyPipeline(device,pipeline,nullptr);vkDestroyPipelineLayout(device,layout,nullptr);
        vkDestroyDescriptorPool(device,pool,nullptr);
        vkDestroyDescriptorPool(device,cullPool,nullptr);vkDestroyDescriptorSetLayout(device,cullLayout,nullptr);
        vkDestroyDescriptorSetLayout(device,emptyLayout,nullptr);vkDestroyDescriptorSetLayout(device,dataLayout,nullptr);
        vkUnmapMemory(device,memory);vkDestroyBuffer(device,buffer,nullptr);vkFreeMemory(device,memory,nullptr);
    }
};

#include "vklayer_wmo_gpu.inl"
#include "vklayer_hdr_sky_art.inl"
#include "vklayer_blob_gpu.inl"
#include "vklayer_hdr_gpu.inl"
#include "native_water_visibility.inl"
#include "native_vbao_gpu.inl"
#include "vklayer_spell_fog_consumer.inl"

bool indirectActorFixture(){
    const char* scene=std::getenv("NORTHLIGHT_TEST_ACTOR_SCENE");
    const char* shadow=std::getenv("NORTHLIGHT_TEST_HAZE_SCENE");
    return (scene&&!std::strcmp(scene,"indirect"))||(shadow&&!std::strncmp(shadow,"static-sun-actor-indirect",25));
}

int render(VkDevice device,uint32_t family,const char* output,const char* shaderDir,bool colorOnly,bool submit=true,uint32_t queueIndex=0,
           bool skipSpellResume=false,uint32_t W=::W){
    const char* hdrReference=std::getenv("NORTHLIGHT_TEST_HDR_PRESENTATION");
    const bool frostWarmup=std::getenv("NORTHLIGHT_TEST_FROST_WARMUP")!=nullptr;
    const char* waterScene=std::getenv("NORTHLIGHT_TEST_WATER_SCENE");
    const bool magmaScene=waterScene&&std::strncmp(waterScene,"magma-receiver",14)==0;
    const bool shoreBeach=waterScene&&std::strncmp(waterScene,"shore-beach",11)==0;
    const bool texturedMagma=magmaScene&&std::strstr(waterScene,"-textured");
    const bool surface=magmaScene||(waterScene&&std::strncmp(waterScene,"surface",7)==0);
    const bool distantWater=waterScene&&!std::strcmp(waterScene,"surface-distant");
    const bool receiverPools=waterScene&&!std::strncmp(waterScene,"reflection-pools",16);
    const bool biasedViewport=(surface||receiverPools)&&std::strstr(waterScene,"subpixel");
    // The same liquid seen from below, four yards above the camera.
    const bool ceiling=waterScene&&!std::strncmp(waterScene,"reflection-ceiling",18);
    const bool insetViewport=ceiling&&std::strstr(waterScene,"-inset");
    const bool mixedPools=receiverPools&&std::strstr(waterScene,"-liquids");
    const bool reflectionFullOccluder=receiverPools&&std::strstr(waterScene,"-screen");
    // Pools of different heights that meet at an odd pixel column, and a thin post with odd edges in front of one.
    const bool poolSeam=receiverPools&&std::strstr(waterScene,"-seam"),reed=receiverPools&&std::strstr(waterScene,"-reed");
    const char* reflectionWall=std::getenv("NORTHLIGHT_TEST_REFLECTION_WALL");   // yards ahead of the camera
    const float reflectionWallDepth=reflectionWall?2500.f/(2500.f-.2f)*(1.f-.2f/float(std::atof(reflectionWall))):.98008f;
    // Flat open ground this many yards above the camera, with a sky on its other side. The quads and the actor lie on it.
    const char* groundPlane=std::getenv("NORTHLIGHT_TEST_GROUND_PLANE");
    const auto groundDepth=[&](unsigned y,float raised){
        const float distance=-(float(std::atof(groundPlane))+raised)*1.96f/((float(y)+.5f)*2/H-1);
        return std::min(2500.f/(2500.f-.2f)*(1.f-.2f/distance),1.f);
    };
    const bool reflectionScene=receiverPools||ceiling||(waterScene&&std::strcmp(waterScene,"reflection")==0);
    const bool missingResume=waterScene&&std::strstr(waterScene,"no-resume");
    const bool mixedWater=missingResume||(waterScene&&std::strstr(waterScene,"mixed"));
    const bool mixedReceiver=mixedWater&&std::getenv("NORTHLIGHT_TEST_MIXED_RECEIVER");
#define LOAD_DEVICE(fn) vk##fn=reinterpret_cast<PFN_vk##fn>(vkGetDeviceProcAddr(device,"vk" #fn));if(!vk##fn)FAIL("missing vk" #fn);
    DEVICE_FUNCS(LOAD_DEVICE)
    MODEL_FUNCS(LOAD_DEVICE)
    const bool dynamicDepth=dynamicDepthFixture();
    if(dynamicDepth){
        DYNAMIC_DEPTH_FUNCS(LOAD_DEVICE)
    }
    VkQueue queue;vkGetDeviceQueue(device,family,queueIndex,&queue);

    const bool attachmentOnly=std::getenv("NORTHLIGHT_TEST_ATTACHMENT_ONLY_VIEW")!=nullptr;
    auto image=[&](VkFormat format,VkImageUsageFlags usage,VkImageAspectFlags aspect,VkImage& img,VkImageView& view,VkDeviceMemory& mem){
        // The restricted view can finish in SHADER_READ_ONLY without supporting sampled descriptors.
        const bool restricted=aspect==VK_IMAGE_ASPECT_COLOR_BIT&&attachmentOnly;
        if(restricted)usage|=VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
        VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType=VK_IMAGE_TYPE_2D;ii.format=format;ii.extent={W,H,1};ii.mipLevels=1;ii.arrayLayers=1;
        ii.samples=VK_SAMPLE_COUNT_1_BIT;ii.tiling=VK_IMAGE_TILING_OPTIMAL;ii.usage=usage;ii.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
        if(vkCreateImage(device,&ii,nullptr,&img))return false;
        VkMemoryRequirements req;vkGetImageMemoryRequirements(device,img,&req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize=req.size;ai.memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if(ai.memoryTypeIndex==~0u||vkAllocateMemory(device,&ai,nullptr,&mem)||vkBindImageMemory(device,img,mem,0))return false;
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image=img;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=format;vi.subresourceRange={aspect,0,1,0,1};
        VkImageViewUsageCreateInfo colorUsage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
        if(restricted){
            colorUsage.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
            vi.pNext=&colorUsage;
        }
        return vkCreateImageView(device,&vi,nullptr,&view)==VK_SUCCESS;
    };
    if(const char* fragment=std::getenv("NORTHLIGHT_TEST_NATIVE_VBAO"))
        return nativeVbao(device,queue,family,image,shaderDir,fragment,output);
    if(const char* cases=std::getenv("NORTHLIGHT_TEST_NATIVE_WATER_VISIBILITY"))
        return nativeWaterVisibility(device,queue,family,image,shaderDir,cases,output);
    VkDeviceMemory colorMemory,depthMemory;
    const char* restart=std::getenv("NORTHLIGHT_TEST_RESTART");
    const auto scenario=[&](const char* name){return restart&&!std::strcmp(restart,name);};
    const bool stateRestart=scenario("state");
    const bool discard=restart&&!std::strncmp(restart,"discard-",8);
    const auto depthFormat=discard?VK_FORMAT_D24_UNORM_S8_UINT:VK_FORMAT_D32_SFLOAT_S8_UINT;
    const bool checkContents=scenario("discard-alpha")||scenario("discard-clear")||scenario("discard-load")||scenario("color")||scenario("depth")||scenario("bias");
    const bool readStencil=checkContents||std::getenv("NORTHLIGHT_TEST_RECEIVER_MARKS");
    VkImage color,depth;VkImageView colorView,depthView;
    if(!image(VK_FORMAT_B8G8R8A8_UNORM,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
              VK_IMAGE_ASPECT_COLOR_BIT,color,colorView,colorMemory))FAIL("colour target");
    if(!image(depthFormat,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT|
              (readStencil?VK_IMAGE_USAGE_TRANSFER_SRC_BIT:0),
              VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT,depth,depthView,depthMemory))FAIL("depth target");
    StockHdrFixture hdr;
    if(hdrReference&&(!shaderDir||hdr.create(device,shaderDir,colorView,image,hdrReference)))
        FAIL("cannot initialize the offscreen HDR presentation fixture");

    // The stock client's world pass: colour final layout 5, depth final layout 3.
    VkAttachmentDescription att[2]{};
    att[0].format=VK_FORMAT_B8G8R8A8_UNORM;att[0].samples=VK_SAMPLE_COUNT_1_BIT;
    att[0].loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;att[0].storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    att[0].stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;att[0].stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att[0].initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;att[0].finalLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    att[1]=att[0];att[1].format=depthFormat;att[1].stencilLoadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;
    att[1].stencilStoreOp=VK_ATTACHMENT_STORE_OP_STORE;att[1].finalLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    const bool waterDiscard=waterScene&&std::strstr(waterScene,"discard");
    if(discard||waterDiscard){
        att[1].stencilLoadOp=scenario("discard-initial")?VK_ATTACHMENT_LOAD_OP_CLEAR:VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att[1].stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    }
    // NORTHLIGHT_TEST_RECEIVER_FIXTURE: a world pass the receiver marks must refuse (store-dont-care, load-dont-care), or a client
    // pipeline that writes stencil bit 0x10 (writer, below).
    const char* receiverFixture=std::getenv("NORTHLIGHT_TEST_RECEIVER_FIXTURE");
    const bool stencilToggle=receiverFixture&&!std::strncmp(receiverFixture,"stencil-toggle-",15);
    if(receiverFixture&&!std::strcmp(receiverFixture,"store-dont-care"))att[1].stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    if(receiverFixture&&!std::strcmp(receiverFixture,"load-dont-care"))att[1].stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    VkAttachmentReference colorRef{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},depthRef{1,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;sub.colorAttachmentCount=1;sub.pColorAttachments=&colorRef;sub.pDepthStencilAttachment=colorOnly?nullptr:&depthRef;
    VkRenderPassCreateInfo rpi{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rpi.attachmentCount=colorOnly?1:2;rpi.pAttachments=att;rpi.subpassCount=1;rpi.pSubpasses=&sub;
    // Exact stage and access masks from the client's CLEAR and LOAD passes.
    const VkSubpassDependency captured[]={
        {VK_SUBPASS_EXTERNAL,0,8064,1792,7456,1920,0},
        {0,VK_SUBPASS_EXTERNAL,1792,8064,1280,4000,0}};
    if(discard){rpi.dependencyCount=2;rpi.pDependencies=captured;}
    VkRenderPass pass;VKCHECK(vkCreateRenderPass(device,&rpi,nullptr,&pass));
    VkRenderPass resumedPass=VK_NULL_HANDLE,inlineOverlayPass=VK_NULL_HANDLE,depthlessPass=VK_NULL_HANDLE;
    const char* curveMode=std::getenv("NORTHLIGHT_TEST_SPELL_FOG_CURVE");
    const char* useSpellFog=std::getenv("NORTHLIGHT_TEST_SPELL_FOG_LAYER");
    const char* curvePose=std::getenv("NORTHLIGHT_TEST_HAZE_SCENE");
    const bool earlyCurve=(curveMode&&std::atoi(curveMode)>=3)||(useSpellFog&&!std::strcmp(useSpellFog,"1"));
    const bool noCurveResume=skipSpellResume||(curvePose&&!std::strcmp(curvePose,"spell-fog-no-resume"));
    if((waterScene||earlyCurve||restart||std::getenv("NORTHLIGHT_TEST_MIXED_UI"))&&!colorOnly&&!missingResume&&!noCurveResume&&!scenario("missing")){
        VkAttachmentDescription loaded[2]={att[0],att[1]};
        for(auto& attachment:loaded){
            attachment.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;
            attachment.initialLayout=attachment.finalLayout;
        }
        loaded[1].stencilLoadOp=(discard||waterDiscard)&&!scenario("discard-mismatch")?VK_ATTACHMENT_LOAD_OP_DONT_CARE:VK_ATTACHMENT_LOAD_OP_LOAD;
        if(scenario("discard-store"))loaded[1].stencilStoreOp=VK_ATTACHMENT_STORE_OP_STORE;
        if(scenario("color-load"))loaded[0].loadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        if(scenario("depth-load"))loaded[1].loadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        if(scenario("stencil-load"))loaded[1].stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        if(scenario("layout"))loaded[0].initialLayout=VK_IMAGE_LAYOUT_GENERAL;
        auto resumed=rpi;
        VkSubpassDependency dependency{VK_SUBPASS_EXTERNAL,0,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                       VK_ACCESS_COLOR_ATTACHMENT_READ_BIT,0};
        if(scenario("dependency")){resumed.dependencyCount=1;resumed.pDependencies=&dependency;}
        resumed.pAttachments=loaded;
        VKCHECK(vkCreateRenderPass(device,&resumed,nullptr,&resumedPass));
    }
    const VkImageView views[2]={colorView,depthView};
    VkFramebufferCreateInfo fbi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fbi.renderPass=pass;fbi.attachmentCount=rpi.attachmentCount;fbi.pAttachments=views;fbi.width=W;fbi.height=H;fbi.layers=1;
    VkFramebuffer framebuffer;VKCHECK(vkCreateFramebuffer(device,&fbi,nullptr,&framebuffer));

    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size=W*H*4;bci.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if(scenario("conditional"))bci.usage|=VK_BUFFER_USAGE_CONDITIONAL_RENDERING_BIT_EXT;
    VkBuffer readback;VKCHECK(vkCreateBuffer(device,&bci,nullptr,&readback));
    VkMemoryRequirements breq;vkGetBufferMemoryRequirements(device,readback,&breq);
    VkMemoryAllocateInfo bai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    bai.allocationSize=breq.size;bai.memoryTypeIndex=memoryType(breq.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if(bai.memoryTypeIndex==~0u)FAIL("no host-visible memory");
    VkDeviceMemory readbackMemory;VKCHECK(vkAllocateMemory(device,&bai,nullptr,&readbackMemory));
    VKCHECK(vkBindBufferMemory(device,readback,readbackMemory,0));
    // NORTHLIGHT_TEST_RECEIVER_MARKS also reads the world depth-stencil's stencil back (one byte a texel) into <frame>.stencil.
    VkBufferCreateInfo sci=bci;sci.size=W*H*(checkContents?5:1);
    VkBuffer stencilReadback;VKCHECK(vkCreateBuffer(device,&sci,nullptr,&stencilReadback));
    VkMemoryRequirements sreq;vkGetBufferMemoryRequirements(device,stencilReadback,&sreq);
    VkMemoryAllocateInfo sai=bai;sai.allocationSize=sreq.size;sai.memoryTypeIndex=memoryType(sreq.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkDeviceMemory stencilMemory;VKCHECK(vkAllocateMemory(device,&sai,nullptr,&stencilMemory));
    VKCHECK(vkBindBufferMemory(device,stencilReadback,stencilMemory,0));

    VkCommandPoolCreateInfo cpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};cpi.queueFamilyIndex=family;
    VkCommandPool pool;VKCHECK(vkCreateCommandPool(device,&cpi,nullptr,&pool));
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool=pool;cai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;cai.commandBufferCount=1;
    VkCommandBuffer cb;VKCHECK(vkAllocateCommandBuffers(device,&cai,&cb));
    // A material scene supplies the fixture camera but owns its shader set
    // and carries projection rows in its own set 3.
    const bool materialFrame=std::getenv("NORTHLIGHT_TEST_MATERIAL_FRAME")!=nullptr;
    const auto* questArt=std::getenv("NORTHLIGHT_TEST_QUEST_ART");
    const bool grassFrame=std::getenv("NORTHLIGHT_TEST_GRASS_FRAME")!=nullptr;
    const char* hazePose=materialFrame&&!grassFrame?nullptr:std::getenv("NORTHLIGHT_TEST_HAZE_SCENE");
    const char* fogEffect=std::getenv("NORTHLIGHT_TEST_FOG_EFFECT");
    const bool fogTorch=fogEffect&&std::strcmp(fogEffect,"torch")==0;
    const bool fogWeb=fogEffect&&std::strcmp(fogEffect,"web")==0;
    const bool shadowActor=hazePose&&!std::strncmp(hazePose,"static-sun-actor",16);
    const bool shadowIndirect=hazePose&&!std::strncmp(hazePose,"static-sun-actor-indirect",25);
    const bool shadowNonIndexed=shadowIndirect&&std::strstr(hazePose,"-nonindexed");
    const bool shadowRejected=shadowIndirect&&std::strstr(hazePose,"-rejected");
    const bool mirrorActor=hazePose&&!std::strncmp(hazePose,"static-sun-actor-mirror",23);
    const bool shadowRigid=shadowActor&&(!std::strcmp(hazePose,"static-sun-actor-rigid")||
        !std::strcmp(hazePose,"static-sun-actor-mirror-rigid"));
    // static-sun-actor-rigid is the actor draw on the real client's rigid (one-bone) pipeline: bone indices at vertex input location 7,
    // no blend weights at 6, and a palette. The mirror-rigid scene keeps the draw without a palette (it never reaches the actor path).
    const bool rigidPipeline=hazePose&&!std::strcmp(hazePose,"static-sun-actor-rigid");
    const int mirrorPose=mirrorActor?(!std::strcmp(hazePose,"static-sun-actor-mirror-moved")?2:1):0;
    const bool bloomScene=std::getenv("NORTHLIGHT_TEST_BLOOM_SCENE")!=nullptr;
    const bool actorScene=std::getenv("NORTHLIGHT_TEST_ACTOR_SCENE")!=nullptr;
    const char* spellFog=std::getenv("NORTHLIGHT_TEST_SPELL_FOG");
    const bool spellFogConsumer=spellFog&&!std::strncmp(spellFog,"consumer-",9);
    // consumer-layer-inline: the stock translucent draw is recorded straight into the primary's world pass, as the updated
    // client records some world draws, instead of into a secondary.
    const bool spellFogInline=spellFogConsumer&&!std::strcmp(spellFog,"consumer-layer-inline");
    const char* terrainShader=std::getenv("NORTHLIGHT_TEST_TERRAIN_WEATHER");
    const char* blobDecal=std::getenv("NORTHLIGHT_TEST_BLOB_DECAL");
    const bool menuGeometry=menuGeometryFixture();
    const char* skyBand=std::getenv("NORTHLIGHT_TEST_SKY_BAND");
    const char* materialShader=terrainShader?terrainShader:std::getenv("NORTHLIGHT_TEST_WMO_CAVITY");
    if(!materialShader)materialShader=blobDecal;
    const auto* skyEmitter=std::getenv("NORTHLIGHT_TEST_HDR_SKY");
    if(skyEmitter)materialShader="hdr-sky.frag.spv";
    const bool indirectActor=indirectActorFixture();
    const bool quads=shaderDir&&!hdrReference&&!actorScene&&!spellFog&&!materialShader&&(!hazePose||std::getenv("NORTHLIGHT_TEST_HAZE_QUADS"));
    const unsigned secondaryCount=hazePose||actorScene?6:5;
    VkCommandBuffer secondaries[6];
    cai.level=VK_COMMAND_BUFFER_LEVEL_SECONDARY;cai.commandBufferCount=secondaryCount;
    VKCHECK(vkAllocateCommandBuffers(device,&cai,secondaries));

    // The quads use the client's depth-tested alpha blending. Water scenes also exercise depth writers.
    struct Quad {float rect[4],color[4],depth;};
    struct WorldQuad {float origin[4],color[4],axisU[4],axisV[4],camPos[4];};
    VkPipelineLayout quadLayout=VK_NULL_HANDLE,shoreLayout=VK_NULL_HANDLE,shoreActorLayout=VK_NULL_HANDLE;
    VkPipeline effectPipe=VK_NULL_HANDLE,liquidPipe=VK_NULL_HANDLE;
    VkPipeline shoreTerrainPipe=VK_NULL_HANDLE,shoreWorldPipe=VK_NULL_HANDLE,shoreWaterPipe=VK_NULL_HANDLE,shoreActorPipe=VK_NULL_HANDLE;
    VkPipeline staticDepthProbe=VK_NULL_HANDLE,depthlessPipeline=VK_NULL_HANDLE,skyProbe=VK_NULL_HANDLE;
    const char* depthlessRestore=std::getenv("NORTHLIGHT_TEST_DYNAMIC_DEPTH_DEPTHLESS");
    VkPipeline overlayPipe=VK_NULL_HANDLE,opaquePipe=VK_NULL_HANDLE,magmaPipe=VK_NULL_HANDLE,namePipe=VK_NULL_HANDLE;
    VkPipeline skyBgPipe=VK_NULL_HANDLE,skyFgPipe=VK_NULL_HANDLE,skyBillPipe=VK_NULL_HANDLE;
    VkPipelineLayout skyBillLayout=VK_NULL_HANDLE;
    VkDescriptorSetLayout skyBillSetLayout=VK_NULL_HANDLE;
    VkDescriptorPool skyBillPool=VK_NULL_HANDLE;
    VkDescriptorSet skyBillSet=VK_NULL_HANDLE;
    VkImage skyTexImage=VK_NULL_HANDLE;
    VkDeviceMemory skyTexMemory=VK_NULL_HANDLE,skyStageMemory=VK_NULL_HANDLE;
    VkImageView skyTexView=VK_NULL_HANDLE;
    VkSampler skyTexSampler=VK_NULL_HANDLE;
    VkBuffer skyStageBuffer=VK_NULL_HANDLE;
    VkQueryPool skyQueryPool=VK_NULL_HANDLE,directQueryPool=VK_NULL_HANDLE;
    // NORTHLIGHT_TEST_NAME_MASK: a dark world-name quad at pixels 96..120 x 72..104 replaces the white effect and liquid quads.
    const bool nameMaskFixture=std::getenv("NORTHLIGHT_TEST_NAME_MASK")!=nullptr;
    ModelData model;
    StockMaterialData material;
    HdrSkyArt emitterArt[2];
    SpellFogConsumerFixture fogConsumer;
    if(waterScene&&!hazePose&&model.create(device,false,true))return 1;
    if((materialShader||stateRestart)&&(!shaderDir||material.create(device,terrainShader||stateRestart)))return 1;
    BlobDecalData decal;
    if(blobDecal&&decal.create(device,family,material))return 1;
    if(questArt){
        if(!materialFrame||!std::getenv("NORTHLIGHT_TEST_QUEST_INDICES"))FAIL("Missing quest marker geometry");
        if(emitterArt[0].upload(device,queue,pool,material,questArt,1,32,32))return 1;
    }
    if(const auto* glow=std::getenv("NORTHLIGHT_TEST_PARTICLE_ART")){
        if(emitterArt[0].upload(device,queue,pool,material,glow,1,16,16))return 1;
    }
    if(skyEmitter){
        const bool ribbon=!std::strcmp(skyEmitter,"aurora");
        auto* art=std::getenv("NORTHLIGHT_TEST_HDR_SKY_ART");
        auto* mask=std::getenv("NORTHLIGHT_TEST_HDR_SKY_MASK");
        if(!art||emitterArt[0].upload(device,queue,pool,material,art,1,ribbon?32:128,ribbon?16:128))return 1;
        if(ribbon&&(!mask||emitterArt[1].upload(device,queue,pool,material,mask,2,32,16)))return 1;
    }
    VkPipeline uiPipe{},terrainProof{};
    VkPipelineLayout boundaryLayout{};
    const bool mixedUI=std::getenv("NORTHLIGHT_TEST_MIXED_UI")!=nullptr;
    const bool boundary=!restart&&!colorOnly&&!hdrReference&&!std::getenv("NORTHLIGHT_TEST_READBACK_ONLY");
    const char* fixtureShaders=shaderDir?shaderDir:std::getenv("GX_VULKAN_SHADERS");
    if(!fixtureShaders)fixtureShaders="VulkanShaders";
    if((shaderDir||boundary)&&!hdrReference){
        VkShaderModule cameraFs=VK_NULL_HANDLE;
        auto module=[&](const char* name,VkShaderModule& m){
            const std::string path=std::string(fixtureShaders)+"\\"+name;
            FILE* f=std::fopen(path.c_str(),"rb");if(!f)return false;
            std::vector<uint32_t> code;uint32_t word;
            while(std::fread(&word,4,1,f)==1)code.push_back(word);
            std::fclose(f);
            VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};mi.codeSize=code.size()*4;mi.pCode=code.data();
            if(!std::strcmp(name,"actor.frag.spv")||!std::strcmp(name,"indirect.frag.spv"))
                cameraFs=NorthlightActorDraw::cameraModule(mi,[&](auto* info,auto* dest){
                    return vkCreateShaderModule(device,info,nullptr,dest);
                });
            return !code.empty()&&vkCreateShaderModule(device,&mi,nullptr,&m)==VK_SUCCESS;
        };
        VkShaderModule vs,effectFs,liquidFs{};
        const char* effect=materialShader?materialShader:spellFog&&!std::strcmp(spellFog,"on")?"SpellFogFixture.spv":
                           waterScene?"detail.frag.spv":"quad.frag.spv";
        const char* terrainVertex=std::getenv("NORTHLIGHT_TEST_TERRAIN_VERTEX");
        const char* vertex=skyEmitter?(std::getenv("NORTHLIGHT_TEST_SKY_UNLISTED")?"hdr-unlisted.vert.spv":"hdr-sky.vert.spv"):terrainShader?(terrainVertex?terrainVertex:"terrain.vert.spv"):materialShader?"wmo.vert.spv":"quad.vert.spv";
        if(!module(vertex,vs)||!module(effect,effectFs)||
           (!materialShader&&!module(surface?"liquid_surface.frag.spv":"liquid.frag.spv",liquidFs)))FAIL("fixture shaders in %s",fixtureShaders);
        VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(Quad)};
        VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};pli.pushConstantRangeCount=1;pli.pPushConstantRanges=&range;
        if(materialShader||stateRestart){
            if(materialShader)range.size=128;
            pli.setLayoutCount=4;pli.pSetLayouts=material.layouts;
        }
        VKCHECK(vkCreatePipelineLayout(device,&pli,nullptr,&quadLayout));
        VkPipelineShaderStageCreateInfo stages[2]={
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_VERTEX_BIT,vs,"main",nullptr},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_FRAGMENT_BIT,effectFs,"main",nullptr}};
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        const VkVertexInputBindingDescription terrainBinding{0,8*sizeof(float),VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription terrainAttributes[]={{0,0,VK_FORMAT_R32G32B32A32_SFLOAT,0},
                                                                    {1,0,VK_FORMAT_R32G32B32A32_SFLOAT,4*sizeof(float)}};
        if(terrainShader||menuGeometry||questArt){
            vi.vertexBindingDescriptionCount=1;vi.pVertexBindingDescriptions=&terrainBinding;
            vi.vertexAttributeDescriptionCount=(menuGeometry||questArt)?1:2;vi.pVertexAttributeDescriptions=terrainAttributes;
        }
        const VkVertexInputAttributeDescription skyAttributes[]={
            {0,0,VK_FORMAT_R32G32B32A32_SFLOAT,0},{4,0,VK_FORMAT_R32G32B32A32_SFLOAT,16},
            {5,0,VK_FORMAT_R32G32B32A32_SFLOAT,16},{7,0,VK_FORMAT_R32G32B32A32_SFLOAT,16}};
        if(skyEmitter){
            vi.vertexBindingDescriptionCount=1;vi.pVertexBindingDescriptions=&terrainBinding;
            vi.vertexAttributeDescriptionCount=4;vi.pVertexAttributeDescriptions=skyAttributes;
        }
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};vp.viewportCount=1;vp.scissorCount=1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode=VK_POLYGON_MODE_FILL;rs.cullMode=VK_CULL_MODE_NONE;rs.lineWidth=1.f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable=VK_TRUE;ds.depthWriteEnable=waterScene!=nullptr;ds.depthCompareOp=VK_COMPARE_OP_LESS;
        VkPipelineColorBlendAttachmentState blend{VK_TRUE,VK_BLEND_FACTOR_SRC_ALPHA,VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,VK_BLEND_OP_ADD,
                                                  VK_BLEND_FACTOR_SRC_ALPHA,VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,VK_BLEND_OP_ADD,0xf};
        VkPipelineColorBlendStateCreateInfo cbs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};cbs.attachmentCount=1;cbs.pAttachments=&blend;
        VkDynamicState dyn[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR,VK_DYNAMIC_STATE_DEPTH_BIAS};
        VkPipelineDynamicStateCreateInfo dsi{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};dsi.dynamicStateCount=2;dsi.pDynamicStates=dyn;
        if(scenario("bias")){rs.depthBiasEnable=VK_TRUE;dsi.dynamicStateCount=3;}
        // The live UI declares dynamic constants even though its source-alpha factors ignore them.
        if(scenario("blend-constants")||scenario("discard-alpha")){
            dyn[2]=VK_DYNAMIC_STATE_BLEND_CONSTANTS;
            dsi.dynamicStateCount=3;
            if(scenario("blend-constants"))blend.srcColorBlendFactor=VK_BLEND_FACTOR_CONSTANT_COLOR;
        }
        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gp.stageCount=2;gp.pStages=stages;gp.pVertexInputState=&vi;gp.pInputAssemblyState=&ia;gp.pViewportState=&vp;gp.pRasterizationState=&rs;
        gp.pMultisampleState=&ms;gp.pDepthStencilState=&ds;gp.pColorBlendState=&cbs;gp.pDynamicState=&dsi;gp.layout=quadLayout;gp.renderPass=pass;
        auto createWorldPipeline=[&](const VkGraphicsPipelineCreateInfo& base,VkPipeline* out,bool dynamicStencilMasks=false,bool dynamicStencilTest=false){
            if(!dynamicDepth)return vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&base,nullptr,out);
            std::vector<VkDynamicState> states={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR,
                VK_DYNAMIC_STATE_DEPTH_BIAS,VK_DYNAMIC_STATE_BLEND_CONSTANTS,VK_DYNAMIC_STATE_CULL_MODE_EXT,
                VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE_EXT,VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE_EXT,
                VK_DYNAMIC_STATE_DEPTH_COMPARE_OP_EXT};
            // Menu geometry capture requires a fixed triangle list even with dynamic depth.
            if(!menuGeometry||out!=&effectPipe)states.push_back(VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY_EXT);
            if(dynamicStencilMasks)states.insert(states.end(),{VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,VK_DYNAMIC_STATE_STENCIL_WRITE_MASK});
            if(dynamicStencilTest)states.push_back(VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE_EXT);
            auto dynamic=dsi;
            dynamic.dynamicStateCount=uint32_t(states.size());
            dynamic.pDynamicStates=states.data();
            VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
            depth.depthCompareOp=VK_COMPARE_OP_ALWAYS;
            const auto& fixed=*base.pDepthStencilState;
            depth.stencilTestEnable=fixed.stencilTestEnable;
            depth.front=fixed.front;depth.back=fixed.back;
            auto pipeline=base;pipeline.pDynamicState=&dynamic;pipeline.pDepthStencilState=&depth;
            return vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&pipeline,nullptr,out);
        };
        if(boundary){
            VkShaderModule fragment{};
            if(!module("quad.frag.spv",fragment))FAIL("boundary fragment");
            VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(Quad)};
            VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            layout.pushConstantRangeCount=1;layout.pPushConstantRanges=&push;
            VKCHECK(vkCreatePipelineLayout(device,&layout,nullptr,&boundaryLayout));
            VkPipelineVertexInputStateCreateInfo empty{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            VkPipelineDepthStencilStateCreateInfo off{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
            auto graphics=gp;graphics.pVertexInputState=&empty;graphics.pDepthStencilState=&off;graphics.layout=boundaryLayout;
            for(auto* target:{&uiPipe,&terrainProof}){
                VkShaderModule vertexModule{};
                if(!module(target==&uiPipe?"boundary-ui.vert.spv":"boundary-world.vert.spv",vertexModule))FAIL("boundary vertex");
                auto shaderStages=std::array{stages[0],stages[1]};
                shaderStages[0].module=vertexModule;shaderStages[1].module=fragment;graphics.pStages=shaderStages.data();
                if(depthlessRestore&&target==&uiPipe){
                    VKCHECK(createWorldPipeline(graphics,target));
                }else{
                    VKCHECK(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&graphics,nullptr,target));
                }
                vkDestroyShaderModule(device,vertexModule,nullptr);
            }
            vkDestroyShaderModule(device,fragment,nullptr);
        }
        auto createQuadPipeline=[&](VkPipeline* out,bool dynamicStencilMasks=false,bool dynamicStencilTest=false){
            return createWorldPipeline(gp,out,dynamicStencilMasks,dynamicStencilTest);};
        if(fogTorch)blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE;
        if(spellFog){
            blend.dstColorBlendFactor=blend.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
            ds.depthCompareOp=VK_COMPARE_OP_LESS_OR_EQUAL;
            using namespace nlvk;
            if(spellFogBlendState(gp)!=3)FAIL("SpellFog refused the stock additive pipeline state");
            ds.depthWriteEnable=VK_TRUE;
            if(spellFogBlendState(gp))
                FAIL("SpellFog admitted a depth-writing draw");
            ds.depthWriteEnable=VK_FALSE;
            blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            if(spellFogBlendState(gp))
                FAIL("SpellFog admitted mismatched blend factors");
            blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE;
            if(const char* override=std::getenv("NORTHLIGHT_TEST_SPELL_FOG_BLEND")){
                const unsigned mode=std::atoi(override);
                if(mode==2)blend.dstColorBlendFactor=blend.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                if(mode==4||mode==5){
                    blend.srcColorBlendFactor=blend.srcAlphaBlendFactor=VK_BLEND_FACTOR_DST_COLOR;
                    blend.dstColorBlendFactor=blend.dstAlphaBlendFactor=mode==4?VK_BLEND_FACTOR_ZERO:VK_BLEND_FACTOR_SRC_COLOR;
                }
                if(spellFogBlendState(gp)!=mode)FAIL("wrong SpellFog blend");
            }
        }
        if(spellFogConsumer&&fogConsumer.create(device,gp,module,createWorldPipeline))return 1;
        if(materialShader){
            const bool blended=std::getenv("NORTHLIGHT_TEST_WMO_BLEND")!=nullptr;
            blend.blendEnable=blended;
            ds.depthWriteEnable=!blended;
            if(menuGeometry||std::getenv("NORTHLIGHT_TEST_WMO_GEOMETRY")){
                ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
                ds.depthCompareOp=VK_COMPARE_OP_LESS_OR_EQUAL;
            }
            if(skyEmitter){
                blend.blendEnable=VK_TRUE;ds.depthWriteEnable=VK_FALSE;ds.depthCompareOp=VK_COMPARE_OP_LESS_OR_EQUAL;
                if(std::strcmp(skyEmitter,"fade"))blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE;
                blend.colorWriteMask=7;
            }
            if(blobDecal){   // the client's decal blend: DST_COLOR*ZERO, a modulate
                blend.blendEnable=VK_TRUE;ds.depthWriteEnable=VK_FALSE;
                blend.srcColorBlendFactor=blend.srcAlphaBlendFactor=VK_BLEND_FACTOR_DST_COLOR;
                blend.dstColorBlendFactor=blend.dstAlphaBlendFactor=VK_BLEND_FACTOR_ZERO;
                if(std::getenv("NORTHLIGHT_TEST_RAIN_BLEND"))   // the stock rain streaks' blend: DST_COLOR*SRC_COLOR
                    blend.dstColorBlendFactor=blend.dstAlphaBlendFactor=VK_BLEND_FACTOR_SRC_COLOR;
                if(std::getenv("NORTHLIGHT_TEST_MIST_TEXTURE")){   // the mist's blend: SRC_ALPHA, ONE_MINUS_SRC_ALPHA (or opaque)
                    blend.blendEnable=std::getenv("NORTHLIGHT_TEST_MIST_OPAQUE")==nullptr;
                    blend.srcColorBlendFactor=blend.srcAlphaBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;
                    blend.dstColorBlendFactor=blend.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                }
            }
        }
        VKCHECK(createQuadPipeline(&effectPipe,false,scenario("discard-dynamic")));
        if(scenario("discard-draw")){
            auto stencil=ds;
            stencil.stencilTestEnable=VK_TRUE;
            stencil.front=stencil.back={VK_STENCIL_OP_KEEP,VK_STENCIL_OP_REPLACE,VK_STENCIL_OP_KEEP,VK_COMPARE_OP_ALWAYS,255,255,1};
            auto writer=gp;writer.pDepthStencilState=&stencil;
            VKCHECK(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&writer,nullptr,&staticDepthProbe));
        }
        if(stateRestart){
            // Reuse a quad shader outside sceneDrawClass. Only its viewport identifies sky.
            VkShaderModule sky{};
            if(!module("ripples.vert.spv",sky))FAIL("missing sky probe vertex shader");
            stages[0].module=sky;
            VKCHECK(createQuadPipeline(&skyProbe));
            vkDestroyShaderModule(device,sky,nullptr);
            VkShaderModule ui{};
            if(!module("restart.vert.spv",ui))FAIL("missing UI vertex shader");
            stages[0].module=ui;
            vi.vertexBindingDescriptionCount=1;vi.pVertexBindingDescriptions=&terrainBinding;
            vi.vertexAttributeDescriptionCount=1;vi.pVertexAttributeDescriptions=terrainAttributes;
            VKCHECK(createQuadPipeline(&overlayPipe));
            stages[0].module=vs;vi.vertexBindingDescriptionCount=vi.vertexAttributeDescriptionCount=0;
            vkDestroyShaderModule(device,ui,nullptr);
        }
        if(checkContents){
            const VkViewport fixed{0,0,float(W),float(H),0,1};
            const VkRect2D rect{{0,0},{W,H}};
            auto viewport=vp;viewport.pViewports=&fixed;viewport.pScissors=&rect;
            auto pipeline=gp;pipeline.pDynamicState=nullptr;pipeline.pViewportState=&viewport;
            VKCHECK(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&pipeline,nullptr,&staticDepthProbe));
        }
        if(depthlessRestore){
            auto depthlessSubpass=sub;depthlessSubpass.pDepthStencilAttachment=nullptr;
            auto depthlessInfo=rpi;depthlessInfo.attachmentCount=1;depthlessInfo.pSubpasses=&depthlessSubpass;
            VKCHECK(vkCreateRenderPass(device,&depthlessInfo,nullptr,&depthlessPass));
            const VkDynamicState depthlessStates[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR,
                VK_DYNAMIC_STATE_DEPTH_BIAS,VK_DYNAMIC_STATE_BLEND_CONSTANTS,VK_DYNAMIC_STATE_CULL_MODE_EXT,
                VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY_EXT};
            auto depthlessDynamic=dsi;
            depthlessDynamic.dynamicStateCount=std::size(depthlessStates);depthlessDynamic.pDynamicStates=depthlessStates;
            auto depthless=gp;depthless.renderPass=depthlessPass;depthless.pDepthStencilState=nullptr;
            depthless.pDynamicState=&depthlessDynamic;
            VKCHECK(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&depthless,nullptr,&depthlessPipeline));
        }
        if(dynamicDepth&&std::getenv("NORTHLIGHT_TEST_DYNAMIC_DEPTH_KEYS"))
            VKCHECK(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&gp,nullptr,&staticDepthProbe));
        if(nameMaskFixture){
            // The world-name draw: the same alpha-blended fixed-function program, but writing depth like the stock name text.
            const auto priorWrite=ds.depthWriteEnable;
            ds.depthWriteEnable=VK_TRUE;
            VKCHECK(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&gp,nullptr,&namePipe));
            ds.depthWriteEnable=priorWrite;
        }
        // Uploads before the secondaries are recorded, so the layer has hashed the texture when a draw binds it.
        const auto sampledTexture=[&](uint32_t side)->int{
            VkDescriptorSetLayoutBinding b{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
            VkDescriptorSetLayoutCreateInfo sli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            sli.bindingCount=1;sli.pBindings=&b;
            VKCHECK(vkCreateDescriptorSetLayout(device,&sli,nullptr,&skyBillSetLayout));
            VkPushConstantRange pc{VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(Quad)};
            VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            pli.setLayoutCount=1;pli.pSetLayouts=&skyBillSetLayout;pli.pushConstantRangeCount=1;pli.pPushConstantRanges=&pc;
            VKCHECK(vkCreatePipelineLayout(device,&pli,nullptr,&skyBillLayout));
            VkImageCreateInfo ti{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            ti.imageType=VK_IMAGE_TYPE_2D;ti.format=VK_FORMAT_B8G8R8A8_UNORM;ti.extent={side,side,1};ti.mipLevels=1;ti.arrayLayers=1;
            ti.samples=VK_SAMPLE_COUNT_1_BIT;ti.tiling=VK_IMAGE_TILING_OPTIMAL;
            ti.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
            VKCHECK(vkCreateImage(device,&ti,nullptr,&skyTexImage));
            VkMemoryRequirements treq{};vkGetImageMemoryRequirements(device,skyTexImage,&treq);
            VkMemoryAllocateInfo tai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            tai.allocationSize=treq.size;tai.memoryTypeIndex=memoryType(treq.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            VKCHECK(vkAllocateMemory(device,&tai,nullptr,&skyTexMemory));
            VKCHECK(vkBindImageMemory(device,skyTexImage,skyTexMemory,0));
            VkImageViewCreateInfo tvi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            tvi.image=skyTexImage;tvi.viewType=VK_IMAGE_VIEW_TYPE_2D;tvi.format=VK_FORMAT_B8G8R8A8_UNORM;
            tvi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            VKCHECK(vkCreateImageView(device,&tvi,nullptr,&skyTexView));
            VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            VKCHECK(vkCreateSampler(device,&sci,nullptr,&skyTexSampler));
            VkBufferCreateInfo sbi2{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            sbi2.size=side*side*4;sbi2.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            VKCHECK(vkCreateBuffer(device,&sbi2,nullptr,&skyStageBuffer));
            VkMemoryRequirements sreq{};vkGetBufferMemoryRequirements(device,skyStageBuffer,&sreq);
            VkMemoryAllocateInfo sai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            sai.allocationSize=sreq.size;sai.memoryTypeIndex=memoryType(sreq.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            VKCHECK(vkAllocateMemory(device,&sai,nullptr,&skyStageMemory));
            VKCHECK(vkBindBufferMemory(device,skyStageBuffer,skyStageMemory,0));
            void* smap=nullptr;VKCHECK(vkMapMemory(device,skyStageMemory,0,side*side*4,0,&smap));
            uint8_t* px=static_cast<uint8_t*>(smap);
            for(unsigned k=0;k<side*side*4;++k)px[k]=uint8_t(k*13+7);
            VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1};
            VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            dpi.maxSets=1;dpi.poolSizeCount=1;dpi.pPoolSizes=&ps;
            VKCHECK(vkCreateDescriptorPool(device,&dpi,nullptr,&skyBillPool));
            VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            dsai.descriptorPool=skyBillPool;dsai.descriptorSetCount=1;dsai.pSetLayouts=&skyBillSetLayout;
            VKCHECK(vkAllocateDescriptorSets(device,&dsai,&skyBillSet));
            VkDescriptorImageInfo dii{skyTexSampler,skyTexView,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet wds{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            wds.dstSet=skyBillSet;wds.dstBinding=0;wds.descriptorCount=1;
            wds.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;wds.pImageInfo=&dii;
            vkUpdateDescriptorSets(device,1,&wds,0,nullptr);
            VkCommandBuffer upCb=VK_NULL_HANDLE;
            VkCommandBufferAllocateInfo ucai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            ucai.commandPool=pool;ucai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ucai.commandBufferCount=1;
            VKCHECK(vkAllocateCommandBuffers(device,&ucai,&upCb));
            VkCommandBufferBeginInfo ubi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            ubi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            VKCHECK(vkBeginCommandBuffer(upCb,&ubi));
            VkImageMemoryBarrier toDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            toDst.srcQueueFamilyIndex=toDst.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
            toDst.image=skyTexImage;toDst.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            toDst.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;toDst.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toDst.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
            vkCmdPipelineBarrier(upCb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&toDst);
            VkBufferImageCopy reg{};reg.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};reg.imageExtent={side,side,1};
            vkCmdCopyBufferToImage(upCb,skyStageBuffer,skyTexImage,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&reg);
            VkImageMemoryBarrier toShader=toDst;
            toShader.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;toShader.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            toShader.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;toShader.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(upCb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&toShader);
            VKCHECK(vkEndCommandBuffer(upCb));
            VkSubmitInfo usi{VK_STRUCTURE_TYPE_SUBMIT_INFO};usi.commandBufferCount=1;usi.pCommandBuffers=&upCb;
            VKCHECK(vkQueueSubmit(queue,1,&usi,VK_NULL_HANDLE));
            VKCHECK(vkQueueWaitIdle(queue));
            vkUnmapMemory(device,skyStageMemory);
            return 0;
        };
        if(skyBand){
            // Sky-band pipelines: depth test/write disabled, opaque background + alpha foreground + textured billboard.
            auto skyDs=ds;skyDs.depthTestEnable=VK_FALSE;skyDs.depthWriteEnable=VK_FALSE;
            auto skyBlend=blend;
            skyBlend.blendEnable=VK_FALSE;
            auto skyCb=cbs;skyCb.pAttachments=&skyBlend;
            auto skyGp=gp;skyGp.pDepthStencilState=&skyDs;skyGp.pColorBlendState=&skyCb;
            VKCHECK(createWorldPipeline(skyGp,&skyBgPipe));
            skyBlend.blendEnable=VK_TRUE;
            skyBlend.srcColorBlendFactor=skyBlend.srcAlphaBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;
            skyBlend.dstColorBlendFactor=skyBlend.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            VKCHECK(createWorldPipeline(skyGp,&skyFgPipe));
            if(std::strstr(skyBand,"billboard")||std::strstr(skyBand,"query")||std::strstr(skyBand,"flash")){
                if(std::strstr(skyBand,"flash")){
                    skyBlend.srcColorBlendFactor=skyBlend.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
                    skyBlend.dstColorBlendFactor=skyBlend.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
                }
                if(sampledTexture(4))return 1;
                skyGp.layout=skyBillLayout;
                VKCHECK(createWorldPipeline(skyGp,&skyBillPipe));
            }
            if(std::strstr(skyBand,"query")){
                VkQueryPoolCreateInfo qpi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
                qpi.queryType=VK_QUERY_TYPE_OCCLUSION;qpi.queryCount=1;
                VKCHECK(vkCreateQueryPool(device,&qpi,nullptr,&skyQueryPool));
            }
        }
        stages[1].module=liquidFs;
        VkShaderModule reflectionWater=VK_NULL_HANDLE;
        if(reflectionScene){
            if(!module("reflection_water.vert.spv",reflectionWater))FAIL("reflection water shader in %s",shaderDir);
            stages[0].module=reflectionWater;
        }
        if(!materialShader)VKCHECK(createQuadPipeline(&liquidPipe));
        if(reflectionWater)vkDestroyShaderModule(device,reflectionWater,nullptr);
        if(magmaScene||mixedPools){
            VkShaderModule magmaVs,magmaFs;
            const bool unknownPair=mixedPools&&std::strstr(waterScene,"-unknown");
            if(!module(mixedPools?"magma_pool.vert.spv":"magma.vert.spv",magmaVs)||
               !module(unknownPair?"liquid.frag.spv":"magma.frag.spv",magmaFs))FAIL("magma fixture shaders");
            stages[0].module=magmaVs;stages[1].module=magmaFs;
            const auto priorBlend=blend.blendEnable;
            const auto priorCompare=ds.depthCompareOp;
            if(std::strstr(waterScene,"equal-colour"))ds.depthCompareOp=VK_COMPARE_OP_LESS_OR_EQUAL;
            blend.blendEnable=VK_FALSE;
            VKCHECK(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&gp,nullptr,&magmaPipe));
            blend.blendEnable=priorBlend;
            ds.depthCompareOp=priorCompare;
            vkDestroyShaderModule(device,magmaFs,nullptr);vkDestroyShaderModule(device,magmaVs,nullptr);
            if(texturedMagma&&sampledTexture(16))return 1;
        }
        stages[0].module=vs;
        if(surface||(ceiling&&std::getenv("NORTHLIGHT_TEST_WATER_OVERLAY"))){
            VkShaderModule stockQuad;
            if(!module("quad.frag.spv",stockQuad))FAIL("fixed-function fixture shader in %s",shaderDir);
            stages[1].module=stockQuad;ds.depthWriteEnable=VK_FALSE;
            // Test the same post-water blend with a depth-writing ghost too.
            const bool faded=!std::strcmp(waterScene,"surface-ghost");
            if(faded)ds.depthWriteEnable=VK_TRUE;
            VkShaderModule overlayVs=VK_NULL_HANDLE;
            const char* overlayName=faded||!std::strcmp(waterScene,"surface-mixed")?"model.vert.spv":
                                    !std::strcmp(waterScene,"surface-subpixel")?"ripples.vert.spv":nullptr;
            if(overlayName){
                if(!module(overlayName,overlayVs))FAIL("water overlay shader %s",overlayName);
                stages[0].module=overlayVs;
            }
            const auto overlayBlend=blend;
            if(const char* overlay=std::getenv("NORTHLIGHT_TEST_WATER_OVERLAY");overlay&&!std::strcmp(overlay,"additive"))
                blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE;
            VKCHECK(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&gp,nullptr,&overlayPipe));
            blend=overlayBlend;
            stages[0].module=vs;
            if(overlayVs)vkDestroyShaderModule(device,overlayVs,nullptr);
            ds.depthWriteEnable=VK_TRUE;blend.blendEnable=VK_FALSE;
            VKCHECK(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&gp,nullptr,&opaquePipe));
            vkDestroyShaderModule(device,stockQuad,nullptr);
        }
        if(hazePose||actorScene){
            if(model.create(device,actorScene||groundPlane||(shadowActor&&(!shadowRigid||rigidPipeline)),indirectActor||waterScene||shadowActor||ModelData::receiverBatch(),
                            mirrorPose,shadowIndirect))return 1;
            const VkDescriptorSetLayout layouts[]={model.emptyLayout,model.emptyLayout,model.emptyLayout,model.dataLayout};
            pli.setLayoutCount=4;pli.pSetLayouts=layouts;
            VKCHECK(vkCreatePipelineLayout(device,&pli,nullptr,&model.layout));
            VkShaderModule modelVs;
            if(!module(shadowActor?"actor-shadow.vert.spv":indirectActor?"indirect.vert.spv":"model.vert.spv",modelVs))
                FAIL("model shader in %s",shaderDir);
            stages[0].module=modelVs;stages[1].module=effectFs;
            VkShaderModule actorFs{};
            const bool hdrMaterial=std::getenv("NORTHLIGHT_TEST_HDR_MATERIAL")!=nullptr;
            if(hdrMaterial){
                if(!module("hdr-surface.frag.spv",actorFs))FAIL("HDR material shader in %s",shaderDir);
                stages[1].module=actorFs;
            }else if(skyEmitter||grassFrame){
                // The receiver has no dependency on the emitter or grass descriptors.
                vi.vertexBindingDescriptionCount=vi.vertexAttributeDescriptionCount=0;
                if(!module("quad.frag.spv",actorFs))FAIL("Missing sky receiver shader");
                stages[1].module=actorFs;
            }else if(actorScene||shadowActor){
                if(!module(indirectActor||shadowActor?"indirect.frag.spv":"actor.frag.spv",actorFs))FAIL("actor shader in %s",shaderDir);
                stages[1].module=actorFs;
            }
            gp.layout=model.layout;ds.depthWriteEnable=VK_TRUE;
            ds.depthCompareOp=hdrMaterial&&std::getenv("NORTHLIGHT_TEST_HDR_STRICT_LESS")?
                VK_COMPARE_OP_LESS:VK_COMPARE_OP_LESS_OR_EQUAL;
            blend.blendEnable=VK_FALSE;
            const VkVertexInputBindingDescription boneBinding{0,4,VK_VERTEX_INPUT_RATE_VERTEX};
            const VkVertexInputAttributeDescription boneAttribute{7,0,VK_FORMAT_R8G8B8A8_UINT,0};
            if(rigidPipeline){
                vi.vertexBindingDescriptionCount=1;vi.pVertexBindingDescriptions=&boneBinding;
                vi.vertexAttributeDescriptionCount=1;vi.pVertexAttributeDescriptions=&boneAttribute;
            }
            if(receiverFixture&&(!std::strcmp(receiverFixture,"writer")||stencilToggle)){   // a client pipeline writing stencil bit 0x10
                ds.stencilTestEnable=!stencilToggle;
                ds.front=ds.back={VK_STENCIL_OP_KEEP,VK_STENCIL_OP_REPLACE,VK_STENCIL_OP_KEEP,VK_COMPARE_OP_ALWAYS,0xFF,0x10,0};
            }
            if(actorFs&&!hdrMaterial&&!skyEmitter&&!grassFrame&&NorthlightActorDraw::cameraCulling()){
                VkPipelineShaderStageCreateInfo early[2];
                const auto lookup=[&](VkShaderModule shader){return shader==actorFs?cameraFs:VK_NULL_HANDLE;};
                if(!cameraFs||NorthlightActorDraw::cameraStages(gp,early,lookup))
                    FAIL("Missing camera shader or early tests on a depth writer");
                auto read=ds;read.depthWriteEnable=VK_FALSE;read.stencilTestEnable=VK_FALSE;
                auto camera=gp;camera.pDepthStencilState=&read;
                if(!NorthlightActorDraw::cameraStages(camera,early,lookup)||early[1].module!=cameraFs||stages[1].module!=actorFs)
                    FAIL("Read-only camera stage selection");
                camera.pStages=early;
                VkPipeline pipeline=VK_NULL_HANDLE;
                VKCHECK(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&camera,nullptr,&pipeline));
                vkDestroyPipeline(device,pipeline,nullptr);
                vkDestroyShaderModule(device,cameraFs,nullptr);
            }
            // Stencil stays disabled in the game pipeline, so the masks are never set.
            const bool dynamicStencilMasks=receiverFixture&&!std::strcmp(receiverFixture,"dynamic-masks");
            rs.cullMode=actorCull();
            VKCHECK(createQuadPipeline(&model.pipeline,dynamicStencilMasks,stencilToggle));
            if(hdrMaterial&&std::getenv("NORTHLIGHT_TEST_HDR_COVER")){
                VkShaderModule cover{};
                if(!module("hdr-cover.vert.spv",cover))FAIL("Missing HDR cover vertex shader");
                stages[0].module=cover;
                VKCHECK(createQuadPipeline(&model.cover,dynamicStencilMasks,stencilToggle));
                vkDestroyShaderModule(device,cover,nullptr);
            }
            rs.cullMode=VK_CULL_MODE_NONE;
            ds.stencilTestEnable=VK_FALSE;
            vi.vertexBindingDescriptionCount=vi.vertexAttributeDescriptionCount=0;
            vkDestroyShaderModule(device,modelVs,nullptr);
            if(actorFs)vkDestroyShaderModule(device,actorFs,nullptr);
        }
        if(shoreBeach){
            VkShaderModule shoreTerrainVs{},shoreWorldVs{},shoreActorVs{},shoreQuadFs{};
            if(!module("shore_terrain.vert.spv",shoreTerrainVs)||!module("shore_world.vert.spv",shoreWorldVs)||
               !module("shore_actor.vert.spv",shoreActorVs)||!module("quad.frag.spv",shoreQuadFs))
                FAIL("shore beach fixture shaders in %s",shaderDir);
            VkPushConstantRange wqRange{VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(WorldQuad)};
            VkPipelineLayoutCreateInfo spli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            spli.pushConstantRangeCount=1;spli.pPushConstantRanges=&wqRange;
            VKCHECK(vkCreatePipelineLayout(device,&spli,nullptr,&shoreLayout));
            const VkDescriptorSetLayout actorLayouts[]={model.emptyLayout,model.emptyLayout,model.emptyLayout,model.dataLayout};
            spli.setLayoutCount=4;spli.pSetLayouts=actorLayouts;
            VKCHECK(vkCreatePipelineLayout(device,&spli,nullptr,&shoreActorLayout));
            auto sgp=gp;auto sds=ds;auto sblend=blend;auto scbs=cbs;
            sds.depthTestEnable=VK_TRUE;sds.depthWriteEnable=VK_TRUE;sds.depthCompareOp=VK_COMPARE_OP_LESS;
            sblend.blendEnable=VK_FALSE;scbs.pAttachments=&sblend;
            sgp.pDepthStencilState=&sds;sgp.pColorBlendState=&scbs;sgp.layout=shoreLayout;
            VkPipelineShaderStageCreateInfo sstages[2]={
                {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_VERTEX_BIT,shoreTerrainVs,"main",nullptr},
                {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_FRAGMENT_BIT,shoreQuadFs,"main",nullptr}};
            sgp.pStages=sstages;
            VKCHECK(createWorldPipeline(sgp,&shoreTerrainPipe));
            sstages[0].module=shoreWorldVs;
            VKCHECK(createWorldPipeline(sgp,&shoreWorldPipe));
            sblend.blendEnable=VK_TRUE;
            sstages[1].module=liquidFs;
            VKCHECK(createWorldPipeline(sgp,&shoreWaterPipe));
            sblend.blendEnable=VK_FALSE;
            sds.depthCompareOp=VK_COMPARE_OP_LESS_OR_EQUAL;
            sgp.layout=shoreActorLayout;
            sstages[0].module=shoreActorVs;sstages[1].module=shoreQuadFs;
            VKCHECK(createWorldPipeline(sgp,&shoreActorPipe));
            vkDestroyShaderModule(device,shoreTerrainVs,nullptr);
            vkDestroyShaderModule(device,shoreWorldVs,nullptr);
            vkDestroyShaderModule(device,shoreActorVs,nullptr);
            vkDestroyShaderModule(device,shoreQuadFs,nullptr);
        }
        vkDestroyShaderModule(device,vs,nullptr);
        vkDestroyShaderModule(device,effectFs,nullptr);
        vkDestroyShaderModule(device,liquidFs,nullptr);
    }

    // NORTHLIGHT_TEST_SUN_STEP records the world over these same images four times (frame, direction-step frame, mid-fade frame,
    // faded frame), setting the fixture sun and the layer's fade clock for each; "step" moves the sun one lattice cell at the
    // second frame, "same" keeps it. The extra frames go to <output>.sunstep, .sunfade and .sunend.
    const char* sunStepMode=std::getenv("NORTHLIGHT_TEST_SUN_STEP");
    // NORTHLIGHT_TEST_REFLECTION_RESOLUTIONS (for example "100,50,75") also records the world over the same images, once at
    // each ReflectionResolution. The output holds the last one.
    std::vector<std::string> resolutions;
    if(const char* list=std::getenv("NORTHLIGHT_TEST_REFLECTION_RESOLUTIONS")){
        std::istringstream values(list);
        for(std::string value;std::getline(values,value,',');)resolutions.push_back(value);
    }
    // NORTHLIGHT_TEST_TIDEGLASS_SHIP_FRAMES does the same with one value of NORTHLIGHT_TEST_TIDEGLASS_SHIPS per frame, separated by '|'.
    std::vector<std::string> shipFrames;
    if(const char* list=std::getenv("NORTHLIGHT_TEST_TIDEGLASS_SHIP_FRAMES")){
        std::istringstream values(list);
        for(std::string value;std::getline(values,value,'|');)shipFrames.push_back(value);
    }
    // NORTHLIGHT_TEST_CAMERA_MAPS does the same with one map per frame, separated by ','. Frames are 100 ms apart so the world cache can load.
    std::vector<std::string> cameraMaps;
    if(const char* list=std::getenv("NORTHLIGHT_TEST_CAMERA_MAPS")){
        std::istringstream values(list);
        for(std::string value;std::getline(values,value,',');)cameraMaps.push_back(value);
    }
    const unsigned sunFrames=stateRestart&&W!=::W?2u:sunStepMode?4u:std::max({1u,unsigned(resolutions.size()),unsigned(shipFrames.size()),unsigned(cameraMaps.size())});
    const struct {const char* suffix;const char* direction;const char* clock;} sunSequence[4]={
        {"","-0.3,0,0.954","1000"},{".sunstep","-0.302,0,0.954","1100"},{".sunfade","-0.302,0,0.954","1600"},{".sunend","-0.302,0,0.954","2600"}};
    for(unsigned sunFrame=0;sunFrame<sunFrames;++sunFrame){
    std::string frameOutput=output;
    if(sunStepMode){
        const auto& at=sunSequence[sunFrame];
        if(std::strcmp(sunStepMode,"contact"))_putenv_s("NORTHLIGHT_TEST_SUN_DIRECTION",std::strcmp(sunStepMode,"step")==0?at.direction:sunSequence[0].direction);
        _putenv_s("NORTHLIGHT_TEST_SUN_CLOCK_MS",at.clock);
        frameOutput+=at.suffix;
    }else if(!resolutions.empty())_putenv_s("NORTHLIGHT_TEST_REFLECTION_RESOLUTION",resolutions[sunFrame].c_str());
    else if(!shipFrames.empty())_putenv_s("NORTHLIGHT_TEST_TIDEGLASS_SHIPS",shipFrames[sunFrame].c_str());
    else if(!cameraMaps.empty()){
        _putenv_s("NORTHLIGHT_TEST_CAMERA_MAP",cameraMaps[sunFrame].c_str());
        if(sunFrame)Sleep(100);
    }
    if(sunFrame)VKCHECK(vkResetCommandPool(device,pool,0));
    // Secondaries, like the client's worker threads: the first one draws the scene's depth.
    VkCommandBufferInheritanceInfo inherit{VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO};
    inherit.renderPass=pass;inherit.subpass=0;inherit.framebuffer=framebuffer;
    // The client records its lists against one variant of the world pass and runs them in another compatible one.
    if((waterScene&&!std::strcmp(waterScene,"mixed-load"))||std::getenv("NORTHLIGHT_TEST_INHERIT_LOAD_PASS")){
        if(!resumedPass)FAIL("NORTHLIGHT_TEST_INHERIT_LOAD_PASS needs a scene with a LOAD pass");
        inherit.renderPass=resumedPass;
    }
    if(dynamicDepth&&effectPipe&&std::getenv("NORTHLIGHT_TEST_DYNAMIC_DEPTH_CONCURRENT")){
        VkCommandPool workerPools[2]{};
        VkCommandBuffer workerBuffers[2]{};
        VkResult results[2]{};
        std::thread workers[2];
        for(unsigned i=0;i<2;++i){
            VKCHECK(vkCreateCommandPool(device,&cpi,nullptr,&workerPools[i]));
            auto allocate=cai;
            allocate.commandPool=workerPools[i];
            allocate.level=VK_COMMAND_BUFFER_LEVEL_SECONDARY;
            allocate.commandBufferCount=1;
            VKCHECK(vkAllocateCommandBuffers(device,&allocate,&workerBuffers[i]));
        }
        std::promise<void> start;
        std::promise<void> recorded[2];
        const auto ready=start.get_future().share();
        for(unsigned i=0;i<2;++i)workers[i]=std::thread([&,i]{
            VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            begin.flags=VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
            begin.pInheritanceInfo=&inherit;
            const auto commands=workerBuffers[i];
            results[i]=vkBeginCommandBuffer(commands,&begin);
            if(results[i]!=VK_SUCCESS){recorded[i].set_value();return;}
            const VkViewport viewport{0,0,float(W),float(H),0,1};
            const VkRect2D scissor{{0,0},{W,H}};
            const Quad quad{{0,0,1,1},{1,1,1,1},Box};
            vkCmdSetViewport(commands,0,1,&viewport);
            vkCmdSetScissor(commands,0,1,&scissor);
            vkCmdBindPipeline(commands,VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
            setFixtureDepth(commands,VK_FALSE,VK_COMPARE_OP_NEVER);
            vkCmdPushConstants(commands,quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof quad,&quad);
            recorded[i].set_value();
            ready.wait();
            vkCmdDraw(commands,4,1,0,0);
            results[i]=vkEndCommandBuffer(commands);
        });
        for(auto& command:recorded)command.get_future().wait();
        start.set_value();
        for(auto& worker:workers)worker.join();
        for(unsigned i=0;i<2;++i){
            vkDestroyCommandPool(device,workerPools[i],nullptr);
            VKCHECK(results[i]);
        }
    }
    // The sky secondary begins and ends its own query. The primary has no active query to inherit.
    VkCommandBufferBeginInfo sbi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    sbi.flags=VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT|VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;sbi.pInheritanceInfo=&inherit;
    if((terrainShader||materialFrame)&&std::getenv("NORTHLIGHT_TEST_TERRAIN_REUSABLE"))sbi.flags=VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
    if(spellFogConsumer&&!std::strcmp(spellFog,"consumer-layer-simultaneous"))
        sbi.flags=VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT|VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT;
    if(model.hostCount)std::memset(model.hostCount,0,sizeof(uint32_t));   // the last frame's GPU copy filled it
    // NORTHLIGHT_TEST_WORLD_DIRECT draws the world straight into the primary, as the client does in some buildings.
    const bool direct=std::getenv("NORTHLIGHT_TEST_WORLD_DIRECT")!=nullptr;
    // NORTHLIGHT_TEST_WORLD_PREPASS_QUERY draws and asks for visibility in the inline pass that clears the world, then
    // executes the secondaries in a second pass that loads it.
    const bool prepassQuery=std::getenv("NORTHLIGHT_TEST_WORLD_PREPASS_QUERY")!=nullptr;
    if((direct||prepassQuery)&&!directQueryPool){
        VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        info.queryType=VK_QUERY_TYPE_OCCLUSION;info.queryCount=1;
        VKCHECK(vkCreateQueryPool(device,&info,nullptr,&directQueryPool));
    }
    const auto recordWorld=[&](VkCommandBuffer* secondaries)->int{
    for(unsigned i=0;i<secondaryCount;++i){
        if(!direct)VKCHECK(vkBeginCommandBuffer(secondaries[i],&sbi));
        if(i==0&&waterDiscard&&std::strstr(waterScene,"clear")){
            VkClearAttachment stencil{VK_IMAGE_ASPECT_STENCIL_BIT};
            VkClearRect rect{{{0,0},{W,H}},0,1};
            vkCmdClearAttachments(secondaries[i],1,&stencil,1,&rect);
        }
        if(materialShader&&i==1){
            vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
            setFixtureDepth(secondaries[i],!blobDecal&&!std::getenv("NORTHLIGHT_TEST_WMO_BLEND"),VK_COMPARE_OP_LESS,VK_TRUE,!menuGeometry);
            vkCmdBindDescriptorSets(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,quadLayout,0,4,material.sets,0,nullptr);
            if(terrainShader||menuGeometry||materialFrame){
                vkCmdBindVertexBuffers(secondaries[i],0,1,&material.buffer,&StockMaterialData::VertexOffset);
                vkCmdBindIndexBuffer(secondaries[i],material.buffer,StockMaterialData::IndexOffset,VK_INDEX_TYPE_UINT16);
            }
            if(decal.stagedPages&&decal.drawRain(device,secondaries[i]))return 1;
            if(skyEmitter){
                const auto cmd=secondaries[i];
                vkCmdBindVertexBuffers(cmd,0,1,&material.buffer,&StockMaterialData::VertexOffset);
                vkCmdBindIndexBuffer(cmd,material.buffer,StockMaterialData::IndexOffset,VK_INDEX_TYPE_UINT16);
                const VkViewport vp{0,0,float(W),float(H),1023.f/1024.f,1.f};
                const VkRect2D rect{{0,0},{W,H}};
                const uint32_t push[32]{};
                vkCmdSetViewport(cmd,0,1,&vp);vkCmdSetScissor(cmd,0,1,&rect);
                setFixtureDepth(cmd,VK_FALSE,VK_COMPARE_OP_LESS_OR_EQUAL);
                vkCmdPushConstants(cmd,quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof push,push);
                if(std::getenv("NORTHLIGHT_TEST_SKY_DIRECT")){
                    vkCmdDrawIndexed(cmd,4,1,0,0,1);
                    vkCmdDrawIndexed(cmd,4,1,0,0,2);
                }else vkCmdDrawIndexedIndirectCount(cmd,material.buffer,StockMaterialData::IndirectOffset,
                    material.buffer,StockMaterialData::CountOffset,2,sizeof(VkDrawIndexedIndirectCommand));
            }else
            for(unsigned draw=0;draw<2;++draw){
                // NORTHLIGHT_TEST_BACKDROP_FULL: both draws fill the target, as a menu backdrop's draws do.
                const bool full=std::getenv("NORTHLIGHT_TEST_BACKDROP_FULL")!=nullptr;
                const VkViewport viewport{float(full?0:draw*W/2),0,float(full?W:W/2),float(H),0,1};
                const bool split=materialFrame||!full;
                const VkRect2D scissor{{int32_t(split?draw*W/2:0),0},{split?W/2:W,H}};
                vkCmdSetViewport(secondaries[i],0,1,&viewport);
                vkCmdSetScissor(secondaries[i],0,1,&scissor);
                if(decal.inlineSet)   // the client's path: a set 0 of its own, rewritten per draw
                    vkCmdBindDescriptorSets(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,quadLayout,0,1,
                                            draw?&decal.inlineSet:&material.sets[0],0,nullptr);
                if(questArt){
                    if(!draw)continue;
                    const auto cmd=secondaries[i];
                    vkCmdBindVertexBuffers(cmd,0,1,&material.buffer,&StockMaterialData::MarkerVertices);
                    vkCmdBindIndexBuffer(cmd,material.buffer,StockMaterialData::MarkerIndices,VK_INDEX_TYPE_UINT16);
                    if(std::getenv("NORTHLIGHT_TEST_QUEST_INDIRECT"))
                        vkCmdDrawIndexedIndirectCount(cmd,material.buffer,StockMaterialData::IndirectOffset,
                            material.buffer,StockMaterialData::CountOffset,1,sizeof(VkDrawIndexedIndirectCommand));
                    else vkCmdDrawIndexed(cmd,StockMaterialData::MarkerCount,1,0,0,1);
                }else if(materialFrame){
                    if(!grassFrame||draw)vkCmdDrawIndexed(secondaries[i],3,1,0,0,draw);
                }else if(terrainShader)
                    vkCmdDrawIndexedIndirectCount(secondaries[i],material.buffer,
                        StockMaterialData::IndirectOffset+draw*sizeof(VkDrawIndexedIndirectCommand),
                        material.buffer,StockMaterialData::CountOffset,1,sizeof(VkDrawIndexedIndirectCommand));
                else vkCmdDraw(secondaries[i],menuGeometry||std::getenv("NORTHLIGHT_TEST_WMO_GEOMETRY")?3:4,1,0,draw);
            }
        }
        if(groundPlane&&i==0){
            // Above the camera it is a ceiling, with the sky below it.
            const bool overhead=std::atof(groundPlane)>0;
            const VkClearRect sky{{{0,overhead?int32_t(H/2):0},{W,H/2}},0,1};
            VkClearAttachment clears[2]{{VK_IMAGE_ASPECT_DEPTH_BIT,0,{}},{VK_IMAGE_ASPECT_COLOR_BIT,0,{}}};
            clears[0].clearValue.depthStencil={Sky,0};
            clears[1].clearValue.color={{.3f,.4f,.7f,.375f}};
            vkCmdClearAttachments(secondaries[i],2,clears,1,&sky);
            clears[1].clearValue.color={{.5f,.45f,.35f,.375f}};
            // NORTHLIGHT_TEST_GROUND_WALL=<yards> puts an upright wall across the whole view instead.
            const char* wall=std::getenv("NORTHLIGHT_TEST_GROUND_WALL");
            for(unsigned y=wall||overhead?0:H/2;y<(overhead&&!wall?H/2:H);++y){
                const VkClearRect row{{{0,int32_t(y)},{W,1}},0,1};
                clears[0].clearValue.depthStencil={wall?2500.f/(2500.f-.2f)*(1.f-.2f/float(std::atof(wall))):groundDepth(y,0),0};
                vkCmdClearAttachments(secondaries[i],2,clears,1,&row);
            }
        }
        // NORTHLIGHT_TEST_SKY_COLOR=<r>,<g>,<b> paints the upper half, which is sky in the reflection scenes.
        if(const char* skyColor=reflectionScene&&i==0?std::getenv("NORTHLIGHT_TEST_SKY_COLOR"):nullptr){
            VkClearAttachment paint{VK_IMAGE_ASPECT_COLOR_BIT,0,{}};
            paint.clearValue.color={{1.f,1.f,1.f,.375f}};
            std::sscanf(skyColor,"%f,%f,%f",paint.clearValue.color.float32,paint.clearValue.color.float32+1,paint.clearValue.color.float32+2);
            const VkClearRect upper{{{0,0},{W,H/2}},0,1};
            vkCmdClearAttachments(secondaries[i],1,&paint,1,&upper);
        }
        if(!colorOnly&&i==0&&!reflectionScene&&!groundPlane&&!shoreBeach){
            VkClearAttachment clear{VK_IMAGE_ASPECT_DEPTH_BIT,0,{}};
            clear.clearValue.depthStencil={Box,0};
            VkClearRect box{{{int32_t(W*3/8),H*3/8},{W/4,H/3}},0,1};
            const bool flatShadowPlane=shadowActor||(hazePose&&
                (!std::strcmp(hazePose,"static-sun-far")||!std::strcmp(hazePose,"static-sun-blend")));
            if(hazePose&&!std::strcmp(hazePose,"static-sun-contact")){
                // Flat floor below the horizon and a post four yards away, absent from the caster cache.
                VkClearAttachment surface[2]{clear,{VK_IMAGE_ASPECT_COLOR_BIT,0,{}}};
                const auto paint=[&](VkRect2D area,float distance,float red){
                    surface[0].clearValue.depthStencil={.94f*2500.f/(2500.f-.2f)*(1.f-.2f/distance),0};
                    surface[1].clearValue.color={{red,.45f,.35f,.375f}};
                    const VkClearRect rect{area,0,1};
                    vkCmdClearAttachments(secondaries[i],2,surface,1,&rect);
                };
                for(int y=91;y<int(H);++y)paint({{0,y},{W,1}},244.f/(y-90),.5f);
                paint({{156,107},{8,44}},3.98f,.25f);
            }else if(!flatShadowPlane)vkCmdClearAttachments(secondaries[i],1,&clear,1,&box);
            if(std::getenv("NORTHLIGHT_TEST_AO_GROOVE")){
                clear.clearValue.depthStencil={Background,0};
                VkClearRect groove{{{int32_t(W/2-6),H*3/8},{12,H/3}},0,1};
                vkCmdClearAttachments(secondaries[i],1,&clear,1,&groove);
            }
            clear.clearValue.depthStencil={Sky,0};
            VkClearRect sky{{{0,0},{W,H/4}},0,1};
            vkCmdClearAttachments(secondaries[i],1,&clear,1,&sky);
            if(hazePose&&!std::strcmp(hazePose,"night-ridge")){
                // Ordinary far plane, WDL seam, receding ridge and clear sky.
                const float depths[]={.94f,1022.f/1024,1022.6f/1024,1.f};
                for(int band=0;band<4;++band){
                    VkClearRect stripe{{{band*int(W/4),int(H/4)},{W/4,H/2}},0,1};
                    clear.clearValue.depthStencil={depths[band],0};
                    vkCmdClearAttachments(secondaries[i],1,&clear,1,&stripe);
                }
            }
        }
        if(bloomScene&&i==0){
            VkClearAttachment light{VK_IMAGE_ASPECT_COLOR_BIT,0,{}};
            light.clearValue.color={{1.f,1.f,1.f,.375f}};
            VkClearRect emitter{{{112,80},{16,16}},0,1};
            vkCmdClearAttachments(secondaries[i],1,&light,1,&emitter);
            light.clearValue.color={{.6f,.6f,.6f,.375f}};
            emitter.rect.offset.x=208;
            vkCmdClearAttachments(secondaries[i],1,&light,1,&emitter);
        }
        if(spellFog&&i==1&&!spellFogInline){
            const VkViewport viewport{0,0,float(W),float(H),0.f,1.f};const VkRect2D scissor{{0,0},{W,H}};
            vkCmdSetViewport(secondaries[i],0,1,&viewport);
            vkCmdSetScissor(secondaries[i],0,1,&scissor);
            if(spellFogConsumer)fogConsumer.draw(secondaries[i]);
            else{
                vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
                setFixtureDepth(secondaries[i],VK_FALSE);
                const Quad glow{{-.9f,-.6f,.9f,.6f},{.6f,.4f,.25f,.5f},.895f};
                vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof glow,&glow);
                vkCmdDraw(secondaries[i],4,1,0,0);
            }
            VkClearAttachment late{VK_IMAGE_ASPECT_COLOR_BIT,0,{}};
            late.clearValue.color={{.7f,.2f,.3f,.5f}};
            const VkClearRect receiver{{{int32_t(W/8),H/3},{W/8,H/3}},0,1};
            vkCmdClearAttachments(secondaries[i],1,&late,1,&receiver);
        }
        if(quads&&nameMaskFixture&&i==1&&namePipe){
            const Quad q{{-.4f,-.2f,-.25f,.1556f},{.1f,.1f,.1f,1.f},.5f};
            const VkViewport viewport{0,0,float(W),float(H),0.f,1.f};const VkRect2D scissor{{0,0},{W,H}};
            vkCmdSetViewport(secondaries[i],0,1,&viewport);
            vkCmdSetScissor(secondaries[i],0,1,&scissor);
            vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,namePipe);
            vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof q,&q);
            vkCmdDraw(secondaries[i],4,1,0,0);
        }
        if(quads&&(i==1||i==2)&&!waterScene&&!nameMaskFixture){
            // Below the sky (NDC y from -.5), in front of everything (depth .5); 1: effect, left half; 2: water, right half.
            const bool coverSky=hazePose&&!std::strcmp(hazePose,"sky-clouds-covered");
            // NORTHLIGHT_TEST_EFFECT_ALPHA: the effect quad's alpha (default 1), for a partly covered effect pixel.
            const char* effectAlpha=std::getenv("NORTHLIGHT_TEST_EFFECT_ALPHA");
            const float alpha=i==1&&effectAlpha?float(std::atof(effectAlpha)):1.f;
            Quad q=coverSky?Quad{{i==1?-1.f:.55f,-1.f,i==1?-.55f:1.f,-.55f},{1,1,1,1},.5f}:
                Quad{{i==1?-1.f:0.f,-.5f,i==1?0.f:1.f,1.f},{1.f,1.f,1.f,alpha},.5f};
            if(groundPlane)q=Quad{{i==1?-.95f:.65f,.3f,i==1?-.65f:.95f,.9f},{.8f,.3f,.2f,alpha},.5f};
            VkViewport viewport{0,0,float(W),float(H),0.f,1.f};VkRect2D scissor{{0,0},{W,H}};
            if(i==1&&(fogTorch||fogWeb)){
                q.color[0]=fogTorch?(std::getenv("NORTHLIGHT_TEST_HDR_TORCH")?.95f:.55f):0.f;
                q.color[1]=fogTorch?.16f:0.f;
                q.color[2]=0.f;
            }
            // The layer uses primitive count for intensity. Keep the heavy
            // weather draw off the visible scene so frost has an isolated witness.
            if(frostWarmup)scissor.extent={1,1};
            vkCmdSetViewport(secondaries[i],0,1,&viewport);
            vkCmdSetScissor(secondaries[i],0,1,&scissor);
            vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,i==1?effectPipe:liquidPipe);
            setFixtureDepth(secondaries[i],VK_FALSE);
            vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof q,&q);
            vkCmdDraw(secondaries[i],4,frostWarmup?10000:1,0,0);
            if(dynamicDepth&&i==1&&std::getenv("NORTHLIGHT_TEST_DYNAMIC_DEPTH_KEYS")){
                setFixtureDepth(secondaries[i],VK_FALSE);
                vkCmdDraw(secondaries[i],4,1,0,0);
                vkCmdSetDepthCompareOpEXT(secondaries[i],VK_COMPARE_OP_NEVER);
                vkCmdDraw(secondaries[i],4,1,0,0);
                vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,staticDepthProbe);
                vkCmdDraw(secondaries[i],0,1,0,0);
                vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
                setFixtureDepth(secondaries[i],VK_FALSE,VK_COMPARE_OP_NEVER);
                vkCmdDraw(secondaries[i],4,1,0,0);
            }
        }
        if(shoreBeach&&(i==0||i==2)){
            const VkViewport viewport=std::getenv("NORTHLIGHT_TEST_SHORE_VIEWPORT")?
                VkViewport{.375f,.25f,float(W),float(H),.125f,.875f}:VkViewport{0,0,float(W),float(H),0,1};
            const VkRect2D scissor{{0,0},{W,H}};
            vkCmdSetViewport(secondaries[i],0,1,&viewport);
            vkCmdSetScissor(secondaries[i],0,1,&scissor);
            float cam[4]{0.f,0.f,0.f,0.f};
            if(const char* at=std::getenv("NORTHLIGHT_TEST_CAMERA_POSITION"))std::sscanf(at,"%f,%f,%f",cam,cam+1,cam+2);
            const float slopeX=std::getenv("NORTHLIGHT_TEST_SHORE_TERRAIN_SLOPE_X")?float(std::atof(std::getenv("NORTHLIGHT_TEST_SHORE_TERRAIN_SLOPE_X"))):0.f;
            const float waterSlopeX=std::getenv("NORTHLIGHT_TEST_SHORE_WATER_SLOPE_X")?float(std::atof(std::getenv("NORTHLIGHT_TEST_SHORE_WATER_SLOPE_X"))):slopeX;
            const bool flatShelf=std::getenv("NORTHLIGHT_TEST_SHORE_FLAT")!=nullptr;
            const bool noTerrain=std::getenv("NORTHLIGHT_TEST_SHORE_NO_TERRAIN")!=nullptr;
            const auto drawWorld=[&](VkPipeline pipe,VkPipelineLayout layout,const WorldQuad& wq,bool indexed,uint32_t firstInst){
                vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,pipe);
                setFixtureDepth(secondaries[i],VK_TRUE,firstInst?VK_COMPARE_OP_LESS_OR_EQUAL:VK_COMPARE_OP_LESS);
                if(firstInst)vkCmdBindDescriptorSets(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,layout,3,1,&model.set,0,nullptr);
                if(indexed)vkCmdBindIndexBuffer(secondaries[i],model.buffer,ModelData::IndexOffset,VK_INDEX_TYPE_UINT16);
                vkCmdPushConstants(secondaries[i],layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof wq,&wq);
                if(indexed)vkCmdDrawIndexed(secondaries[i],4,1,0,0,firstInst);
                else vkCmdDraw(secondaries[i],4,1,0,0);
            };
            if(i==0){
                const VkClearRect sky{{{0,0},{W,H}},0,1};
                VkClearAttachment clears[2]{{VK_IMAGE_ASPECT_DEPTH_BIT,0,{}},{VK_IMAGE_ASPECT_COLOR_BIT,0,{}}};
                clears[0].clearValue.depthStencil={Sky,0};
                clears[1].clearValue.color={{.3f,.4f,.7f,.375f}};
                vkCmdClearAttachments(secondaries[i],2,clears,1,&sky);
                // A zero-index draw supplies the set 3 projection through noteDraw, with no actor replay op.
                // Keep a one-index opaque witness where the test also needs model fog inputs.
                const WorldQuad witness{};
                vkCmdPushConstants(secondaries[i],shoreActorLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof witness,&witness);
                vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,shoreActorPipe);
                setFixtureDepth(secondaries[i],VK_TRUE,VK_COMPARE_OP_LESS_OR_EQUAL);
                vkCmdBindDescriptorSets(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,shoreActorLayout,3,1,&model.set,0,nullptr);
                vkCmdBindIndexBuffer(secondaries[i],model.buffer,ModelData::IndexOffset,VK_INDEX_TYPE_UINT16);
                vkCmdDrawIndexed(secondaries[i],std::getenv("NORTHLIGHT_TEST_SHORE_EMPTY_ACTORS")?0u:1u,1,0,0,1);
                const VkPipeline tPipe=noTerrain?shoreWorldPipe:shoreTerrainPipe;
                const float x0=cam[0]+4.f,dx=20.f;
                const float zAtX0=-1.5f+slopeX*(x0-10.f);
                if(flatShelf){
                    const WorldQuad dry{{x0,-10.f,-1.45f,0.f},{.62f,.56f,.42f,1.f},{dx,0.f,0.f,0.f},{0.f,10.f,0.f,0.f},{cam[0],cam[1],cam[2],0.f}};
                    const WorldQuad wet{{x0,0.f,-1.5f,0.f},{.62f,.56f,.42f,1.f},{dx,0.f,0.f,0.f},{0.f,10.f,-.8f,0.f},{cam[0],cam[1],cam[2],0.f}};
                    drawWorld(tPipe,shoreLayout,dry,false,0);
                    drawWorld(tPipe,shoreLayout,wet,false,0);
                }else{
                    const WorldQuad beach{{x0,-10.f,zAtX0+.8f,0.f},{.62f,.56f,.42f,1.f},{dx,0.f,slopeX*dx,0.f},{0.f,20.f,-1.6f,0.f},{cam[0],cam[1],cam[2],0.f}};
                    drawWorld(tPipe,shoreLayout,beach,false,0);
                }
                if(std::getenv("NORTHLIGHT_TEST_SHORE_DOCK")){
                    const float dx0=cam[0]+5.5f,ddx=2.f;
                    const float dz0=-1.5f+slopeX*(dx0-10.f)+.16f+.10f;
                    const WorldQuad dock{{dx0,-2.f,dz0,0.f},{.45f,.32f,.20f,1.f},{ddx,0.f,slopeX*ddx,0.f},{0.f,4.f,-.32f,0.f},{cam[0],cam[1],cam[2],0.f}};
                    drawWorld(shoreWorldPipe,shoreLayout,dock,false,0);
                }
                if(std::getenv("NORTHLIGHT_TEST_SHORE_AO_POST")){
                    const float px=cam[0]+8.0f;
                    const WorldQuad post{{px,-1.5f,-2.0f,0.f},{.35f,.35f,.35f,1.f},{0.f,4.f,0.f,0.f},{0.f,0.f,1.5f,0.f},{cam[0],cam[1],cam[2],0.f}};
                    drawWorld(shoreWorldPipe,shoreLayout,post,false,0);
                }
                if(std::getenv("NORTHLIGHT_TEST_SHORE_ACTOR")){
                    const float ax0=cam[0]+5.5f,adx=2.f;
                    const float az0=-1.5f+slopeX*(ax0-10.f)+.12f+.10f;
                    const WorldQuad feet{{ax0,-1.5f,az0,0.f},{.35f,.50f,.70f,1.f},{adx,0.f,slopeX*adx,0.f},{0.f,3.3f,-.264f,0.f},{cam[0],cam[1],cam[2],0.f}};
                    drawWorld(shoreActorPipe,shoreActorLayout,feet,true,1);
                }
            }
            if(i==2){
                const float x0=cam[0]+4.f,dx=20.f;
                const float wz0=-1.5f+waterSlopeX*(x0-10.f);
                const WorldQuad waterQ{{x0,-2.f,wz0,0.f},{.12f,.38f,.48f,.625f},{dx,0.f,waterSlopeX*dx,0.f},{0.f,12.f,0.f,0.f},{cam[0],cam[1],cam[2],0.f}};
                drawWorld(shoreWaterPipe,shoreLayout,waterQ,true,0);
            }
        }
        const bool contactStrip=waterScene&&!std::strcmp(waterScene,"surface-contact");
        const bool prefix=waterScene&&!shoreBeach&&!contactStrip&&i==(mixedWater?2u:1u);
        const bool water=waterScene&&!shoreBeach&&i==2;
        const bool afterWater=waterScene&&!shoreBeach&&!contactStrip&&i==3&&!reflectionScene;
        if(ceiling&&i==3&&std::getenv("NORTHLIGHT_TEST_WATER_OVERLAY")){
            // A see-through draw between a diving camera and the ground, like an air bubble.
            const Quad bubble{{-.3f,.1f,-.1f,.25f},{.9f,.5f,.1f,.45f},.25f};
            const VkViewport whole{0,0,float(W),float(H),0,1};const VkRect2D all{{0,0},{W,H}};
            vkCmdSetViewport(secondaries[i],0,1,&whole);
            vkCmdSetScissor(secondaries[i],0,1,&all);
            vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,overlayPipe);
            setFixtureDepth(secondaries[i],VK_FALSE);
            vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof bubble,&bubble);
            vkCmdDraw(secondaries[i],4,1,0,0);
        }
        if(prefix||water||afterWater){
            const VkViewport viewport{0,0,float(W),float(H),0,1};const VkRect2D scissor{{0,0},{W,H}};
            vkCmdSetViewport(secondaries[i],0,1,&viewport);
            vkCmdSetScissor(secondaries[i],0,1,&scissor);
            if(prefix){
                const Quad q=reflectionScene?Quad{{reflectionFullOccluder?-.95f:-.48f,-.75f,
                                                   reflectionFullOccluder?.95f:.48f,.32f},{.97f,.17f,.08f,1.f},reflectionWallDepth}
                                            :Quad{{-1.f,-.5f,1.f,1.f},{.25f,.5f,.75f,1.f},distantWater?.9999f:LiquidPrefixDepth};
                vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
                setFixtureDepth(secondaries[i],VK_TRUE);
                vkCmdBindIndexBuffer(secondaries[i],model.buffer,ModelData::IndexOffset,VK_INDEX_TYPE_UINT16);
                vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof q,&q);
                vkCmdDrawIndexedIndirectCount(secondaries[i],model.buffer,ModelData::IndirectOffset,
                                               model.buffer,ModelData::CountOffset,1,sizeof(VkDrawIndexedIndirectCommand));
                if(receiverPools&&std::strstr(waterScene,"-post")){
                    // A post 1.5 yards away stands in front of the left pool.
                    const float red=std::strstr(waterScene,"-post-red")?1.f:0.f;
                    const Quad post{{-.4f,-.2f,-.3f,.98f},{red,1.f-red,0.f,1.f},.86673f};
                    vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof post,&post);
                    vkCmdDraw(secondaries[i],4,1,0,0);
                }
                if(reed){
                    const Quad stem{{-.39375f,-.2f,-.3125f,.98f},{0.f,1.f,0.f,1.f},.86673f};
                    vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof stem,&stem);
                    vkCmdDraw(secondaries[i],4,1,0,0);
                }
            }
            if(water){
                if(mixedReceiver){
                    // The receiver is part of the same recording as the first liquid draw.
                    const Quad room{{-.65f,.4f,-.35f,.8f},{.3f,.3f,.3f,.375f},.5f};
                    vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,model.pipeline);
                    setFixtureDepth(secondaries[i],VK_TRUE,VK_COMPARE_OP_LESS_OR_EQUAL);
                    vkCmdBindDescriptorSets(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,model.layout,3,1,&model.set,0,nullptr);
                    vkCmdPushConstants(secondaries[i],model.layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof room,&room);
                    vkCmdDrawIndexed(secondaries[i],4,1,0,0,1);
                }
                if(biasedViewport||insetViewport){
                    const float offset=insetViewport?2.f:.4921875f;
                    const VkViewport liquidViewport{offset,offset,float(W),float(H),0,1};
                    vkCmdSetViewport(secondaries[i],0,1,&liquidViewport);
                }
                // Column 75 starts the verified pool. Column 74 shares its half-size sample.
                const bool boundary=receiverPools&&std::strstr(waterScene,"-boundary");
                const float split=2.f*75.f/320.f-1.f;
                Quad q=ceiling?Quad{{-.94f,-.98f,.94f,-.18f},{.12f,.4f,.42f,.625f},-4.f}
                                            :reflectionScene?Quad{{-.94f,.18f,boundary?split:poolSeam?.00625f:receiverPools?-.08f:.94f,.98f},{.12f,.4f,.42f,.625f},boundary?.98f:1.f}
                                            :Quad{{0.f,-.5f,1.f,1.f},{.75f,.25f,.5f,surface?.625f:1.f},distantWater?.99945f:.35f};
                // A two-pixel strip touches the shadow on one bank and continues onto unshadowed ground.
                if(contactStrip)q=Quad{{-.075f,.58f,-.0625f,.78f},{.5f,.45f,.35f,.625f},.8926f};
                // NORTHLIGHT_TEST_WATER_HIDDEN_FRAMES: for that many frames the water is drawn behind the ground.
                static int hiddenFrames=std::getenv("NORTHLIGHT_TEST_WATER_HIDDEN_FRAMES")?std::atoi(std::getenv("NORTHLIGHT_TEST_WATER_HIDDEN_FRAMES")):0;
                if(hiddenFrames>0){--hiddenFrames;q.depth=LiquidPrefixDepth+.1f;}
                vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,liquidPipe);
                setFixtureDepth(secondaries[i],VK_TRUE);
                if(!mixedWater)vkCmdBindIndexBuffer(secondaries[i],model.buffer,ModelData::IndexOffset,VK_INDEX_TYPE_UINT16);
                vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof q,&q);
                vkCmdDrawIndexed(secondaries[i],4,1,0,0,0);
                if(receiverPools){
                    const Quad lower{{boundary?split:poolSeam?.00625f:.08f,.18f,.94f,.98f},{.12f,.4f,.42f,.625f},boundary?1.f:3.f};
                    vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof lower,&lower);
                    vkCmdDrawIndexed(secondaries[i],4,1,0,0,0);
                }
                if(mixedPools){
                    // The magma shaders draw a magma pool and a slime pool, both in front of the deepest pool.
                    const Quad pools[]={{{.5f,.5f,.94f,.98f},{.9f,.12f,.03f,.625f},2.f},
                                        {{.08f,.5f,.3f,.98f},{.2f,.7f,.1f,.625f},2.5f}};
                    vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,magmaPipe);
                    for(const auto& pool:pools){
                        vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof pool,&pool);
                        vkCmdDrawIndexed(secondaries[i],4,1,0,0,0);
                    }
                }
                if(magmaScene){
                    const bool equalDepth=std::strstr(waterScene,"equal-colour")!=nullptr;
                    // The fixture magma vertex program adds .0001 to clip depth.
                    Quad lava{{-.94f,-.5f,.22f,.98f},{.9f,.12f,.03f,.625f},equalDepth?LiquidPrefixDepth-.0001f:.45f};
                    vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,magmaPipe);
                    if(texturedMagma){
                        if(!std::strstr(waterScene,"-whole")){
                            // The left part binds no texture; the right part is a second draw with one.
                            lava.rect[2]=-.4f;
                            vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof lava,&lava);
                            vkCmdDrawIndexed(secondaries[i],4,1,0,0,0);
                            lava.rect[0]=-.4f;lava.rect[2]=.22f;
                        }
                        vkCmdBindDescriptorSets(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,skyBillLayout,0,1,&skyBillSet,0,nullptr);
                    }
                    vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof lava,&lava);
                    vkCmdDrawIndexed(secondaries[i],4,1,0,0,0);
                }
            }
            if(afterWater){
                const Quad q{{-.8f,0.f,.8f,.25f},{.1f,.9f,.3f,1.f},.6f};
                vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
                setFixtureDepth(secondaries[i],VK_TRUE);
                vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof q,&q);
                vkCmdDraw(secondaries[i],4,1,0,0);
                if(surface){
                    // This opaque draw writes the liquid depth inside the liquid shader's discard region.
                    const Quad hole{{.35f,.35f,.42f,.55f},{.9f,.2f,.15f,.31f},.35f};
                    const Quad foreground{{.22f,.58f,.33f,.72f},{.7f,.8f,.14f,.4f},.25f};
                    vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,opaquePipe);
                    if(magmaScene&&std::strstr(waterScene,"-heat")){
                        // A striped wall above the pool and a closer post across the plume.
                        for(int x=112;x<192;x+=8){
                            const Quad stripe{{x/160.f-1,-1.f,(x+4)/160.f-1,-.5f},{.12f,.8f,.4f,.75f},.98f};
                            vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof stripe,&stripe);
                            vkCmdDraw(secondaries[i],4,1,0,0);
                        }
                        const Quad post{{.05f,-1.f,.1f,-.5f},{.9f,.7f,.2f,.5f},.25f};
                        vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof post,&post);
                        vkCmdDraw(secondaries[i],4,1,0,0);
                    }
                    for(const auto& item:{hole,foreground}){
                        vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof item,&item);
                        vkCmdDraw(secondaries[i],4,1,0,0);
                    }
                    const Quad overlay{{.60f,.48f,.80f,.62f},{.12f,.8f,.1f,.45f},.25f};
                    vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,overlayPipe);
                    vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof overlay,&overlay);
                    const char* overlayMode=std::getenv("NORTHLIGHT_TEST_WATER_OVERLAY");
                    if(!overlayMode||std::strcmp(overlayMode,"none"))vkCmdDraw(secondaries[i],4,1,0,0);
                    if(magmaScene){
                        const Quad translucent{{-.82f,.46f,-.6f,.63f},{.12f,.8f,.1f,.45f},.25f};
                        vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof translucent,&translucent);
                        vkCmdDraw(secondaries[i],4,1,0,0);
                    }
                }
            }
        }
        if(skyBand&&i==(std::strstr(skyBand,"with-water")?2u:1u)){
            const VkViewport skyVp{0,0,float(W),float(H),1023.f/1024.f,1.f};
            const VkRect2D skySc{{0,0},{W,H}};
            vkCmdSetViewport(secondaries[i],0,1,&skyVp);
            vkCmdSetScissor(secondaries[i],0,1,&skySc);
            vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,skyBgPipe);
            setFixtureDepth(secondaries[i],VK_FALSE,VK_COMPARE_OP_ALWAYS,VK_FALSE);
            const Quad bg{{-1.f,-1.f,1.f,-.5f},{.15f,.25f,.45f,1.f},.5f};
            vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof bg,&bg);
            vkCmdDraw(secondaries[i],4,1,0,0);
            if(std::strstr(skyBand,"cloud")){
                vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,skyFgPipe);
                const Quad cloud{{0.f,-1.f,1.f,-.5f},{.85f,.85f,.85f,.5f},.5f};
                vkCmdPushConstants(secondaries[i],quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof cloud,&cloud);
                vkCmdDraw(secondaries[i],4,1,0,0);
            }
            if(skyBillPipe){
                vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,skyBillPipe);
                vkCmdBindDescriptorSets(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,skyBillLayout,0,1,&skyBillSet,0,nullptr);
                const Quad bill{{-.6f,-.95f,-.2f,-.6f},{1.f,1.f,0.f,1.f},.5f};
                vkCmdPushConstants(secondaries[i],skyBillLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof bill,&bill);
                if(skyQueryPool)vkCmdBeginQuery(secondaries[i],skyQueryPool,0,0);
                vkCmdDraw(secondaries[i],4,1,0,0);
                if(skyQueryPool)vkCmdEndQuery(secondaries[i],skyQueryPool,0);
            }
        }
        if(i==5&&!mixedReceiver&&!shoreBeach){
            Quad q=indirectActor?Quad{{-.325f,0.f,-.275f,.55f},{1,1,1,.375f},Box}
                :actorScene?Quad{{.415f,0.f,.465f,.55f},{1,1,1,.375f},Box}
                                   :std::getenv("NORTHLIGHT_TEST_RECEIVER_MARKS")   // lower and darker, on the lamps' receivers
                                        ?Quad{{-.1f,.4f,.1f,.8f},{.3f,.3f,.3f,.375f},Background-.001f}:Quad{{-.1f,-.1f,.1f,.1f},{1,1,1,.375f},Box};
            if(std::getenv("NORTHLIGHT_TEST_HDR_OPAQUE")){q.color[0]=1.7f;q.color[1]=.4f;q.color[2]=.15f;}
            if(shadowActor&&std::getenv("NORTHLIGHT_TEST_ACTOR_DISTANCE"))q.depth=float(std::atof(std::getenv("NORTHLIGHT_TEST_ACTOR_DISTANCE")));
            const VkViewport viewport{0,0,float(W),float(H),0,shadowActor&&!reflectionScene?.94f:1.f};const VkRect2D scissor{{0,0},{W,H}};
            vkCmdSetViewport(secondaries[i],0,1,&viewport);
            vkCmdSetScissor(secondaries[i],0,1,&scissor);
            vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,model.pipeline);
            setFixtureDepth(secondaries[i],VK_TRUE,VK_COMPARE_OP_LESS_OR_EQUAL);
            if(dynamicDepth)vkCmdSetCullModeEXT(secondaries[i],actorCull());
            if(stencilToggle)vkCmdSetStencilTestEnableEXT(secondaries[i],!std::strcmp(receiverFixture,"stencil-toggle-on"));
            vkCmdBindDescriptorSets(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,model.layout,3,1,&model.set,0,nullptr);
            vkCmdBindIndexBuffer(secondaries[i],model.buffer,ModelData::IndexOffset,VK_INDEX_TYPE_UINT16);
            if(rigidPipeline){const VkDeviceSize none=0;vkCmdBindVertexBuffers(secondaries[i],0,1,&model.buffer,&none);}
            vkCmdPushConstants(secondaries[i],model.layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof q,&q);
            if(grassFrame){
                // Read the same opaque camera as an actor scene, without casting.
                vkCmdDrawIndexed(secondaries[i],1,1,0,0,1);
            }else if(shadowIndirect){
                // Establish the exact world projection from a rigid, non-rasterizing indexed draw.
                vkCmdDrawIndexed(secondaries[i],1,1,0,0,2);
                if(shadowNonIndexed)
                    vkCmdDrawIndirect(secondaries[i],model.buffer,ModelData::IndirectOffset,4,sizeof(VkDrawIndirectCommand));
                else vkCmdDrawIndexedIndirectCount(secondaries[i],model.buffer,ModelData::IndirectOffset,
                                                   model.buffer,ModelData::CountOffset,4,sizeof(VkDrawIndexedIndirectCommand));
            }else if(indirectActor)
                vkCmdDrawIndexedIndirectCount(secondaries[i],model.buffer,ModelData::IndirectOffset,
                                               model.buffer,ModelData::CountOffset,4,sizeof(VkDrawIndexedIndirectCommand));
            else if(groundPlane)for(unsigned y=H*13/20;y<H*19/20;++y){
                // Lies an inch above the ground, so only the actor mask can tell the two apart.
                const Quad strip{{-.15f,float(y)*2/H-1,.15f,float(y+1)*2/H-1},{.2f,.6f,.3f,.375f},groundDepth(y,.03f)};
                vkCmdPushConstants(secondaries[i],model.layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof strip,&strip);
                vkCmdDrawIndexed(secondaries[i],4,1,0,0,1);
            }
            else if(ModelData::receiverBatch()){
                // One index draws nothing, but the layer reads the camera from a direct draw.
                vkCmdDrawIndexed(secondaries[i],1,1,0,0,1);
                vkCmdDrawIndexedIndirectCount(secondaries[i],model.buffer,ModelData::IndirectOffset,
                                               model.buffer,ModelData::CountOffset,4,sizeof(VkDrawIndexedIndirectCommand));
            }else{
                uint32_t first=1,count=1;
                ModelData::actorRange(first,count);
                vkCmdDrawIndexed(secondaries[i],4,count,0,0,first);
            }
            if(model.cover){
                // Depth-equal ordinary material, after a lifted self-lit draw.
                vkCmdBindPipeline(secondaries[i],VK_PIPELINE_BIND_POINT_GRAPHICS,model.cover);
                vkCmdDrawIndexed(secondaries[i],4,1,0,0,1);
            }
            if(receiverFixture&&!std::strcmp(receiverFixture,"front")){
                const Quad front{{0.f,.4f,.1f,.8f},{.9f,.6f,.3f,.375f},Background-.01f};
                vkCmdPushConstants(secondaries[i],model.layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof front,&front);
                vkCmdDrawIndexed(secondaries[i],4,1,0,0,0);
            }
            if(std::getenv("NORTHLIGHT_TEST_DYNAMIC_DEPTH_INLINE")){
                const Quad next{{.65f,.45f,.8f,.7f},{.2f,.7f,.3f,1.f},q.depth};
                vkCmdPushConstants(secondaries[i],model.layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof next,&next);
                // This draw reuses the pipeline and depth settings from before the receiver mark.
                vkCmdDrawIndexed(secondaries[i],4,1,0,0,0);
            }
            if(actorScene&&!indirectActor){
                const Quad rigid{{-.725f,0.f,-.675f,.55f},{1,1,1,1},Box};
                vkCmdPushConstants(secondaries[i],model.layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof rigid,&rigid);
                vkCmdDrawIndexed(secondaries[i],4,1,0,0,0);
            }
            if(actorScene){
                VkClearAttachment clear{VK_IMAGE_ASPECT_DEPTH_BIT,0,{}};
                clear.clearValue.depthStencil={Background,0};
                const VkClearRect gap{{{228,111},{5,3}},0,1};
                vkCmdClearAttachments(secondaries[i],1,&clear,1,&gap);
            }
        }
        if(!direct)VKCHECK(vkEndCommandBuffer(secondaries[i]));
    }
    return 0;
    };
    if(!direct&&!questArt&&recordWorld(secondaries))return 1;

    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if(std::getenv("NORTHLIGHT_TEST_REGIONAL_APPEARANCE_REUSABLE"))bi.flags=0;
    if(const char* mode=std::getenv("NORTHLIGHT_TEST_CATALOGUE_POINT_SHADOW");mode&&!std::strcmp(mode,"reusable"))bi.flags=0;
    VKCHECK(vkBeginCommandBuffer(cb,&bi));
    if(materialShader)material.upload(cb);
    if(skyQueryPool)vkCmdResetQueryPool(cb,skyQueryPool,0,1);
    if(spellFogConsumer)fogConsumer.produce(cb);
    if(indirectActor||waterScene||ModelData::receiverBatch()){
        const uint32_t count=shadowIndirect?4:waterScene||ModelData::receiverBatch()?1:3;
        const uint32_t validCount=shadowRejected?0:4;
        if(shadowNonIndexed){
            const VkDrawIndirectCommand draws[]={{validCount,1,0,1},{4,1,0,2},{4,1,0,0},{4,1,0,3}};
            vkCmdUpdateBuffer(cb,model.buffer,ModelData::IndirectOffset,sizeof draws,draws);
        }else{
            const auto draws=ModelData::indexedBatch(validCount);
            vkCmdUpdateBuffer(cb,model.buffer,ModelData::IndirectOffset,sizeof draws,draws.data());
        }
        vkCmdUpdateBuffer(cb,model.buffer,ModelData::CountOffset,sizeof count,&count);
        VkBufferMemoryBarrier ready{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
        ready.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;ready.dstAccessMask=VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
        ready.srcQueueFamilyIndex=ready.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        ready.buffer=model.buffer;ready.offset=ModelData::IndirectOffset;ready.size=VK_WHOLE_SIZE;
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,0,0,nullptr,1,&ready,0,nullptr);
    }
    VkClearValue clears[2];
    clears[0].color={{1.f,1.f,1.f,hazePose ? .375f : 1.f}};
    if(bloomScene||spellFog||(hazePose&&(!std::strncmp(hazePose,"night-",6)||!std::strncmp(hazePose,"solar-",6)||
                              !std::strncmp(hazePose,"lunar-",6))))
        clears[0].color={{.25f,.25f,.25f,.375f}};
    if(questArt)clears[0].color={{.12f,.12f,.12f,.375f}};
    if(fogEffect)clears[0].color={{0.f,0.f,0.f,.375f}};
    // ~500 yards on the distant plane, with the original 3.5-yard box in front.
    clears[1].depthStencil={reflectionScene||distantWater?1.f:hazePose?.9397f:Background,0};
    if(hazePose&&!std::strcmp(hazePose,"haze-ramp"))clears[1].depthStencil.depth=.93938f;
    if(hazePose&&(!std::strcmp(hazePose,"static-sun")||!std::strcmp(hazePose,"static-sun-fog")))clears[1].depthStencil.depth=.9334f;
    if(hazePose&&!std::strcmp(hazePose,"static-sun-far"))clears[1].depthStencil.depth=.9388f;
    // NORTHLIGHT_TEST_FOG_DEPTH_STEP=<depth> moves the distant plane from recording NORTHLIGHT_TEST_FOG_DEPTH_STEP_FROM (default 4), so the fog histories see a depth change.
    static unsigned recordings=0;
    ++recordings;
    if(const char* step=std::getenv("NORTHLIGHT_TEST_FOG_DEPTH_STEP")){
        const char* from=std::getenv("NORTHLIGHT_TEST_FOG_DEPTH_STEP_FROM");
        if(recordings>=(from?unsigned(std::atoi(from)):4u))clears[1].depthStencil.depth=float(std::atof(step));
    }
    if(shadowActor&&!reflectionScene)clears[1].depthStencil.depth=hazePose&&!std::strcmp(hazePose,"static-sun-actor-far")?.9388f:.9334f;
    if(hazePose&&!std::strcmp(hazePose,"static-sun-blend"))clears[1].depthStencil.depth=.9364f;
    // A white surface would hide added torch light in the indirect actor scene.
    const char* torchBank=std::getenv("NORTHLIGHT_TEST_EQUIPMENT_FOG_BANK");
    if((hazePose&&!std::strncmp(hazePose,"catalogue-",10))||(shadowIndirect&&torchBank&&!std::strcmp(torchBank,"indirect"))){
        clears[0].color={{.24f,.24f,.24f,.375f}};
        clears[1].depthStencil.depth=.9334f;
    }
    if(hazePose&&(!std::strcmp(hazePose,"local-probe-gi")||!std::strcmp(hazePose,"ray-query-gi"))){
        clears[0].color={{.24f,.24f,.24f,.375f}};
        clears[1].depthStencil.depth=.918f;
    }
    if(hdrReference)clears[0].color={{.45f,.55f,.65f,.375f}};
    if(std::getenv("NORTHLIGHT_TEST_REGIONAL_APPEARANCE_HOUR"))clears[0].color={{.45f,.55f,.65f,.375f}};
    VkRenderPassBeginInfo rbi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rbi.renderPass=pass;rbi.framebuffer=framebuffer;rbi.renderArea={{0,0},{W,H}};rbi.clearValueCount=rpi.attachmentCount;rbi.pClearValues=clears;
    // Use a real, classified UI draw. Clip it out of existing pixel comparisons.
    auto boundaryDraw=[&](VkCommandBuffer cmd,VkPipeline pipeline){
        const bool ui=pipeline==uiPipe;
        const VkViewport viewport{0,0,float(W),float(H),0,ui?1.f:.94f};
        VkRect2D rect{{0,0},{ui&&mixedUI?1u:0u,1}};
        const Quad quad{{-1,-1,1,1},{0,1,0,.5f},0};
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
        if(ui&&depthlessRestore)setFixtureDepth(cmd,VK_FALSE,VK_COMPARE_OP_ALWAYS,VK_FALSE);
        vkCmdSetViewport(cmd,0,1,&viewport);
        vkCmdSetScissor(cmd,0,1,&rect);
        vkCmdPushConstants(cmd,boundaryLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof quad,&quad);
        vkCmdDraw(cmd,4,1,0,0);
        if(ui&&mixedUI){
            rect.offset.x=1;
            vkCmdSetScissor(cmd,0,1,&rect);
            vkCmdDraw(cmd,4,1,0,0);
        }
    };
    auto overlayBoundary=[&](VkCommandBuffer cmd,VkRenderPassBeginInfo info,VkRenderPass& load,bool general=false)->int{
        VkAttachmentDescription loaded[]={att[0],att[1]};
        for(auto& a:loaded){
            if(general)a.finalLayout=VK_IMAGE_LAYOUT_GENERAL;
            a.initialLayout=a.finalLayout;a.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;
        }
        // The overlay must support a restart even when the preceding world
        // pass deliberately discards its receiver marks.
        loaded[1].stencilLoadOp=VK_ATTACHMENT_LOAD_OP_LOAD;
        loaded[1].stencilStoreOp=VK_ATTACHMENT_STORE_OP_STORE;
        auto create=rpi;create.pAttachments=loaded;
        VKCHECK(vkCreateRenderPass(device,&create,nullptr,&load));
        info.renderPass=load;info.clearValueCount=0;info.pClearValues=nullptr;
        VkMemoryBarrier order{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_MEMORY_WRITE_BIT,
                              VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT};
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,1,&order,0,nullptr,0,nullptr);
        vkCmdBeginRenderPass(cmd,&info,VK_SUBPASS_CONTENTS_INLINE);
        boundaryDraw(cmd,uiPipe);
        vkCmdEndRenderPass(cmd);
        return 0;
    };
    VkRenderPass primeOverlay{},finalOverlay{};
    // Prime the host using the exact same image views and a compatible framebuffer.
    // The measured pass below clears the full scene and must use its own layouts and area.
    VkRenderPass earlierPass=VK_NULL_HANDLE,loadPass=VK_NULL_HANDLE;
    VkFramebuffer earlierFramebuffer=VK_NULL_HANDLE;
    if(const char* reuse=std::getenv("NORTHLIGHT_TEST_REUSE_WORLD")){
        VkRenderPassBeginInfo earlier=rbi;
        const bool abandon=!std::strcmp(reuse,"abandoned-framebuffer");
        if(!std::strcmp(reuse,"layouts")){
            VkAttachmentDescription general[]{att[0],att[1]};
            general[0].finalLayout=general[1].finalLayout=VK_IMAGE_LAYOUT_GENERAL;
            auto info=rpi;info.pAttachments=general;
            VKCHECK(vkCreateRenderPass(device,&info,nullptr,&earlierPass));
            earlier.renderPass=earlierPass;
        }else if(!std::strcmp(reuse,"area")){
            earlier.renderArea={{int32_t(W/2),0},{W/2,H}};
        }else if(!std::strcmp(reuse,"submitted")||!std::strcmp(reuse,"submitted-inline")){
            // The same pass, submitted on its own first: the measured pass is then a later frame.
        }else if(!std::strcmp(reuse,"other-framebuffer")||!std::strcmp(reuse,"destroyed-framebuffer")||abandon){
            // Prove the world on a second framebuffer over the same views.
            VKCHECK(vkCreateFramebuffer(device,&fbi,nullptr,&earlierFramebuffer));
            earlier.framebuffer=earlierFramebuffer;
        }else FAIL("unknown world reuse mode: %s",reuse);
        const bool destroyEarlier=abandon||!std::strcmp(reuse,"destroyed-framebuffer");
        // A priming pass needs its own primary to receive independent effects.
        const bool inlineEarlier=!std::strcmp(reuse,"submitted-inline");
        const bool separate=destroyEarlier||inlineEarlier||!std::strcmp(reuse,"submitted")||!std::strcmp(reuse,"layouts")||!std::strcmp(reuse,"area");
        VkCommandBuffer primeCb=cb;
        if(separate){
            VkCommandBufferAllocateInfo primary=cai;primary.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;primary.commandBufferCount=1;
            VKCHECK(vkAllocateCommandBuffers(device,&primary,&primeCb));
            VkCommandBufferBeginInfo once{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};once.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            VKCHECK(vkBeginCommandBuffer(primeCb,&once));
        }
        VkCommandBuffer priming[6];
        cai.commandBufferCount=abandon?secondaryCount:5;
        VKCHECK(vkAllocateCommandBuffers(device,&cai,priming));
        inherit.renderPass=earlier.renderPass;inherit.framebuffer=earlier.framebuffer;
        if(abandon){
            // Fog needs opaque draw rows. Empty secondaries never claim history.
            if(!hazePose||direct)FAIL("abandoned-framebuffer needs a secondary fog scene");
            if(recordWorld(priming))return 1;
        }else for(unsigned i=0;i<cai.commandBufferCount;++i){
            VKCHECK(vkBeginCommandBuffer(priming[i],&sbi));
            VKCHECK(vkEndCommandBuffer(priming[i]));
        }
        if(inlineEarlier){
            if(!effectPipe||colorOnly)FAIL("submitted-inline needs the quad shaders and a depth attachment");
            const VkViewport viewport{0,0,float(W),float(H),0.f,.94f};const VkRect2D scissor{{0,0},{W,H}};
            const Quad wall{{-.5f,-.5f,.5f,.5f},{.5f,.5f,.5f,1.f},.5f};
            vkCmdBeginRenderPass(primeCb,&earlier,VK_SUBPASS_CONTENTS_INLINE);
            vkCmdSetViewport(primeCb,0,1,&viewport);
            vkCmdSetScissor(primeCb,0,1,&scissor);
            vkCmdBindPipeline(primeCb,VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
            setFixtureDepth(primeCb,VK_FALSE);
            vkCmdPushConstants(primeCb,quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof wall,&wall);
            vkCmdDraw(primeCb,4,1,0,0);
        }else{
            vkCmdBeginRenderPass(primeCb,&earlier,VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
            vkCmdExecuteCommands(primeCb,cai.commandBufferCount,priming);
        }
        vkCmdEndRenderPass(primeCb);
        if(boundary&&std::strcmp(reuse,"area")&&overlayBoundary(primeCb,earlier,primeOverlay,earlierPass!=VK_NULL_HANDLE))return 1;
        if(separate){
            VKCHECK(vkEndCommandBuffer(primeCb));
            if(abandon){
                // Invalidate only the first recording. Its pool and the shared
                // views live through submission of the measured primary.
                _putenv_s("NORTHLIGHT_TEST_REUSE_WORLD","");
            }else{
                VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};si.commandBufferCount=1;si.pCommandBuffers=&primeCb;
                VKCHECK(vkQueueSubmit(queue,1,&si,VK_NULL_HANDLE));
                VKCHECK(vkQueueWaitIdle(queue));
            }
            if(destroyEarlier){
                vkDestroyFramebuffer(device,earlierFramebuffer,nullptr);
                earlierFramebuffer=VK_NULL_HANDLE;
            }
        }else{
            VkMemoryBarrier finished{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,
                VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT};
            vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,1,&finished,0,nullptr,0,nullptr);
        }
    }
    // Marker admission needs a previous world pass on this exact framebuffer.
    if(!direct&&questArt&&recordWorld(secondaries))return 1;
    if(std::getenv("NORTHLIGHT_TEST_WORLD_INLINE")){
        // The updated client's world pass with its draws inline, then the overlay pass (name plates) on the same images,
        // whose draw relies on state the primary bound before the world pass. The layer's passes run between the two
        // and must leave that state as it was.
        if(!effectPipe||colorOnly)FAIL("NORTHLIGHT_TEST_WORLD_INLINE needs the quad shaders and a depth attachment");
        VkAttachmentDescription loaded[2]={att[0],att[1]};
        for(auto& attachment:loaded){attachment.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;attachment.initialLayout=attachment.finalLayout;}
        loaded[1].stencilLoadOp=VK_ATTACHMENT_LOAD_OP_LOAD;
        auto overlayInfo=rpi;overlayInfo.pAttachments=loaded;
        VKCHECK(vkCreateRenderPass(device,&overlayInfo,nullptr,&inlineOverlayPass));
        const VkViewport viewport{0,0,float(W),float(H),0.f,1.f};const VkRect2D scissor{{0,0},{W,H}};
        // unbound: secondaries draw the world, then the primary sets depth state before its first pipeline bind.
        const bool unbound=depthlessRestore&&std::strstr(depthlessRestore,"unbound");
        if(unbound){
            vkCmdBeginRenderPass(cb,&rbi,VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
            vkCmdExecuteCommands(cb,secondaryCount,secondaries);
            vkCmdEndRenderPass(cb);
        }
        vkCmdSetViewport(cb,0,1,&viewport);
        vkCmdSetScissor(cb,0,1,&scissor);
        if(!unbound)vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
        setFixtureDepth(cb,VK_FALSE);
        const Quad mark{{-.9f,-.9f,-.5f,-.5f},{0.f,1.f,0.f,1.f},.5f};
        vkCmdPushConstants(cb,quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof mark,&mark);
        // The client can bind the draw records (set 3) before the pass and never again inside it.
        if(actorScene)vkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,model.layout,3,1,&model.set,0,nullptr);
        if(!unbound){
            vkCmdBeginRenderPass(cb,&rbi,VK_SUBPASS_CONTENTS_INLINE);
            if(!std::getenv("NORTHLIGHT_TEST_REUSE_WORLD")||std::strcmp(std::getenv("NORTHLIGHT_TEST_REUSE_WORLD"),"submitted-inline")){
                boundaryDraw(cb,terrainProof);
                vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
                vkCmdSetViewport(cb,0,1,&viewport);
                vkCmdSetScissor(cb,0,1,&scissor);
                setFixtureDepth(cb,VK_FALSE);
                vkCmdPushConstants(cb,quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof mark,&mark);
            }
            if(depthlessRestore)vkCmdDraw(cb,4,1,0,0);
            if(actorScene){
                const Quad actor{{.415f,0.f,.465f,.55f},{1,1,1,.375f},Box};
                vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,model.pipeline);
                setFixtureDepth(cb,VK_TRUE,VK_COMPARE_OP_LESS_OR_EQUAL);
                if(dynamicDepth)vkCmdSetCullModeEXT(cb,actorCull());
                vkCmdBindIndexBuffer(cb,model.buffer,ModelData::IndexOffset,VK_INDEX_TYPE_UINT16);
                vkCmdPushConstants(cb,model.layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof actor,&actor);
                vkCmdDrawIndexed(cb,4,1,0,0,1);
                vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
                setFixtureDepth(cb,VK_FALSE);
                vkCmdPushConstants(cb,quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof mark,&mark);
            }
            vkCmdEndRenderPass(cb);
            if(std::getenv("NORTHLIGHT_TEST_EMPTY_SECONDARY_PASS")){
                VkRenderPassBeginInfo emptySecondary=rbi;
                emptySecondary.renderPass=inlineOverlayPass;
                emptySecondary.clearValueCount=0;
                emptySecondary.pClearValues=nullptr;
                vkCmdBeginRenderPass(cb,&emptySecondary,VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
                vkCmdEndRenderPass(cb);
            }
        }
        if(depthlessRestore){
            // A depthless bind preserves the depth state for the later overlay draw.
            setFixtureDepth(cb,VK_FALSE,VK_COMPARE_OP_NEVER);
            if(!unbound)vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,depthlessPipeline);
            // Disable testing for the boundary, then re-enable it without reissuing
            // the comparison. The next draw must still use NEVER after the split.
            vkCmdSetDepthTestEnableEXT(cb,VK_FALSE);
            vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,uiPipe);
            // The depthless pipeline has no tracked world viewport.
            vkCmdSetViewport(cb,0,1,&viewport);
            vkCmdSetScissor(cb,0,1,&scissor);
            const Quad invisible{{-1,-1,1,1},{0,0,0,0},0};
            vkCmdPushConstants(cb,boundaryLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof invisible,&invisible);
        }
        VkRenderPassBeginInfo overlay=rbi;overlay.renderPass=inlineOverlayPass;overlay.clearValueCount=0;overlay.pClearValues=nullptr;
        if(!depthlessRestore){
            vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,uiPipe);
            vkCmdPushConstants(cb,boundaryLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof mark,&mark);
        }
        vkCmdBeginRenderPass(cb,&overlay,VK_SUBPASS_CONTENTS_INLINE);
        if(depthlessRestore){
            vkCmdDraw(cb,4,1,0,0);
            vkCmdSetDepthTestEnableEXT(cb,VK_TRUE);
            vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
            const Quad rejected{{.5f,.5f,.9f,.9f},{0.f,1.f,0.f,1.f},.5f};
            vkCmdPushConstants(cb,quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof rejected,&rejected);
            if(std::strstr(depthlessRestore,"reissue"))setFixtureDepth(cb,VK_FALSE,VK_COMPARE_OP_NEVER);
        }
        vkCmdDraw(cb,4,1,0,0);
        vkCmdEndRenderPass(cb);
    }else if(spellFogInline){
        // A pass with secondaries first, so the layer learns the world pair as it does in game; the translucent draw is then
        // recorded inline in a second pass on the same framebuffer.
        vkCmdBeginRenderPass(cb,&rbi,VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
        vkCmdExecuteCommands(cb,secondaryCount,secondaries);
        vkCmdEndRenderPass(cb);
        VkAttachmentDescription loaded[2]={att[0],att[1]};
        for(auto& attachment:loaded){attachment.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;attachment.initialLayout=attachment.finalLayout;}
        loaded[1].stencilLoadOp=VK_ATTACHMENT_LOAD_OP_LOAD;
        auto loadInfo=rpi;loadInfo.pAttachments=loaded;
        VKCHECK(vkCreateRenderPass(device,&loadInfo,nullptr,&loadPass));
        VkRenderPassBeginInfo inlineBegin=rbi;inlineBegin.renderPass=loadPass;inlineBegin.clearValueCount=0;inlineBegin.pClearValues=nullptr;
        const VkViewport viewport{0,0,float(W),float(H),0.f,1.f};const VkRect2D scissor{{0,0},{W,H}};
        vkCmdBeginRenderPass(cb,&inlineBegin,VK_SUBPASS_CONTENTS_INLINE);
        vkCmdSetViewport(cb,0,1,&viewport);
        vkCmdSetScissor(cb,0,1,&scissor);
        fogConsumer.draw(cb);
        vkCmdEndRenderPass(cb);
    }else if(restart){
        using Probe=int(*)(VkCommandBuffer,VkRenderPass,bool);
        const auto probe=reinterpret_cast<Probe>(GetProcAddress(GetModuleHandleA("northlight.vulkan.dll"),"nlvk_restart_selftest"));
        if(!probe)FAIL("missing restart probe");
        if(scenario("color")){
            using FailedFlush=int(*)(VkCommandBuffer,VkImage,VkImage);
            const auto check=reinterpret_cast<FailedFlush>(GetProcAddress(GetModuleHandleA("northlight.vulkan.dll"),"nlvk_failed_flush_selftest"));
            if(!check||check(cb,color,depth)!=1)FAIL("failed restore retained world draws across transfer");
        }
        clears[0].color={{.25f,.5f,.75f,1.f}};
        clears[1].depthStencil={.375f,0xa5};
        if(scenario("discard-load")){
            vkCmdBeginRenderPass(cb,&rbi,VK_SUBPASS_CONTENTS_INLINE);
            vkCmdEndRenderPass(cb);
            rbi.renderPass=resumedPass;
            rbi.clearValueCount=0;
        }
        if(scenario("partial"))--rbi.renderArea.extent.width;
        VkDeviceGroupRenderPassBeginInfo group{VK_STRUCTURE_TYPE_DEVICE_GROUP_RENDER_PASS_BEGIN_INFO};
        group.deviceMask=1;
        if(scenario("extension"))rbi.pNext=&group;
        vkCmdResetQueryPool(cb,directQueryPool,0,1);
        vkCmdBeginRenderPass(cb,&rbi,scenario("secondary")?VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS:VK_SUBPASS_CONTENTS_INLINE);
        if(stateRestart){
            VkViewport viewport{0,0,float(W),float(H),0,.94f};
            VkRect2D rect{{0,0},{8,8}};
            Quad quad{{-1,-1,1,1},{0,1,0,1},.125f};
            constexpr auto stages=VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT;
            vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
            vkCmdSetViewport(cb,0,1,&viewport);
            vkCmdSetScissor(cb,0,1,&rect);
            setFixtureDepth(cb,VK_FALSE);
            vkCmdPushConstants(cb,quadLayout,stages,0,sizeof quad,&quad);
            vkCmdDraw(cb,4,1,0,0);
            // Indirect sky bypasses direct sky-layer capture. The first four
            // words of the terrain command are also a valid {4,1,0,0} draw.
            vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,skyProbe);
            viewport.minDepth=viewport.maxDepth=1;
            vkCmdSetViewport(cb,0,1,&viewport);
            vkCmdDrawIndirect(cb,material.buffer,StockMaterialData::IndirectOffset,1,sizeof(VkDrawIndirectCommand));
            viewport.minDepth=0;
            vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,overlayPipe);
            viewport.maxDepth=1;
            rect={{8,8},{16,16}};
            quad={{-1,-1,1,1},{1,0,0,1},.75f};
            vkCmdSetViewport(cb,0,1,&viewport);
            vkCmdSetScissor(cb,0,1,&rect);
            setFixtureDepth(cb,VK_FALSE,VK_COMPARE_OP_LESS,VK_FALSE);
            vkCmdPushConstants(cb,quadLayout,stages,0,sizeof quad,&quad);
            if(probe(cb,VK_NULL_HANDLE,false)!=0)FAIL("accepted missing resources");
            vkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,quadLayout,0,4,material.sets,0,nullptr);
            if(probe(cb,VK_NULL_HANDLE,false)!=0)FAIL("accepted missing vertex buffer");
            vkCmdBindVertexBuffers(cb,0,1,&material.buffer,&StockMaterialData::VertexOffset);
            if(probe(cb,VK_NULL_HANDLE,false)!=0)FAIL("accepted missing index buffer");
            vkCmdBindIndexBuffer(cb,material.buffer,StockMaterialData::IndexOffset,VK_INDEX_TYPE_UINT16);
            if(probe(cb,VK_NULL_HANDLE,true)!=1)FAIL("state restart failed at width %u frame %u",W,sunFrame);
            vkCmdDrawIndexed(cb,4,1,0,0,0);
        }else if(!scenario("secondary")){
            if(checkContents&&probe(cb,VK_NULL_HANDLE,false)!=0)FAIL("accepted missing pipeline");
            const VkViewport viewport{0,0,24,24,0,1};
            const VkRect2D rect{{8,8},{32,32}};
            const Quad quad{{-1,-1,1,1},{1,0,0,1},.125f};
            vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
            vkCmdSetViewport(cb,0,1,&viewport);
            if(checkContents){
                vkCmdSetScissor(cb,0,1,&rect);
                if(probe(cb,VK_NULL_HANDLE,false)!=0)FAIL("accepted missing push constants");
                vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,staticDepthProbe);
                vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
                vkCmdSetViewport(cb,0,1,&viewport);
            }
            vkCmdPushConstants(cb,quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof quad,&quad);
            if(checkContents){
                if(probe(cb,VK_NULL_HANDLE,false)!=0)FAIL("accepted missing scissor");
                vkCmdSetScissor(cb,0,1,&rect);
                vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,staticDepthProbe);
                vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
                if(probe(cb,VK_NULL_HANDLE,false)!=0)FAIL("accepted invalidated viewport and scissor");
                vkCmdSetViewport(cb,0,1,&viewport);
            }
            vkCmdSetScissor(cb,0,1,&rect);
            if(scenario("discard-draw")){
                if(probe(cb,VK_NULL_HANDLE,false)!=1)FAIL("missing initial stencil proof");
                vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,staticDepthProbe);
                vkCmdDraw(cb,4,1,0,0);
                vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
            }
            if(scenario("discard-dynamic")){
                setFixtureDepth(cb,VK_FALSE);
                if(probe(cb,VK_NULL_HANDLE,false)!=0)FAIL("accepted unknown dynamic stencil");
                vkCmdSetStencilTestEnableEXT(cb,VK_FALSE);
                if(probe(cb,VK_NULL_HANDLE,false)!=1)FAIL("rejected disabled dynamic stencil");
                vkCmdSetStencilTestEnableEXT(cb,VK_TRUE);
                vkCmdDraw(cb,4,1,0,0);
                vkCmdSetStencilTestEnableEXT(cb,VK_FALSE);
            }
            if(scenario("discard-mask")){
                if(probe(cb,VK_NULL_HANDLE,false)!=1)FAIL("missing proof before stencil clear");
                VkClearAttachment clear{};clear.aspectMask=VK_IMAGE_ASPECT_STENCIL_BIT;
                const VkClearRect area{rbi.renderArea,0,1};
                vkCmdClearAttachments(cb,1,&clear,1,&area);
            }
        }
        if(scenario("bias")){
            // Restoring the old positive offset would hide the blue quad behind the cleared depth.
            const auto oldBias=reinterpret_cast<PFN_vkCmdSetDepthBias>(vkGetDeviceProcAddr(device,"vkCmdSetDepthBias"));
            const auto setBias=reinterpret_cast<PFN_vkCmdSetDepthBias2EXT>(vkGetDeviceProcAddr(device,"vkCmdSetDepthBias2EXT"));
            if(!oldBias||!setBias)FAIL("missing depth bias control");
            oldBias(cb,1.e9f,0,0);
            VkDepthBiasInfoEXT bias{VK_STRUCTURE_TYPE_DEPTH_BIAS_INFO_EXT};
            setBias(cb,&bias);
        }
        if(!stateRestart&&scenario("conditional")){
            VkConditionalRenderingBeginInfoEXT cond{VK_STRUCTURE_TYPE_CONDITIONAL_RENDERING_BEGIN_INFO_EXT};
            cond.buffer=readback;
            const auto begin=reinterpret_cast<PFN_vkCmdBeginConditionalRenderingEXT>(vkGetDeviceProcAddr(device,"vkCmdBeginConditionalRenderingEXT"));
            const auto end=reinterpret_cast<PFN_vkCmdEndConditionalRenderingEXT>(vkGetDeviceProcAddr(device,"vkCmdEndConditionalRenderingEXT"));
            if(!begin||!end)FAIL("missing conditional rendering");
            begin(cb,&cond);
            if(probe(cb,VK_NULL_HANDLE,false)!=0)FAIL("accepted conditional rendering");
            end(cb);
        }else if(checkContents){
            vkCmdBeginQuery(cb,directQueryPool,0,0);
            if(probe(cb,VK_NULL_HANDLE,false)!=0)FAIL("accepted active query");
            vkCmdEndQuery(cb,directQueryPool,0);
            // Change one property at a time without ever binding a mismatched pass to the framebuffer.
            auto reject=[&](const VkRenderPassCreateInfo& info){
                VkRenderPass other{};
                if(vkCreateRenderPass(device,&info,nullptr,&other)!=VK_SUCCESS)return false;
                const int result=probe(cb,other,false);
                vkDestroyRenderPass(device,other,nullptr);
                return result==0;
            };
            for(unsigned i=0;i<(discard?2u:3u);++i){
                VkAttachmentDescription attachments[]={att[0],att[1]};
                if(i<2)attachments[i].storeOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
                else attachments[1].stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
                auto info=rpi;info.pAttachments=attachments;
                if(!reject(info))FAIL("unsafe store %u",i);
            }
            auto info=rpi;
            VkSubpassDescription steps[]={sub,sub};
            info.pSubpasses=steps;info.subpassCount=2;
            if(!reject(info))FAIL("multiple subpasses");
            info.subpassCount=1;
            steps[0].pDepthStencilAttachment=nullptr;
            if(!reject(info))FAIL("missing depth");
            steps[0]=sub;
            VkAttachmentReference unused{VK_ATTACHMENT_UNUSED,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
            steps[0].pResolveAttachments=&unused;
            if(!reject(info))FAIL("resolve array");
            steps[0]=sub;
            VkAttachmentReference colors[]={colorRef,unused};
            steps[0].colorAttachmentCount=2;steps[0].pColorAttachments=colors;
            if(!reject(info))FAIL("extra color slot");
            steps[0]=sub;
            VkAttachmentDescription multi[]={att[0],att[1]};
            multi[0].samples=multi[1].samples=VK_SAMPLE_COUNT_4_BIT;
            info.pAttachments=multi;
            if(!reject(info))FAIL("multiple samples");
            if(probe(cb,VK_NULL_HANDLE,true)!=1)FAIL("inline restart failed: %s",restart);
            vkCmdDraw(cb,4,1,0,0);
        }else if(!stateRestart&&probe(cb,VK_NULL_HANDLE,false)!=0)FAIL("unsafe restart: %s",restart);
        vkCmdEndRenderPass(cb);
    }else if(mixedUI){
        vkCmdBeginRenderPass(cb,&rbi,VK_SUBPASS_CONTENTS_INLINE);
        boundaryDraw(cb,terrainProof);
        boundaryDraw(cb,uiPipe);
        vkCmdEndRenderPass(cb);
    }else if(direct){
        const std::vector<VkCommandBuffer> lists(secondaries,secondaries+secondaryCount);
        std::fill_n(secondaries,secondaryCount,cb);
        vkCmdResetQueryPool(cb,directQueryPool,0,1);
        vkCmdBeginRenderPass(cb,&rbi,VK_SUBPASS_CONTENTS_INLINE);
        boundaryDraw(cb,terrainProof);
        // The client asks what is visible after its water. "query-first" asks before it, "query-open" all the way through.
        const char* order=std::getenv("NORTHLIGHT_TEST_WORLD_DIRECT");
        const bool queryFirst=!std::strcmp(order,"query-first"),queryOpen=!std::strcmp(order,"query-open");
        if(queryFirst||queryOpen)vkCmdBeginQuery(cb,directQueryPool,0,0);
        if(queryFirst)vkCmdEndQuery(cb,directQueryPool,0);
        if(recordWorld(secondaries))return 1;
        if(!queryFirst&&!queryOpen)vkCmdBeginQuery(cb,directQueryPool,0,0);
        if(!queryFirst)vkCmdEndQuery(cb,directQueryPool,0);
        vkCmdEndRenderPass(cb);
        std::copy(lists.begin(),lists.end(),secondaries);
    }else{
    VkRenderPassBeginInfo worldBegin=rbi;
    if(prepassQuery){
        if(!effectPipe||!resumedPass)FAIL("NORTHLIGHT_TEST_WORLD_PREPASS_QUERY needs the quad shaders and a scene with a LOAD pass");
        const VkViewport viewport{0,0,float(W),float(H),0.f,1.f};const VkRect2D scissor{{0,0},{W,H}};
        const Quad wall{{-1.f,-1.f,-.9f,-.9f},{.5f,.5f,.5f,1.f},.9f};
        vkCmdResetQueryPool(cb,directQueryPool,0,1);
        vkCmdBeginRenderPass(cb,&rbi,VK_SUBPASS_CONTENTS_INLINE);
        boundaryDraw(cb,terrainProof);
        vkCmdSetViewport(cb,0,1,&viewport);
        vkCmdSetScissor(cb,0,1,&scissor);
        vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,effectPipe);
        setFixtureDepth(cb,VK_FALSE);
        vkCmdPushConstants(cb,quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof wall,&wall);
        vkCmdBeginQuery(cb,directQueryPool,0,0);
        vkCmdDraw(cb,4,1,0,0);
        vkCmdEndQuery(cb,directQueryPool,0);
        if(!std::strcmp(std::getenv("NORTHLIGHT_TEST_WORLD_PREPASS_QUERY"),"water")){
            // Water of its own, clear of the water that the secondaries draw.
            const Quad pool{{-.9f,.6f,-.5f,.9f},{.75f,.25f,.5f,.625f},.35f};
            vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,liquidPipe);
            setFixtureDepth(cb,VK_TRUE);
            vkCmdPushConstants(cb,quadLayout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof pool,&pool);
            vkCmdDraw(cb,4,1,0,0);
        }
        vkCmdEndRenderPass(cb);
        worldBegin.renderPass=resumedPass;worldBegin.clearValueCount=0;worldBegin.pClearValues=nullptr;
    }
    vkCmdBeginRenderPass(cb,&worldBegin,VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
    // The stale control records the model and valid rows but never executes its command buffer.
    const auto* equipmentBank=std::getenv("NORTHLIGHT_TEST_EQUIPMENT_FOG_BANK");
    const bool stale=(hazePose&&!std::strcmp(hazePose,"stale-rows"))||
                     (equipmentBank&&!std::strcmp(equipmentBank,"unexecuted"));
    // NORTHLIGHT_TEST_WORLD_SECONDARIES executes only the first n, like the updated client when little is visible.
    const char* worldSecondaries=std::getenv("NORTHLIGHT_TEST_WORLD_SECONDARIES");
    const unsigned executed=worldSecondaries?(std::atoi(worldSecondaries)>0&&unsigned(std::atoi(worldSecondaries))<secondaryCount?unsigned(std::atoi(worldSecondaries)):1u):stale?5:secondaryCount;
    vkCmdExecuteCommands(cb,executed,secondaries);
    vkCmdEndRenderPass(cb);
    }
    if(boundary&&!mixedUI&&!std::getenv("NORTHLIGHT_TEST_WORLD_INLINE")&&overlayBoundary(cb,rbi,finalOverlay))return 1;
    if(hdrReference)hdr.record(cb);

    VkImageMemoryBarrier toCopy{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toCopy.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;toCopy.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    toCopy.oldLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;toCopy.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toCopy.srcQueueFamilyIndex=toCopy.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    toCopy.image=color;toCopy.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&toCopy);
    VkBufferImageCopy region{};
    region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.imageExtent={W,H,1};
    vkCmdCopyImageToBuffer(cb,color,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback,1,&region);
    if(readStencil){
        VkImageMemoryBarrier toStencil=toCopy;
        toStencil.srcAccessMask=VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;toStencil.oldLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        toStencil.image=depth;toStencil.subresourceRange={VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT,0,1,0,1};
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&toStencil);
        VkBufferImageCopy stencilRegion{};
        stencilRegion.imageSubresource={VK_IMAGE_ASPECT_STENCIL_BIT,0,0,1};stencilRegion.imageExtent={W,H,1};
        vkCmdCopyImageToBuffer(cb,depth,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,stencilReadback,1,&stencilRegion);
        if(checkContents){
            stencilRegion.bufferOffset=W*H;
            stencilRegion.imageSubresource.aspectMask=VK_IMAGE_ASPECT_DEPTH_BIT;
            vkCmdCopyImageToBuffer(cb,depth,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,stencilReadback,1,&stencilRegion);
        }
    }
    VKCHECK(vkEndCommandBuffer(cb));

    if(submit){
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};si.commandBufferCount=1;si.pCommandBuffers=&cb;
        if(std::getenv("NORTHLIGHT_TEST_SUBMIT2")){
            const auto submit2=reinterpret_cast<PFN_vkQueueSubmit2KHR>(vkGetDeviceProcAddr(device,"vkQueueSubmit2KHR"));
            if(!submit2)FAIL("missing vkQueueSubmit2KHR");
            VkCommandBufferSubmitInfo frame{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};frame.commandBuffer=cb;
            VkSubmitInfo2 si2{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};si2.commandBufferInfoCount=1;si2.pCommandBufferInfos=&frame;
            VKCHECK(submit2(queue,1,&si2,VK_NULL_HANDLE));
        }else VKCHECK(vkQueueSubmit(queue,1,&si,VK_NULL_HANDLE));
        VKCHECK(vkQueueWaitIdle(queue));
        if(hdrReference&&hdr.save(frameOutput.c_str()))return 1;
        void* mapped;VKCHECK(vkMapMemory(device,readbackMemory,0,W*H*4,0,&mapped));
        if(stateRestart){
            const auto* pixels=static_cast<const uint32_t*>(mapped);
            for(unsigned y=0;y<H;++y)for(unsigned x=0;x<W;++x){
                const auto expected=x<8&&y<8?0xff00ff00u:x>=8&&x<24&&y>=8&&y<24?0xffff0000u:0xff4080bfu;
                if(pixels[y*W+x]!=expected&&!(expected==0xff4080bfu&&pixels[y*W+x]==0xff407fbfu))FAIL("restart %u frame %u pixel %u,%u: %08x",W,sunFrame,x,y,pixels[y*W+x]);
            }
        }
        FILE* f=std::fopen(frameOutput.c_str(),"wb");
        if(!f||std::fwrite(mapped,1,W*H*4,f)!=W*H*4)FAIL("cannot write %s",frameOutput.c_str());
        std::fclose(f);
        std::printf("wrote %ux%u BGRA to %s\n",W,H,frameOutput.c_str());
        vkUnmapMemory(device,readbackMemory);
        if(readStencil){
            void* stencil;VKCHECK(vkMapMemory(device,stencilMemory,0,sci.size,0,&stencil));
            if(checkContents){
                const auto* bytes=static_cast<const unsigned char*>(stencil);
                for(unsigned i=0;i<W*H;++i){
                    if(discard){
                        uint32_t packed{};
                        std::memcpy(&packed,bytes+W*H+4*i,sizeof packed);
                        if((packed&0xffffffu)!=0x600000u)FAIL("restart changed D24 depth at %u: %08x",i,packed);
                        continue;
                    }
                    float z{};
                    std::memcpy(&z,bytes+W*H+4*i,sizeof z);
                    if(bytes[i]!=0xa5||z!=.375f)FAIL("restart changed stencil or depth at %u",i);
                }
            }
            const std::string stencilOutput=frameOutput+".stencil";
            FILE* sf=std::fopen(stencilOutput.c_str(),"wb");
            if(!sf||std::fwrite(stencil,1,W*H,sf)!=W*H)FAIL("cannot write %s",stencilOutput.c_str());
            std::fclose(sf);
            vkUnmapMemory(device,stencilMemory);
        }
    }
    if(earlierFramebuffer)vkDestroyFramebuffer(device,earlierFramebuffer,nullptr);
    vkDestroyRenderPass(device,primeOverlay,nullptr);
    vkDestroyRenderPass(device,finalOverlay,nullptr);
    if(earlierPass)vkDestroyRenderPass(device,earlierPass,nullptr);
    if(loadPass)vkDestroyRenderPass(device,loadPass,nullptr);
    }
    vkDestroyCommandPool(device,pool,nullptr);
    if(hazePose||actorScene||waterScene)model.destroy(device);
    vkDestroyPipeline(device,effectPipe,nullptr);
    vkDestroyPipeline(device,staticDepthProbe,nullptr);
    vkDestroyPipeline(device,skyProbe,nullptr);
    vkDestroyPipeline(device,depthlessPipeline,nullptr);
    vkDestroyPipeline(device,liquidPipe,nullptr);
    vkDestroyPipeline(device,shoreTerrainPipe,nullptr);
    vkDestroyPipeline(device,shoreWorldPipe,nullptr);
    vkDestroyPipeline(device,shoreWaterPipe,nullptr);
    vkDestroyPipeline(device,shoreActorPipe,nullptr);
    vkDestroyPipelineLayout(device,shoreLayout,nullptr);
    vkDestroyPipelineLayout(device,shoreActorLayout,nullptr);
    vkDestroyPipeline(device,overlayPipe,nullptr);
    vkDestroyPipeline(device,magmaPipe,nullptr);
    vkDestroyPipeline(device,opaquePipe,nullptr);
    vkDestroyPipeline(device,namePipe,nullptr);
    vkDestroyPipeline(device,skyBgPipe,nullptr);
    vkDestroyPipeline(device,skyFgPipe,nullptr);
    vkDestroyPipeline(device,skyBillPipe,nullptr);
    vkDestroyPipelineLayout(device,skyBillLayout,nullptr);
    vkDestroyDescriptorSetLayout(device,skyBillSetLayout,nullptr);
    vkDestroyDescriptorPool(device,skyBillPool,nullptr);
    vkDestroySampler(device,skyTexSampler,nullptr);
    vkDestroyImageView(device,skyTexView,nullptr);
    vkDestroyImage(device,skyTexImage,nullptr);
    vkFreeMemory(device,skyTexMemory,nullptr);
    vkDestroyBuffer(device,skyStageBuffer,nullptr);
    vkFreeMemory(device,skyStageMemory,nullptr);
    vkDestroyQueryPool(device,skyQueryPool,nullptr);vkDestroyQueryPool(device,directQueryPool,nullptr);
    vkDestroyPipeline(device,uiPipe,nullptr);
    vkDestroyPipeline(device,terrainProof,nullptr);
    vkDestroyPipelineLayout(device,boundaryLayout,nullptr);
    vkDestroyPipelineLayout(device,quadLayout,nullptr);
    if(blobDecal)decal.destroy(device);
    if(materialShader||stateRestart)material.destroy(device);
    for(auto& art:emitterArt)art.destroy(device);
    vkDestroyFramebuffer(device,framebuffer,nullptr);
    if(resumedPass)vkDestroyRenderPass(device,resumedPass,nullptr);
    if(inlineOverlayPass)vkDestroyRenderPass(device,inlineOverlayPass,nullptr);
    if(depthlessPass)vkDestroyRenderPass(device,depthlessPass,nullptr);
    vkDestroyRenderPass(device,pass,nullptr);
    vkDestroyImageView(device,colorView,nullptr);
    vkDestroyImageView(device,depthView,nullptr);
    vkDestroyImage(device,color,nullptr);
    vkDestroyImage(device,depth,nullptr);
    vkDestroyBuffer(device,readback,nullptr);
    vkDestroyBuffer(device,stencilReadback,nullptr);
    vkFreeMemory(device,stencilMemory,nullptr);
    vkFreeMemory(device,colorMemory,nullptr);
    vkFreeMemory(device,depthMemory,nullptr);
    vkFreeMemory(device,readbackMemory,nullptr);
    return 0;
}

int main(int argc,char** argv){
    if(argc!=2&&argc!=3)FAIL("usage: vklayer-gpu <out.bgra> [<shader dir>]");
    const char* shaders=argc==3?argv[2]:nullptr;
    const bool colorOnly=std::getenv("NORTHLIGHT_TEST_COLOR_ONLY")!=nullptr;
    DWORD versionHandle=0;   // imports VERSION.dll like WowClient64.exe, so the loader stub can be tested beside it
    if(!GetFileVersionInfoSizeW(L"kernel32.dll",&versionHandle))FAIL("GetFileVersionInfoSizeW failed");
    HMODULE loader=LoadLibraryW(L"vulkan-1.dll");
    if(!loader){std::fprintf(stderr,"vulkan-1.dll not found\n");return 2;}
    gipa=reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(loader,"vkGetInstanceProcAddr"));
    vkCreateInstance=reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr,"vkCreateInstance"));

    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName="northlight-vklayer-test";app.apiVersion=VK_API_VERSION_1_2;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};   // the layer is enabled by the environment
    ici.pApplicationInfo=&app;
    VkInstance instance;
    VKCHECK(vkCreateInstance(&ici,nullptr,&instance));
#define LOAD_INSTANCE(fn) vk##fn=reinterpret_cast<PFN_vk##fn>(gipa(instance,"vk" #fn));if(!vk##fn)FAIL("missing vk" #fn);
    INSTANCE_FUNCS(LOAD_INSTANCE)

    uint32_t count=0;
    VKCHECK(vkEnumeratePhysicalDevices(instance,&count,nullptr));
    std::vector<VkPhysicalDevice> physicals(count);
    if(count)VKCHECK(vkEnumeratePhysicalDevices(instance,&count,physicals.data()));
    VkPhysicalDevice physical=VK_NULL_HANDLE;uint32_t family=0,graphicsQueues=0;int best=-1;
    for(VkPhysicalDevice p:physicals){
        VkPhysicalDeviceProperties props;vkGetPhysicalDeviceProperties(p,&props);
        VkFormatProperties depth;vkGetPhysicalDeviceFormatProperties(p,VK_FORMAT_D32_SFLOAT_S8_UINT,&depth);
        if(const char* test=std::getenv("NORTHLIGHT_TEST_RESTART");test&&!std::strncmp(test,"discard-",8)){
            vkGetPhysicalDeviceFormatProperties(p,VK_FORMAT_D24_UNORM_S8_UINT,&depth);
            if(!(depth.optimalTilingFeatures&VK_FORMAT_FEATURE_TRANSFER_SRC_BIT))continue;
        }
        const VkFormatFeatureFlags need=VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT|VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        if((depth.optimalTilingFeatures&need)!=need)continue;
        uint32_t n=0;vkGetPhysicalDeviceQueueFamilyProperties(p,&n,nullptr);
        std::vector<VkQueueFamilyProperties> families(n);vkGetPhysicalDeviceQueueFamilyProperties(p,&n,families.data());
        for(uint32_t f=0;f<n;++f){
            if(!(families[f].queueFlags&VK_QUEUE_GRAPHICS_BIT))continue;
            const int score=props.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU?2:props.deviceType==VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU?1:0;
            if(score>best){best=score;physical=p;family=f;graphicsQueues=families[f].queueCount;}
            break;
        }
    }
    if(!physical){std::fprintf(stderr,"no device with graphics and sampled D32S8\n");return 2;}
    {VkPhysicalDeviceProperties props;vkGetPhysicalDeviceProperties(physical,&props);std::printf("device: %s\n",props.deviceName);}
    const bool dynamicDepth=dynamicDepthFixture();
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT eds{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT};
    if(dynamicDepth){
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&eds};
        vkGetPhysicalDeviceFeatures2(physical,&features);
        if(!eds.extendedDynamicState)FAIL("extendedDynamicState is unavailable");
    }
    vkGetPhysicalDeviceMemoryProperties(physical,&memoryProperties);

    const float priority[]{1.f,1.f};
    const char* magmaSequence=std::getenv("NORTHLIGHT_TEST_MAGMA_SHADE_SEQUENCE");
    bool magmaQueues=magmaSequence&&!std::strcmp(magmaSequence,"3")&&graphicsQueues>=2;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex=family;qci.queueCount=1;qci.pQueuePriorities=priority;
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount=1;dci.pQueueCreateInfos=&qci;
    VkPhysicalDeviceFeatures core{};
    VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    const bool skyFixture=std::getenv("NORTHLIGHT_TEST_HDR_SKY")!=nullptr;
    const bool indirect=skyFixture||std::getenv("NORTHLIGHT_TEST_QUEST_INDIRECT")||indirectActorFixture()||std::getenv("NORTHLIGHT_TEST_WATER_SCENE")||std::getenv("NORTHLIGHT_TEST_TERRAIN_WEATHER")||
        ModelData::receiverBatch();
    const char* spellFogMode=std::getenv("NORTHLIGHT_TEST_SPELL_FOG");
    const bool stockMaterial=skyFixture||std::getenv("NORTHLIGHT_TEST_WMO_CAVITY")||std::getenv("NORTHLIGHT_TEST_BLOB_DECAL")||std::getenv("NORTHLIGHT_TEST_TERRAIN_WEATHER")||
                             (spellFogMode&&!std::strncmp(spellFogMode,"consumer-",9));
    if(indirect||stockMaterial||magmaQueues){
        VkPhysicalDeviceVulkan12Features supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&supported};
        vkGetPhysicalDeviceFeatures2(physical,&features);
        magmaQueues=magmaQueues&&supported.timelineSemaphore;
        if(magmaQueues){qci.queueCount=2;v12.timelineSemaphore=VK_TRUE;}
        if(indirect){
            if(!features.features.multiDrawIndirect||!features.features.drawIndirectFirstInstance||!supported.drawIndirectCount)
                FAIL("device has no indexed indirect-count drawing with first instance");
            v12.drawIndirectCount=VK_TRUE;
            core.multiDrawIndirect=core.drawIndirectFirstInstance=VK_TRUE;
        }
        if(skyFixture||std::getenv("NORTHLIGHT_TEST_PARTICLE_ART")||std::getenv("NORTHLIGHT_TEST_QUEST_ART")){
            if(!features.features.textureCompressionBC)FAIL("device does not support BC3 sky art");
            core.textureCompressionBC=VK_TRUE;
        }
        if(stockMaterial){
            if(!supported.runtimeDescriptorArray||!supported.shaderSampledImageArrayNonUniformIndexing)
                FAIL("device has no bindless sampled-image indexing for the stock material fixture");
            v12.runtimeDescriptorArray=v12.shaderSampledImageArrayNonUniformIndexing=VK_TRUE;
        }
        dci.pEnabledFeatures=&core;dci.pNext=&v12;
    }
    VkDevice device;
    std::vector<const char*> extensions;
    if(std::getenv("NORTHLIGHT_TEST_UPLOAD_READS"))extensions.push_back(VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
    if(dynamicDepth){
        eds.pNext=const_cast<void*>(dci.pNext);
        dci.pNext=&eds;
        extensions.push_back(VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME);
    }
    VkPhysicalDeviceSynchronization2Features sync2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES};
    if(std::getenv("NORTHLIGHT_TEST_SUBMIT2")){
        sync2.synchronization2=VK_TRUE;sync2.pNext=const_cast<void*>(dci.pNext);
        dci.pNext=&sync2;
        extensions.push_back(VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME);
    }
    VkPhysicalDeviceConditionalRenderingFeaturesEXT conditional{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CONDITIONAL_RENDERING_FEATURES_EXT};
    VkPhysicalDeviceDepthBiasControlFeaturesEXT biasControl{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_BIAS_CONTROL_FEATURES_EXT};
    if(const char* restart=std::getenv("NORTHLIGHT_TEST_RESTART")){
        if(!std::strcmp(restart,"bias")){
            biasControl.depthBiasControl=VK_TRUE;
            biasControl.pNext=const_cast<void*>(dci.pNext);dci.pNext=&biasControl;
            extensions.push_back(VK_EXT_DEPTH_BIAS_CONTROL_EXTENSION_NAME);
        }
        if(!std::strcmp(restart,"conditional")){
            conditional.conditionalRendering=VK_TRUE;
            conditional.pNext=const_cast<void*>(dci.pNext);dci.pNext=&conditional;
            extensions.push_back(VK_EXT_CONDITIONAL_RENDERING_EXTENSION_NAME);
        }
        if(!std::strcmp(restart,"feedback"))extensions.push_back(VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME);
    }
    dci.enabledExtensionCount=uint32_t(extensions.size());dci.ppEnabledExtensionNames=extensions.data();
    VKCHECK(vkCreateDevice(physical,&dci,nullptr,&device));
    if(dynamicDepth)std::printf("extended dynamic state enabled\n");
    if(const char* mode=std::getenv("NORTHLIGHT_TEST_MAGMA_SHADE_SEQUENCE");mode&&!std::strcmp(mode,"2"))
        if(render(device,family,argv[1],shaders,colorOnly,false))return 1;
    uint64_t clockOffsetMs=0;
    const auto advanceClock=[&](uint64_t stepMs){
        clockOffsetMs+=stepMs;
        char buf[32];
        std::snprintf(buf,sizeof buf,"%llu",(unsigned long long)clockOffsetMs);
        _putenv_s("NORTHLIGHT_TEST_CLOCK_OFFSET_MS",buf);
    };
    if(const char* mode=std::getenv("NORTHLIGHT_TEST_CATALOGUE_POINT_SHADOW");mode&&!std::strcmp(mode,"discard")){
        // Destroy ten recorded primaries without submitting any lamp draw.
        // Empty submissions advance the fixture frame, not the refresh clock.
        for(unsigned i=0;i<10;++i){
            if(render(device,family,argv[1],shaders,colorOnly,false))return 1;
            VkQueue queue;vkGetDeviceQueue(device,family,0,&queue);
            VKCHECK(vkQueueSubmit(queue,0,nullptr,VK_NULL_HANDLE));
        }
        // Allow a full refresh even on the old path before reading device pixels.
        advanceClock(200);
    }
    if(const char* restart=std::getenv("NORTHLIGHT_TEST_RESTART");restart&&!std::strcmp(restart,"state")){
        // Cold and repeat on the same framebuffer, then a new size on the same device.
        if(render(device,family,argv[1],shaders,colorOnly,true,0,false,W+32))return 1;
    }
    if(render(device,family,argv[1],shaders,colorOnly))return 1;
    if(const char* mode=std::getenv("NORTHLIGHT_TEST_CATALOGUE_POINT_SHADOW");mode&&!std::strcmp(mode,"reusable"))
        _putenv_s("NORTHLIGHT_TEST_CATALOGUE_POINT_SHADOW","wait");
    if(const char* prefix=std::getenv("NORTHLIGHT_TEST_NATIVE_SEQUENCE")){
        // Save the first three frames separately. The normal output holds recovery.
        for(int i=0;i<3;++i){
            const auto path=std::string(prefix)+std::to_string(i);
            if(!CopyFileA(argv[1],path.c_str(),FALSE))return 1;
            if(render(device,family,argv[1],shaders,colorOnly))return 1;
        }
    }else if(std::getenv("NORTHLIGHT_TEST_BLOB_DECAL")||std::getenv("NORTHLIGHT_TEST_RECEIVER_MARKS")){
        // Secondary draws see the filter settings from the preceding world pass.
        if(render(device,family,argv[1],shaders,colorOnly))return 1;
    }
    if(std::getenv("NORTHLIGHT_TEST_OVERLAY_DRAW")){
        // The layer draws a clipped settings-panel quad list onto its own offscreen image (settings_overlay.inl).
        using Selftest=int(*)(VkDevice,VkQueue,uint32_t,uint32_t*,uint32_t*,uint32_t*);
        const auto selftest=reinterpret_cast<Selftest>(GetProcAddress(GetModuleHandleA("northlight.vulkan.dll"),"nlvk_overlay_selftest"));
        if(!selftest)FAIL("the layer exports no nlvk_overlay_selftest");
        VkQueue overlayQueue;vkGetDeviceQueue(device,family,0,&overlayQueue);
        uint32_t covered=0,uncovered=0,clippedOut=0;
        const int bad=selftest(device,overlayQueue,family,&covered,&uncovered,&clippedOut);
        std::printf("overlay selftest: bad=%d covered=%u uncovered=%u clippedOut=%u\n",bad,covered,uncovered,clippedOut);
        if(bad||covered!=512||uncovered!=128*64-512||clippedOut)FAIL("overlay selftest mismatch");
    }
    if(spellFogMode&&!std::strcmp(spellFogMode,"consumer-layer-reuse")){
        const auto second=std::string(argv[1])+".neutral";
        if(render(device,family,second.c_str(),shaders,colorOnly,true,0,true))return 1;
    }
    if(magmaSequence){
        const auto repeated=std::string(argv[1])+".magma-reuse";
        if(render(device,family,repeated.c_str(),shaders,colorOnly,true,magmaQueues?1u:0u))return 1;
    }
    if(const char* mode=std::getenv("NORTHLIGHT_TEST_CATALOGUE_POINT_SHADOW");mode&&!std::strcmp(mode,"repeat")){
        const auto repeated=std::string(argv[1])+".repeat";
        if(render(device,family,repeated.c_str(),shaders,colorOnly))return 1;
    }
    const auto readLog=[&](std::streamoff from){
        const char* path=std::getenv("NORTHLIGHT_TEST_LOG_PATH");
        std::ifstream file(path?path:"",std::ios::binary);
        file.seekg(from);
        return std::string(std::istreambuf_iterator<char>(file),{});
    };
    std::streamoff logStart=0;   // where the current device's lines begin
    const ULONGLONG waitUntil=GetTickCount64()+40000;   // for all devices together, below the harness's own limit
    const auto extraFrames=[&]{
        const char* frames=std::getenv("NORTHLIGHT_TEST_EXTRA_FRAMES");
        if(!frames)return 0;
        // Render until the layer's log has this text.
        if(const char* text=std::getenv("NORTHLIGHT_TEST_WAIT_LOG"))
            while(readLog(logStart).find(text)==std::string::npos){
                if(GetTickCount64()>=waitUntil)FAIL("the layer never logged what NORTHLIGHT_TEST_WAIT_LOG waits for");
                advanceClock(50);
                if(render(device,family,argv[1],shaders,colorOnly))return 1;
            }
        // Time-based trackers (equipment lights fade in over several frames) need a running session.
        const unsigned sleepMs=std::getenv("NORTHLIGHT_TEST_EXTRA_FRAME_SLEEP_MS")?unsigned(std::atoi(std::getenv("NORTHLIGHT_TEST_EXTRA_FRAME_SLEEP_MS"))):0u;
        const int count=std::atoi(frames);
        for(int frame=0;frame<count;++frame){
            advanceClock(50);
            if(frame+1==count){
                if(const char* inner=std::getenv("NORTHLIGHT_TEST_LAST_LAMP_INNER_CM"))
                    _putenv_s("NORTHLIGHT_TEST_LAMP_INNER_CM",std::string(inner).c_str());
            }
            if(sleepMs)Sleep(sleepMs);
            if(render(device,family,argv[1],shaders,colorOnly))return 1;
        }
        return 0;
    };
    if(extraFrames())return 1;
    if(const char* path=std::getenv("NORTHLIGHT_TEST_MEDIUM_PATH")){
        // One frame with the camera in each of these, separated by ';'.
        const std::string media=path;
        for(size_t at=0;at<media.size();){
            const size_t end=std::min(media.find(';',at),media.size());
            _putenv_s("NORTHLIGHT_TEST_UNDERWATER",media.substr(at,end-at).c_str());
            if(render(device,family,argv[1],shaders,colorOnly))return 1;
            at=end+1;
        }
    }
    if(const char* path=std::getenv("NORTHLIGHT_TEST_ACTOR_PATH")){
        // One frame per actor root "right,up,forward", separated by ';'. A '!' in front records the frame and drops it.
        const std::string roots=path;
        for(unsigned frame=0;frame<10;++frame){   // the liquid tiles load asynchronously
            Sleep(45);
            if(render(device,family,argv[1],shaders,colorOnly))return 1;
        }
        for(size_t at=0;at<roots.size();){
            const size_t end=std::min(roots.find(';',at),roots.size());
            const bool dropped=roots[at]=='!';
            _putenv_s("NORTHLIGHT_TEST_ACTOR_ROOT",roots.substr(at+dropped,end-at-dropped).c_str());
            if(render(device,family,argv[1],shaders,colorOnly,!dropped))return 1;
            at=end+1;
        }
    }
    if(const char* path=std::getenv("NORTHLIGHT_TEST_LAST_CAMERAS")){
        // One frame per camera position "x,y,z", separated by ';'. The draws stay those of the camera at the origin.
        const std::string cameras=path;
        for(size_t at=0;at<cameras.size();){
            const size_t end=std::min(cameras.find(';',at),cameras.size());
            _putenv_s("NORTHLIGHT_TEST_CAMERA_POSITION",cameras.substr(at,end-at).c_str());
            if(render(device,family,argv[1],shaders,colorOnly))return 1;
            at=end+1;
        }
    }
    if(std::getenv("NORTHLIGHT_TEST_FROST_WARMUP")){
        for(unsigned frame=0;frame<30;++frame){
            advanceClock(50);
            if(render(device,family,argv[1],shaders,colorOnly))return 1;
        }
    }
    if(std::getenv("NORTHLIGHT_TEST_TIDEGLASS_RECEIVER_PLANE")||std::getenv("NORTHLIGHT_TEST_TIDEGLASS_ACTOR_OCCLUSION")){
        // The archive index and then its current tile window load asynchronously.
        for(unsigned frame=0;frame<8;++frame){
            Sleep(45);
            if(render(device,family,argv[1],shaders,colorOnly))return 1;
        }
    }
    if(std::getenv("NORTHLIGHT_TEST_RECREATE_DEVICE")){
        logStart=std::streamoff(readLog(0).size());
        VkDevice second;
        VKCHECK(vkCreateDevice(physical,&dci,nullptr,&second));
        const std::string secondFrame=std::string(argv[1])+".second";
        if(render(second,family,secondFrame.c_str(),shaders,colorOnly))return 1;
        vkDestroyDevice(device,nullptr);
        device=second;
        const std::string afterDestroy=std::string(argv[1])+".after-destroy";
        if(render(device,family,afterDestroy.c_str(),shaders,colorOnly))return 1;
        if(extraFrames())return 1;   // the picture is now the second device's
    }
    vkDestroyDevice(device,nullptr);
    vkDestroyInstance(instance,nullptr);
    return 0;
}
