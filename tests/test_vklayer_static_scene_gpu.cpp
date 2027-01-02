// Hardware test of nlvk::GpuStaticWorldScene: incremental BLAS caching, TLAS reuse, eviction and Dalaran peak memory.
#define VK_NO_PROTOTYPES
#include "windows_worker_policy.h"
#include <windows.h>
#include <vulkan/vulkan.h>
#include "gpu_static_world_scene.h"
#include "scene_source_cache.h"
#include "utf8_path.h"
#include "static_scene_probe_comp.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace NorthlightGI;
using namespace nlvk;
namespace sw = nlvk::static_world;

#define REQUIRE(ok, ...) do { if (!(ok)) { std::fprintf(stderr, "FAIL %d: ", __LINE__); std::fprintf(stderr, __VA_ARGS__); std::fputc('\n', stderr); std::exit(1); } } while (0)
#define VKCHECK(call) do { const VkResult r_ = (call); REQUIRE(r_ == VK_SUCCESS, "%s: %d", #call, int(r_)); } while (0)

namespace {

#define INSTANCE_FUNCS(X) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceQueueFamilyProperties) X(GetPhysicalDeviceProperties2) \
    X(GetPhysicalDeviceFeatures2) X(GetPhysicalDeviceMemoryProperties) X(GetPhysicalDeviceFormatProperties) \
    X(EnumerateDeviceExtensionProperties) X(CreateDevice) X(GetDeviceProcAddr) X(DestroyInstance)
#define DEVICE_FUNCS(X) X(GetDeviceQueue) X(CreateBuffer) X(DestroyBuffer) X(GetBufferMemoryRequirements) X(AllocateMemory) X(FreeMemory) \
    X(BindBufferMemory) X(MapMemory) X(UnmapMemory) X(FlushMappedMemoryRanges) X(GetBufferDeviceAddress) \
    X(CreateCommandPool) X(DestroyCommandPool) X(AllocateCommandBuffers) X(BeginCommandBuffer) X(EndCommandBuffer) X(ResetCommandBuffer) \
    X(CmdPipelineBarrier) X(CmdCopyBuffer) X(CmdBindPipeline) X(CmdBindDescriptorSets) X(CmdPushConstants) X(CmdDispatch) \
    X(CreateFence) X(DestroyFence) X(ResetFences) X(WaitForFences) X(QueueSubmit) \
    X(CreateShaderModule) X(DestroyShaderModule) X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) \
    X(CreatePipelineLayout) X(DestroyPipelineLayout) X(CreateComputePipelines) X(DestroyPipeline) \
    X(CreateDescriptorPool) X(DestroyDescriptorPool) X(AllocateDescriptorSets) X(UpdateDescriptorSets) X(DestroyDevice) \
    X(CreateAccelerationStructureKHR) X(DestroyAccelerationStructureKHR) X(GetAccelerationStructureBuildSizesKHR) \
    X(CmdBuildAccelerationStructuresKHR) X(GetAccelerationStructureDeviceAddressKHR)
#define DECLARE(fn) PFN_vk##fn vk##fn = nullptr;
INSTANCE_FUNCS(DECLARE)
DEVICE_FUNCS(DECLARE)
#undef DECLARE

struct Counters {
    uint32_t blasBuilds = 0, tlasBuilds = 0;
    int liveBuffers = 0, liveMemories = 0, liveLevels = 0;
    void resetBuilds() { blasBuilds = tlasBuilds = 0; }
};
Counters gCounters;

struct SceneDevice {
    VkDevice handle = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties memory{};
    nlvk::RayQueryDevice rayQuery;

    static VKAPI_ATTR VkResult VKAPI_CALL CreateBuffer(VkDevice d, const VkBufferCreateInfo* i, const VkAllocationCallbacks* a, VkBuffer* o) {
        const VkResult r = vkCreateBuffer(d, i, a, o);
        if (r == VK_SUCCESS) ++gCounters.liveBuffers;
        return r;
    }
    static VKAPI_ATTR void VKAPI_CALL DestroyBuffer(VkDevice d, VkBuffer b, const VkAllocationCallbacks* a) {
        if (b) --gCounters.liveBuffers;
        vkDestroyBuffer(d, b, a);
    }
    static VKAPI_ATTR void VKAPI_CALL GetBufferMemoryRequirements(VkDevice d, VkBuffer b, VkMemoryRequirements* o) {
        vkGetBufferMemoryRequirements(d, b, o);
    }
    static VKAPI_ATTR VkResult VKAPI_CALL AllocateMemory(VkDevice d, const VkMemoryAllocateInfo* i, const VkAllocationCallbacks* a, VkDeviceMemory* o) {
        const VkResult r = vkAllocateMemory(d, i, a, o);
        if (r == VK_SUCCESS) ++gCounters.liveMemories;
        return r;
    }
    static VKAPI_ATTR void VKAPI_CALL FreeMemory(VkDevice d, VkDeviceMemory m, const VkAllocationCallbacks* a) {
        if (m) --gCounters.liveMemories;
        vkFreeMemory(d, m, a);
    }
    static VKAPI_ATTR VkResult VKAPI_CALL BindBufferMemory(VkDevice d, VkBuffer b, VkDeviceMemory m, VkDeviceSize o) {
        return vkBindBufferMemory(d, b, m, o);
    }
    static VKAPI_ATTR VkResult VKAPI_CALL MapMemory(VkDevice d, VkDeviceMemory m, VkDeviceSize o, VkDeviceSize s, VkMemoryMapFlags f, void** p) {
        return vkMapMemory(d, m, o, s, f, p);
    }
    static VKAPI_ATTR void VKAPI_CALL UnmapMemory(VkDevice d, VkDeviceMemory m) {
        vkUnmapMemory(d, m);
    }
    static VKAPI_ATTR void VKAPI_CALL CmdPipelineBarrier(VkCommandBuffer cb, VkPipelineStageFlags ss, VkPipelineStageFlags ds,
                                                         VkDependencyFlags f, uint32_t mn, const VkMemoryBarrier* m,
                                                         uint32_t bn, const VkBufferMemoryBarrier* b,
                                                         uint32_t in, const VkImageMemoryBarrier* im) {
        vkCmdPipelineBarrier(cb, ss, ds, f, mn, m, bn, b, in, im);
    }
    static VKAPI_ATTR VkResult VKAPI_CALL createAS(VkDevice d, const VkAccelerationStructureCreateInfoKHR* i, const VkAllocationCallbacks* a, VkAccelerationStructureKHR* o) {
        const VkResult r = vkCreateAccelerationStructureKHR(d, i, a, o);
        if (r == VK_SUCCESS) ++gCounters.liveLevels;
        return r;
    }
    static VKAPI_ATTR void VKAPI_CALL destroyAS(VkDevice d, VkAccelerationStructureKHR h, const VkAllocationCallbacks* a) {
        if (h) --gCounters.liveLevels;
        vkDestroyAccelerationStructureKHR(d, h, a);
    }
    static VKAPI_ATTR void VKAPI_CALL buildAS(VkCommandBuffer cb, uint32_t n, const VkAccelerationStructureBuildGeometryInfoKHR* infos,
                                              const VkAccelerationStructureBuildRangeInfoKHR* const* ranges) {
        for (uint32_t i = 0; i < n; ++i) {
            if (infos[i].type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR) ++gCounters.blasBuilds;
            else if (infos[i].type == VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR) ++gCounters.tlasBuilds;
        }
        vkCmdBuildAccelerationStructuresKHR(cb, n, infos, ranges);
    }
};

