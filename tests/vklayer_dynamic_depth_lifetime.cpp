// Real depth factory and retirement paths, with fake shader and pipeline handles.
#define VK_USE_64_BIT_PTR_DEFINES 0
#include "dynamic_depth_key.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <future>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>

struct ModuleClass {bool actorMultiDraw=false;};
#include "depth_copy_registry.inc"

constexpr VkPipeline Original=51,Clone=52;
enum class Outcome {Success,DriverFailure,ShaderException,RegistrationException};
std::mutex objectLock;
uint64_t hid(uint64_t id){return id;}
void logf(const char*,...){}

struct Derivatives : std::unordered_map<VkShaderModule,VkShaderModule> {
    bool fail=false;
    auto emplace(VkShaderModule source,VkShaderModule module){
        if(fail)throw std::bad_alloc();
        return std::unordered_map<VkShaderModule,VkShaderModule>::emplace(source,module);
    }
};

struct Device {
    VkDevice handle{};
    VkPipelineCache northlightPipelineCache{};
    DynamicDepthRegistry dynamicDepth;
    std::unordered_set<VkShaderModule> live,modules,actorVertices;
    std::unordered_map<VkShaderModule,ModuleClass> moduleClasses;
    std::unordered_set<uint64_t> terrainShadowLogged;
    struct {std::unordered_set<VkShaderModule> shaders;} aurora;
    struct {bool enabled=false,shadows=true,mirror=false;uint32_t indirectLimit=8;Derivatives vertex,guardedVertex;} actorSun;
    Derivatives terrainShadowFragments;
    Derivatives cameraFragments,hdrDerivatives,actorFragments,modelNormalVertices,modelNormalFragments;
    unsigned created=0,registered=0,destroyed=0;
    Outcome outcome;
    std::promise<void> started,resume;
    explicit Device(Outcome mode):outcome(mode){}
    VkResult CreateShaderModule(VkDevice,const VkShaderModuleCreateInfo*,const void*,VkShaderModule* out){
        *out=100+live.size();
        assert(live.insert(*out).second);
        return VK_SUCCESS;
    }
    void DestroyShaderModule(VkDevice,VkShaderModule module,const void*){
        auto unlocked=std::async(std::launch::async,[]{std::lock_guard<std::mutex> guard(objectLock);});
        assert(unlocked.wait_for(std::chrono::seconds(2))==std::future_status::ready);
        assert(live.erase(module)==1);
    }
    VkResult createNorthlightPipeline(const VkGraphicsPipelineCreateInfo& info,VkPipeline* out){
        assert(info.pDepthStencilState->depthTestEnable&&info.basePipelineIndex==-1);
        assert(++created==1);
        *out=Clone;
        return outcome==Outcome::DriverFailure?VK_ERROR_OUT_OF_HOST_MEMORY:VK_SUCCESS;
    }
    void DestroyPipeline(VkDevice,VkPipeline pipeline,const void*){
        assert(pipeline==Clone&&++destroyed==1);
    }
};

