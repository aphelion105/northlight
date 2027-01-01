#pragma once
#include <vulkan/vulkan_core.h>
#include <cstring>
#include <functional>
#include <type_traits>
#include <utility>
#include <variant>

namespace nlvk {
// The journal is copied when a primary pass is split. Store one owned
// payload per command. Larger arrays and uncommon commands use Call.
template<class Device>
struct ReplayCommand {
    static constexpr uint32_t MaxSets=8,MaxOffsets=8,MaxPushBytes=128,MaxVertices=4;
    struct Sets {
        VkPipelineBindPoint point;
        VkPipelineLayout layout;
        uint32_t first,setCount,offsetCount;
        VkDescriptorSet sets[MaxSets];
        uint32_t offsets[MaxOffsets];
    };
    struct Push {
        VkPipelineLayout layout;
        VkShaderStageFlags stages;
        uint32_t offset,size;
        unsigned char bytes[MaxPushBytes];
    };
    struct Vertices {
        uint32_t first,count;
        bool extended,hasSizes,hasStrides;
        VkBuffer buffers[MaxVertices];
        VkDeviceSize offsets[MaxVertices],sizes[MaxVertices],strides[MaxVertices];
    };
    struct Viewport {uint32_t first;VkViewport value;};
    struct Scissor {uint32_t first;VkRect2D value;};
    using Call=std::function<void(Device*,VkCommandBuffer)>;
    std::variant<Call,Sets,Push,Vertices,Viewport,Scissor> payload;

    ReplayCommand()=default;
    template<class F,class=std::enable_if_t<!std::is_same_v<std::decay_t<F>,ReplayCommand>>>
    ReplayCommand(F&& f):payload(std::forward<F>(f)){}

    static bool bindSets(ReplayCommand& r,VkPipelineBindPoint point,VkPipelineLayout layout,uint32_t first,
                         uint32_t count,const VkDescriptorSet* sets,uint32_t offsetCount,const uint32_t* offsets){
        if(count>MaxSets||offsetCount>MaxOffsets)return false;
        auto& s=r.payload.template emplace<Sets>();
        s.point=point;s.layout=layout;s.first=first;s.setCount=count;s.offsetCount=offsetCount;
        if(count)std::memcpy(s.sets,sets,count*sizeof(*sets));
        if(offsetCount)std::memcpy(s.offsets,offsets,offsetCount*sizeof(*offsets));
        return true;
    }
    static bool pushConstants(ReplayCommand& r,VkPipelineLayout layout,VkShaderStageFlags stages,uint32_t offset,
                              uint32_t size,const void* values){
        if(size>MaxPushBytes)return false;
        auto& p=r.payload.template emplace<Push>();
        p.layout=layout;p.stages=stages;p.offset=offset;p.size=size;
        if(size)std::memcpy(p.bytes,values,size);
        return true;
    }
    static bool bindVertices(ReplayCommand& r,uint32_t first,uint32_t count,const VkBuffer* buffers,
                             const VkDeviceSize* offsets,bool extended=false,
                             const VkDeviceSize* sizes=nullptr,const VkDeviceSize* strides=nullptr){
        if(!count||count>MaxVertices)return false;
        auto& v=r.payload.template emplace<Vertices>();
        v.first=first;v.count=count;v.extended=extended;v.hasSizes=sizes!=nullptr;v.hasStrides=strides!=nullptr;
        std::memcpy(v.buffers,buffers,count*sizeof(*buffers));
        std::memcpy(v.offsets,offsets,count*sizeof(*offsets));
        if(sizes)std::memcpy(v.sizes,sizes,count*sizeof(*sizes));
        if(strides)std::memcpy(v.strides,strides,count*sizeof(*strides));
        return true;
    }
    const Sets* sets()const{return std::get_if<Sets>(&payload);}
    const Push* push()const{return std::get_if<Push>(&payload);}
    explicit operator bool()const{
        const auto* call=std::get_if<Call>(&payload);
        return call?bool(*call):!payload.valueless_by_exception();
    }
    void operator()(Device* d,VkCommandBuffer c)const{
        if(const auto* s=sets()){
            d->CmdBindDescriptorSets(c,s->point,s->layout,s->first,s->setCount,s->sets,s->offsetCount,s->offsets);
        }else if(const auto* p=push()){
            d->CmdPushConstants(c,p->layout,p->stages,p->offset,p->size,p->bytes);
        }else if(const auto* v=std::get_if<Vertices>(&payload)){
            if(!v->extended)d->CmdBindVertexBuffers(c,v->first,v->count,v->buffers,v->offsets);
            else{
                auto submit=d->CmdBindVertexBuffers2?d->CmdBindVertexBuffers2:d->CmdBindVertexBuffers2EXT;
                submit(c,v->first,v->count,v->buffers,v->offsets,v->hasSizes?v->sizes:nullptr,v->hasStrides?v->strides:nullptr);
            }
        }else if(const auto* vp=std::get_if<Viewport>(&payload)){
            d->CmdSetViewport(c,vp->first,1,&vp->value);
        }else if(const auto* sc=std::get_if<Scissor>(&payload)){
            d->CmdSetScissor(c,sc->first,1,&sc->value);
        }else std::get<Call>(payload)(d,c);
    }
};
} // namespace nlvk