struct ProbeRay { float ox, oy, oz, tmin, dx, dy, dz, tmax; };
struct ProbeHit { uint32_t hit, customIndex, geometryIndex, primitiveIndex, tBits, categoryMask, page, materialId; };

struct HostBuffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void* mapped = nullptr;
    VkDeviceSize size = 0;
};

class Gpu {
public:
    static constexpr uint32_t MaxRays = 64;

    Gpu() {
        const HMODULE loader = LoadLibraryW(L"vulkan-1.dll");
        REQUIRE(loader, "no Vulkan loader");
        const auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(reinterpret_cast<void*>(GetProcAddress(loader, "vkGetInstanceProcAddr")));
        const auto create = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "northlight-static-scene-gpu";
        app.apiVersion = VK_API_VERSION_1_2;
        VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ici.pApplicationInfo = &app;
        VKCHECK(create(&ici, nullptr, &instance_));
#define LOAD_I(fn) vk##fn = reinterpret_cast<PFN_vk##fn>(gipa(instance_, "vk" #fn)); REQUIRE(vk##fn, "missing vk" #fn);
        INSTANCE_FUNCS(LOAD_I)
#undef LOAD_I
        selectDevice();
        createDevice();
        createPipeline();
    }

    ~Gpu() {
        destroyBuffer(rays_);
        destroyBuffer(hits_);
        vkDestroyFence(device_, fence_, nullptr);
        vkDestroyCommandPool(device_, pool_, nullptr);
        vkDestroyDescriptorPool(device_, descPool_, nullptr);
        vkDestroyPipeline(device_, pipeline_, nullptr);
        vkDestroyPipelineLayout(device_, pipeLayout_, nullptr);
        vkDestroyDescriptorSetLayout(device_, setLayout_, nullptr);
        vkDestroyDevice(device_, nullptr);
        vkDestroyInstance(instance_, nullptr);
    }

    Gpu(const Gpu&) = delete;
    Gpu& operator=(const Gpu&) = delete;

    SceneDevice makeSceneDevice(VkDeviceSize overrideHeapBytes = 0) const {
        SceneDevice d{};
        d.handle = device_;
        d.memory = memory_;
        if (overrideHeapBytes) {
            for (uint32_t i = 0; i < d.memory.memoryHeapCount; ++i)
                if (d.memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
                    d.memory.memoryHeaps[i].size = std::min(d.memory.memoryHeaps[i].size, overrideHeapBytes);
        }
        d.rayQuery.ready = true;
        d.rayQuery.queueFamily = family_;
        d.rayQuery.maxPrimitives = asProps_.maxPrimitiveCount;
        d.rayQuery.maxGeometry = asProps_.maxGeometryCount;
        d.rayQuery.maxInstance = asProps_.maxInstanceCount;
        d.rayQuery.scratchAlignment = asProps_.minAccelerationStructureScratchOffsetAlignment;
        d.rayQuery.limits = basicProps_.limits;
        d.rayQuery.CreateAccelerationStructureKHR = SceneDevice::createAS;
        d.rayQuery.DestroyAccelerationStructureKHR = SceneDevice::destroyAS;
        d.rayQuery.GetAccelerationStructureBuildSizesKHR = vkGetAccelerationStructureBuildSizesKHR;
        d.rayQuery.GetAccelerationStructureDeviceAddressKHR = vkGetAccelerationStructureDeviceAddressKHR;
        d.rayQuery.CmdBuildAccelerationStructuresKHR = SceneDevice::buildAS;
        d.rayQuery.GetBufferDeviceAddress = vkGetBufferDeviceAddress;
        d.rayQuery.CmdCopyBuffer = vkCmdCopyBuffer;
        d.rayQuery.FlushMappedMemoryRanges = vkFlushMappedMemoryRanges;
        return d;
    }

    void begin() {
        VKCHECK(vkResetCommandBuffer(cmd_, 0));
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VKCHECK(vkBeginCommandBuffer(cmd_, &bi));
    }

    void submitAsync() {
        VKCHECK(vkEndCommandBuffer(cmd_));
        VKCHECK(vkResetFences(device_, 1, &fence_));
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd_;
        VKCHECK(vkQueueSubmit(queue_, 1, &si, fence_));
    }

    void waitFence() {
        VKCHECK(vkWaitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX));
    }

    VkCommandBuffer cmd() const { return cmd_; }

    void bindView(const sw::View& view) {
        VkWriteDescriptorSetAccelerationStructureKHR asWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};
        asWrite.accelerationStructureCount = 1;
        asWrite.pAccelerationStructures = &view.top;

        VkDescriptorBufferInfo geo[4]{};
        for (uint32_t i = 0; i < 4; ++i)
            geo[i] = view.geometry[i].buffer ? view.geometry[i] : view.geometry[0];
        const VkDescriptorBufferInfo rayBuf{rays_.buffer, 0, VK_WHOLE_SIZE};
        const VkDescriptorBufferInfo hitBuf{hits_.buffer, 0, VK_WHOLE_SIZE};

