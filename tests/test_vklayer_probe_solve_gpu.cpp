// Direct probe solves on a standalone Vulkan device.
#define VK_NO_PROTOTYPES
#include "windows_worker_policy.h"
#include <windows.h>
#include <vulkan/vulkan.h>
#include "gpu_static_world_scene.h"
#include "scene_source_cache.h"
#include "utf8_path.h"
#include "catalogue_bounce.h"
#include "gi_solve_pool.h"
#include "gpu_probe_dispatch.h"
#include "gpu_probe_queue.h"
#include "gpu_probe_solve_comp.h"
#include "probe_cascade.h"
#include "probe_detail_volume.h"
#include "probe_request.h"
#include "world_dynamic_probes.h"
#include <chrono>
#include <atomic>
extern std::atomic<unsigned> transportCalls;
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
    X(CreateFence) X(DestroyFence) X(ResetFences) X(WaitForFences) X(QueueSubmit) X(DeviceWaitIdle) X(InvalidateMappedMemoryRanges) \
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
#define HOOK(fn) PFN_vk##fn fn = vk##fn;
    HOOK(CreateDescriptorSetLayout) HOOK(CreateDescriptorPool) HOOK(AllocateDescriptorSets)
    HOOK(CreatePipelineLayout) HOOK(CreateShaderModule) HOOK(CreateComputePipelines)
    HOOK(DestroyShaderModule) HOOK(WaitForFences) HOOK(DeviceWaitIdle) HOOK(DestroyPipeline)
    HOOK(DestroyPipelineLayout) HOOK(DestroyDescriptorPool) HOOK(DestroyDescriptorSetLayout)
    HOOK(InvalidateMappedMemoryRanges) HOOK(UpdateDescriptorSets) HOOK(CmdBindPipeline)
    HOOK(CmdBindDescriptorSets) HOOK(CmdDispatch)
    HOOK(CreateCommandPool) HOOK(DestroyCommandPool) HOOK(AllocateCommandBuffers) HOOK(BeginCommandBuffer)
    HOOK(EndCommandBuffer) HOOK(CreateFence) HOOK(DestroyFence) HOOK(ResetFences) HOOK(QueueSubmit)
#undef HOOK
    VkResult (*setDeviceLoaderData)(VkDevice, void*) = [](VkDevice, void*) { return VK_SUCCESS; };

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

class Gpu {
public:
    Gpu() {
        const HMODULE loader = LoadLibraryW(L"vulkan-1.dll");
        REQUIRE(loader, "no Vulkan loader");
        const auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(reinterpret_cast<void*>(GetProcAddress(loader, "vkGetInstanceProcAddr")));
        const auto create = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "northlight-probe-solve-gpu";
        app.apiVersion = VK_API_VERSION_1_2;
        VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ici.pApplicationInfo = &app;
        VKCHECK(create(&ici, nullptr, &instance_));
#define LOAD_I(fn) vk##fn = reinterpret_cast<PFN_vk##fn>(gipa(instance_, "vk" #fn)); REQUIRE(vk##fn, "missing vk" #fn);
        INSTANCE_FUNCS(LOAD_I)
#undef LOAD_I
        selectDevice();
        createDevice();
    }

