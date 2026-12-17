// Menu backdrop geometry capture for shelter queries (plan slice 4, step 9). Included before passBegun.
// Reuses vertex_input_info.h (shared with light_probe.inl) and menu_backdrop_bvh.h (shared with d3d11_actor_geometry.h).
// Captures single-instance triangle-list actor draws on proven backdrop frames (bind pose placed by bone 0's instance
// transform, un-projected by the backdrop's inverse view) and builds a NorthlightGI::BVH off the render thread.
namespace menugeom {
constexpr size_t MaxTriangles=16384;
struct Bound {
    VkCommandBuffer cb=VK_NULL_HANDLE;
    VkBuffer vertex[4]={};VkDeviceSize vertexOffset[4]={};
    VkBuffer index=VK_NULL_HANDLE;VkDeviceSize indexOffset=0;VkIndexType indexType=VK_INDEX_TYPE_UINT16;
};
thread_local Bound bound;
Bound& bind(VkCommandBuffer cb){if(bound.cb!=cb){bound=Bound{};bound.cb=cb;}return bound;}

void pipeline(Device* dev,VkPipeline handle,const VkGraphicsPipelineCreateInfo& c){
    if(!screenWeatherFamilyOn())return;
    const auto pos=nlvk::positionInput(c.pVertexInputState,c.pDynamicState);
    if(pos.offset<0||!pos.stride||pos.binding>=4)return;
    const bool dynamicTopology=nlvk::hasDynamicState(c.pDynamicState,VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY);
    const bool tri=!dynamicTopology&&(!c.pInputAssemblyState||c.pInputAssemblyState->topology==VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
    std::lock_guard<std::mutex> g(dev->weatherLens.menu.geometry.lock);
    dev->weatherLens.menu.geometry.pipes[handle]={pos.offset,pos.stride,pos.binding,pos.format,tri};
}
void pipelineGone(Device* dev,VkPipeline handle){
    std::lock_guard<std::mutex> g(dev->weatherLens.menu.geometry.lock);
    dev->weatherLens.menu.geometry.pipes.erase(handle);
}
void vertex(VkCommandBuffer cb,uint32_t first,uint32_t count,const VkBuffer* buffers,const VkDeviceSize* offsets){
    if(!screenWeatherFamilyOn())return;
    auto& b=bind(cb);
    for(uint32_t i=0;i<count;++i)if(first+i<4){b.vertex[first+i]=buffers[i];b.vertexOffset[first+i]=offsets[i];}
}
void indices(VkCommandBuffer cb,VkBuffer buffer,VkDeviceSize offset,VkIndexType type){
    if(!screenWeatherFamilyOn())return;
    auto& b=bind(cb);b.index=buffer;b.indexOffset=offset;b.indexType=type;
}

void poll(Device* dev,const std::string& scene){
    auto& g=dev->weatherLens.menu.geometry;
    std::lock_guard<std::mutex> lk(g.lock);
    if(g.pending.valid()&&g.pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        try{
            auto mesh=g.pending.get();
            if(g.packetScene==scene){g.published=std::move(mesh);g.residentScene=scene;}
        }catch(const std::exception&){g.published.reset();}
    }
    if(g.residentScene!=scene)g.published.reset();
    const ULONGLONG now=GetTickCount64();
    if(!g.pending.valid()&&!g.recording&&now>=g.due){
        g.recording=true;g.packetScene=scene;g.captured.clear();g.due=now+250;
    }
}

void finish(Device* dev){
    auto& g=dev->weatherLens.menu.geometry;
    std::lock_guard<std::mutex> lk(g.lock);
    if(!g.recording)return;
    g.recording=false;
    if(g.captured.size()<3){g.published.reset();g.residentScene=g.packetScene;return;}
    auto points=std::move(g.captured);
    g.captured.clear();
    try{
        g.pending=std::async(std::launch::async,NorthlightMenuBackdrop::buildTriangleBvh,std::move(points),true);
    }catch(const std::system_error&){}
}

std::shared_ptr<const NorthlightGI::BVH> sceneFor(Device* dev,const std::string& scene){
    auto& g=dev->weatherLens.menu.geometry;
    std::lock_guard<std::mutex> lk(g.lock);
    return g.residentScene==scene?g.published:nullptr;
}

void draw(Device* dev,VkCommandBuffer cb,nlvk::DrawClass cls,bool indexed,uint32_t count,uint32_t instances,
          uint32_t first,int32_t vertexOffset,uint32_t firstInstance){
    if(!menuBackdropWanted.load(std::memory_order_relaxed)||cls!=nlvk::DrawClass::Model)return;
    auto& m=dev->weatherLens.menu;
    if(!m.proven.load(std::memory_order_relaxed)||instances!=1||!count||(count%3)!=0)return;
    const auto& bs=blobshadow::bind();
    if(bs.cb!=cb||!bs.pipeline||bound.cb!=cb)return;
    MenuBackdropState::Geometry::Pipe pipe;
    {
        std::lock_guard<std::mutex> lk(m.geometry.lock);
        if(!m.geometry.recording||m.geometry.captured.size()/3+count/3>MaxTriangles)return;
        const auto it=m.geometry.pipes.find(bs.pipeline);
        if(it==m.geometry.pipes.end()||!it->second.triangles)return;
        pipe=it->second;
    }
    const VkBuffer vb=bound.vertex[pipe.binding];
    const VkDeviceSize vbOff=bound.vertexOffset[pipe.binding];
    const VkBuffer ib=indexed?bound.index:VK_NULL_HANDLE;
    const VkDeviceSize ibOff=bound.indexOffset;
    const VkIndexType ibType=bound.indexType;
    if(!vb||(indexed&&!ib))return;
    float invView[16];
    {
        std::lock_guard<std::mutex> lk(m.lock);
        std::memcpy(invView,m.rows[3],sizeof invView);
    }
    float bone[12];
    std::vector<NorthlightGI::Vec3> tris;
    {
        std::lock_guard<std::mutex> lk(objectLock);
        // Check skinnedActor (set 3 binding 0 boneOffset at +148 != 0) and read bone 0's 3x4 view-space transform.
        const auto set=dev->sets.find(bs.sets[3]);
        if(set==dev->sets.end()||!firstInstance)return;
        const SetBinding *records=nullptr,*rows=nullptr;
        for(const auto& item:set->second)if(item.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER){
            if(item.binding==0)records=&item;
            if(item.binding==1)rows=&item;
        }
        if(!records||!rows)return;
        const auto readBuf=[&](const SetBinding& s,VkDeviceSize off,size_t sz){
            if(off>s.range||sz>s.range-off||off>UINT64_MAX-s.offset)return static_cast<const unsigned char*>(nullptr);
            return bufferBytes(dev,s.buffer,s.offset+off,sz);
        };
        const auto* bonePtr=readBuf(*records,VkDeviceSize(firstInstance)*160+148,4);
        if(!bonePtr){
            if(!(m.geometry.unreadableLogged.fetch_or(1)&1))
                logf("MENUWEATHER backdrop geometry skipped: per-draw record buffer is not host-readable");
            return;
        }
        uint32_t boneBase=0;std::memcpy(&boneBase,bonePtr,4);
        if(!boneBase)return;   // not a skinned actor draw
        const auto* matPtr=readBuf(*rows,VkDeviceSize(boneBase)*16,sizeof bone);
        if(!matPtr){
            if(!(m.geometry.unreadableLogged.fetch_or(2)&2))
                logf("MENUWEATHER backdrop geometry skipped: per-draw row buffer is not host-readable");
            return;
        }
        std::memcpy(bone,matPtr,sizeof bone);
        const size_t idxStride=ibType==VK_INDEX_TYPE_UINT32?4u:2u;
        const unsigned char* idxBytes=nullptr;
        if(indexed){
            idxBytes=bufferBytes(dev,ib,ibOff+VkDeviceSize(first)*idxStride,size_t(count)*idxStride);
            if(!idxBytes){
                if(!(m.geometry.unreadableLogged.fetch_or(4)&4))
                    logf("MENUWEATHER backdrop geometry skipped: actor index buffer is not host-visible");
                return;
            }
        }
        // Check vertex buffer readability on the first vertex before allocating.
        auto vertexIndex=[&](uint32_t k)->int64_t{
            if(!indexed)return int64_t(first)+int64_t(k);
            uint32_t raw=0;
            if(idxStride==4)std::memcpy(&raw,idxBytes+size_t(k)*4,4);
            else{uint16_t raw16=0;std::memcpy(&raw16,idxBytes+size_t(k)*2,2);raw=raw16;}
            return int64_t(raw)+int64_t(vertexOffset);
        };
        const int64_t probe=vertexIndex(0);
        if(probe<0||!bufferBytes(dev,vb,vbOff+VkDeviceSize(probe)*pipe.stride+uint32_t(pipe.offset),12)){
            if(!(m.geometry.unreadableLogged.fetch_or(8)&8))
                logf("MENUWEATHER backdrop geometry skipped: actor vertex buffer is not host-visible");
            return;
        }
        tris.reserve(count);
        for(uint32_t k=0;k<count;++k){
            const int64_t vi=vertexIndex(k);
            if(vi<0){tris.clear();break;}
            const auto* vp=bufferBytes(dev,vb,vbOff+VkDeviceSize(vi)*pipe.stride+uint32_t(pipe.offset),12);
            if(!vp){tris.clear();break;}
            float p[3];std::memcpy(p,vp,12);
            // Bone 0 transform (local -> view) then backdrop inverse view (view -> backdrop world).
            const float vx=bone[0]*p[0]+bone[1]*p[1]+bone[2]*p[2]+bone[3];
            const float vy=bone[4]*p[0]+bone[5]*p[1]+bone[6]*p[2]+bone[7];
            const float vz=bone[8]*p[0]+bone[9]*p[1]+bone[10]*p[2]+bone[11];
            const float wx=vx*invView[0]+vy*invView[4]+vz*invView[8]+invView[12];
            const float wy=vx*invView[1]+vy*invView[5]+vz*invView[9]+invView[13];
            const float wz=vx*invView[2]+vy*invView[6]+vz*invView[10]+invView[14];
            tris.push_back({wx,wy,wz});
        }
    }
    if(tris.size()<3)return;
    std::lock_guard<std::mutex> lk(m.geometry.lock);
    if(m.geometry.recording&&m.geometry.captured.size()+tris.size()<=MaxTriangles*3)
        m.geometry.captured.insert(m.geometry.captured.end(),tris.begin(),tris.end());
}
}