        VkWriteDescriptorSet writes[8]{};
        for (uint32_t i = 0; i < 8; ++i) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = set_;
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        }
        writes[0].pNext = &asWrite;
        writes[1].pBufferInfo = &view.placements;
        for (uint32_t i = 0; i < 4; ++i) writes[2 + i].pBufferInfo = &geo[i];
        writes[6].pBufferInfo = &rayBuf;
        writes[7].pBufferInfo = &hitBuf;
        vkUpdateDescriptorSets(device_, 8, writes, 0, nullptr);
    }

    void recordTrace(const std::vector<ProbeRay>& rays, bool commitNonOpaque) {
        REQUIRE(!rays.empty() && rays.size() <= MaxRays, "ray count %zu", rays.size());
        std::memcpy(rays_.mapped, rays.data(), rays.size() * sizeof(ProbeRay));
        vkCmdBindPipeline(cmd_, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
        vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_COMPUTE, pipeLayout_, 0, 1, &set_, 0, nullptr);
        const uint32_t push[2] = {uint32_t(rays.size()), commitNonOpaque ? 1u : 0u};
        vkCmdPushConstants(cmd_, pipeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), push);
        vkCmdDispatch(cmd_, 1, 1, 1);
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                             0, 1, &mb, 0, nullptr, 0, nullptr);
    }

    std::vector<ProbeHit> trace(const sw::View& view, const std::vector<ProbeRay>& rays, bool commitNonOpaque = false) {
        bindView(view);
        begin();
        recordTrace(rays, commitNonOpaque);
        submitAsync();
        waitFence();
        return readHits(rays.size());
    }

    std::vector<ProbeHit> readHits(size_t count) const {
        std::vector<ProbeHit> out(count);
        std::memcpy(out.data(), hits_.mapped, count * sizeof(ProbeHit));
        return out;
    }

private:
    VkInstance instance_ = VK_NULL_HANDLE;
    VkPhysicalDevice physical_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    uint32_t family_ = 0;
    VkPhysicalDeviceMemoryProperties memory_{};
    VkPhysicalDeviceProperties basicProps_{};
    VkPhysicalDeviceAccelerationStructurePropertiesKHR asProps_{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkCommandPool pool_ = VK_NULL_HANDLE;
    VkCommandBuffer cmd_ = VK_NULL_HANDLE;
    VkFence fence_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout pipeLayout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    VkDescriptorPool descPool_ = VK_NULL_HANDLE;
    VkDescriptorSet set_ = VK_NULL_HANDLE;
    HostBuffer rays_, hits_;

    HostBuffer makeHostBuffer(VkDeviceSize size, VkBufferUsageFlags usage) {
        HostBuffer b{};
        b.size = size;
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        ci.size = size;
        ci.usage = usage;
        VKCHECK(vkCreateBuffer(device_, &ci, nullptr, &b.buffer));
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(device_, b.buffer, &req);
        const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        uint32_t type = UINT32_MAX;
        for (uint32_t i = 0; i < memory_.memoryTypeCount; ++i)
            if ((req.memoryTypeBits & (1u << i)) && (memory_.memoryTypes[i].propertyFlags & want) == want) { type = i; break; }
        REQUIRE(type != UINT32_MAX, "no coherent host memory");
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = type;
        VKCHECK(vkAllocateMemory(device_, &ai, nullptr, &b.memory));
        VKCHECK(vkBindBufferMemory(device_, b.buffer, b.memory, 0));
        VKCHECK(vkMapMemory(device_, b.memory, 0, VK_WHOLE_SIZE, 0, &b.mapped));
        return b;
    }

    void destroyBuffer(HostBuffer& b) {
        if (b.mapped) vkUnmapMemory(device_, b.memory);
        if (b.buffer) vkDestroyBuffer(device_, b.buffer, nullptr);
        if (b.memory) vkFreeMemory(device_, b.memory, nullptr);
        b = {};
    }

    void selectDevice() {
        uint32_t count = 0;
        VKCHECK(vkEnumeratePhysicalDevices(instance_, &count, nullptr));
        std::vector<VkPhysicalDevice> devs(count);
        if (count) VKCHECK(vkEnumeratePhysicalDevices(instance_, &count, devs.data()));
        for (VkPhysicalDevice c : devs) {
            uint32_t n = 0;
            vkEnumerateDeviceExtensionProperties(c, nullptr, &n, nullptr);
            std::vector<VkExtensionProperties> exts(n);
            vkEnumerateDeviceExtensionProperties(c, nullptr, &n, exts.data());
            const auto has = [&](const char* name) {
                return std::any_of(exts.begin(), exts.end(), [&](const auto& e) { return !std::strcmp(e.extensionName, name); });
            };
            VkPhysicalDeviceAccelerationStructurePropertiesKHR ap{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
            VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &ap};
            vkGetPhysicalDeviceProperties2(c, &p2);
            if (p2.properties.apiVersion < VK_API_VERSION_1_2 || !has(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME) ||
                !has(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) || !has(VK_KHR_RAY_QUERY_EXTENSION_NAME)) continue;
            VkPhysicalDeviceRayQueryFeaturesKHR rq{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
            VkPhysicalDeviceAccelerationStructureFeaturesKHR as{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, &rq};
            VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &as};
            VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v12};
            vkGetPhysicalDeviceFeatures2(c, &f2);
            VkFormatProperties fp{};
            vkGetPhysicalDeviceFormatProperties(c, VK_FORMAT_R32G32B32_SFLOAT, &fp);
            if (!rq.rayQuery || !as.accelerationStructure || !v12.bufferDeviceAddress ||
                !(fp.bufferFeatures & VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR)) continue;
            const bool discrete = p2.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
            if (physical_ && !discrete) continue;
            physical_ = c;
            basicProps_ = p2.properties;
            asProps_ = ap;
            vkGetPhysicalDeviceMemoryProperties(c, &memory_);
            if (discrete) break;
        }
        REQUIRE(physical_, "no Vulkan 1.2 ray-query device");
        uint32_t fCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physical_, &fCount, nullptr);
        std::vector<VkQueueFamilyProperties> fams(fCount);
        vkGetPhysicalDeviceQueueFamilyProperties(physical_, &fCount, fams.data());
        family_ = UINT32_MAX;
        for (uint32_t i = 0; i < fCount; ++i)
            if (fams[i].queueFlags & VK_QUEUE_COMPUTE_BIT) {
                family_ = i;
                if (fams[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) break;
            }
        REQUIRE(family_ != UINT32_MAX, "no compute queue family");
    }

    void createDevice() {
        const float prio = 1.0f;
        VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qci.queueFamilyIndex = family_;
        qci.queueCount = 1;
        qci.pQueuePriorities = &prio;
        VkPhysicalDeviceRayQueryFeaturesKHR rq{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
        rq.rayQuery = VK_TRUE;
        VkPhysicalDeviceAccelerationStructureFeaturesKHR as{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, &rq};
        as.accelerationStructure = VK_TRUE;
        VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &as};
        v12.bufferDeviceAddress = VK_TRUE;
        const char* exts[] = {
            VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME,
            VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
            VK_KHR_RAY_QUERY_EXTENSION_NAME,
        };
        VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &v12};
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
        dci.enabledExtensionCount = 3;
        dci.ppEnabledExtensionNames = exts;
        VKCHECK(vkCreateDevice(physical_, &dci, nullptr, &device_));