    ~Gpu() {
        vkDestroyFence(device_, fence_, nullptr);
        vkDestroyCommandPool(device_, pool_, nullptr);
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
    VkFence fence() const { return fence_; }
    VkQueue queue() const { return queue_; }
    const VkPhysicalDeviceProperties& properties() const { return basicProps_; }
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
            if (!ap.maxPerStageDescriptorAccelerationStructures || !ap.maxDescriptorSetAccelerationStructures ||
                !rq.rayQuery || !as.accelerationStructure || !v12.bufferDeviceAddress ||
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
    }
};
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


using Scene=GpuStaticWorldScene<SceneDevice>;
using Solver=GpuProbeDispatch<SceneDevice>;
using Input=gpu_probe::Input;
using Answer=gpu_probe::Answer;
unsigned completions=0;

uint32_t prepare(Solver& solver,const PreparedLighting& light,std::span<const Input> keys,unsigned rays,bool angular){
    return solver.prepare(gpu_probe_solve_comp_spv,sizeof gpu_probe_solve_comp_spv,light,keys,rays,angular);
}

template<class View>
std::vector<Answer> finish(Gpu& gpu,Solver& solver,const View& view,std::span<const Input> keys,unsigned rays,bool angular){
    REQUIRE(solver.record(gpu.cmd(),view),"record solve");
    gpu.submitAsync();
    solver.submitted(gpu.fence());
    gpu.waitFence();
    std::vector<Answer> answers;
    REQUIRE(solver.decode(answers)&&answers.size()==keys.size(),"incomplete GPU batch");
    for(size_t i=0;i<keys.size();++i){
        const auto& p=answers[i].response.fixed;
        REQUIRE(p.samples==rays&&answers[i].key.seed==keys[i].seed&&bool(answers[i].angular)==angular&&
                p.position.x==keys[i].position.x&&p.position.y==keys[i].position.y&&p.position.z==keys[i].position.z,
                "wrong probe key, samples or angular mode");
    }
    REQUIRE(!transportCalls.load(),"CPU transport during GPU work");
    completions+=unsigned(answers.size());
    return answers;
}

void checkDecoder(){
    gpu_probe::Header h{};
    h.rays=48;h.upReach.w=32;
    const Input keys[]={{{1,2,3},7},{{4,5,6},8}};
    gpu_probe::Result results[2]{};
    for(unsigned i=0;i<2;++i){
        results[i].key={i*24,i,keys[i].seed,42};
        results[i].samples=48;
        results[i].valid=1;
    }
    std::vector<Answer> out;
    const auto bytes=std::as_bytes(std::span(results));
    auto decode=[&](){return gpu_probe::decode(bytes,keys,h,42,out);};
    REQUIRE(decode()&&out.size()==2,"valid readback");
    out.clear();
    REQUIRE(!gpu_probe::decode(bytes.first(bytes.size()-1),keys,h,42,out),"truncated readback");
    auto& last=results[1];
    const auto good=last;
    last.key.serial=41;REQUIRE(!decode(),"stale batch");last=good;
    last.key.index=0;REQUIRE(!decode(),"duplicate key");last=good;
    last.valid=2;REQUIRE(!decode(),"invalid flag");last=good;
    last.samples=47;REQUIRE(!decode(),"sample mismatch");last=good;
    last.sectors=33;REQUIRE(!decode(),"sector overflow");last=good;
    last.coefficients[15].z=NAN;REQUIRE(!decode(),"nonfinite response");last=good;
    last.moments[5].y=INFINITY;REQUIRE(!decode(),"nonfinite geometry");
    REQUIRE(out.empty(),"partial batch exposed");
}

void synthetic(Gpu& gpu){
    checkDecoder();
    auto dev=gpu.makeSceneDevice();
    Scene scene(dev);
    Solver solver(dev,scene);
    auto floor=makeQuadModel(-100,-100,100,100,0,true,2);
    floor->materials[0].width=2;floor->materials[0].height=1;
    floor->materials[0].rgba={0,0,0,255,255,255,255,255};
    floor->materials[0].roomDiffuse={.2f,0,0};
    auto roof=makeQuadModel(-100,-100,100,100,4);
    for(auto& v:roof->vertices)v.normal={0,0,-1};
    sw::Sources sources{};
    sources.provider=[&](const std::string& path,std::string&,const AllocationAdmission&){
        return path.front()=='a'?floor:roof;
    };
    sources.revision=[](const std::string&){return 1;};
    StaticSelection selection{};
    sw::Request<StaticSelection> request{"Fixture",{{-6,-4,-2},{2,4,3}},1,selection,true,sources};
    REQUIRE(!scene.prepare(request),"empty selection accepted");
    auto add=[&](char id){
        auto& m=selection.models.emplace_back();
        m.hash=std::string(64,id);m.path=m.hash+".fgs";
        m.placements.push_back({uint64_t(id),1,{-100,-100,-2},{100,100,5},{},{-2,0,0,0,.75f,0,0,0,1}});
    };
    add('a');
    auto& matrix=selection.models[0].placements[0].matrix;
    matrix[0]=0;
    REQUIRE(!scene.prepare(request),"singular placement accepted");
    matrix[0]=-2;
    BVH bvh;
    auto copy=*floor;
    std::string error;
    REQUIRE(bvh.build(std::move(copy),error,true),"floor BVH: %s",error.c_str());
    Lighting light{};
    light.maxDistance=32;light.maxBounces=0;light.sunIrradiance={};
    std::vector<Input> keys={{{0,0,1},1},{{0,0,-1},2},{{0,0,.01f},3},{{0,0,.021f},4},
                             {{0,0,50},5},{{200,0,1},6},{{0,0,.019f},7},{{0,0,.02f*63/64},8},{{200.01f,0,1},9}};
    auto prepared=prepareLighting(light);
    std::vector<bool> valid;
    for(auto k:keys){
        ProbeResponse response{};
        valid.push_back(solveProbeResponse(bvh,k.position,prepared,64,k.seed,response).valid);
    }
    REQUIRE(transportCalls.load()>0,"CPU counter positive control");
    transportCalls=0;
    REQUIRE(!prepare(solver,prepared,keys,5,false),"invalid ray count");
    auto publish=[&](){
        auto ticket=scene.prepare(request);
        REQUIRE(ticket,"fixture prepare: %s",ticket.reason.c_str());
        REQUIRE(prepare(solver,prepareLighting(light),keys,64,true)==keys.size(),"pending batch");
        gpu.begin();
        REQUIRE(!scene.record(gpu.cmd()),"scene record");
        auto answers=finish(gpu,solver,ticket,keys,64,true);
        REQUIRE(scene.complete(ticket,VK_SUCCESS),"publish");
        return answers;
    };
    auto batch=publish();
    // Exactly .02 at the nearest intersection can round either way on different hardware.
    for(size_t i=0;i<keys.size();++i)if(i!=7&&i!=8)
        REQUIRE(batch[i].response.fixed.valid==valid[i],"validity %zu",i);
    // The most horizontal ray in each hemisphere only travels 32/64 yards vertically.
    REQUIRE(batch[0].response.fixed.sh[0].x>0&&!batch[1].response.fixed.valid&&
            batch[1].response.fixed.backFaceSamples==31,"front room or buried probe");
    REQUIRE(batch[4].response.sources[1][0].x>0,"unobstructed sky");
    bool escaped=false;
    for(auto& sector:batch[4].angular->sectors)escaped|=sector[0].x>0;
    REQUIRE(escaped,"no angular sky escape");

    // A restricted range must fit the whole record, including optional sky coefficients.
    const auto saved=dev.rayQuery.limits.maxStorageBufferRange;
    dev.rayQuery.limits.maxStorageBufferRange=gpu_probe::stride(true);
    REQUIRE(prepare(solver,prepared,keys,64,true)==1,"angular range limit");
    dev.rayQuery.limits.maxStorageBufferRange=saved;
    gpu.begin();
    finish(gpu,solver,scene.acquire(),std::span<const Input>(keys).first(1),64,true);
    auto solve=[&](unsigned rays=48){
        const auto one=std::span<const Input>(keys).first(1);
        REQUIRE(prepare(solver,prepareLighting(light),one,rays,false)==1,"tail batch");
        gpu.begin();
        return finish(gpu,solver,scene.acquire(),one,rays,false).front().response;
    };
    light.maxBounces=3;light.sunDirection={0,0,1};light.sunIrradiance={1,1,1};
    REQUIRE(solve(65).sources[0][0].x>0,"sun through cutout");
    light.sunIrradiance={};
    light.additionalDirections.push_back({{0,0,1},{1,1,1}});
    REQUIRE(solve().sources[2][0].x>0,"secondary light");
    light.additionalDirections.clear();
    light.points.push_back({{0,0,6},{0,1,0},1,20});
    const float nearLamp=solve().fixed.sh[0].y;
    light.points[0].attenuationEnd=8;
    const float farLamp=solve().fixed.sh[0].y;
    REQUIRE(nearLamp>farLamp&&farLamp>0,"point falloff");
    light.sunIrradiance={1,1,1};
    add('b'); // Roof is above the crop, but full geometry must still block the lamp and sun.
    ++request.revision;
    auto blocked=publish();
    REQUIRE(blocked[0].response.fixed.valid&&blocked[0].response.fixed.sh[0].y==0&&
            blocked[0].response.sources[0][0].x==0,"out-of-crop shadow");
    request.bounds={{-2,-4,-2},{6,4,3}};
    ++request.revision;
    auto moved=publish();
    REQUIRE(moved[0].response.fixed.valid&&moved[0].response.fixed.sh[0].y==0&&
            moved[0].response.sources[0][0].x==0,"shadow lost after tile movement");
    // The ceiling reflects light back to the red floor. Later hits must add room fill.
    light.maxBounces=0;
    const float first=solve().fixed.sh[0].x;
    light.maxBounces=2;
    REQUIRE(solve().fixed.sh[0].x>first,"no room fill after a bounce");

    // A small patch seen from underneath keeps the probe valid. Back faces must not emit.
    selection.models.resize(1);
    auto& placement=selection.models.front().placements.front();
    placement.matrix={-.005f,0,0,0,.005f,0,0,0,1};
    ++request.revision;
    light.maxBounces=0;
    auto back=publish();
    const auto& underside=back[1].response.fixed;
    REQUIRE(underside.valid&&underside.backFaceSamples&&underside.sh[0].x==0,"back face emitted room fill");

    // Transferred edge/reach/ray sweep, coincident ties, and far-from-origin degenerate soup checks.
    auto checkFinite=[](const gpu_probe::Answer& a){
        auto ok=[](Vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);};
        for(auto& c:a.response.fixed.sh)REQUIRE(ok(c),"nonfinite fixed sh");
        for(auto& s:a.response.sources)for(auto& c:s)REQUIRE(ok(c),"nonfinite source sh");
        for(auto& m:a.response.fixed.moments)REQUIRE(std::isfinite(m.mean)&&std::isfinite(m.meanSquare),"nonfinite moment");
    };
    {
        placement.matrix={1,0,0,0,1,0,0,0,1};
        ++request.revision;
        auto ticket=scene.prepare(request);
        REQUIRE(ticket,"reach sweep prepare");
        gpu.begin();REQUIRE(!scene.record(gpu.cmd()),"reach sweep record");
        gpu.submitAsync();gpu.waitFence();REQUIRE(scene.complete(ticket,VK_SUCCESS),"reach sweep publish");
        auto lease=scene.acquire();
        std::vector<Input> edgeKeys={{{0,0,-1},71},{{0,0,.001f},71},{{0,0,1},71},{{32,32,4},71},{{100,0,4},71}};
        for(float reach:{2.f,64.f})for(unsigned r:{6u,32u,64u}){
            Lighting l{};l.maxDistance=reach;l.maxBounces=1;l.sunIrradiance={1,1,1};
            auto p=prepareLighting(l);
            std::vector<bool> expectedValid;
            for(const auto& k:edgeKeys){
                ProbeResponse cpu{};
                expectedValid.push_back(solveProbeResponse(bvh,k.position,p,r,k.seed,cpu).valid);
            }
            transportCalls=0;
            REQUIRE(prepare(solver,p,edgeKeys,r,false)==edgeKeys.size(),"reach/ray sweep prepare");
            gpu.begin();
            auto ans=finish(gpu,solver,lease,edgeKeys,r,false);
            REQUIRE(ans.size()==edgeKeys.size(),"reach/ray sweep count");
            for(size_t i=0;i<ans.size();++i){
                REQUIRE(ans[i].response.fixed.valid==expectedValid[i],"reach/ray validity");
                checkFinite(ans[i]);
            }
        }
    }
    {
        // Coincident panels + far-from-origin degenerate/sliver soup must stay finite and valid.
        auto soup=std::make_shared<WorldScene>();
        WorldMaterial green{},red{};green.albedo={0,1,0};red.albedo={1,0,0};
        soup->materials={green,red};
        const Vec3 base{-8833.f,626.f,94.f};
        auto addQuad=[&](float z,uint32_t mat){
            uint32_t n=uint32_t(soup->vertices.size());
            for(Vec3 v:{Vec3{-2,-2,z},Vec3{2,-2,z},Vec3{2,2,z},Vec3{-2,2,z}})
                soup->vertices.push_back({base+v,{0,0,-1},0,0});
            soup->triangles.push_back({n,n+1,n+2,mat});soup->triangles.push_back({n,n+2,n+3,mat});
        };
        addQuad(2.f,0);addQuad(2.f,1); // coincident tie panels
        uint32_t st=7;
        auto rnd=[&](){st^=st<<13;st^=st>>17;st^=st<<5;return float(st>>8)/16777216.f*2.f-1.f;};
        for(unsigned i=0;i<512;++i){
            Vec3 c=base+Vec3(rnd()*25.f,rnd()*25.f,rnd()*25.f+10.f);
            uint32_t n=uint32_t(soup->vertices.size());
            if(i%16==0){ // zero-area degenerate triangle
                soup->vertices.push_back({c,{0,0,1},0,0});
                soup->vertices.push_back({c,{0,0,1},0,0});
                soup->vertices.push_back({c+Vec3(1e-6f,0,0),{0,0,1},0,0});
            }else if(i%8==0){ // sliver triangle
                soup->vertices.push_back({c,{0,0,1},0,0});
                soup->vertices.push_back({c+Vec3(4.f,0,0),{0,0,1},0,0});
                soup->vertices.push_back({c+Vec3(2.f,1e-4f,0),{0,0,1},0,0});
            }else{
                for(unsigned k=0;k<3;++k)soup->vertices.push_back({c+Vec3(rnd(),rnd(),rnd()),{0,0,1},.5f,.5f});
            }
            soup->triangles.push_back({n,n+1,n+2,i%2});
        }
        sw::Sources soupSrc{};
        soupSrc.provider=[&](const std::string&,std::string&,const AllocationAdmission&){return soup;};
        soupSrc.revision=[](const std::string&){return 2;};
        StaticSelection soupSel{};
        auto& m=soupSel.models.emplace_back();
        m.hash=std::string(64,'c');m.path=m.hash+".fgs";
        m.placements.push_back({99,1,{base.x-40,base.y-40,base.z-10},{base.x+40,base.y+40,base.z+50},{},{1,0,0,0,1,0,0,0,1}});
        sw::Request<StaticSelection> soupReq{"Soup",{{base.x-40,base.y-40,base.z-10},{base.x+40,base.y+40,base.z+50}},
                                             request.revision+1,soupSel,true,soupSrc};
        auto t=scene.prepare(soupReq);
        REQUIRE(t,"soup prepare: %s",t.reason.c_str());
        gpu.begin();REQUIRE(!scene.record(gpu.cmd()),"soup record");
        gpu.submitAsync();gpu.waitFence();REQUIRE(scene.complete(t,VK_SUCCESS),"soup publish");
        std::vector<Input> soupKeys;
        soupKeys.push_back({base+Vec3(.3f,.2f,0.f),71});
        for(unsigned i=0;i<63;++i)soupKeys.push_back({base+Vec3(rnd()*15.f,rnd()*15.f,rnd()*15.f),i+1});
        Lighting l{};l.maxDistance=64;l.maxBounces=1;l.sunIrradiance={1,1,1};
        auto p=prepareLighting(l);
        REQUIRE(prepare(solver,p,soupKeys,64,false)==soupKeys.size(),"soup solve prepare");
        gpu.begin();
        auto ans=finish(gpu,solver,scene.acquire(),soupKeys,64,false);
        REQUIRE(ans.size()==soupKeys.size(),"soup solve count");
        unsigned validSoup=0;
        for(const auto& a:ans){checkFinite(a);validSoup+=a.response.fixed.valid;}
        REQUIRE(validSoup>0,"soup had no valid probes");
    }
}
// workload <world-cache> <runs> <rays> <bounces> <name> <map> <x> <y> <z> <step>
// step 0 records a cold window; otherwise the one `step` yards on from an already solved window.
// Cancel a batch the GPU is working on, reuse its models, then tear everything down with another one still out.
void queueLifetime(Gpu& gpu){
    using Queue=GpuProbeQueue<SceneDevice>;
    auto dev=gpu.makeSceneDevice();
    {
        Scene scene(dev);
        Queue queue;
        queue.addQueue(&dev,gpu.queue(),dev.rayQuery.queueFamily);
        auto floor=makeQuadModel(-100,-100,100,100,0);
        sw::Sources sources{};
        sources.provider=[&](const std::string&,std::string&,const AllocationAdmission&){return floor;};
        sources.revision=[](const std::string&){return 1;};
        StaticSelection selection{};
        auto& model=selection.models.emplace_back();
        model.hash=std::string(64,'a');model.path=model.hash+".fgs";
        model.placements.push_back({1,1,{-100,-100,-1},{100,100,1},{},{1,0,0,0,1,0,0,0,1}});
        Lighting light{};
        light.maxDistance=32;
        const auto prepared=prepareLighting(light);
        const auto request=[&](uint64_t revision){
            Queue::BatchRequest r{};
            r.map="Fixture";r.geometryRevision=revision;r.lighting=&prepared;r.rays=64;r.reach=32;
            static_assert(nlvk::gpu_probe::batchLimit(64,false)==512);
            static_assert(nlvk::gpu_probe::batchLimit(128,true)==512);
            for(int i=0;i<1024;++i){
                r.inputs.push_back({{float(i%32),float(i/32),1},unsigned(i+1)});
                r.keys.push_back({i%32,i/32,0});
            }
            r.shaderCode=gpu_probe_solve_comp_spv;r.shaderBytes=sizeof gpu_probe_solve_comp_spv;
            return r;
        };
        const auto enqueue=[&](Queue::BatchRequest r){
            uint32_t accepted=0;
            std::string reason;
            REQUIRE(queue.enqueue(&dev,scene,std::move(r),accepted,reason)&&accepted==1024,"enqueue: %s",reason.c_str());
            queue.onSubmit(&dev,gpu.queue(),VK_SUCCESS);
            REQUIRE(queue.state()==Queue::State::Pending,"batch not submitted");
        };
        const auto build=[&](uint64_t revision){
            auto r=request(revision);
            r.hasBuild=true;
            r.sceneTicket=scene.prepare(sw::Request<StaticSelection>{"Fixture",{{-10,-10,-10},{10,10,10}},revision,selection,true,sources});
            REQUIRE(r.sceneTicket,"fixture prepare: %s",r.sceneTicket.reason.c_str());
            return r;
        };
        enqueue(build(1));
        REQUIRE(!queue.cancel(&dev,scene),"submitted batch freed at once");
        REQUIRE(queue.reclaim(&dev,scene,true)&&!scene.acquire(),"cancelled scene published");

        auto next=build(2);
        REQUIRE(next.sceneTicket.blasBuilds==0&&next.sceneTicket.blasReuses==1,"finished model built again");
        enqueue(std::move(next));
        Queue::PollResult result;
        while((result=queue.poll(&dev,scene,0)).status==Queue::PollResult::Status::Waiting)queue.waitBriefly(std::chrono::milliseconds(1));
        REQUIRE(result.status==Queue::PollResult::Status::Ready&&result.answers.size()==1024&&result.answers[0].response.fixed.valid,
                "batch after a cancelled one: %s",result.reason.c_str());
        completions+=unsigned(result.answers.size());

        auto last=request(2);
        last.sceneLease=scene.acquire();
        REQUIRE(last.sceneLease&&last.sceneLease->revision==2,"scene not published");
        enqueue(std::move(last));
        const auto counts=queue.drain(&dev,&scene);
        REQUIRE(counts.builds==2&&counts.submitted==3&&counts.answered==3&&counts.discarded==1,"batch counts");
        REQUIRE(scene.drain()&&!scene.budget().used,"scene still holds memory");
    }
    REQUIRE(!gCounters.liveBuffers&&!gCounters.liveMemories&&!gCounters.liveLevels,"leaked GPU objects");
}

