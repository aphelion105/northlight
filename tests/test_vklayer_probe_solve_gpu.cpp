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
#include "gpu_probe_solve_comp.h"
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
#undef HOOK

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
}
// workload <world-cache> <runs> <rays> <bounces> <name> <map> <x> <y> <z> <step>
// step 0 records a cold window; otherwise the one `step` yards on from an already solved window.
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
                        [&](const std::string& path){return sources.findIdentity(path);},false,nullptr,{},&selection),"%s",error.c_str());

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
                            provider.admit,true,provider.provider,provider.revision,false,nullptr,{},&selection),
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
}

int main(int argc,char** argv){
    Gpu gpu;
    if(argc==2&&!std::strcmp(argv[1],"synthetic"))synthetic(gpu);
    else{
        REQUIRE(argc==12&&!std::strcmp(argv[1],"workload"),"usage");
        workload(gpu,argv+2);
    }
    REQUIRE(completions&&!transportCalls.load(),"no GPU completions or CPU fallback");
    std::printf("PROBE_SOLVE_GPU_DONE completions=%u CPU transport=0\n",completions);
}