#define LOAD_D(fn) vk##fn = reinterpret_cast<PFN_vk##fn>(vkGetDeviceProcAddr(device_, "vk" #fn)); REQUIRE(vk##fn, "missing vk" #fn);
        DEVICE_FUNCS(LOAD_D)
#undef LOAD_D
        vkGetDeviceQueue(device_, family_, 0, &queue_);
        VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pci.queueFamilyIndex = family_;
        VKCHECK(vkCreateCommandPool(device_, &pci, nullptr, &pool_));
        VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        cbai.commandPool = pool_;
        cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbai.commandBufferCount = 1;
        VKCHECK(vkAllocateCommandBuffers(device_, &cbai, &cmd_));
        VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VKCHECK(vkCreateFence(device_, &fci, nullptr, &fence_));
        rays_ = makeHostBuffer(MaxRays * sizeof(ProbeRay), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        hits_ = makeHostBuffer(MaxRays * sizeof(ProbeHit), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    }

    void createPipeline() {
        VkDescriptorSetLayoutBinding bindings[8]{};
        for (uint32_t i = 0; i < 8; ++i) {
            bindings[i].binding = i;
            bindings[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            bindings[i].descriptorCount = 1;
            bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        }
        VkDescriptorSetLayoutCreateInfo dsl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dsl.bindingCount = 8;
        dsl.pBindings = bindings;
        VKCHECK(vkCreateDescriptorSetLayout(device_, &dsl, nullptr, &setLayout_));
        VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, 8};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1;
        pl.pSetLayouts = &setLayout_;
        pl.pushConstantRangeCount = 1;
        pl.pPushConstantRanges = &pcr;
        VKCHECK(vkCreatePipelineLayout(device_, &pl, nullptr, &pipeLayout_));
        VkShaderModuleCreateInfo smci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        smci.codeSize = sizeof(static_scene_probe_comp_spv);
        smci.pCode = static_scene_probe_comp_spv;
        VkShaderModule mod = VK_NULL_HANDLE;
        VKCHECK(vkCreateShaderModule(device_, &smci, nullptr, &mod));
        VkComputePipelineCreateInfo cp{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cp.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cp.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        cp.stage.module = mod;
        cp.stage.pName = "main";
        cp.layout = pipeLayout_;
        VKCHECK(vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &cp, nullptr, &pipeline_));
        vkDestroyShaderModule(device_, mod, nullptr);
        VkDescriptorPoolSize sizes[2] = {
            {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1},
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 7},
        };
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dp.maxSets = 1;
        dp.poolSizeCount = 2;
        dp.pPoolSizes = sizes;
        VKCHECK(vkCreateDescriptorPool(device_, &dp, nullptr, &descPool_));
        VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        dsai.descriptorPool = descPool_;
        dsai.descriptorSetCount = 1;
        dsai.pSetLayouts = &setLayout_;
        VKCHECK(vkAllocateDescriptorSets(device_, &dsai, &set_));
    }
};

struct Fgs3Entry {
    uint8_t hashByte;
    uint64_t uid;
    uint32_t category;
    Vec3 low, high;
    std::array<float, 9> matrix;
    Vec3 translation;
};

std::string hashString(uint8_t b) {
    char hex[65]{};
    const char digits[] = "0123456789abcdef";
    for (int i = 0; i < 62; ++i) hex[i] = '0';
    hex[62] = digits[b >> 4];
    hex[63] = digits[b & 15];
    return std::string(hex, 64);
}

void writeTile(const std::filesystem::path& path, const std::vector<Fgs3Entry>& entries) {
    FILE* f = std::fopen(path.string().c_str(), "wb");
    REQUIRE(f, "open %s", path.string().c_str());
    auto u32 = [&](uint32_t v) { REQUIRE(std::fwrite(&v, 4, 1, f) == 1, "write"); };
    auto f32 = [&](float v) { REQUIRE(std::fwrite(&v, 4, 1, f) == 1, "write"); };
    REQUIRE(std::fwrite("FGS3", 1, 4, f) == 4, "write");
    u32(3);
    u32(uint32_t(entries.size()));
    for (const auto& e : entries) {
        uint8_t h[32]{};
        h[31] = e.hashByte;
        REQUIRE(std::fwrite(h, 1, 32, f) == 32, "write");
        u32(uint32_t(e.uid & 0xffffffffu));
        u32(uint32_t(e.uid >> 32));
        u32(e.category);
        f32(e.low.x); f32(e.low.y); f32(e.low.z);
        f32(e.high.x); f32(e.high.y); f32(e.high.z);
        for (float m : e.matrix) f32(m);
        f32(e.translation.x); f32(e.translation.y); f32(e.translation.z);
    }
    std::fclose(f);
}