void workload(Gpu& gpu,char** argv){
    const std::filesystem::path root=NorthlightFiles::pathFromUtf8(argv[0]);
    const unsigned runs=std::atoi(argv[1]),rays=std::atoi(argv[2]),bounces=std::atoi(argv[3]);
    const std::string name=argv[4],map=argv[5];
    const Vec3 start{float(std::atof(argv[6])),float(std::atof(argv[7])),float(std::atof(argv[8]))};
    const float step=float(std::atof(argv[9]));
    REQUIRE(runs&&rays>=6&&rays<=64,"runs and rays");

    // The layer's crop around the request (probe_gi.inl loadGeometry).
    const Vec3 extent(288,288,320),low=start-extent,high=start+extent;
    const auto tile=[](float v){return int(std::floor((17066.666015625f-v)/533.333313f));};
    std::vector<std::string> files;
    for(int y=tile(high.x);y<=tile(low.x);++y)for(int x=tile(high.y);x<=tile(low.y);++x){
        const auto path=root/map/(std::to_string(x)+"_"+std::to_string(y)+".fg3");
        if(std::filesystem::is_regular_file(path))files.push_back(NorthlightFiles::pathUtf8(path));
    }
    REQUIRE(!files.empty(),"no world cache tiles at this position");
    SceneSourceCache sources;
    LocalSceneCache cache{LocalSceneCache::Limits{16u*1024u*1024u}};
    StaticSelection selection;BVH bvh;std::string error;
    REQUIRE(cache.build(files,NorthlightFiles::pathUtf8(root/"models"),map,low,high,bvh,error,
                        [](uint64_t bytes){return bytes<=96u*1024u*1024u;},true,sources.provider(),
                        [&](const std::string& path){return sources.findIdentity(path);},false,nullptr,{},{},&selection),"%s",error.c_str());

    Lighting lighting;
    lighting.sunDirection={.35f,-.4f,.85f};lighting.sunIrradiance={3.f,2.8f,2.5f};
    lighting.skyRadiance={.3f,.4f,.6f};lighting.maxBounces=bounces;
    NorthlightLocalLights::Cache lamps(NorthlightFiles::pathUtf8(root/"lights"));
    std::vector<NorthlightLocalLights::Light> raw;
    const float eye[]={start.x,start.y,start.z};
    if(lamps.loadLights(map,eye,NorthlightLocalLights::BounceRadius,raw))NorthlightLocalLights::appendBounce(raw,lighting.points);
    const auto light=prepareLighting(lighting);
    REQUIRE(light.valid(),"lighting");


    // Record the uncached probes the layer's static pass asks for, in its order.
    std::vector<Input> requests;
    {
        ProbeCache probes;ProbeVisibilityCache visibility;ProbeRelightCache relight;
        relight.configure(light,rays);
        const StaticProbeSolve<ProbeRelightCache> solver{relight,visibility,bvh,light,rays};
        const auto pass=[&](Vec3 camera){
            requests.clear();
            solveProbePass(nullptr,probes,probeWindowOrigin(camera),probeSolveOrder(camera),
                           [&](ProbeGridKey key,Vec3 p){requests.push_back({p,probeSeed(key)});return solver(key,p);},
                           [](unsigned){return true;},[](Vec3){},[](bool,bool){});
        };
        if(step!=0)pass(start);
        pass({start.x+step,start.y,start.z});
    }
    REQUIRE(!requests.empty(),"the recorded pass solved nothing");
    auto dev=gpu.makeSceneDevice();
    Scene scene(dev);
    Solver solver(dev,scene);
    sw::Sources provider{};
    provider.provider=sources.provider();
    provider.revision=[&](const std::string& path){return sources.findIdentity(path);};
    provider.admit=[](uint64_t bytes){return bytes<=96u*1024u*1024u;};
    sw::Request<StaticSelection> req{map,{{low.x,low.y,low.z},{high.x,high.y,high.z}},1,selection,true,provider};
    transportCalls=0;
    auto build=[&](){
        auto t=scene.prepare(req);
        REQUIRE(t,"prepare %s: %s",name.c_str(),t.reason.c_str());
        gpu.begin();
        REQUIRE(!scene.record(gpu.cmd()),"world record");
        gpu.submitAsync();gpu.waitFence();
        REQUIRE(scene.complete(t,VK_SUCCESS),"world publication");
    };
    build();
    auto lease=scene.acquire();
    REQUIRE(lease,"missing lease");
    if(name=="dalaran-cold"){
        const auto count=prepare(solver,light,requests,rays,true);
        REQUIRE(count,"Dalaran solver buffers");
        const Vec3 next=start+Vec3(48,0,0),lo=next-extent,hi=next+extent;
        files.clear();
        for(int y=tile(hi.x);y<=tile(lo.x);++y)for(int x=tile(hi.y);x<=tile(lo.y);++x){
            const auto path=root/map/(std::to_string(x)+"_"+std::to_string(y)+".fg3");
            if(std::filesystem::is_regular_file(path))files.push_back(NorthlightFiles::pathUtf8(path));
        }
        BVH second;
        REQUIRE(cache.build(files,NorthlightFiles::pathUtf8(root/"models"),map,lo,hi,second,error,
                            provider.admit,true,provider.provider,provider.revision,false,nullptr,{},{},&selection),
                "Dalaran move: %s",error.c_str());
        req.bounds={{lo.x,lo.y,lo.z},{hi.x,hi.y,hi.z}};
        ++req.revision;
        build();
        gpu.begin();
        finish(gpu,solver,lease,std::span<const Input>(requests).first(count),rays,true);
    }
    std::vector<double> timings;
    for(unsigned run=0;run<runs;++run){
        auto begin=std::chrono::steady_clock::now();
        std::span<const Input> pending(requests);
        while(!pending.empty()){
            auto count=prepare(solver,light,pending,rays,false);
            REQUIRE(count,"no solver capacity");
            gpu.begin();
            finish(gpu,solver,lease,pending.first(count),rays,false);
            pending=pending.subspan(count);
        }
        timings.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count());
    }
    std::sort(timings.begin(),timings.end());
    REQUIRE(scene.budget().peak<scene.budget().cap,"scene and solver over cap");
    std::printf("%s probes=%zu median_ms=%.3f peak=%llu cap=%llu\n",name.c_str(),requests.size(),
                timings[runs/2],scene.budget().peak,scene.budget().cap);
}

struct CpuAnswer {
    ProbeResponse response{};
    AngularSkyResponse angular{};
    bool hasAngular = false;
};

struct MetricSummary {
    double p95 = 0, maxVal = 0;
    size_t worstIndex = 0;
    uint32_t worstSeed = 0;
    Vec3 worstPos{};
    void finish(std::vector<double>& vals) {
        if (vals.empty()) return;
        std::sort(vals.begin(), vals.end());
        const size_t idx = std::min(vals.size() - 1, size_t(std::ceil(0.95 * double(vals.size()))) - 1);
        p95 = vals[idx];
    }
};

struct ParityReport {
    size_t total = 0, jointValid = 0, validMismatch = 0;
    double validityMismatchFraction = 0;
    MetricSummary fixedSh, sunSh, skySh, secondarySh, relitSh, auroraSh, moment1, moment2;
};