namespace NorthlightActorDraw {
template<class Create> VkShaderModule cameraModule(const VkShaderModuleCreateInfo& info,Create create){
    VkShaderModule module{};
    return create(&info,&module)==VK_SUCCESS?module:VK_NULL_HANDLE;
}
}
namespace nlvk::actor_spirv {
struct Module {
    bool vs;
    Module(const uint32_t* words,size_t):vs(*words!=0){}
    bool entry(unsigned)const{return !vs;}
};
bool vertex(const Module& code){return code.vs;}
std::vector<uint32_t> fragment(const Module&){return {1};}
}
namespace nlvk::hdr_vertex_spirv {
enum class Family {None,Model};
std::vector<uint32_t> taggedFragment(const actor_spirv::Module&){return {1};}
std::vector<uint32_t> vertex(const actor_spirv::Module&,Family){return {1};}
}
namespace nlvk::model_normal_spirv {
std::vector<uint32_t> vertex(const actor_spirv::Module& m){return std::vector<uint32_t>(m.vs?1:0);}
std::vector<uint32_t> fragment(const actor_spirv::Module&){return {1};}
}
namespace nlvk::actor_shadow_spirv {
uint32_t indirectLimit(const actor_spirv::Module& code,uint32_t limit){return code.vs?limit:1;}
std::vector<uint32_t> vertex(const actor_spirv::Module&,bool* guarded=nullptr,bool /*grass*/=false){
    if(guarded)*guarded=true;
    return {1};
}
}
namespace nlvk::terrain_shadow {
enum class Status {Rewritten};
struct Result {Status status;std::vector<uint32_t> code;};
Result rewrite(const actor_spirv::Module&){return {Status::Rewritten,{1}};}
}
bool shadowsFamilyOn(){return true;}
void registerGrassShadow(Device*,VkShaderModule,const nlvk::actor_spirv::Module&){}
void blobModule(Device*,const VkShaderModuleCreateInfo*,VkShaderModule){}
void blobModuleGone(Device*,VkShaderModule){}
#include "depth_copy_helpers.inc"
#include "depth_shadow_modules.inc"
void derive(Device* dev,const VkShaderModuleCreateInfo* info,VkShaderModule shader){
    const auto device=dev->handle;
    constexpr bool grassCandidate=false;
    constexpr bool cameraCandidate=true,terrainCandidate=false,actorCandidate=true,hdrMaterial=true;
    constexpr uint64_t h=0;
    using HdrFamily=nlvk::hdr_vertex_spirv::Family;
    constexpr auto hdrFamily=HdrFamily::Model;
#include "depth_copy_derivatives.inc"
}
void exerciseDerivatives(){
    constexpr VkShaderModule original=77;
    for(auto member:{&Device::cameraFragments,&Device::hdrDerivatives,&Device::actorFragments,
                     &Device::modelNormalVertices,&Device::modelNormalFragments}){
        for(bool fail:{true,false}){
            Device dev(Outcome::Success);
            dev.live.insert(original);
            const uint32_t vertex=member==&Device::modelNormalVertices;
            VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            info.codeSize=sizeof vertex;info.pCode=&vertex;
            auto& target=dev.*member;
            target.fail=fail;
            if(!fail)target.emplace(original,42);
            bool threw=false;
            try{derive(&dev,&info,original);}catch(const std::bad_alloc&){threw=true;}
            assert(threw==fail);
            assert(fail?target.empty():target.at(original)==42);
            for(auto* table:{&dev.cameraFragments,&dev.hdrDerivatives,&dev.actorFragments,
                             &dev.modelNormalVertices,&dev.modelNormalFragments}){
                if(!table->empty()&&table->at(original)!=42)assert(dev.live.erase(table->at(original))==1);
            }
            assert(dev.live.size()==1&&dev.live.count(original)&&"unregistered module leaked");
        }
    }
}

void registerShaderModule(Device* dev,const VkShaderModuleCreateInfo*,VkShaderModule,const ModuleClass*){
    if(dev->live.size()!=2)return;
    dev->started.set_value();
    dev->resume.get_future().wait();
    if(dev->outcome==Outcome::ShaderException)throw std::bad_alloc();
}
Device* deviceOf(VkDevice device){return reinterpret_cast<Device*>(device);}
void registerShaderModule(Device* dev,const VkShaderModuleCreateInfo* info,VkShaderModule module){
    dev->modules.insert(module);
    dev->moduleClasses.try_emplace(module);
    dev->dynamicDepth.shaders[module]={};
    dev->aurora.shaders.insert(module);
    derive(dev,info,module);
    if(!*info->pCode)terrainShadowModule(dev,info,module,0);
}
#include "depth_module_hooks.inc"
void exerciseModuleHooks(){
    unsigned escaped=0,unreleased=0;
    for(unsigned failure=0;failure<4;++failure){
        Device dev(Outcome::Success);
        dev.handle=reinterpret_cast<VkDevice>(&dev);
        dev.actorSun.enabled=true;
        dev.actorSun.vertex.fail=failure==0;
        dev.actorSun.guardedVertex.fail=failure==1;
        dev.terrainShadowFragments.fail=failure==2;
        dev.modelNormalFragments.fail=failure==3;
        const uint32_t vertex=failure<2;
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize=sizeof vertex;info.pCode=&vertex;
        VkShaderModule original{};
        try{assert(CreateShaderModule(dev.handle,&info,nullptr,&original)==VK_SUCCESS);}
        catch(const std::bad_alloc&){++escaped;}
        assert(original&&dev.live.count(original));
        if(dev.live.size()!=1||!dev.modules.empty()||!dev.moduleClasses.empty()||
           !dev.dynamicDepth.shaders.empty()||!dev.aurora.shaders.empty()||!dev.actorVertices.empty())++unreleased;
        DestroyShaderModule(dev.handle,original,nullptr);
        if(!dev.live.empty())++unreleased;
    }
    std::fprintf(stderr,"Shader registration exceptions across API=%u, incomplete cleanups=%u\n",escaped,unreleased);
    assert(!escaped&&!unreleased);
    for(uint32_t vertex:{0u,1u}){
        Device dev(Outcome::Success);
        dev.handle=reinterpret_cast<VkDevice>(&dev);
        dev.actorSun.enabled=true;
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize=sizeof vertex;info.pCode=&vertex;
        VkShaderModule original{};
        assert(CreateShaderModule(dev.handle,&info,nullptr,&original)==VK_SUCCESS);
        assert(dev.live.size()>1&&dev.modules.count(original));
        if(vertex)assert(dev.actorSun.vertex.count(original)&&dev.actorSun.guardedVertex.count(original));
        else assert(dev.terrainShadowFragments.count(original));
        assert(dev.moduleClasses.at(original).actorMultiDraw==(vertex!=0));
        DestroyShaderModule(dev.handle,original,nullptr);
        assert(dev.live.empty()&&dev.modules.empty()&&dev.actorSun.vertex.empty()&&dev.actorSun.guardedVertex.empty());
    }
}
bool createStockSurfaceReplacement(Device*,VkPipelineCache,const VkGraphicsPipelineCreateInfo&,const void*,VkPipeline*){return false;}
void registerGraphicsPipelines(Device* dev,uint32_t,const VkGraphicsPipelineCreateInfo*,const VkPipeline* pipeline,bool,bool){
    assert(*pipeline==Clone&&++dev->registered==1);
    if(dev->outcome==Outcome::RegistrationException)throw std::bad_alloc();
}
void destroyGraphicsPipeline(Device* dev,VkPipeline pipeline,const void*){
    assert(dev->registered==1);
    dev->DestroyPipeline(dev->handle,pipeline,nullptr);
}
#include "depth_copy_factory.inc"