std::shared_ptr<WorldScene> makeQuadModel(float x0, float y0, float x1, float y1, float z,
                                          bool addCutout = false, float cutoutZ = 0.f) {
    auto s = std::make_shared<WorldScene>();
    s->sourceIdentity = 1;
    s->materials.resize(addCutout ? 2 : 1);
    if (addCutout) {
        s->materials[1].width = s->materials[1].height = 1;
        s->materials[1].rgba = {255, 255, 255, 0};
    }
    s->vertices.push_back({{x0, y0, z}, {0, 0, 1}});
    s->vertices.push_back({{x1, y0, z}, {0, 0, 1}});
    s->vertices.push_back({{x1, y1, z}, {0, 0, 1}});
    s->vertices.push_back({{x0, y1, z}, {0, 0, 1}});
    s->triangles.push_back({0, 1, 2, 0});
    s->triangles.push_back({0, 2, 3, 0});
    if (addCutout) {
        s->vertices.push_back({{x0, y0, cutoutZ}, {0, 0, 1}});
        s->vertices.push_back({{x1, y0, cutoutZ}, {0, 0, 1}});
        s->vertices.push_back({{x1, y1, cutoutZ}, {0, 0, 1}});
        s->vertices.push_back({{x0, y1, cutoutZ}, {0, 0, 1}});
        s->triangles.push_back({4, 5, 6, 1});
        s->triangles.push_back({4, 6, 7, 1});
    }
    return s;
}