bool finiteVec3(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

double shChannelL2Max(const Vec3 a[4], const Vec3 b[4]) {
    double sx = 0, sy = 0, sz = 0;
    for (int k = 0; k < 4; ++k) {
        REQUIRE(finiteVec3(a[k]) && finiteVec3(b[k]), "nonfinite SH coefficient");
        const double dx = double(a[k].x) - double(b[k].x);
        const double dy = double(a[k].y) - double(b[k].y);
        const double dz = double(a[k].z) - double(b[k].z);
        sx += dx * dx; sy += dy * dy; sz += dz * dz;
    }
    return std::max({std::sqrt(sx), std::sqrt(sy), std::sqrt(sz)});
}

ParityReport compareProbes(std::span<const Input> keys, const std::vector<CpuAnswer>& cpu,
                           const std::vector<Answer>& gpu, const PreparedLighting& light, bool angular) {
    REQUIRE(!keys.empty() && cpu.size() == keys.size() && gpu.size() == keys.size(), "empty or mismatched comparison");
    const double reach = double(light.values().maxDistance);
    REQUIRE(std::isfinite(reach) && reach > 0, "invalid reach");
    ParityReport r{};
    r.total = keys.size();
    std::vector<double> vFixed, vSun, vSky, vSec, vRelit, vAurora, vM1, vM2;
    auto push = [&](std::vector<double>& v, MetricSummary& m, double val, size_t i) {
        REQUIRE(std::isfinite(val), "nonfinite parity metric");
        v.push_back(val);
        if (v.size() == 1 || val > m.maxVal) {
            m.maxVal = val;
            m.worstIndex = i;
            m.worstSeed = keys[i].seed;
            m.worstPos = keys[i].position;
        }
    };
    for (size_t i = 0; i < keys.size(); ++i) {
        const auto& cp = cpu[i].response.fixed;
        const auto& gp = gpu[i].response.fixed;
        if (cp.valid != gp.valid) ++r.validMismatch;
        double m1 = 0, m2 = 0;
        for (int d = 0; d < 6; ++d) {
            REQUIRE(std::isfinite(cp.moments[d].mean) && std::isfinite(cp.moments[d].meanSquare) &&
                    std::isfinite(gp.moments[d].mean) && std::isfinite(gp.moments[d].meanSquare), "nonfinite moment");
            m1 = std::max(m1, std::abs(double(gp.moments[d].mean) - double(cp.moments[d].mean)) / reach);
            m2 = std::max(m2, std::abs(double(gp.moments[d].meanSquare) - double(cp.moments[d].meanSquare)) / (reach * reach));
        }
        push(vM1, r.moment1, m1, i);
        push(vM2, r.moment2, m2, i);
        if (cp.valid && gp.valid) {
            ++r.jointValid;
            push(vFixed, r.fixedSh, shChannelL2Max(gp.sh, cp.sh), i);
            push(vSun, r.sunSh, shChannelL2Max(gpu[i].response.sources[0], cpu[i].response.sources[0]), i);
            push(vSky, r.skySh, shChannelL2Max(gpu[i].response.sources[1], cpu[i].response.sources[1]), i);
            push(vSec, r.secondarySh, shChannelL2Max(gpu[i].response.sources[2], cpu[i].response.sources[2]), i);
            const Probe cRelit = relightProbe(cpu[i].response, light, angular ? &cpu[i].angular : nullptr);
            const Probe gRelit = relightProbe(gpu[i].response, light, angular && gpu[i].angular ? &*gpu[i].angular : nullptr);
            push(vRelit, r.relitSh, shChannelL2Max(gRelit.sh, cRelit.sh), i);
            if (angular) {
                REQUIRE(cpu[i].hasAngular && gpu[i].angular, "missing angular response");
                double aMax = 0;
                for (unsigned s = 0; s < NorthlightAuroraSource::SectorCount; ++s)
                    aMax = std::max(aMax, shChannelL2Max(gpu[i].angular->sectors[s], cpu[i].angular.sectors[s]));
                push(vAurora, r.auroraSh, aMax, i);
            }
        }
    }
    REQUIRE(r.jointValid > 0, "no jointly valid probes to compare");
    r.validityMismatchFraction = double(r.validMismatch) / double(r.total);
    r.fixedSh.finish(vFixed); r.sunSh.finish(vSun); r.skySh.finish(vSky); r.secondarySh.finish(vSec);
    r.relitSh.finish(vRelit); r.auroraSh.finish(vAurora); r.moment1.finish(vM1); r.moment2.finish(vM2);
    return r;
}

void printMetricJson(const char* name, const MetricSummary& m, bool comma) {
    std::printf("\"%s\":{\"p95\":%.9g,\"max\":%.9g,\"worst_index\":%zu,\"worst_seed\":%u,\"worst_pos\":[%.3f,%.3f,%.3f]}%s",
                name, m.p95, m.maxVal, m.worstIndex, m.worstSeed, m.worstPos.x, m.worstPos.y, m.worstPos.z, comma ? "," : "");
}

void printParityJson(const char* tag, const std::string& dataset, const std::string& cls, const std::string& map,
                     Vec3 pos, unsigned rays, unsigned bounces, const StaticSelection& selection, size_t placements,
                     std::span<const Input> keys,
                     const VkPhysicalDeviceProperties& props, const ParityReport& r) {
    std::printf("%s {\"dataset\":\"%s\",\"class\":\"%s\",\"map\":\"%s\",\"pos\":[%.3f,%.3f,%.3f],"
                "\"rays\":%u,\"bounces\":%u,\"models\":%zu,\"placements\":%zu,"
                "\"device\":\"%s\",\"vendor_id\":%u,\"device_id\":%u,\"driver_version\":%u,\"api_version\":%u,"
                "\"total\":%zu,\"joint_valid\":%zu,\"valid_mismatch\":%zu,\"validity_mismatch_fraction\":%.9g,\"metrics\":{",
                tag, dataset.c_str(), cls.c_str(), map.c_str(), pos.x, pos.y, pos.z,
                rays, bounces, selection.models.size(), placements,
                props.deviceName, props.vendorID, props.deviceID, props.driverVersion, props.apiVersion,
                r.total, r.jointValid, r.validMismatch, r.validityMismatchFraction);
    printMetricJson("fixed_sh", r.fixedSh, true);
    printMetricJson("source_sun_sh", r.sunSh, true);
    printMetricJson("source_sky_sh", r.skySh, true);
    printMetricJson("source_secondary_sh", r.secondarySh, true);
    printMetricJson("relit_sh", r.relitSh, true);
    printMetricJson("aurora_sector_sh", r.auroraSh, true);
    printMetricJson("moment1_norm", r.moment1, true);
    printMetricJson("moment2_norm", r.moment2, false);
    std::printf("},\"model_hashes\":[");
    for (size_t i = 0; i < selection.models.size(); ++i)
        std::printf("%s\"%s\"", i ? "," : "", selection.models[i].hash.c_str());
    std::printf("],\"seeds\":[");
    for (size_t i = 0; i < keys.size(); ++i)
        std::printf("%s%u", i ? "," : "", keys[i].seed);
    std::printf("]}\n");
}

// Both solvers on the same simplified surfaces. Only rays on a triangle edge should still differ.
void printNearExact(const std::string& dataset, const std::string& cls, std::span<const Input> keys,
                    const std::vector<CpuAnswer>& cpu, const std::vector<Answer>& gpu, const PreparedLighting& light) {
    REQUIRE(!keys.empty() && cpu.size() == keys.size() && gpu.size() == keys.size(), "empty or mismatched comparison");
    const double reach = double(light.values().maxDistance), lightLimit = .01, momentLimit = .001;
    std::vector<double> relative;
    size_t different = 0, mismatched = 0;
    double largest = 0, largestMoment = 0;
    Vec3 worst{};
    for (size_t i = 0; i < keys.size(); ++i) {
        const auto &c = cpu[i].response.fixed, &g = gpu[i].response.fixed;
        if (c.valid != g.valid) { ++mismatched; continue; }
        if (!c.valid) continue;
        REQUIRE(cpu[i].hasAngular && gpu[i].angular, "missing angular response");
        const Probe cRelit = relightProbe(cpu[i].response, light, &cpu[i].angular), gRelit = relightProbe(gpu[i].response, light, &*gpu[i].angular);
        const double lit = double(cRelit.sh[0].x) + cRelit.sh[0].y + cRelit.sh[0].z;
        const double error = shChannelL2Max(gRelit.sh, cRelit.sh) / std::max(lit, 1e-3);
        double moment = 0;
        for (int d = 0; d < 6; ++d) moment = std::max(moment, std::abs(double(g.moments[d].mean) - double(c.moments[d].mean)) / reach);
        REQUIRE(std::isfinite(error) && std::isfinite(moment), "nonfinite near-exact metric");
        if (relative.empty() || error > largest) { largest = error; worst = keys[i].position; }
        relative.push_back(error);
        largestMoment = std::max(largestMoment, moment);
        different += error > lightLimit || moment > momentLimit;
    }
    REQUIRE(!relative.empty(), "no jointly valid probes to compare");
    std::sort(relative.begin(), relative.end());
    const auto at = [&](double q) { return relative[size_t(q * double(relative.size() - 1))]; };
    std::printf("NEAR_EXACT_RESULT {\"dataset\":\"%s\",\"class\":\"%s\",\"total\":%zu,\"joint_valid\":%zu,\"different\":%zu,"
                "\"different_fraction\":%.6g,\"median\":%.6g,\"validity_mismatch_fraction\":%.6g,"
                "\"light_limit\":%g,\"moment_limit\":%g,\"p95\":%.6g,\"max\":%.6g,\"max_moment1\":%.6g,\"worst_pos\":[%.3f,%.3f,%.3f]}\n",
                dataset.c_str(), cls.c_str(), keys.size(), relative.size(), different, double(different) / double(relative.size()),
                at(.5), double(mismatched) / double(keys.size()), lightLimit, momentLimit, at(.95), relative.back(), largestMoment, worst.x, worst.y, worst.z);
}

std::shared_ptr<const NorthlightAuroraSource::Snapshot> makeAurora(uint64_t rev, float phase) {
    auto snap = std::make_shared<NorthlightAuroraSource::Snapshot>();
    snap->revision = rev;
    snap->selection = rev;
    snap->complete = true;
    for (unsigned s = 0; s < NorthlightAuroraSource::SectorCount; ++s) {
        const float a = float(s) * 0.37f + phase;
        snap->radiance[s] = {0.08f + 0.06f * std::fabs(std::sin(a)),
                             0.24f + 0.16f * std::fabs(std::cos(a * 0.7f)),
                             0.14f + 0.10f * std::fabs(std::sin(a * 1.3f))};
    }
    return snap;
}

std::vector<CpuAnswer> solveCpuBatch(const BVH& bvh, const PreparedLighting& light, std::span<const Input> keys,
                                     unsigned rays, bool angular) {
    std::vector<CpuAnswer> out(keys.size());
    auto pool = makeSolvePool(std::min(8u, std::max(1u, std::thread::hardware_concurrency())));
    auto job = [&](size_t i) {
        out[i].hasAngular = angular;
        solveProbeResponse(bvh, keys[i].position, light, rays, keys[i].seed, out[i].response,
                           angular ? &out[i].angular : nullptr);
    };
    if (pool) pool->run(keys.size(), job);
    else for (size_t i = 0; i < keys.size(); ++i) job(i);
    return out;
}

template<class Lease>
std::vector<Answer> solveGpuBatch(Gpu& gpu, Solver& solver, const Lease& lease, const PreparedLighting& light,
                                  std::span<const Input> keys, unsigned rays, bool angular) {
    std::vector<Answer> all;
    all.reserve(keys.size());
    std::span<const Input> pending = keys;
    while (!pending.empty()) {
        const auto count = prepare(solver, light, pending, rays, angular);
        REQUIRE(count > 0, "no solver capacity");
        gpu.begin();
        auto part = finish(gpu, solver, lease, pending.first(count), rays, angular);
        all.insert(all.end(), std::make_move_iterator(part.begin()), std::make_move_iterator(part.end()));
        pending = pending.subspan(count);
    }
    return all;
}

std::vector<Input> collectWindowKeys(Vec3 camera) {
    const Vec3 origin = probeWindowOrigin(camera);
    const auto order = probeSolveOrder(camera);
    std::vector<Input> keys;
    keys.reserve(order.size());
    for (unsigned idx : order) {
        const Vec3 p = probeWindowPosition(origin, idx);
        ProbeGridKey key{};
        if (probeGridKey(p, key)) keys.push_back({p, probeSeed(key)});
    }
    return keys;
}

std::vector<Input> filterCutoutProbes(const BVH& bvh, std::span<const Input> keys, float radius = 24.f) {
    const auto& scene = bvh.scene();
    std::vector<uint8_t> isCutout(scene.materials.size(), 0);
    for (size_t i = 0; i < scene.materials.size(); ++i) {
        StaticMaterialSummary s{};
        if (summarizeStaticMaterial(scene.materials[i], s) && s.cutout) isCutout[i] = 1;
    }
    std::vector<Vec3> cutoutCenters;
    for (size_t t = 0; t < scene.triangles.size(); ++t) {
        const auto& tri = scene.triangles[t];
        if (tri.material < isCutout.size() && isCutout[tri.material]) {
            const Vec3 c = (scene.vertices[tri.v0].position + scene.vertices[tri.v1].position +
                            scene.vertices[tri.v2].position) / 3.f;
            cutoutCenters.push_back(c);
        }
    }
    if (cutoutCenters.empty()) return {};
    const float r2 = radius * radius;
    std::vector<Input> out;
    for (const auto& k : keys) {
        for (const auto& c : cutoutCenters) {
            const Vec3 d = k.position - c;
            if (dot(d, d) <= r2) { out.push_back(k); break; }
        }
    }
    return out;
}

float length(Vec3 v) { return std::sqrt(dot(v, v)); }

float decodeHalf(int16_t bits) {
    const uint16_t h = uint16_t(bits);
    const int exponent = (h >> 10) & 31, fraction = h & 1023;
    const float size = exponent ? std::ldexp(float(1024 + fraction), exponent - 25) : std::ldexp(float(fraction), -24);
    return h & 0x8000 ? -size : size;
}

struct Gaps {
    MetricSummary summary;
    std::vector<double> values;
    void add(double value, Vec3 position) {
        REQUIRE(std::isfinite(value), "nonfinite downstream metric");
        if (values.empty() || value > summary.maxVal) { summary.maxVal = value; summary.worstPos = position; }
        values.push_back(value);
    }
};

// The layers that run on the CPU over a static atlas, once over the CPU's probes, once over the GPU's and once with the two side by side.
void checkDownstream(const std::string& name, const std::string& cls, const std::string& map, const BVH& bvh,
                     const PreparedLighting& light, unsigned rays, Vec3 camera, Vec3 feet, float radius,
                     std::span<const Input> keys, const std::vector<CpuAnswer>& cpu, const std::vector<Answer>& gpu) {
    using Atlas = std::vector<ProbeAtlasEntry>;
    auto pool = makeSolvePool(std::min(8u, std::max(1u, std::thread::hardware_concurrency())));
    Atlas fromCpu, fromGpu, mixed;
    for (size_t i = 0; i < keys.size(); ++i) {
        ProbeGridKey key{};
        REQUIRE(probeGridKey(keys[i].position, key), "probe outside the grid");
        REQUIRE(cpu[i].hasAngular && gpu[i].angular, "missing angular response");
        const Probe c = relightProbe(cpu[i].response, light, &cpu[i].angular), g = relightProbe(gpu[i].response, light, &*gpu[i].angular);
        if (!c.valid || !g.valid) continue;
        fromCpu.push_back({key, c, true});
        fromGpu.push_back({key, g, true});
        mixed.push_back({key, keys[i].position.x < feet.x ? c : g, true});
    }
    REQUIRE(!fromCpu.empty(), "%s has no probes both solvers accept", name.c_str());

    const auto never = [] { return false; };
    unsigned full = 0, fading = 0, corrected = 0, limited = 0;
    double largest = 0;
    const auto luma = [](const Probe& p) { return double(p.sh[0].x) + p.sh[0].y + p.sh[0].z; };
    // An actor enters, walks six yards and leaves again.
    const auto rootAt = [&](size_t step) { return feet + Vec3(step == 2 ? 6.f : 0.f, 0, 0); };
    const auto withActor = [&](const Atlas& before, bool count) {
        DynamicProbeLayer layer;
        MovingSolveStats stats;
        std::vector<Atlas> steps;
        layer.reset(nullptr);
        for (int step = 0; step < 4; ++step) {
            const bool present = step == 1 || step == 2;
            const Vec3 root = rootAt(step);
            BVH actor; std::string error;
            if (present) REQUIRE(actor.buildActor(actorBoxScene({root}), error, true, pool.get()), "actor: %s", error.c_str());
            layer.observe(present ? &actor.scene() : nullptr);
            MovingProbeGroup moving(bvh, present ? &actor : nullptr, light, rays, 1, stats, pool.get());
            Atlas after;
            unsigned reused = 0, computed = 1;
            for (int pass = 0; computed; ++pass) {
                REQUIRE(pass < 8, "actor corrections never settled");
                after = before; computed = 0;
                REQUIRE(layer.apply(after, std::ref(moving), never, reused, computed), "actor correction cancelled");
            }
            const Vec3 low = root - Vec3(.5f, .5f, 0), high = root + Vec3(.5f, .5f, 2);
            for (size_t i = 0; i < after.size(); ++i) {
                const Probe &b = before[i].probe, &a = after[i].probe;
                bool same = a.valid == b.valid;
                for (int d = 0; d < 6; ++d)
                    same = same && a.moments[d].mean == b.moments[d].mean && a.moments[d].meanSquare == b.moments[d].meanSquare;
                REQUIRE(same, "an actor changed the validity or the moments of a static probe");
                const Vec3 p = b.position;
                const Vec3 away{std::max({low.x - p.x, 0.f, p.x - high.x}), std::max({low.y - p.y, 0.f, p.y - high.y}),
                                std::max({low.z - p.z, 0.f, p.z - high.z})};
                const float distance = length(away);
                const double change = shChannelL2Max(a.sh, b.sh);
                if (!present || distance >= 24) { REQUIRE(!change, "a correction without an actor within 24 yards"); continue; }
                if (luma(b) > 1e-6) REQUIRE(luma(a) >= luma(b) * .75 - 1e-5, "an actor removed more than a quarter of the light");
                const float t = std::clamp((24 - distance) / 12, 0.f, 1.f), weight = t * t * (3 - 2 * t);
                if (weight < 1.f / 64) continue;
                const Probe solved = solveProbePrepared(bvh, p, light, rays, probeSeed(before[i].key), &actor);
                if (!solved.valid) { REQUIRE(!change, "an invalid correction was applied"); continue; }
                const double lost = luma(b) - luma(solved);
                const bool cut = luma(b) > 1e-6 && luma(solved) < luma(b) * .75;
                Vec3 expected[4];
                for (int k = 0; k < 4; ++k) {
                    const Vec3 delta = solved.sh[k] - b.sh[k];
                    expected[k] = b.sh[k] + delta * (cut ? float(luma(b) * .25 / lost) : 1.f) * weight;
                }
                REQUIRE(shChannelL2Max(a.sh, expected) <= 1e-5 * std::max(1., luma(b)), "wrong actor correction %g yards away", distance);
                if (!count) continue;
                ++(distance <= 12 ? full : fading);
                corrected += change > 1e-4;
                limited += cut;
                largest = std::max(largest, change);
            }
            steps.push_back(std::move(after));
        }
        return steps;
    };
    const auto cpuSteps = withActor(fromCpu, false), gpuSteps = withActor(fromGpu, true), mixedSteps = withActor(mixed, false);
    REQUIRE(full && fading && corrected && largest > 1e-3, "%s: no visible correction (full %u, fading %u, corrected %u, largest %g)",
            name.c_str(), full, fading, corrected, largest);

    // `patch` is what a correction adds only because the two solvers disagree: light that would follow the actor around.
    Gaps correctedGap, patch, seam, detailGap, coarseGap;
    std::vector<double> relativePatch;
    for (size_t step = 0; step < cpuSteps.size(); ++step) for (size_t i = 0; i < fromCpu.size(); ++i) {
        const Vec3 p = fromCpu[i].probe.position;
        const auto &c = cpuSteps[step][i].probe, &g = gpuSteps[step][i].probe;
        correctedGap.add(shChannelL2Max(g.sh, c.sh), p);
        seam.add(shChannelL2Max(mixedSteps[step][i].probe.sh, c.sh), p);
        Vec3 cpuAdds[4], gpuAdds[4];
        for (int k = 0; k < 4; ++k) {
            cpuAdds[k] = c.sh[k] - fromCpu[i].probe.sh[k];
            gpuAdds[k] = g.sh[k] - fromGpu[i].probe.sh[k];
        }
        if (step != 1 && step != 2) continue;
        patch.add(shChannelL2Max(gpuAdds, cpuAdds), p);
        const double base = std::max(luma(fromGpu[i].probe), 1e-3);
        if (length(p - rootAt(step)) <= 12)
            relativePatch.push_back(((luma(g) - luma(fromGpu[i].probe)) - (luma(c) - luma(fromCpu[i].probe))) / base);
    }
    REQUIRE(!relativePatch.empty(), "%s: no comparable probes within 12 yards of the actor", name.c_str());
    std::sort(relativePatch.begin(), relativePatch.end());

    const auto compareLayer = [&](Gaps& gap, Vec3 p, const Vec3 sh[4]) {
        for (int k = 0; k < 4; ++k) REQUIRE(finiteVec3(sh[k]), "nonfinite probe in a layer over the static grid");
        for (size_t i = 0; i < fromCpu.size(); ++i) {
            const Vec3 d = fromCpu[i].probe.position - p;
            if (dot(d, d) < 1e-4f)
                gap.add(std::fabs(shChannelL2Max(fromGpu[i].probe.sh, sh) - shChannelL2Max(fromCpu[i].probe.sh, sh)), p);
        }
    };
    unsigned detailValid = 0, coarseValid = 0;
    DetailProbeLayer detail;
    if (const auto bank = detail.refine(camera, 1, map, pool.get(), bvh, light, rays, never, DetailProbeVolume::Count))
        for (unsigned i = 0; i < DetailProbeVolume::Count; ++i) {
            const auto key = bank->key(i);
            const auto* tile = bank->find(key);
            if (!tile) continue;
            const auto* row = tile + DetailProbeVolume::Tile * DetailProbeVolume::Width;
            if (!row[3][0]) continue;
            ++detailValid;
            Vec3 sh[4];
            for (int k = 0; k < 4; ++k) sh[k] = {decodeHalf(row[0][k]), decodeHalf(row[1][k]), decodeHalf(row[2][k])};
            compareLayer(detailGap, DetailProbeVolume::position(key), sh);
        }
    CoarseProbeLayer coarse;
    coarse.run(camera, camera, radius, bvh, light, rays, 1, map, never, [](const auto&) {}, [] { return uint32_t(GetTickCount()); }, 0, pool.get());
    REQUIRE(coarse.completeFor(camera) && coarse.atlas(map), "the coarse layer did not finish");
    for (const auto& entry : *coarse.atlas(map)) {
        if (!entry.occupied || !entry.probe.valid) continue;
        ++coarseValid;
        const auto& key = entry.key;
        compareLayer(coarseGap, Vec3(float(key.x), float(key.y), float(key.z)) * 32.f, entry.probe.sh);
    }
    REQUIRE(coarseValid, "%s: no coarse probes", name.c_str());
    // Open ground has no detail probes, and a hill can bury the few coarse positions near the actor.
    if (map == "Downstream")
        REQUIRE(detailValid && !detailGap.values.empty() && !coarseGap.values.empty(), "%s: a layer shares no probe with the static grid", name.c_str());

    const auto at = [&](double q) { return relativePatch[size_t(q * double(relativePatch.size() - 1))]; };
    std::printf("DOWNSTREAM_RESULT {\"dataset\":\"%s\",\"class\":\"%s\",\"probes\":%zu,\"full\":%u,\"fading\":%u,\"corrected\":%u,"
                "\"limited\":%u,\"largest\":%.6g,\"detail_valid\":%u,\"coarse_valid\":%u,\"relative_patch\":[%.17g,%.17g,%.17g],\"metrics\":{",
                name.c_str(), cls.c_str(), fromCpu.size(), full, fading, corrected, limited, largest, detailValid, coarseValid,
                at(.05), at(.5), at(.95));
    for (auto* gap : {&correctedGap, &patch, &seam, &detailGap, &coarseGap}) gap->summary.finish(gap->values);
    printMetricJson("corrected_sh", correctedGap.summary, true);
    printMetricJson("patch_sh", patch.summary, true);
    printMetricJson("seam_sh", seam.summary, true);
    printMetricJson("detail_gap_sh", detailGap.summary, true);
    printMetricJson("coarse_gap_sh", coarseGap.summary, false);
    std::printf("}}\n");
}

// How far the CPU's own fixed light moves when a probe is nudged: a ray on a geometric edge makes it jump.
void checkStability(const std::string& name, const BVH& bvh, const PreparedLighting& light, unsigned rays,
                    std::span<const Input> keys, const std::vector<CpuAnswer>& cpu) {
    Gaps gap;
    for (int axis = 0; axis < 3; ++axis) for (float shift : {-3e-5f, -1e-5f, 1e-5f, 3e-5f}) {
        std::vector<Input> moved(keys.begin(), keys.end());
        for (auto& key : moved) (axis == 0 ? key.position.x : axis == 1 ? key.position.y : key.position.z) += shift;
        const auto nudged = solveCpuBatch(bvh, light, moved, rays, false);
        for (size_t i = 0; i < keys.size(); ++i) {
            REQUIRE(nudged[i].response.fixed.valid == cpu[i].response.fixed.valid, "%s: a nudge changed a probe's validity", name.c_str());
            gap.add(shChannelL2Max(nudged[i].response.fixed.sh, cpu[i].response.fixed.sh), keys[i].position);
        }
    }
    gap.summary.finish(gap.values);
    std::printf("STABILITY_RESULT {\"dataset\":\"%s\",\"probes\":%zu,\"solves\":%zu,", name.c_str(), keys.size(), gap.values.size());
    printMetricJson("fixed_sh", gap.summary, false);
    std::printf("}\n");
}

// worldParity: used by calibrate-world, accept-world, downstream-world and near-exact-world.
void worldParity(Gpu& gpu, char** argv, bool isCalibration, bool downstream = false, bool nearExact = false) {
    const std::filesystem::path root = NorthlightFiles::pathFromUtf8(argv[0]);
    const unsigned rays = std::atoi(argv[1]), bounces = std::atoi(argv[2]);
    const std::string name = argv[3], map = argv[4];
    const Vec3 start{float(std::atof(argv[5])), float(std::atof(argv[6])), float(std::atof(argv[7]))};
    const std::string mode = argv[8]; // calibrate: opaque_untextured|textured|cutout ; accept: step (float)
    REQUIRE(rays >= 6 && rays <= 64, "rays");

    const bool stripOpaque = isCalibration && mode == "opaque_untextured";
    const bool cutoutOnly = isCalibration && mode == "cutout";
    const float moveStep = isCalibration ? 0.f : float(std::atof(mode.c_str()));

    const Vec3 extent(288, 288, 320);
    const auto tile = [](float v) { return int(std::floor((17066.666015625f - v) / 533.333313f)); };
    auto collectTiles = [&](Vec3 low, Vec3 high) {
        std::vector<std::string> files;
        for (int y = tile(high.x); y <= tile(low.x); ++y)
            for (int x = tile(high.y); x <= tile(low.y); ++x) {
                const auto path = root / map / (std::to_string(x) + "_" + std::to_string(y) + ".fg3");
                if (std::filesystem::is_regular_file(path)) files.push_back(NorthlightFiles::pathUtf8(path));
            }
        REQUIRE(!files.empty(), "no world cache tiles at %s", name.c_str());
        return files;
    };

    SceneSourceCache rawSources;
    std::map<std::string, std::shared_ptr<const WorldScene>> strippedCache;
    uint64_t nextStrippedId = 1000000;
    auto makeSources = [&]() {
        sw::Sources s{};
        s.admit = [](uint64_t bytes) { return bytes <= 96u * 1024u * 1024u; };
        if (stripOpaque) {
            s.provider = [&](const std::string& path, std::string& err, const AllocationAdmission& admit) -> std::shared_ptr<const WorldScene> {
                auto it = strippedCache.find(path);
                if (it != strippedCache.end()) return it->second;
                auto base = rawSources.provider()(path, err, admit);
                if (!base) return {};
                auto copy = std::make_shared<WorldScene>(*base);
                copy->sourceIdentity = ++nextStrippedId;
                for (auto& m : copy->materials) {
                    StaticMaterialSummary sum{};
                    if (summarizeStaticMaterial(m, sum)) m.albedo = sum.reflectance;
                    m.rgba.clear(); m.sharedTexels.reset(); m.sharedTexelBytes = 0;
                    m.width = 0; m.height = 0; m.alphaCutoff = 0.f;
                }
                strippedCache.emplace(path, copy);
                return copy;
            };
            s.revision = [&](const std::string& path) -> uint64_t {
                auto it = strippedCache.find(path);
                return it != strippedCache.end() ? it->second->sourceIdentity : 0;
            };
        } else {
            s.provider = rawSources.provider();
            s.revision = [&](const std::string& path) { return rawSources.findIdentity(path); };
        }
        return s;
    };
    auto provider = makeSources();

    LocalSceneCache cache{LocalSceneCache::Limits{16u * 1024u * 1024u}};
    auto dev = gpu.makeSceneDevice();
    Scene scene(dev);
    Solver solver(dev, scene);
    uint64_t revision = 0;

    auto runAt = [&](const std::string& dsName, Vec3 center, bool checkReuse, bool checkRepeatability) {
        const Vec3 low = center - extent, high = center + extent;
        auto files = collectTiles(low, high);
        StaticSelection selection; BVH bvh;
        const auto buildCrop = [&](BVH& crop, bool simplified) {
            std::string error;
            REQUIRE(cache.build(files, NorthlightFiles::pathUtf8(root / "models"), map, low, high, crop, error,
                                provider.admit, true, provider.provider, provider.revision, false, nullptr, {}, {}, &selection, simplified),
                    "%s: %s", dsName.c_str(), error.c_str());
        };
        buildCrop(bvh, nearExact);

        Lighting lighting;
        lighting.sunDirection = {.35f, -.4f, .85f};
        lighting.sunIrradiance = {3.f, 2.8f, 2.5f};
        lighting.skyRadiance = {.3f, .4f, .6f};
        lighting.additionalDirections.push_back({normalized({-.55f, .6f, .58f}), {.45f, .5f, .7f}});
        lighting.aurora = isCalibration ? makeAurora(1, 0.3f) : makeAurora(2, 1.1f);
        lighting.maxBounces = bounces;
        NorthlightLocalLights::Cache lamps(NorthlightFiles::pathUtf8(root / "lights"));
        std::vector<NorthlightLocalLights::Light> raw;
        const float eye[] = {center.x, center.y, center.z};
        if (lamps.loadLights(map, eye, NorthlightLocalLights::BounceRadius, raw))
            NorthlightLocalLights::appendBounce(raw, lighting.points);
        const auto light = prepareLighting(lighting);
        REQUIRE(light.valid(), "lighting");

        auto keys = collectWindowKeys(center);
        if (cutoutOnly) {
            keys = filterCutoutProbes(bvh, keys, 8.f);
            REQUIRE(!keys.empty(), "no cutout probes found in %s", dsName.c_str());
        }
        Vec3 feet = center;
        if (downstream) {
            const auto ground = bvh.trace(center, {0, 0, -1}, .02f, 64.f);
            if (ground.hit) feet.z -= ground.distance;
            std::erase_if(keys, [&](const Input& key) { return length(key.position - feet) > 40; });
        }
        REQUIRE(!keys.empty(), "no probes in %s", dsName.c_str());

        size_t placementCount = 0;
        for (const auto& m : selection.models) placementCount += m.placements.size();

        auto cpu = solveCpuBatch(bvh, light, keys, rays, true);
        REQUIRE(transportCalls.load() > 0, "CPU reference did not trace");
        transportCalls = 0;

        sw::Request<StaticSelection> req{map, {{low.x, low.y, low.z}, {high.x, high.y, high.z}}, ++revision, selection, true, provider};
        gCounters.resetBuilds();
        auto ticket = scene.prepare(req);
        REQUIRE(ticket, "prepare %s: %s", dsName.c_str(), ticket.reason.c_str());
        gpu.begin();
        REQUIRE(!scene.record(gpu.cmd()), "record %s", dsName.c_str());
        gpu.submitAsync(); gpu.waitFence();
        REQUIRE(scene.complete(ticket, VK_SUCCESS), "complete %s", dsName.c_str());
        if (checkReuse) REQUIRE(gCounters.tlasBuilds == 1, "expected incremental TLAS rebuild");
        auto lease = scene.acquire();
        REQUIRE(lease, "lease %s", dsName.c_str());

        auto gpuAns = solveGpuBatch(gpu, solver, lease, light, keys, rays, true);

        if (checkRepeatability) {
            auto gpuAns2 = solveGpuBatch(gpu, solver, lease, light, keys, rays, true);
            std::vector<CpuAnswer> asCpu(gpuAns.size());
            for (size_t i = 0; i < gpuAns.size(); ++i) {
                asCpu[i].response = gpuAns[i].response;
                if (gpuAns[i].angular) { asCpu[i].angular = *gpuAns[i].angular; asCpu[i].hasAngular = true; }
            }
            const auto rep = compareProbes(keys, asCpu, gpuAns2, light, true);
            printParityJson("REPEATABILITY_RESULT", dsName + "-repeat", "repeatability", map, center, rays, bounces,
                            selection, placementCount, keys, gpu.properties(), rep);
        }

        if (nearExact) {
            printNearExact(dsName, "textured", keys, cpu, gpuAns, light);
            std::vector<Input> cutKeys; std::vector<CpuAnswer> cutCpu; std::vector<Answer> cutGpu;
            for (const auto& key : filterCutoutProbes(bvh, keys, 8.f)) {
                const auto i = size_t(std::find_if(keys.begin(), keys.end(), [&](const Input& k) {
                    return k.position.x == key.position.x && k.position.y == key.position.y && k.position.z == key.position.z; }) - keys.begin());
                cutKeys.push_back(key); cutCpu.push_back(cpu[i]); cutGpu.push_back(std::move(gpuAns[i]));
            }
            if (!cutKeys.empty()) printNearExact(dsName + "-cutout", "cutout", cutKeys, cutCpu, cutGpu, light);
            return;
        }

        const std::string cls = stripOpaque ? "opaque_untextured" : (cutoutOnly ? "cutout" : "textured");
        const auto report = compareProbes(keys, cpu, gpuAns, light, true);
        printParityJson("PARITY_RESULT", dsName, cls, map, center, rays, bounces,
                        selection, placementCount, keys, gpu.properties(), report);
        if (downstream) {
            BVH simple;
            buildCrop(simple, true);
            checkDownstream(dsName, cls, map, simple, light, rays, center, feet, extent.x, keys, solveCpuBatch(simple, light, keys, rays, true), gpuAns);
            transportCalls = 0;
            return;
        }

        if (!isCalibration && !cutoutOnly) {
            auto cutKeys = filterCutoutProbes(bvh, keys, 8.f);
            if (!cutKeys.empty()) {
                std::vector<CpuAnswer> cCut; std::vector<Answer> gCut;
                cCut.reserve(cutKeys.size()); gCut.reserve(cutKeys.size());
                // Match by seed+pos order (subset of keys in same order).
                size_t ci = 0;
                for (size_t i = 0; i < keys.size() && ci < cutKeys.size(); ++i) {
                    if (keys[i].seed == cutKeys[ci].seed && keys[i].position.x == cutKeys[ci].position.x &&
                        keys[i].position.y == cutKeys[ci].position.y && keys[i].position.z == cutKeys[ci].position.z) {
                        cCut.push_back(cpu[i]); gCut.push_back(std::move(gpuAns[i])); ++ci;
                    }
                }
                if (cCut.size() == cutKeys.size()) {
                    const auto cutReport = compareProbes(cutKeys, cCut, gCut, light, true);
                    printParityJson("PARITY_RESULT", dsName + "-cutout", "cutout", map, center, rays, bounces,
                                    selection, placementCount, cutKeys, gpu.properties(), cutReport);
                }
            }
        }
    };

    runAt(name, start, false, isCalibration && stripOpaque && name == "stormwind-cal-opaque");
    if (!isCalibration && moveStep != 0.f) {
        runAt(name + "-moved", {start.x + moveStep, start.y, start.z}, true, false);
    }
}

void addBoxQuad(WorldScene& s, Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 n, uint32_t mat,
                float u0 = 0, float v0 = 0, float u1 = 1, float v1 = 1) {
    const uint32_t base = uint32_t(s.vertices.size());
    s.vertices.push_back({p0, n, u0, v0});
    s.vertices.push_back({p1, n, u1, v0});
    s.vertices.push_back({p2, n, u1, v1});
    s.vertices.push_back({p3, n, u0, v1});
    s.triangles.push_back({base, base + 1, base + 2, mat});
    s.triangles.push_back({base, base + 2, base + 3, mat});
}

void runSyntheticParity(Gpu& gpu, const std::string& name, const std::string& cls,
                        const std::vector<std::shared_ptr<WorldScene>>& models,
                        const StaticSelection& selection, const Lighting& lighting,
                        const std::vector<Input>& keys, unsigned rays,
                        const StaticSelection* movedSelection = nullptr, const std::string& movedName = "", const Vec3* actorFeet = nullptr) {
    auto dev = gpu.makeSceneDevice();
    Scene scene(dev);
    Solver solver(dev, scene);
    sw::Sources sources{};
    sources.provider = [&](const std::string& path, std::string&, const AllocationAdmission&) -> std::shared_ptr<const WorldScene> {
        const size_t idx = size_t(path.front() - 'a');
        return idx < models.size() ? models[idx] : nullptr;
    };
    sources.revision = [&](const std::string& path) -> uint64_t {
        const size_t idx = size_t(path.front() - 'a');
        return idx < models.size() ? models[idx]->sourceIdentity : 0;
    };
    const auto light = prepareLighting(lighting);
    REQUIRE(light.valid(), "synthetic lighting");

    auto buildCpu = [&](const StaticSelection& sel, bool simplified) {
        WorldScene merged;
        for (const auto& m : sel.models) {
            const auto& src = *models[size_t(m.hash.front() - 'a')];
            for (const auto& pl : m.placements) {
                const uint32_t vBase = uint32_t(merged.vertices.size());
                const uint32_t mBase = uint32_t(merged.materials.size());
                const auto& mat = pl.matrix;
                const float c0 = mat[4] * mat[8] - mat[5] * mat[7], c1 = mat[5] * mat[6] - mat[3] * mat[8], c2 = mat[3] * mat[7] - mat[4] * mat[6];
                const float det = mat[0] * c0 + mat[1] * c1 + mat[2] * c2;
                const float inv = 1.f / det;
                const float adj[9] = {c0 * inv, (mat[2] * mat[7] - mat[1] * mat[8]) * inv, (mat[1] * mat[5] - mat[2] * mat[4]) * inv,
                                      c1 * inv, (mat[0] * mat[8] - mat[2] * mat[6]) * inv, (mat[2] * mat[3] - mat[0] * mat[5]) * inv,
                                      c2 * inv, (mat[1] * mat[6] - mat[0] * mat[7]) * inv, (mat[0] * mat[4] - mat[1] * mat[3]) * inv};
                for (size_t i = 0; i < src.vertices.size(); ++i) {
                    const auto& v = src.vertices[i];
                    Vec3 p{mat[0] * v.position.x + mat[1] * v.position.y + mat[2] * v.position.z + pl.translation.x,
                           mat[3] * v.position.x + mat[4] * v.position.y + mat[5] * v.position.z + pl.translation.y,
                           mat[6] * v.position.x + mat[7] * v.position.y + mat[8] * v.position.z + pl.translation.z};
                    Vec3 n{adj[0] * v.normal.x + adj[3] * v.normal.y + adj[6] * v.normal.z,
                           adj[1] * v.normal.x + adj[4] * v.normal.y + adj[7] * v.normal.z,
                           adj[2] * v.normal.x + adj[5] * v.normal.y + adj[8] * v.normal.z};
                    merged.vertices.push_back({p, normalized(n), v.u, v.v});
                }
                for (const auto& mt : src.materials) {
                    merged.materials.push_back(mt);
                    if (simplified) REQUIRE(simplifyStaticMaterial(mt, merged.materials.back()), "material not simplified");
                }
                for (size_t i = 0; i < src.triangles.size(); ++i) {
                    const auto& t = src.triangles[i];
                    merged.triangles.push_back({vBase + t.v0, vBase + t.v1, vBase + t.v2, mBase + t.material});
                }
            }
        }
        BVH bvh; std::string err;
        REQUIRE(bvh.build(std::move(merged), err, true), "synth BVH: %s", err.c_str());
        return bvh;
    };

    auto runOne = [&](const std::string& ds, const StaticSelection& sel, uint64_t rev, bool expectZeroBlas) {
        BVH bvh = buildCpu(sel, false);
        auto cpu = solveCpuBatch(bvh, light, keys, rays, true);
        REQUIRE(transportCalls.load() > 0, "synth CPU reference did not trace");
        transportCalls = 0;
        sw::Request<StaticSelection> req{sel.map, {{sel.low.x, sel.low.y, sel.low.z}, {sel.high.x, sel.high.y, sel.high.z}}, rev, sel, true, sources};
        gCounters.resetBuilds();
        auto ticket = scene.prepare(req);
        REQUIRE(ticket, "synth prepare %s: %s", ds.c_str(), ticket.reason.c_str());
        gpu.begin();
        REQUIRE(!scene.record(gpu.cmd()), "synth record %s", ds.c_str());
        gpu.submitAsync(); gpu.waitFence();
        REQUIRE(scene.complete(ticket, VK_SUCCESS), "synth complete %s", ds.c_str());
        if (expectZeroBlas) REQUIRE(gCounters.blasBuilds == 0 && gCounters.tlasBuilds == 1, "expected zero BLAS rebuilds on move");
        auto lease = scene.acquire();
        auto gpuAns = solveGpuBatch(gpu, solver, lease, light, keys, rays, true);
        size_t plc = 0;
        for (const auto& m : sel.models) plc += m.placements.size();
        const auto rep = compareProbes(keys, cpu, gpuAns, light, true);
        printParityJson("PARITY_RESULT", ds, cls, sel.map, keys[0].position, rays, lighting.maxBounces,
                        sel, plc, keys, gpu.properties(), rep);
        const BVH simple = buildCpu(sel, true);
        const auto simpleCpu = solveCpuBatch(simple, light, keys, rays, true);
        if (cls != "opaque_untextured") printNearExact(ds, cls, keys, simpleCpu, gpuAns, light);
        if (actorFeet) {
            if (cls == "opaque_untextured") checkStability(ds, bvh, light, rays, keys, cpu);
            checkDownstream(ds, cls, sel.map, simple, light, rays, *actorFeet + Vec3(0, 0, 2), *actorFeet, 288, keys, simpleCpu, gpuAns);
        }
        transportCalls = 0;
    };

    runOne(name, selection, 1, false);
    if (movedSelection) runOne(movedName, *movedSelection, 2, true);
}

void calibrateHighContrast(Gpu& gpu, char** argv) {
    const unsigned rays = std::atoi(argv[0]), bounces = std::atoi(argv[1]);
    auto s = std::make_shared<WorldScene>();
    s->sourceIdentity = 1;
    // Material 0: 2x2 large black/white checker (50/50 balanced high contrast).
    WorldMaterial bw{};
    bw.albedo = {1, 1, 1}; bw.width = 2; bw.height = 2; bw.alphaCutoff = 0.f;
    bw.rgba = {0,0,0,255, 255,255,255,255, 255,255,255,255, 0,0,0,255};
    bw.roomDiffuse = {0.14f, 0.05f, 0.02f};
    // Material 1: skewed 4:1 black/white stripes (mean 0.20, max deviation 0.80 from white).
    WorldMaterial darkSkew{};
    darkSkew.albedo = {1, 1, 1}; darkSkew.width = 5; darkSkew.height = 1; darkSkew.alphaCutoff = 0.f;
    darkSkew.rgba = {0,0,0,255, 0,0,0,255, 0,0,0,255, 0,0,0,255, 255,255,255,255};
    // Material 2: skewed 1:4 black/white stripes (mean 0.80, max deviation 0.80 from black).
    WorldMaterial lightSkew{};
    lightSkew.albedo = {0.95f, 0.92f, 0.88f}; lightSkew.width = 5; lightSkew.height = 1; lightSkew.alphaCutoff = 0.f;
    lightSkew.rgba = {255,255,255,255, 255,255,255,255, 255,255,255,255, 255,255,255,255, 0,0,0,255};
    lightSkew.roomDiffuse = {0.08f, 0.12f, 0.16f};
    s->materials = {bw, darkSkew, lightSkew};
    addBoxQuad(*s, {-20,-20,0}, {20,-20,0}, {20,20,0}, {-20,20,0}, {0,0,1}, 1);
    addBoxQuad(*s, {-20,-20,0}, {20,-20,0}, {20,-20,12}, {-20,-20,12}, {0,1,0}, 2);
    addBoxQuad(*s, {20,-20,0}, {20,20,0}, {20,20,12}, {20,-20,12}, {-1,0,0}, 0);
    addBoxQuad(*s, {-20,-20,12}, {4,-20,12}, {4,20,12}, {-20,20,12}, {0,0,-1}, 2);

    StaticSelection sel{};
    sel.map = "CalHighContrast"; sel.low = {-24,-24,-4}; sel.high = {24,24,16}; sel.reason = StaticSelection::Ready;
    auto& m = sel.models.emplace_back();
    m.hash = std::string(64, 'a'); m.path = m.hash + ".fgs"; m.sourceIdentity = 1;
    m.placements.push_back({1, 2, {-20,-20,0}, {20,20,12}, {}, {1,0,0, 0,1,0, 0,0,1}});

    Lighting lighting{};
    lighting.sunDirection = normalized({.4f, -.3f, .86f}); lighting.sunIrradiance = {2.8f, 2.6f, 2.4f};
    lighting.skyRadiance = {.3f, .4f, .6f};
    lighting.additionalDirections.push_back({normalized({-.5f, .6f, .6f}), {.45f, .5f, .7f}});
    lighting.points.push_back({{-6, 6, 5}, {1.2f, 0.8f, 0.4f}, 1.f, 18.f});
    lighting.aurora = makeAurora(1, 0.5f);
    lighting.maxDistance = 64.f; lighting.maxBounces = bounces;

    std::vector<Input> keys;
    uint32_t seed = 100;
    for (float x : {-14.f, -5.f, 5.f, 14.f})
        for (float y : {-14.f, -5.f, 5.f, 14.f})
            for (float z : {1.5f, 4.5f, 8.f})
                keys.push_back({{x, y, z}, ++seed});

    runSyntheticParity(gpu, "cal-high-contrast", "high_contrast", {s}, sel, lighting, keys, rays);
}

void acceptSynthetic(Gpu& gpu, char** argv) {
    const unsigned rays = std::atoi(argv[0]), bounces = std::atoi(argv[1]);
    // 1. Fresh held-out opaque untextured with reflection + nonuniform scale + roomDiffuse + multi-bounce + aurora.
    {
        auto room = std::make_shared<WorldScene>(); room->sourceIdentity = 211;
        WorldMaterial m0{}; m0.albedo = {0.54f, 0.56f, 0.44f}; m0.roomDiffuse = {0.13f, 0.09f, 0.05f}; m0.alphaCutoff = 0.f;
        WorldMaterial m1{}; m1.albedo = {0.46f, 0.50f, 0.62f}; m1.alphaCutoff = 0.f;
        room->materials = {m0, m1};
        addBoxQuad(*room, {-20,-16,0}, {20,-16,0}, {20,16,0}, {-20,16,0}, {0,0,1}, 0);
        addBoxQuad(*room, {-20,-16,0}, {-20,16,0}, {-20,16,13}, {-20,-16,13}, {1,0,0}, 1);
        addBoxQuad(*room, {-20,-16,13}, {2,-16,13}, {2,16,13}, {-20,16,13}, {0,0,-1}, 0);
        auto pillar = std::make_shared<WorldScene>(); pillar->sourceIdentity = 212;
        WorldMaterial pm{}; pm.albedo = {0.58f, 0.38f, 0.30f}; pm.alphaCutoff = 0.f;
        pillar->materials = {pm};
        addBoxQuad(*pillar, {-1,-1,0}, {1,-1,0}, {1,-1,10}, {-1,-1,10}, {0,-1,0}, 0);
        addBoxQuad(*pillar, {1,-1,0}, {1,1,0}, {1,1,10}, {1,-1,10}, {1,0,0}, 0);
        addBoxQuad(*pillar, {1,1,0}, {-1,1,0}, {-1,1,10}, {1,1,10}, {0,1,0}, 0);
        addBoxQuad(*pillar, {-1,1,0}, {-1,-1,0}, {-1,-1,10}, {-1,1,10}, {-1,0,0}, 0);

        StaticSelection sel{};
        sel.map = "AccOpaqueV3"; sel.low = {-28,-24,-4}; sel.high = {28,24,18}; sel.reason = StaticSelection::Ready;
        auto& ma = sel.models.emplace_back(); ma.hash = std::string(64, 'a'); ma.path = ma.hash + ".fgs"; ma.sourceIdentity = 211;
        ma.placements.push_back({1, 2, {-20,-16,0}, {20,16,13}, {}, {1,0,0, 0,1,0, 0,0,1}});
        auto& mb = sel.models.emplace_back(); mb.hash = std::string(64, 'b'); mb.path = mb.hash + ".fgs"; mb.sourceIdentity = 212;
        mb.placements.push_back({2, 1, {3,-5,0}, {9,3,12}, {6,-1,0}, {-1.15f,0,0, 0,1.2f,0, 0,0,0.85f}});

        Lighting lighting{};
        lighting.sunDirection = normalized({.42f, -.38f, .82f}); lighting.sunIrradiance = {2.5f, 2.4f, 2.2f};
        lighting.skyRadiance = {.27f, .35f, .52f};
        lighting.additionalDirections.push_back({normalized({-.52f, .48f, .70f}), {.35f, .40f, .58f}});
        lighting.points.push_back({{-6, 5, 5.5f}, {0.95f, 0.80f, 0.55f}, 1.f, 18.f});
        lighting.aurora = makeAurora(22, 2.3f);
        lighting.maxDistance = 64.f; lighting.maxBounces = bounces;

        std::vector<Input> keys; uint32_t seed = 2200;
        for (float x : {-13.f, -4.f, 3.f, 12.f})
            for (float y : {-10.f, -2.f, 5.f, 11.f})
                for (float z : {1.7f, 5.1f, 8.6f})
                    keys.push_back({{x, y, z}, ++seed});
        runSyntheticParity(gpu, "acc-synthetic-opaque-v3", "opaque_untextured", {room, pillar}, sel, lighting, keys, rays);
    }

    // 2. Fresh held-out textured courtyard.
    {
        auto s = std::make_shared<WorldScene>(); s->sourceIdentity = 221;
        WorldMaterial brick{}; brick.albedo = {1,1,1}; brick.width = 4; brick.height = 4; brick.alphaCutoff = 0.f;
        brick.rgba.resize(4 * 4 * 4);
        for (int i = 0; i < 16; ++i) {
            const uint8_t v = uint8_t(120 + ((i * 29) % 50));
            brick.rgba[i*4+0] = v; brick.rgba[i*4+1] = uint8_t(v - 18); brick.rgba[i*4+2] = uint8_t(v - 28); brick.rgba[i*4+3] = 255;
        }
        WorldMaterial dirt{}; dirt.albedo = {1,1,1}; dirt.width = 4; dirt.height = 4; dirt.alphaCutoff = 0.f;
        dirt.rgba.resize(4 * 4 * 4);
        for (int i = 0; i < 16; ++i) {
            const uint8_t g = uint8_t(100 + ((i * 19) % 42));
            dirt.rgba[i*4+0] = uint8_t(g * 0.88f); dirt.rgba[i*4+1] = uint8_t(g * 0.82f); dirt.rgba[i*4+2] = uint8_t(g * 0.64f); dirt.rgba[i*4+3] = 255;
        }
        s->materials = {dirt, brick};
        addBoxQuad(*s, {-24,-20,0}, {24,-20,0}, {24,20,0}, {-24,20,0}, {0,0,1}, 0, 0, 0, 6, 5);
        addBoxQuad(*s, {-24,16,0}, {24,16,0}, {24,16,12}, {-24,16,12}, {0,-1,0}, 1, 0, 0, 5, 2);

        StaticSelection sel{};
        sel.map = "AccTexturedV3"; sel.low = {-28,-24,-4}; sel.high = {28,24,16}; sel.reason = StaticSelection::Ready;
        auto& m = sel.models.emplace_back(); m.hash = std::string(64, 'a'); m.path = m.hash + ".fgs"; m.sourceIdentity = 221;
        m.placements.push_back({1, 2, {-24,-20,0}, {24,20,12}, {}, {1,0,0, 0,1,0, 0,0,1}});

        Lighting lighting{};
        lighting.sunDirection = normalized({.30f, -.52f, .80f}); lighting.sunIrradiance = {2.5f, 2.35f, 2.15f};
        lighting.skyRadiance = {.26f, .37f, .54f};
        lighting.additionalDirections.push_back({normalized({-.48f, .56f, .67f}), {.38f, .42f, .54f}});
        lighting.points.push_back({{5, 9, 4.5f}, {0.85f, 0.72f, 0.48f}, 1.f, 16.f});
        lighting.aurora = makeAurora(23, 2.8f);
        lighting.maxDistance = 64.f; lighting.maxBounces = bounces;

        std::vector<Input> keys; uint32_t seed = 2300;
        for (float x : {-14.f, -5.f, 5.f, 14.f})
            for (float y : {-11.f, -3.f, 4.f, 11.f})
                for (float z : {2.1f, 5.6f})
                    keys.push_back({{x, y, z}, ++seed});
        runSyntheticParity(gpu, "acc-synthetic-textured-v3", "textured", {s}, sel, lighting, keys, rays);
    }

    // 3. Fresh held-out cutout scene (opaque ground + vertical cutout fence & partial canopy).
    {
        auto s = std::make_shared<WorldScene>(); s->sourceIdentity = 231;
        WorldMaterial ground{}; ground.albedo = {0.42f, 0.41f, 0.34f}; ground.alphaCutoff = 0.f;
        WorldMaterial foliage{}; foliage.albedo = {1,1,1}; foliage.width = 2; foliage.height = 2; foliage.alphaCutoff = 0.5f;
        foliage.rgba = {50,120,42,255, 50,120,42,0, 50,120,42,0, 62,138,52,255};
        s->materials = {ground, foliage};
        addBoxQuad(*s, {-24,-24,0}, {24,-24,0}, {24,24,0}, {-24,24,0}, {0,0,1}, 0);
        addBoxQuad(*s, {-7,-5,9}, {7,-5,9}, {7,7,9}, {-7,7,9}, {0,0,-1}, 1);
        addBoxQuad(*s, {0,-11,0}, {0,11,0}, {0,11,5.5f}, {0,-11,5.5f}, {1,0,0}, 1);

        StaticSelection sel{};
        sel.map = "AccCutoutV3"; sel.low = {-28,-28,-4}; sel.high = {28,28,16}; sel.reason = StaticSelection::Ready;
        auto& m = sel.models.emplace_back(); m.hash = std::string(64, 'a'); m.path = m.hash + ".fgs"; m.sourceIdentity = 231;
        m.placements.push_back({1, 2, {-24,-24,0}, {24,24,10}, {}, {1,0,0, 0,1,0, 0,0,1}});

        Lighting lighting{};
        lighting.sunDirection = normalized({-.38f, .34f, .86f}); lighting.sunIrradiance = {2.2f, 2.15f, 2.0f};
        lighting.skyRadiance = {.29f, .39f, .53f};
        lighting.additionalDirections.push_back({normalized({.48f, -.52f, .70f}), {.34f, .39f, .51f}});
        lighting.points.push_back({{-5, -4, 3.2f}, {0.82f, 0.68f, 0.44f}, 1.f, 14.f});
        lighting.aurora = makeAurora(24, 1.7f);
        lighting.maxDistance = 64.f; lighting.maxBounces = bounces;

        std::vector<Input> keys; uint32_t seed = 2400;
        for (float x : {-12.f, -4.f, 4.f, 12.f})
            for (float y : {-12.f, -4.f, 4.f, 12.f})
                for (float z : {1.9f, 4.9f})
                    keys.push_back({{x, y, z}, ++seed});
        runSyntheticParity(gpu, "acc-synthetic-cutout-v3", "cutout", {s}, sel, lighting, keys, rays);
    }

    // 4. Fresh held-out high-contrast fixture (disjoint geometry, 3:1 stripes, different lighting/seeds).
    {
        auto s = std::make_shared<WorldScene>(); s->sourceIdentity = 241;
        WorldMaterial floorStripe{}; floorStripe.albedo = {1,1,1}; floorStripe.width = 4; floorStripe.height = 1; floorStripe.alphaCutoff = 0.f;
        floorStripe.rgba = {0,0,0,255, 0,0,0,255, 0,0,0,255, 255,255,255,255};
        WorldMaterial wallStripe{}; wallStripe.albedo = {0.92f, 0.90f, 0.94f}; wallStripe.width = 4; wallStripe.height = 1; wallStripe.alphaCutoff = 0.f;
        wallStripe.rgba = {255,255,255,255, 255,255,255,255, 255,255,255,255, 0,0,0,255};
        wallStripe.roomDiffuse = {0.08f, 0.10f, 0.11f};
        s->materials = {floorStripe, wallStripe};
        addBoxQuad(*s, {-22,-20,0}, {22,-20,0}, {22,20,0}, {-22,20,0}, {0,0,1}, 0);
        addBoxQuad(*s, {-22,-20,0}, {22,-20,0}, {22,-20,12}, {-22,-20,12}, {0,1,0}, 1);
        addBoxQuad(*s, {22,-20,0}, {22,20,0}, {22,20,12}, {22,-20,12}, {-1,0,0}, 1);
        addBoxQuad(*s, {0,-20,12}, {22,-20,12}, {22,20,12}, {0,20,12}, {0,0,-1}, 1);

        StaticSelection sel{};
        sel.map = "AccHighContrastV3"; sel.low = {-26,-24,-4}; sel.high = {26,24,16}; sel.reason = StaticSelection::Ready;
        auto& m = sel.models.emplace_back(); m.hash = std::string(64, 'a'); m.path = m.hash + ".fgs"; m.sourceIdentity = 241;
        m.placements.push_back({1, 2, {-22,-20,0}, {22,20,12}, {}, {1,0,0, 0,1,0, 0,0,1}});

        Lighting lighting{};
        lighting.sunDirection = normalized({.48f, -.42f, .77f}); lighting.sunIrradiance = {2.4f, 2.35f, 2.5f};
        lighting.skyRadiance = {.25f, .34f, .52f};
        lighting.additionalDirections.push_back({normalized({-.52f, .46f, .72f}), {.40f, .40f, .48f}});
        lighting.points.push_back({{-9, 7, 4.8f}, {0.70f, 0.88f, 1.02f}, 1.f, 16.f});
        lighting.aurora = makeAurora(25, 3.2f);
        lighting.maxDistance = 64.f; lighting.maxBounces = bounces;

        std::vector<Input> keys; uint32_t seed = 2500;
        for (float x : {-14.f, -4.f, 6.f, 14.f})
            for (float y : {-12.f, -2.f, 10.f})
                for (float z : {1.8f, 5.0f, 8.4f})
                    keys.push_back({{x, y, z}, ++seed});
        runSyntheticParity(gpu, "acc-synthetic-high-contrast-v3", "high_contrast", {s}, sel, lighting, keys, rays);
    }

    // 5. Fresh held-out tile-movement + out-of-crop shadow caster before/after move (AC-2).
    {
        auto ground = std::make_shared<WorldScene>(); ground->sourceIdentity = 251;
        WorldMaterial gm{}; gm.albedo = {0.46f, 0.45f, 0.42f}; gm.alphaCutoff = 0.f;
        ground->materials = {gm};
        addBoxQuad(*ground, {-40,-34,0}, {54,-34,0}, {54,34,0}, {-40,34,0}, {0,0,1}, 0);
        auto tower = std::make_shared<WorldScene>(); tower->sourceIdentity = 252;
        WorldMaterial tm{}; tm.albedo = {0.38f, 0.36f, 0.44f}; tm.alphaCutoff = 0.f;
        tower->materials = {tm};
        addBoxQuad(*tower, {24,-15,0}, {24,15,0}, {24,15,28}, {24,-15,28}, {-1,0,0}, 0);
        addBoxQuad(*tower, {24,-15,28}, {40,-15,28}, {40,15,28}, {24,15,28}, {0,0,1}, 0);

        StaticSelection sel1{};
        sel1.map = "AccMoveShadowV3"; sel1.low = {-30,-26,-4}; sel1.high = {26,26,20}; sel1.reason = StaticSelection::Ready;
        auto& m1 = sel1.models.emplace_back(); m1.hash = std::string(64, 'a'); m1.path = m1.hash + ".fgs"; m1.sourceIdentity = 251;
        m1.placements.push_back({1, 0, {-40,-34,0}, {54,34,1}, {}, {1,0,0, 0,1,0, 0,0,1}});
        auto& m2 = sel1.models.emplace_back(); m2.hash = std::string(64, 'b'); m2.path = m2.hash + ".fgs"; m2.sourceIdentity = 252;
        m2.placements.push_back({2, 2, {24,-15,0}, {40,15,28}, {}, {1,0,0, 0,1,0, 0,0,1}});

        StaticSelection sel2 = sel1;
        sel2.low = {-14,-26,-4}; sel2.high = {42,26,32};

        Lighting lighting{};
        lighting.sunDirection = normalized({.70f, -.12f, .70f}); lighting.sunIrradiance = {2.35f, 2.25f, 2.05f};
        lighting.skyRadiance = {.25f, .35f, .50f};
        lighting.additionalDirections.push_back({normalized({-.42f, .58f, .70f}), {.34f, .37f, .46f}});
        lighting.aurora = makeAurora(26, 1.1f);
        lighting.maxDistance = 64.f; lighting.maxBounces = bounces;

        std::vector<Input> keys; uint32_t seed = 2600;
        for (float x : {-10.f, -2.f, 6.f, 16.f})
            for (float y : {-10.f, 1.f, 10.f})
                for (float z : {1.9f, 5.2f})
                    keys.push_back({{x, y, z}, ++seed});
        runSyntheticParity(gpu, "acc-synthetic-move-shadow-v3-before", "opaque_untextured", {ground, tower}, sel1, lighting, keys, rays,
                           &sel2, "acc-synthetic-move-shadow-v3-after");
    }
}

// A hall with one open side, large enough for the actor's full and fading range, in each kind of surface the GPU simplifies.
void downstreamSynthetic(Gpu& gpu, char** argv) {
    const unsigned rays = std::atoi(argv[0]), bounces = std::atoi(argv[1]);
    const auto texture = [](unsigned width, unsigned height, std::initializer_list<std::array<uint8_t, 4>> texels, float cutoff = 0) {
        WorldMaterial m{};
        m.albedo = {1, 1, 1}; m.width = width; m.height = height; m.alphaCutoff = cutoff;
        for (const auto& texel : texels) m.rgba.insert(m.rgba.end(), texel.begin(), texel.end());
        return m;
    };
    WorldMaterial stone{}; stone.albedo = {.5f, .47f, .4f}; stone.alphaCutoff = 0.f;
    WorldMaterial plaster{}; plaster.albedo = {.62f, .6f, .66f}; plaster.alphaCutoff = 0.f; plaster.roomDiffuse = {.06f, .05f, .04f};
    const auto checker = texture(2, 2, {{0, 0, 0, 255}, {255, 255, 255, 255}, {255, 255, 255, 255}, {0, 0, 0, 255}});
    const auto stripes = texture(4, 1, {{0, 0, 0, 255}, {0, 0, 0, 255}, {255, 255, 255, 255}, {255, 255, 255, 255}});
    const auto brick = texture(2, 2, {{150, 128, 110, 255}, {128, 104, 92, 255}, {138, 120, 100, 255}, {160, 140, 118, 255}});
    const auto dirt = texture(2, 2, {{110, 100, 74, 255}, {96, 88, 66, 255}, {124, 112, 86, 255}, {104, 90, 70, 255}});
    const auto leaves = texture(2, 2, {{52, 118, 44, 255}, {52, 118, 44, 0}, {52, 118, 44, 0}, {60, 134, 50, 255}}, .5f);
    struct Case { const char *name, *cls; WorldMaterial ground, wall; bool foliage; float repeats = 1; };
    for (const Case& c : {Case{"down-opaque", "opaque_untextured", stone, plaster, false}, Case{"down-textured", "textured", dirt, brick, false},
                          Case{"down-cutout", "cutout", stone, plaster, true}, Case{"down-high-contrast", "high_contrast", stripes, checker, false, 2.75f}}) {
        auto s = std::make_shared<WorldScene>(); s->sourceIdentity = 301;
        s->materials = {c.ground, c.wall, leaves};
        // Uneven coordinates keep the edges, and the diagonals inside each quad, away from the probe grid.
        // The floor distance and the 8-yard stripes match the scene that set the high-contrast limits.
        const Vec3 lo{-44.13f, -43.87f, -1.57f}, hi{43.71f, 44.29f, 22.19f};
        const float opening = 4.17f;
        addBoxQuad(*s, {lo.x,lo.y,lo.z}, {hi.x,lo.y,lo.z}, {hi.x,hi.y,lo.z}, {lo.x,hi.y,lo.z}, {0,0,1}, 0, 0, 0, c.repeats, 1);
        addBoxQuad(*s, {lo.x,lo.y,lo.z}, {hi.x,lo.y,lo.z}, {hi.x,lo.y,hi.z}, {lo.x,lo.y,hi.z}, {0,1,0}, 1);
        addBoxQuad(*s, {hi.x,lo.y,lo.z}, {hi.x,hi.y,lo.z}, {hi.x,hi.y,hi.z}, {hi.x,lo.y,hi.z}, {-1,0,0}, 1);
        addBoxQuad(*s, {lo.x,hi.y,lo.z}, {lo.x,lo.y,lo.z}, {lo.x,lo.y,hi.z}, {lo.x,hi.y,hi.z}, {1,0,0}, 1);
        addBoxQuad(*s, {lo.x,lo.y,hi.z}, {lo.x,opening,hi.z}, {hi.x,opening,hi.z}, {hi.x,lo.y,hi.z}, {0,0,-1}, 1);
        if (c.foliage) {
            addBoxQuad(*s, {-20,12,10.5f}, {-20,36,10.5f}, {20,36,10.5f}, {20,12,10.5f}, {0,0,-1}, 2);
            addBoxQuad(*s, {13,-20,lo.z}, {13,20,lo.z}, {13,20,7}, {13,-20,7}, {-1,0,0}, 2);
        }
        StaticSelection sel{};
        sel.map = "Downstream"; sel.low = {-48,-48,-4}; sel.high = {48,48,26}; sel.reason = StaticSelection::Ready;
        auto& m = sel.models.emplace_back();
        m.hash = std::string(64, 'a'); m.path = m.hash + ".fgs"; m.sourceIdentity = 301;
        m.placements.push_back({1, 2, lo, hi, {}, {1,0,0, 0,1,0, 0,0,1}});

        Lighting lighting{};
        lighting.sunDirection = normalized({.25f, .5f, .8f}); lighting.sunIrradiance = {2.6f, 2.45f, 2.2f};
        lighting.skyRadiance = {.27f, .36f, .54f};
        lighting.additionalDirections.push_back({normalized({-.4f, .6f, .7f}), {.36f, .4f, .52f}});
        lighting.points.push_back({{6, -14, 5}, {.9f, .75f, .5f}, 1.f, 18.f});
        lighting.maxDistance = 96.f; lighting.maxBounces = bounces;

        std::vector<Input> keys;
        for (int x = -5; x <= 5; ++x) for (int y = -5; y <= 5; ++y) for (int z = 0; z <= 2; ++z) {
            const Vec3 p{float(x * 8), float(y * 8), float(z * 8)};
            ProbeGridKey key{};
            REQUIRE(probeGridKey(p, key), "probe outside the grid");
            keys.push_back({p, probeSeed(key)});
        }
        const Vec3 feet{1, -3, lo.z};
        runSyntheticParity(gpu, c.name, c.cls, {s}, sel, lighting, keys, rays, nullptr, "", &feet);
    }
}
}

