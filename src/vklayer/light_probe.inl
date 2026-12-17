// Evidence probes for the lights-gi plan (step 9 Part A, step 11). They log only under NORTHLIGHT_VKLAYER_EVIDENCE=Lights
// (or 1), never change a draw, and are rate-limited per pipeline: the first 3 draws, then one per 600 presents.
// PROBE_BANK: per-draw record and row dump of non-skinned Wmo/Model draws, beside the frame's ambient/direct sky values.
// PROBE_PARTICLE: particle-light candidate pipelines and draws (world-space data, host-mapped buffers).
namespace lightprobe {
constexpr uint32_t BankRows=61,FirstDraws=3,EveryPresents=600,FirstSkinned=2;
struct Pipe {
    Device* dev=nullptr;
    uint64_t vs=0,ps=0;nlvk::DrawClass cls=nlvk::DrawClass::Unknown;
    bool particle=false;int32_t posOffset=-1;uint32_t stride=0,binding=0;
    std::string blend,attrs;
    unsigned logged=0,skinnedLogged=0;unsigned long long last=0;
};
std::mutex lock;   // taken after objectLock, never before it
std::unordered_map<VkPipeline,Pipe> pipes;
std::atomic<unsigned> imagesOptimal{0},imagesLinear{0};
std::atomic<unsigned> particlePipelinesLogged{0};
struct Bound {
    VkCommandBuffer cb=VK_NULL_HANDLE;VkDescriptorSet sets[5]={};
    VkBuffer vertex[4]={};VkDeviceSize vertexOffset[4]={};
    VkBuffer index=VK_NULL_HANDLE;VkDeviceSize indexOffset=0;VkIndexType indexType=VK_INDEX_TYPE_UINT16;
    uint32_t pushBytes=0;float push[16]={};
};
thread_local Bound bound;
bool on(){return layerSettings.evidence.has(nlvk::Family::Lights);}
Bound& bind(VkCommandBuffer cb){if(bound.cb!=cb){bound=Bound{};bound.cb=cb;}return bound;}
void emit(const std::string& text){
    SYSTEMTIME t;GetLocalTime(&t);
    char head[64];
    snprintf(head,sizeof head,"%02u:%02u:%02u.%03u [%5lu] ",t.wHour,t.wMinute,t.wSecond,t.wMilliseconds,GetCurrentThreadId());
    logRaw((head+text+"\n").c_str());
}
std::string where(Device* dev,VkBuffer buffer,VkDeviceSize offset,VkDeviceSize need){
    if(!buffer)return "unbound";
    const auto bi=dev->buffers.find(buffer);
    if(bi==dev->buffers.end())return "untracked";
    const auto mi=dev->memories.find(bi->second.memory);
    if(mi==dev->memories.end())return fmt("buf=%llx no-memory",hid(buffer));
    const auto f=mi->second.flags;
    return fmt("buf=%llx+%llu usage=%x mem=%llx flags=%x host=%d coherent=%d local=%d mapped=%d readable=%d",hid(buffer),
               (unsigned long long)offset,bi->second.usage,hid(bi->second.memory),unsigned(f),!!(f&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT),
               !!(f&VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),!!(f&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),mi->second.mapped!=nullptr,
               bufferBytes(dev,buffer,offset,need)!=nullptr);
}

void image(const VkImageCreateInfo& info){
    if(!on()||!(info.usage&VK_IMAGE_USAGE_SAMPLED_BIT))return;
    (info.tiling==VK_IMAGE_TILING_LINEAR?imagesLinear:imagesOptimal).fetch_add(1,std::memory_order_relaxed);
}
void sets(VkCommandBuffer cb,uint32_t first,uint32_t count,const VkDescriptorSet* list){
    if(!on())return;
    auto& b=bind(cb);
    for(uint32_t i=0;i<count;++i)if(first+i<5)b.sets[first+i]=list[i];
}
void vertex(VkCommandBuffer cb,uint32_t first,uint32_t n,const VkBuffer* buffers,const VkDeviceSize* offsets){
    if(!on())return;
    auto& b=bind(cb);
    for(uint32_t i=0;i<n;++i)if(first+i<4){b.vertex[first+i]=buffers[i];b.vertexOffset[first+i]=offsets[i];}
}
void indices(VkCommandBuffer cb,VkBuffer buffer,VkDeviceSize offset,VkIndexType type){
    if(!on())return;
    auto& b=bind(cb);b.index=buffer;b.indexOffset=offset;b.indexType=type;
}
void push(VkCommandBuffer cb,uint32_t offset,uint32_t size,const void* values){
    if(!on()||offset>=sizeof bound.push)return;
    auto& b=bind(cb);
    const uint32_t n=std::min<uint32_t>(size,sizeof b.push-offset);
    std::memcpy(reinterpret_cast<unsigned char*>(b.push)+offset,values,n);
    b.pushBytes=std::max(b.pushBytes,offset+n);
}

void pipeline(Device* dev,VkPipeline handle,const VkGraphicsPipelineCreateInfo& c,uint64_t vs,uint64_t ps,nlvk::DrawClass cls){
    using DC=nlvk::DrawClass;
    if(!on())return;
    const bool bank=cls==DC::Wmo||cls==DC::Model,particle=cls==DC::Particle||cls==DC::ParticleUnlit;
    if(!bank&&!particle)return;
    Pipe p;p.dev=dev;p.vs=vs;p.ps=ps;p.cls=cls;
    const auto* cb=c.pColorBlendState;
    const auto* a=cb&&cb->attachmentCount&&cb->pAttachments?cb->pAttachments:nullptr;
    p.blend=!a||!a->blendEnable?"none":a->dstColorBlendFactor==VK_BLEND_FACTOR_ONE?"additive":
            a->srcColorBlendFactor==VK_BLEND_FACTOR_SRC_ALPHA&&a->dstColorBlendFactor==VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA?"alpha":"other";
    const auto* vi=c.pVertexInputState;
    const auto pos=nlvk::positionInput(vi,c.pDynamicState);
    const bool oneBinding=pos.oneBinding;
    p.posOffset=pos.offset;p.binding=pos.binding;p.stride=pos.stride;
    for(uint32_t i=0;vi&&i<vi->vertexAttributeDescriptionCount;++i){
        const auto& at=vi->pVertexAttributeDescriptions[i];
        p.attrs+=fmt("%sloc%u:fmt%d@b%u+%u",i?",":"",at.location,int(at.format),at.binding,at.offset);
    }
    if(!vi||!vi->vertexAttributeDescriptionCount)p.attrs="none/dynamic";
    p.particle=particle&&oneBinding&&p.posOffset>=0&&(p.blend=="additive"||p.blend=="alpha");
    if(particle&&particlePipelinesLogged.fetch_add(1,std::memory_order_relaxed)<200)
        emit(fmt("PROBE_PARTICLE pipeline pipe=%llx vs=%016llx ps=%016llx class=%s candidate=%d blend=%s oneBinding=%d binding=%u stride=%u posOffset=%d attrs=%s",
                 hid(handle),(unsigned long long)vs,(unsigned long long)ps,nlvk::drawClassName(cls),p.particle,p.blend.c_str(),oneBinding,p.binding,p.stride,p.posOffset,p.attrs.c_str()));
    std::lock_guard<std::mutex> g(lock);
    pipes[handle]=std::move(p);
}
void pipelineGone(Device* dev,VkPipeline handle){
    std::lock_guard<std::mutex> g(lock);
    const auto i=pipes.find(handle);
    if(i!=pipes.end()&&i->second.dev==dev)pipes.erase(i);
}
void gone(Device* dev){
    std::lock_guard<std::mutex> g(lock);
    for(auto i=pipes.begin();i!=pipes.end();)i=i->second.dev==dev?pipes.erase(i):std::next(i);
}

void draw(Device* dev,VkCommandBuffer cb,bool indexed,uint32_t count,uint32_t first,int32_t vertexOffset,uint32_t firstInstance){
    using DC=nlvk::DrawClass;
    if(!on()||boundCb!=cb)return;
    const VkPipeline pl=boundPipeline;
    const unsigned long long now=presents.load(std::memory_order_relaxed);
    Pipe p;
    {
        std::lock_guard<std::mutex> g(lock);
        const auto i=pipes.find(pl);
        if(i==pipes.end())return;
        p=i->second;
    }
    const bool bankDraw=p.cls==DC::Wmo||p.cls==DC::Model;
    if(!bankDraw&&!p.particle)return;
    const bool rigidDue=p.logged<FirstDraws||now>=p.last+EveryPresents;
    if(!rigidDue&&!(p.cls==DC::Model&&p.skinnedLogged<FirstSkinned))return;
    float ambient[3],direct[3],camera[3],projection[16];unsigned long long serial;char map[64];
    {
        std::lock_guard<std::mutex> g(frameLock);
        const auto& s=dev->frameState;
        std::memcpy(ambient,s.ambient,sizeof ambient);std::memcpy(direct,s.direct,sizeof direct);
        std::memcpy(camera,s.position,sizeof camera);std::memcpy(projection,s.projectionRows,sizeof projection);
        std::memcpy(map,s.map,sizeof map);serial=s.serial;
    }
    const Bound empty;
    const Bound& b=bound.cb==cb?bound:empty;
    std::string text=fmt("%s draw pipe=%llx vs=%016llx ps=%016llx class=%s map=%s serial=%llu present=%llu indexed=%d count=%u first=%u firstInstance=%u "
                         "ambient=(%.4f %.4f %.4f) direct=(%.4f %.4f %.4f)",bankDraw?"PROBE_BANK":"PROBE_PARTICLE",hid(pl),(unsigned long long)p.vs,
                         (unsigned long long)p.ps,nlvk::drawClassName(p.cls),map,serial,now,indexed,count,first,firstInstance,
                         ambient[0],ambient[1],ambient[2],direct[0],direct[1],direct[2]);
    std::lock_guard<std::mutex> g(objectLock);
    const auto binding=[&](uint32_t set,uint32_t index)->const SetBinding*{
        if(set>=5||!b.sets[set])return nullptr;
        const auto s=dev->sets.find(b.sets[set]);
        if(s==dev->sets.end())return nullptr;
        for(const auto& item:s->second)if(item.binding==index)return &item;
        return nullptr;
    };
    const auto bytes=[&](const SetBinding* s,VkDeviceSize relative,size_t size)->const unsigned char*{
        if(!s||relative>s->range||size>s->range-relative||relative>UINT64_MAX-s->offset)return nullptr;
        return bufferBytes(dev,s->buffer,s->offset+relative,size);
    };
    const auto* records=binding(3,0);const auto* rows=binding(3,1);
    uint32_t bone=0,block=0;
    const auto* record=bytes(records,VkDeviceSize(firstInstance)*160,160);
    if(record){std::memcpy(&bone,record+148,4);std::memcpy(&block,record+152,4);}
    const bool skinned=p.cls==DC::Model&&bone!=0;   // heuristic, judged offline from skinned=1 lines
    if(skinned?p.skinnedLogged>=FirstSkinned:!rigidDue)return;
    {const auto f=dev->pipelines.find(pl);text+=fmt(" skinned=%d family=\"%s\"",skinned,f==dev->pipelines.end()?"unknown":f->second.c_str());}
    text+=fmt(" bone=%u block=%u record=%s",bone,block,record?"read":records?"unreadable":"no-set3.b0");
    if(record){text+=" recordWords=[";for(int i=0;i<40;++i){uint32_t w;std::memcpy(&w,record+4*i,4);text+=fmt("%s%x",i?" ":"",w);}text+="]";}
    text+=" sets=";
    for(uint32_t s=0;s<5;++s){
        text+=fmt("s%u{",s);
        if(b.sets[s]){const auto i=dev->sets.find(b.sets[s]);
            if(i!=dev->sets.end())for(const auto& item:i->second)text+=fmt("b%u:t%d:r%lld ",item.binding,int(item.type),(long long)item.range);}
        text+="}";
    }
    text+=fmt(" push=%ub[",b.pushBytes);
    for(uint32_t i=0;i<b.pushBytes/4&&i<16;++i)text+=fmt("%s%.4g",i?" ":"",b.push[i]);
    text+="]";
    if(!bankDraw){
        const auto* projectionRow=bytes(rows,(VkDeviceSize(block)+ProjectionRow)*16,64);
        text+=fmt(" projectionRowRead=%d matchesFrame=%d images(sampled)=optimal:%u,linear:%u camera=(%.1f %.1f %.1f)",projectionRow!=nullptr,
                  projectionRow&&!std::memcmp(projectionRow,projection,64),imagesOptimal.load(),imagesLinear.load(),camera[0],camera[1],camera[2]);
        const uint32_t slot=p.binding<4?p.binding:0;
        text+=" vertex["+where(dev,b.vertex[slot],b.vertexOffset[slot],VkDeviceSize(p.stride)*std::min<uint32_t>(count,32))+"]";
        text+=" index["+(indexed?where(dev,b.index,b.indexOffset,2):std::string("not-indexed"))+fmt(" type=%d]",int(b.indexType));
        const uint32_t n=std::min<uint32_t>(count,32);
        const VkDeviceSize base=indexed?VkDeviceSize(std::max(vertexOffset,0)):first;
        const VkDeviceSize tail=p.posOffset>=0?VkDeviceSize(p.posOffset)+12:0;
        const VkDeviceSize need=n?VkDeviceSize(p.stride)*(n-1)+std::max<VkDeviceSize>(p.stride,tail):0;
        const auto* v=n&&p.stride&&p.posOffset>=0&&b.vertex[slot]?bufferBytes(dev,b.vertex[slot],b.vertexOffset[slot]+base*p.stride,need):nullptr;
        if(!v)text+=" positions=unreadable";
        else{
            float lo[3]={1e30f,1e30f,1e30f},hi[3]={-1e30f,-1e30f,-1e30f},sum[3]={};float first3[3]={};
            for(uint32_t k=0;k<n;++k){
                float x[3];std::memcpy(x,v+size_t(k)*p.stride+p.posOffset,sizeof x);
                if(!k)std::memcpy(first3,x,sizeof x);
                for(int j=0;j<3;++j){lo[j]=std::min(lo[j],x[j]);hi[j]=std::max(hi[j],x[j]);sum[j]+=x[j];}
            }
            const float d[3]={sum[0]/n-camera[0],sum[1]/n-camera[1],sum[2]/n-camera[2]};
            text+=fmt(" positions[first %u verts]: first=(%.2f %.2f %.2f) min=(%.2f %.2f %.2f) max=(%.2f %.2f %.2f) centroidToCamera=%.1f",n,first3[0],first3[1],first3[2],
                      lo[0],lo[1],lo[2],hi[0],hi[1],hi[2],std::sqrt(d[0]*d[0]+d[1]*d[1]+d[2]*d[2]));
        }
    }
    text+=fmt(" rows=0..%u | ",BankRows-1);
    for(uint32_t r=0;r<BankRows;++r){
        const auto* row=bytes(rows,(VkDeviceSize(block)+r)*16,16);
        if(!row){text+=fmt("r%u=unreadable",r);break;}
        float f[4];std::memcpy(f,row,16);
        text+=fmt("r%u=[%.4g %.4g %.4g %.4g] ",r,f[0],f[1],f[2],f[3]);
    }
    {
        std::lock_guard<std::mutex> l(lock);
        auto& live=pipes[pl];if(skinned)live.skinnedLogged++;else{live.logged++;live.last=now;}
    }
    emit(text);
}
}  // namespace lightprobe