void testTileEdgeReuse(Gpu& gpu, const std::filesystem::path& scratch) {
    std::filesystem::create_directories(scratch);
    const std::array<float, 9> id = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const std::array<float, 9> rotScale = {0, -2, 0, 2, 0, 0, 0, 0, 1}; // 90 deg Z rotation + 2x XY scale

    const uint8_t bBuilding = 1, bTerrain = 2, bShadow = 3, bOld = 4, bNew = 5;
    std::map<std::string, std::shared_ptr<WorldScene>> models;
    auto reg = [&](uint8_t b, std::shared_ptr<WorldScene> m) {
        models[scratch.string() + "/" + hashString(b) + ".fgs"] = std::move(m);
    };
    // Building: solid floor at z=5, cutout canopy at z=10, straddling x=[20, 60] (clipped by crop 1 high.x=50).
    reg(bBuilding, makeQuadModel(20, -5, 60, 5, 5, true, 10));
    // Partial terrain: spans x=[-40, 120] at z=0 (clipped in both crop 1 and crop 2).
    reg(bTerrain, makeQuadModel(-40, -20, 120, 20, 0));
    // Out-of-crop shadow caster: base at z=2 (in crop), tall overhang at z=90 (above crop high.z=40!).
    {
        auto m = makeQuadModel(25, 10, 35, 20, 2);
        m->vertices.push_back({{25, 10, 90}, {0, 0, -1}});
        m->vertices.push_back({{35, 10, 90}, {0, 0, -1}});
        m->vertices.push_back({{35, 20, 90}, {0, 0, -1}});
        m->vertices.push_back({{25, 20, 90}, {0, 0, -1}});
        m->triangles.push_back({4, 5, 6, 0});
        m->triangles.push_back({4, 6, 7, 0});
        reg(bShadow, std::move(m));
    }
    reg(bOld, makeQuadModel(-35, -5, -25, 5, 4));
    reg(bNew, makeQuadModel(0, 0, 5, 5, 6)); // Transformed by rotScale + translation(80, 0, 0) -> x=[70,80], y=[0,10], z=6

    const auto tile0 = scratch / "0_0.fg3";
    const auto tile1 = scratch / "1_0.fg3";
    const Fgs3Entry eBuilding{bBuilding, 1001, 2, {20, -5, 4}, {60, 5, 11}, id, {0, 0, 0}};
    const Fgs3Entry eTerrain{bTerrain, 2001, 0, {-40, -20, -1}, {120, 20, 1}, id, {0, 0, 0}};
    const Fgs3Entry eShadow{bShadow, 3001, 2, {25, 10, 1}, {35, 20, 91}, id, {0, 0, 0}};
    const Fgs3Entry eOld{bOld, 4001, 1, {-35, -5, 3}, {-25, 5, 5}, id, {0, 0, 0}};
    const Fgs3Entry eNew{bNew, 5001, 1, {70, 0, 5}, {80, 10, 7}, rotScale, {80, 0, 0}};
    // Both tiles list eBuilding and eTerrain (duplicate entries across tile edge!).
    writeTile(tile0, {eBuilding, eTerrain, eShadow, eOld});
    writeTile(tile1, {eBuilding, eTerrain, eShadow, eNew});
    const std::vector<std::string> tiles = {tile0.string(), tile1.string()};

    std::map<std::string, uint32_t> sceneReads;
    SceneSourceProvider provider = [&](const std::string& p, std::string&, const AllocationAdmission&) {
        return models.at(p);
    };
    SceneSourceRevision revFn = [&](const std::string& p) { return models.at(p)->sourceIdentity; };
    sw::Sources gpuSources{};
    gpuSources.provider = [&](const std::string& p, std::string&, const AllocationAdmission&) {
        ++sceneReads[p];
        return models.at(p);
    };
    gpuSources.revision = revFn;

    auto dev = gpu.makeSceneDevice();
    GpuStaticWorldScene<SceneDevice> scene(dev);
    LocalSceneCache local;

    auto loadCrop = [&](Vec3 low, Vec3 high) {
        BVH bvh;
        StaticSelection sel;
        std::string err;
        REQUIRE(local.build(tiles, scratch.string(), "TestMap", low, high, bvh, err, {}, true, provider, revFn, false, nullptr, {}, {}, &sel),
                "LocalSceneCache::build: %s", err.c_str());
        REQUIRE(sel.reason == StaticSelection::Ready, "selection not ready");
        return sel;
    };

    // 1. Cold build on crop 1 [-50,-50,-10]..[50,50,40]: building, terrain, shadowCaster, oldModel.
    const Vec3 low1{-50, -50, -10}, high1{50, 50, 40};
    const auto sel1 = loadCrop(low1, high1);
    const sw::Bounds bounds1{{low1.x, low1.y, low1.z}, {high1.x, high1.y, high1.z}};
    sw::Request<StaticSelection> req1{"TestMap", bounds1, 1, sel1, true, gpuSources};

    gCounters.resetBuilds();
    auto t1 = scene.prepare(req1);
    REQUIRE(t1, "prepare 1 failed: %s", t1.reason.c_str());
    REQUIRE(t1.blasBuilds == 4 && t1.blasReuses == 0 && t1.instances == 4 && t1.topBuilt && !t1.reused,
            "t1 counts: builds=%u reuses=%u inst=%u", t1.blasBuilds, t1.blasReuses, t1.instances);

    // Record build AND first ray-query trace in the same command buffer via pending view!
    const std::vector<ProbeRay> rays1 = {
        {30, 0, 20, 0.01f, 0, 0, -1, 50},   // 0: building (hits solid at z=5 when skip cutout, cutout at z=10 when commit)
        {-30, 0, 20, 0.01f, 0, 0, -1, 50},  // 1: oldModel at z=4
        {30, 15, 20, 0.01f, 0, 0, 1, 100},  // 2: upward ray hits out-of-crop shadowCaster overhang at z=90 (t=70)!
        {0, 0, 20, 0.01f, 0, 0, -1, 50},    // 3: terrain at z=0
    };
    gpu.bindView(*t1.pending);
    gpu.begin();
    const char* recErr = scene.record(gpu.cmd());
    REQUIRE(!recErr, "record 1: %s", recErr);
    gpu.recordTrace(rays1, false);
    gpu.submitAsync();
    gpu.waitFence();
    REQUIRE(scene.complete(t1, VK_SUCCESS), "complete 1 failed");
    REQUIRE(gCounters.blasBuilds == 4 && gCounters.tlasBuilds == 1, "hw builds 1: %u/%u", gCounters.blasBuilds, gCounters.tlasBuilds);
    for (uint8_t b : {bBuilding, bTerrain, bShadow, bOld})
        REQUIRE(sceneReads[scratch.string() + "/" + hashString(b) + ".fgs"] == 1, "per-key read count for %u", b);

    auto hits1 = gpu.readHits(rays1.size());
    REQUIRE(hits1[0].hit && std::fabs(std::bit_cast<float>(hits1[0].tBits) - 15.f) < 0.01f && hits1[0].materialId == 0 && hits1[0].categoryMask == (1u << 2), "ray0 solid building");
    REQUIRE(hits1[1].hit && std::fabs(std::bit_cast<float>(hits1[1].tBits) - 16.f) < 0.01f && hits1[1].categoryMask == (1u << 1), "ray1 oldModel");
    REQUIRE(hits1[2].hit && std::fabs(std::bit_cast<float>(hits1[2].tBits) - 70.f) < 0.01f, "ray2 out-of-crop shadow caster");
    REQUIRE(hits1[3].hit && std::fabs(std::bit_cast<float>(hits1[3].tBits) - 20.f) < 0.01f && hits1[3].categoryMask == (1u << 0), "ray3 terrain");

    // Verify cutout partition commits when non-opaque is confirmed.
    auto lease1 = scene.acquire(t1.generation);
    REQUIRE(lease1 && lease1->generation == t1.generation, "lease1");
    auto hitsCutout = gpu.trace(*lease1, {rays1[0]}, true);
    REQUIRE(hitsCutout[0].hit && std::fabs(std::bit_cast<float>(hitsCutout[0].tBits) - 10.f) < 0.01f && hitsCutout[0].materialId == 1, "cutout hit");

    // 2. Unchanged scene reuses published generation with zero GPU commands.
    gCounters.resetBuilds();
    auto tReuse = scene.prepare(req1);
    REQUIRE(tReuse && tReuse.reused && !tReuse.topBuilt && tReuse.blasBuilds == 0 && tReuse.generation == t1.generation, "reuse prepare");
    REQUIRE(!scene.record(gpu.cmd()) && scene.complete(tReuse, VK_SUCCESS), "reuse complete");
    REQUIRE(gCounters.blasBuilds == 0 && gCounters.tlasBuilds == 0, "reuse hw builds");

    // 3. Move across tile edge to crop 2 [10,-50,-10]..[110,50,40] while holding lease1:
    // building, terrain, shadowCaster reused (0 BLAS rebuilds), newModel built (1 BLAS build), oldModel leaves.
    const Vec3 low2{10, -50, -10}, high2{110, 50, 40};
    const auto sel2 = loadCrop(low2, high2);
    const sw::Bounds bounds2{{low2.x, low2.y, low2.z}, {high2.x, high2.y, high2.z}};
    sw::Request<StaticSelection> req2{"TestMap", bounds2, 2, sel2, true, gpuSources};

    gCounters.resetBuilds();
    auto t2 = scene.prepare(req2);
    REQUIRE(t2, "prepare 2: %s", t2.reason.c_str());
    REQUIRE(t2.blasBuilds == 1 && t2.blasReuses == 3 && t2.instances == 4 && t2.topBuilt && !t2.reused,
            "t2 counts: builds=%u reuses=%u inst=%u", t2.blasBuilds, t2.blasReuses, t2.instances);
    gpu.begin();
    REQUIRE(!scene.record(gpu.cmd()), "record 2");
    gpu.submitAsync();
    // While fence and lease1 are both held, allocations must remain within the cap.
    REQUIRE(scene.budget().used <= scene.budget().cap && scene.budget().peak <= scene.budget().cap, "budget while fence held");
    gpu.waitFence();
    REQUIRE(scene.complete(t2, VK_SUCCESS), "complete 2");
    REQUIRE(gCounters.blasBuilds == 1 && gCounters.tlasBuilds == 1, "hw builds 2: %u/%u", gCounters.blasBuilds, gCounters.tlasBuilds);
    REQUIRE(sceneReads[scratch.string() + "/" + hashString(bNew) + ".fgs"] == 1, "newModel read once");
    REQUIRE(sceneReads[scratch.string() + "/" + hashString(bBuilding) + ".fgs"] == 1, "building not reread");

    auto lease2 = scene.acquire(t2.generation);
    REQUIRE(lease2, "lease2");
    const std::vector<ProbeRay> rays2 = {
        {75, 5, 20, 0.01f, 0, 0, -1, 50},   // 0: transformed newModel at z=6 (t=14)
        {-30, 0, 20, 0.01f, 0, 0, -1, 50},  // 1: oldModel gone -> miss (terrain starts at -40 so z=0 at t=20!)
        {30, 15, 20, 0.01f, 0, 0, 1, 100},  // 2: out-of-crop shadowCaster overhang still hits at t=70
        {55, 0, 20, 0.01f, 0, 0, -1, 50},   // 3: building beyond crop 1 edge still hits solid at z=5 (t=15)
    };
    auto hits2 = gpu.trace(*lease2, rays2, false);
    REQUIRE(hits2[0].hit && std::fabs(std::bit_cast<float>(hits2[0].tBits) - 14.f) < 0.01f, "ray0 transformed newModel");
    REQUIRE(hits2[1].hit && std::fabs(std::bit_cast<float>(hits2[1].tBits) - 20.f) < 0.01f && hits2[1].categoryMask == (1u << 0), "ray1 oldModel absent, hits terrain");
    REQUIRE(hits2[2].hit && std::fabs(std::bit_cast<float>(hits2[2].tBits) - 70.f) < 0.01f, "ray2 shadowCaster retained");
    REQUIRE(hits2[3].hit && std::fabs(std::bit_cast<float>(hits2[3].tBits) - 15.f) < 0.01f, "ray3 building retained");

    // Held lease1 remains valid and still sees oldModel at z=4 (t=16).
    auto hitsOldLease = gpu.trace(*lease1, {rays1[1]}, false);
    REQUIRE(hitsOldLease[0].hit && std::fabs(std::bit_cast<float>(hitsOldLease[0].tBits) - 16.f) < 0.01f, "held lease1 still valid");
    lease1.reset();
    lease2.reset();

    // 4. Move back to crop 1: returning oldModel is still cached -> 0 BLAS builds, only TLAS rebuild!
    req1.revision = 3;
    gCounters.resetBuilds();
    auto t3 = scene.prepare(req1);
    REQUIRE(t3 && t3.blasBuilds == 0 && t3.blasReuses == 4 && t3.topBuilt && !t3.reused, "returning model reuse");
    gpu.begin();
    REQUIRE(!scene.record(gpu.cmd()), "record 3");
    gpu.submitAsync();
    gpu.waitFence();
    REQUIRE(scene.complete(t3, VK_SUCCESS), "complete 3");
    REQUIRE(gCounters.blasBuilds == 0 && gCounters.tlasBuilds == 1, "hw builds 3: %u/%u", gCounters.blasBuilds, gCounters.tlasBuilds);

    REQUIRE(scene.drain(), "drain tile edge");
    REQUIRE(!scene.budget().used && !scene.budget().allocations && !gCounters.liveBuffers && !gCounters.liveMemories && !gCounters.liveLevels,
            "leaks after drain: used=%llu allocs=%u buf=%d mem=%d as=%d",
            (unsigned long long)scene.budget().used, scene.budget().allocations,
            gCounters.liveBuffers, gCounters.liveMemories, gCounters.liveLevels);
    std::printf("CHECK tile-edge reuse, deduplication, out-of-crop shadow caster and returning model passed\n");
}

