#pragma once
#include <vulkan/vulkan_core.h>
#include <cstddef>
#include <optional>
#include <vector>

namespace nlvk {
enum DynamicDepthBit : uint32_t {
    DepthTest=1u<<0, DepthWrite=1u<<1, DepthCompare=1u<<2,
    DepthBoundsTest=1u<<3, StencilTest=1u<<4, StencilOps=1u<<5,
};

struct StencilOpsKey {
    VkStencilOp fail=VK_STENCIL_OP_KEEP, pass=VK_STENCIL_OP_KEEP, depthFail=VK_STENCIL_OP_KEEP;
    VkCompareOp compare=VK_COMPARE_OP_ALWAYS;
    bool operator==(const StencilOpsKey& other) const {
        return fail==other.fail&&pass==other.pass&&depthFail==other.depthFail&&compare==other.compare;
    }
};

struct DepthKey {
    VkBool32 depthTest=VK_FALSE, depthWrite=VK_FALSE, depthBoundsTest=VK_FALSE, stencilTest=VK_FALSE;
    VkCompareOp compare=VK_COMPARE_OP_ALWAYS;
    StencilOpsKey front,back;
    bool operator==(const DepthKey& other) const {
        return depthTest==other.depthTest&&depthWrite==other.depthWrite&&depthBoundsTest==other.depthBoundsTest&&
            stencilTest==other.stencilTest&&compare==other.compare&&front==other.front&&back==other.back;
    }
};

struct DynamicDepthValues : DepthKey {
    uint32_t valid=0;
    bool frontValid=false,backValid=false;
    void setStencil(VkStencilFaceFlags faces,const StencilOpsKey& ops) {
        if(faces&VK_STENCIL_FACE_FRONT_BIT){front=ops;frontValid=true;}
        if(faces&VK_STENCIL_FACE_BACK_BIT){back=ops;backValid=true;}
    }
};

struct DepthKeyHash {
    std::size_t operator()(const DepthKey& key) const {
        std::size_t hash=0;
        const auto add=[&](uint32_t value){hash^=value+0x9e3779b9u+(hash<<6)+(hash>>2);};
        add(key.depthTest);add(key.depthWrite);add(key.depthBoundsTest);add(key.stencilTest);add(key.compare);
        for(const auto& ops:{key.front,key.back}){
            add(ops.fail);add(ops.pass);add(ops.depthFail);add(ops.compare);
        }
        return hash;
    }
};

inline uint32_t dynamicDepthBit(VkDynamicState state) {
    switch(state){
    case VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE:return DepthTest;
    case VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE:return DepthWrite;
    case VK_DYNAMIC_STATE_DEPTH_COMPARE_OP:return DepthCompare;
    case VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE:return DepthBoundsTest;
    case VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE:return StencilTest;
    case VK_DYNAMIC_STATE_STENCIL_OP:return StencilOps;
    default:return 0;
    }
}

inline uint32_t dynamicDepthMask(const VkPipelineDynamicStateCreateInfo* info) {
    uint32_t mask=0;
    if(info)for(uint32_t i=0;i<info->dynamicStateCount;++i)mask|=dynamicDepthBit(info->pDynamicStates[i]);
    return mask;
}

inline std::vector<VkDynamicState> withoutDepth(const VkPipelineDynamicStateCreateInfo* info) {
    std::vector<VkDynamicState> states;
    if(info)for(uint32_t i=0;i<info->dynamicStateCount;++i){
        const auto state=info->pDynamicStates[i];
        if(!dynamicDepthBit(state))states.push_back(state);
    }
    return states;
}

inline std::optional<DepthKey> resolveDepthKey(const VkPipelineDepthStencilStateCreateInfo& fixed,uint32_t mask,
                                               const DynamicDepthValues& values,bool depthBoundsFeature=true) {
    auto unset=[&](uint32_t bits){return (bits&mask&~values.valid)!=0;};
    if(unset(DepthTest|StencilTest|(depthBoundsFeature?uint32_t(DepthBoundsTest):0u)))return std::nullopt;
    DepthKey key;
    key.depthTest=(mask&DepthTest?values.depthTest:fixed.depthTestEnable)!=VK_FALSE;
    key.stencilTest=(mask&StencilTest?values.stencilTest:fixed.stencilTestEnable)!=VK_FALSE;
    key.depthBoundsTest=(mask&DepthBoundsTest?depthBoundsFeature&&values.depthBoundsTest:fixed.depthBoundsTestEnable)!=VK_FALSE;
    if(key.depthTest){
        if(unset(DepthWrite|DepthCompare))return std::nullopt;
        key.depthWrite=(mask&DepthWrite?values.depthWrite:fixed.depthWriteEnable)!=VK_FALSE;
        key.compare=mask&DepthCompare?values.compare:fixed.depthCompareOp;
    }else{
        if(!(mask&DepthWrite))key.depthWrite=fixed.depthWriteEnable!=VK_FALSE;
        if(!(mask&DepthCompare))key.compare=fixed.depthCompareOp;
    }
    if(!(mask&StencilOps)){
        const auto read=[](const VkStencilOpState& ops){
            return StencilOpsKey{ops.failOp,ops.passOp,ops.depthFailOp,ops.compareOp};
        };
        key.front=read(fixed.front);
        key.back=read(fixed.back);
    }else if(key.stencilTest){
        if(!values.frontValid||!values.backValid)return std::nullopt;
        key.front=values.front;
        key.back=values.back;
    }
    return key;
}

inline VkPipelineDepthStencilStateCreateInfo bakeDepthKey(VkPipelineDepthStencilStateCreateInfo fixed,const DepthKey& key) {
    fixed.depthTestEnable=key.depthTest;fixed.depthWriteEnable=key.depthWrite;
    fixed.depthCompareOp=key.compare;fixed.depthBoundsTestEnable=key.depthBoundsTest;fixed.stencilTestEnable=key.stencilTest;
    const auto bake=[](VkStencilOpState& to,const StencilOpsKey& ops){
        to.failOp=ops.fail;to.passOp=ops.pass;to.depthFailOp=ops.depthFail;to.compareOp=ops.compare;
    };
    bake(fixed.front,key.front);bake(fixed.back,key.back);
    return fixed;
}

template<class Register>
VkResult registerDynamicDepthBatch(VkResult result,uint32_t count,const VkGraphicsPipelineCreateInfo* infos,
                                   const VkPipeline* outputs,Register&& record) {
    for(uint32_t i=0;i<count;++i){
        if(!outputs[i])continue;
        if(const auto mask=dynamicDepthMask(infos[i].pDynamicState))record(outputs[i],infos[i],mask);
    }
    return result;
}
}