int main(int argc,char** argv){
    Gpu gpu;
    if(argc==2&&!std::strcmp(argv[1],"synthetic"))synthetic(gpu);
    else if(argc==2&&!std::strcmp(argv[1],"queue"))queueLifetime(gpu);
    else if(argc==12&&!std::strcmp(argv[1],"workload"))workload(gpu,argv+2);
    else if(argc==11&&!std::strcmp(argv[1],"calibrate-world"))worldParity(gpu,argv+2,true);
    else if(argc==4&&!std::strcmp(argv[1],"calibrate-high-contrast"))calibrateHighContrast(gpu,argv+2);
    else if(argc==11&&!std::strcmp(argv[1],"accept-world"))worldParity(gpu,argv+2,false);
    else if(argc==4&&!std::strcmp(argv[1],"accept-synthetic"))acceptSynthetic(gpu,argv+2);
    else if(argc==4&&!std::strcmp(argv[1],"downstream-synthetic"))downstreamSynthetic(gpu,argv+2);
    else if(argc==11&&!std::strcmp(argv[1],"downstream-world"))worldParity(gpu,argv+2,false,true);
    else if(argc==11&&!std::strcmp(argv[1],"near-exact-world"))worldParity(gpu,argv+2,false,false,true);
    else REQUIRE(false,"usage");
    REQUIRE(completions&&!transportCalls.load(),"no GPU completions or CPU fallback");
    std::printf("PROBE_SOLVE_GPU_DONE completions=%u CPU transport=0\n",completions);
}