void testEvictionAndRetirement(Gpu& gpu) {
    // Artificial 16 MiB budget cap (128 MiB heap / 8) with ~4 MiB models forces eviction while fitting the active set.
    auto dev = gpu.makeSceneDevice(128 * sw::MiB);
    GpuStaticWorldScene<SceneDevice> scene(dev);
    const std::array<float, 9> id = {1, 0, 0, 0, 1, 0, 0, 0, 1};

    auto makeLargeModel = [](float z) {
        auto s = std::make_shared<WorldScene>();
        s->sourceIdentity = 1;
        s->materials.resize(1);
        constexpr uint32_t quads = 8000;
        s->vertices.reserve(quads * 4);
        s->triangles.reserve(quads * 2);
        for (uint32_t i = 0; i < quads; ++i) {
            const float x = float(i % 100), y = float(i / 100);
            const uint32_t base = i * 4;
            s->vertices.push_back({{x, y, z}, {0, 0, 1}});
            s->vertices.push_back({{x + 1, y, z}, {0, 0, 1}});
            s->vertices.push_back({{x + 1, y + 1, z}, {0, 0, 1}});
            s->vertices.push_back({{x, y + 1, z}, {0, 0, 1}});
            s->triangles.push_back({base, base + 1, base + 2, 0});
            s->triangles.push_back({base, base + 2, base + 3, 0});
        }
        return s;
    };

    std::map<std::string, std::shared_ptr<WorldScene>> store;
    for (uint8_t i = 1; i <= 8; ++i) store[hashString(i) + ".fgs"] = makeLargeModel(float(i * 2));
    std::map<std::string, uint32_t> reads;
    sw::Sources sources{};
    sources.provider = [&](const std::string& p, std::string&, const AllocationAdmission&) { ++reads[p]; return store.at(p); };
    sources.revision = [&](const std::string& p) { return store.at(p)->sourceIdentity; };

    auto publishModel = [&](uint8_t b, uint64_t rev) {
        StaticSelection sel{};
        auto& m = sel.models.emplace_back();
        m.hash = hashString(b);
        m.path = m.hash + ".fgs";
        m.placements.push_back({b, 1, {0, 0, 0}, {160, 100, 20}, {0, 0, 0}, id});
        sw::Request<StaticSelection> req{"EvictMap", {{0, 0, -10}, {160, 100, 30}}, rev, sel, true, sources};
        auto t = scene.prepare(req);
        REQUIRE(t, "evict prepare %u failed: %s", b, t.reason.c_str());
        gpu.begin();
        REQUIRE(!scene.record(gpu.cmd()), "evict record %u", b);
        gpu.submitAsync();
        gpu.waitFence();
        REQUIRE(scene.complete(t, VK_SUCCESS), "evict complete %u", b);
        REQUIRE(scene.budget().peak <= scene.budget().cap, "evict budget exceeded");
        return t;
    };

    publishModel(1, 1);
    auto held1 = scene.acquire();
    // Publish models 2..7 while held1 pins model 1. Inactive models get evicted as needed, model 1 stays pinned.
    for (uint8_t i = 2; i <= 7; ++i) publishModel(i, i);
    // Re-publish model 1 while held1 kept it alive: must NOT re-read/rebuild!
    const uint32_t reads1 = reads[hashString(1) + ".fgs"];
    auto tPin = publishModel(1, 8);
    REQUIRE(tPin.blasBuilds == 0 && reads[hashString(1) + ".fgs"] == reads1, "pinned model 1 was evicted");
    // Release held1 and publish model 8 to exercise eviction + continued GPU ray queries.
    held1.reset();
    publishModel(8, 9);
    auto lease8 = scene.acquire();
    REQUIRE(lease8, "lease8");
    auto hits = gpu.trace(*lease8, {{10.5f, 10.5f, 30.f, 0.01f, 0, 0, -1, 40.f}}, false);
    REQUIRE(hits[0].hit && std::fabs(std::bit_cast<float>(hits[0].tBits) - 14.f) < 0.01f, "continued GPU use after eviction");
    lease8.reset();
    // Prove model 2 was actually evicted under pressure (re-requesting it triggers a fresh BLAS build).
    auto tEvicted = publishModel(2, 10);
    REQUIRE(tEvicted.blasBuilds == 1, "expected model 2 to have been evicted under the tight cap");

    REQUIRE(scene.drain(), "drain evict");
    REQUIRE(!scene.budget().used && !scene.budget().allocations && !gCounters.liveBuffers && !gCounters.liveMemories && !gCounters.liveLevels,
            "leaks after evict drain");
    std::printf("CHECK eviction under tight cap (%.1f MiB), retirement and continued GPU use passed\n",
                double(scene.budget().cap) / double(sw::MiB));
}