enum class Shutdown {After,Retire,Drain};
void exercise(Outcome outcome,Shutdown shutdown){
    Device dev(outcome);
    auto& registry=dev.dynamicDepth;
    auto record=std::make_shared<DynamicDepthRecord>();
    registry.pipelines.emplace(Original,record);
    record->copy=std::make_unique<DynamicDepthCopy>();
    auto& copy=*record->copy;
    copy.info.layout=1;copy.info.renderPass=2;
    registry.layouts[1]=copy.layoutIdentity=10;
    registry.passes[2].identity=copy.passIdentity=20;
    copy.stages.resize(2);copy.stageData.resize(2);copy.info.stageCount=2;
    for(auto& stage:copy.stageData)stage.code=std::make_shared<const std::vector<uint32_t>>(1);
    nlvk::DepthKey key{};key.depthTest=VK_TRUE;
    const auto request=[&]{return dynamicDepthClone(&dev,Original,key);};
    auto creator=std::async(std::launch::async,request);
    dev.started.get_future().wait();
    const auto pending=record->keys.at(key);
    const auto owners=pending.use_count();
    auto waiter=std::async(std::launch::async,request);
    // The waiter takes its own shared reference before releasing the registry lock in wait().
    const auto awaitRegistry=[&](auto ready){
        for(;;){
            {std::lock_guard<std::mutex> guard(registry.lock);if(ready())return;}
            std::this_thread::yield();
        }
    };
    awaitRegistry([&]{return pending.use_count()>owners;});
    std::future<void> teardown;
    if(shutdown!=Shutdown::After){
        teardown=std::async(std::launch::async,[&]{
            if(shutdown==Shutdown::Drain)drainDynamicDepth(&dev);
            else retireDynamicDepthPipeline(&dev,Original);
        });
        awaitRegistry([&]{return record->retired;});
        // Retirement releases readers immediately, but cannot finish before cleanup.
        waiter.wait();
        assert(teardown.wait_for(std::chrono::seconds(0))!=std::future_status::ready);
    }
    dev.resume.set_value();
    creator.wait();
    assert(pending->complete&&"factory left a key in progress");
    const bool success=shutdown==Shutdown::After&&outcome==Outcome::Success;
    const VkPipeline expected=success?Clone:VK_NULL_HANDLE;
    assert(creator.get()==expected&&waiter.get()==expected);
    if(teardown.valid())teardown.get();
    else{
        assert(request()==expected);
        assert(registry.clones==unsigned(success)&&registry.failed==unsigned(!success));
        retireDynamicDepthPipeline(&dev,Original);
    }
    assert(registry.pipelines.empty()&&dev.live.empty()&&request()==VK_NULL_HANDLE);
    assert(dev.created==unsigned(outcome!=Outcome::ShaderException)&&dev.created==dev.destroyed);
    assert(dev.registered==unsigned(outcome==Outcome::Success||outcome==Outcome::RegistrationException));
}

int main(){
    exerciseDerivatives();
    exerciseModuleHooks();
    exercise(Outcome::ShaderException,Shutdown::After);
    exercise(Outcome::RegistrationException,Shutdown::After);
    exercise(Outcome::DriverFailure,Shutdown::After);
    exercise(Outcome::Success,Shutdown::After);
    exercise(Outcome::Success,Shutdown::Retire);
    exercise(Outcome::RegistrationException,Shutdown::Drain);
    std::puts("PASS dynamic depth creation, waiter notification, failure cleanup and retirement");
}