void testDalaranPeak(Gpu& gpu, const std::filesystem::path& root) {
    const std::string map = "Northrend";
    const Vec3 start{5804.f, 624.f, 648.f}, extent{288.f, 288.f, 320.f};
    const auto tile = [](float v) { return int(std::floor((17066.666015625f - v) / 533.333313f)); };

    auto collectTiles = [&](Vec3 low, Vec3 high) {
        std::vector<std::string> files;
        for (int y = tile(high.x); y <= tile(low.x); ++y)
            for (int x = tile(high.y); x <= tile(low.y); ++x) {
                const auto p = root / map / (std::to_string(x) + "_" + std::to_string(y) + ".fg3");
                if (std::filesystem::is_regular_file(p)) files.push_back(NorthlightFiles::pathUtf8(p));
            }
        REQUIRE(!files.empty(), "no Dalaran tiles found");
        return files;
    };

    SceneSourceCache sourceCache;
    LocalSceneCache local{LocalSceneCache::Limits{16u * 1024u * 1024u}};
    auto dev = gpu.makeSceneDevice();
    GpuStaticWorldScene<SceneDevice> scene(dev);

    sw::Sources gpuSources{};
    gpuSources.provider = sourceCache.provider();
    gpuSources.revision = [&](const std::string& p) { return sourceCache.findIdentity(p); };
    gpuSources.admit = [](uint64_t bytes) { return bytes <= 96u * 1024u * 1024u; };

    auto buildAt = [&](Vec3 center, uint64_t rev) {
        const Vec3 low = center - extent, high = center + extent;
        const auto files = collectTiles(low, high);
        BVH bvh;
        StaticSelection sel;
        std::string err;
        REQUIRE(local.build(files, NorthlightFiles::pathUtf8(root / "models"), map, low, high, bvh, err,
                            gpuSources.admit, true, gpuSources.provider, gpuSources.revision, false, nullptr, {}, {}, &sel),
                "Dalaran LocalSceneCache::build: %s", err.c_str());
        REQUIRE(sel.reason == StaticSelection::Ready, "Dalaran selection not ready");
        const sw::Bounds bounds{{low.x, low.y, low.z}, {high.x, high.y, high.z}};
        sw::Request<StaticSelection> req{map, bounds, rev, sel, true, gpuSources};
        gCounters.resetBuilds();
        auto ticket = scene.prepare(req);
        REQUIRE(ticket, "Dalaran prepare failed: %s", ticket.reason.c_str());
        gpu.begin();
        const char* recErr = scene.record(gpu.cmd());
        REQUIRE(!recErr, "Dalaran record failed: %s", recErr);
        gpu.submitAsync();
        gpu.waitFence();
        REQUIRE(scene.complete(ticket, VK_SUCCESS), "Dalaran complete failed");
        return ticket;
    };

    auto t1 = buildAt(start, 1);
    auto lease1 = scene.acquire(t1.generation);
    REQUIRE(lease1, "Dalaran lease1");
    // Sanity ray downward from Dalaran plaza to verify real GPU geometry hits.
    auto hits = gpu.trace(*lease1, {{start.x, start.y, start.z + 5.f, 0.01f, 0, 0, -1, 100.f}}, false);
    REQUIRE(hits[0].hit, "Dalaran downward ray missed");

    // Step +48 yards while holding lease1 to measure overlap high-water memory.
    auto t2 = buildAt({start.x + 48.f, start.y, start.z}, 2);
    REQUIRE(t2.blasReuses > 0 && t2.blasBuilds < t1.blasBuilds, "Dalaran step did not reuse BLASes");

    const auto& b = scene.budget();
    std::printf("DALARAN_PEAK cold_models=%u cold_instances=%u step_builds=%u step_reuses=%u "
                "used=%.2fMiB peak=%.2fMiB cap=%.2fMiB allocs=%u\n",
                t1.blasBuilds, t1.instances, t2.blasBuilds, t2.blasReuses,
                double(b.used) / double(sw::MiB), double(b.peak) / double(sw::MiB),
                double(b.cap) / double(sw::MiB), b.allocations);
    REQUIRE(b.peak <= b.cap, "Dalaran peak %.2f MiB exceeded cap %.2f MiB",
            double(b.peak) / double(sw::MiB), double(b.cap) / double(sw::MiB));

    lease1.reset();
    REQUIRE(scene.drain(), "Dalaran drain");
    REQUIRE(!b.used && !b.allocations && !gCounters.liveBuffers && !gCounters.liveMemories && !gCounters.liveLevels,
            "Dalaran leaks after drain");
}

} // namespace

int main(int argc, char** argv) {
    Gpu gpu;
    if (argc == 3 && !std::strcmp(argv[1], "synthetic")) {
        testTileEdgeReuse(gpu, NorthlightFiles::pathFromUtf8(argv[2]));
        testEvictionAndRetirement(gpu);
    } else if (argc == 3 && !std::strcmp(argv[1], "dalaran")) {
        testDalaranPeak(gpu, NorthlightFiles::pathFromUtf8(argv[2]));
    } else {
        REQUIRE(false, "usage: synthetic <scratch> | dalaran <world-cache>");
    }
    std::puts("STATIC_SCENE_GPU_DONE");
    return 0;
}
