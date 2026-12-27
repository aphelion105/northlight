#include "tideglass_splash_vert.h"
#include "tideglass_splash_frag.h"

// The PCT positions are copied during the draw, never retained as Vulkan handles.
struct SplashBinding {
    VkCommandBuffer command{};
    VkBuffer buffer{};
    VkDeviceSize offset=0;
    VkDescriptorSet set{};
};
SplashBinding& splashBinding(VkCommandBuffer cb){
    thread_local SplashBinding input;
    if(input.command!=cb)input=SplashBinding{cb};
    return input;
}
void captureTideglassSplashes(Device* dev,VkCommandBuffer cb,unsigned vertices,unsigned first,unsigned instance){
    using namespace NorthlightTideglass;
    const auto& input=splashBinding(cb);
    if(!input.buffer||!vertices||vertices%3||vertices>3*MaxRainParticles)return;
    const auto offset=VkDeviceSize(first)*sizeof(RainVertex),length=VkDeviceSize(vertices)*sizeof(RainVertex);
    if(input.offset>UINT64_MAX-offset-length)return;
    float age=0;
    const auto read=[&](unsigned from,unsigned count,RainVertex* out){
        // A new packet is about 435 KB of slow write-combined memory, so other threads get objectLock back first.
        std::unique_lock<std::mutex> objects(objectLock);
        const auto* raw=bufferBytes(dev,input.buffer,input.offset+offset,length);
        if(!raw)return false;
        std::shared_lock<std::shared_mutex> reading(mappedReads);
        objects.unlock();
        NorthlightMappedRead::copy(reinterpret_cast<unsigned char*>(out),raw+from*sizeof *out,count*sizeof *out);
        return true;
    };
    {
        std::lock_guard<std::mutex> guard(objectLock);
        // Stock instanced draws store c6 after the 17 shared rows. If no
        // bank is readable the first visible packet starts the ring clock.
        const auto set=dev->sets.find(input.set);
        if(instance&&set!=dev->sets.end()){
            const SetBinding *records=nullptr,*rows=nullptr;
            for(const auto& b:set->second)if(b.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER){
                if(b.binding==0)records=&b;
                if(b.binding==1)rows=&b;
            }
            const auto field=VkDeviceSize(instance)*160+152;
            if(records&&rows&&field+4<=records->range&&records->offset<=UINT64_MAX-field-4){
                if(const auto* p=bufferBytes(dev,records->buffer,records->offset+field,4)){
                    uint32_t bank;std::memcpy(&bank,p,4);
                    const auto row=(VkDeviceSize(bank)+17+6)*16;
                    if(bank&&row+4<=rows->range&&rows->offset<=UINT64_MAX-row-4)
                        if(const auto* q=bufferBytes(dev,rows->buffer,rows->offset+row,4))std::memcpy(&age,q,4);
                }
            }
        }
    }
    auto& rain=dev->host.rainImpacts;
    std::lock_guard<std::mutex> guard(rain.lock);
    rain.packets.capture(read,vertices/3,GetTickCount64()*.001,age);
}

void prepareTideglassSplashes(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                               float share,TideglassGroundMap& ground){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    if(!dev->host.splashFormat||!(share>0)||frame.world.key.owner!=cb)return;
    std::vector<WaterSplash> drops;
    {
        auto& rain=dev->host.rainImpacts;
        std::lock_guard<std::mutex> guard(rain.lock);
        if(rain.map!=state.map){
            if(!rain.map.empty())rain.packets.reset();
            rain.map=state.map;
        }
        rain.packets.sample(GetTickCount64()*.001,state.position,drops);
    }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(std::getenv("NORTHLIGHT_TEST_TIDEGLASS_IMPACTS")){
        using namespace NorthlightTideglass;
        std::vector<RainVertex> vertices;
        for(int x=-16;x<=16;++x)for(int y=-16;y<=16;++y)
            for(unsigned i=0;i<3;++i)
                vertices.push_back({state.position[0]+x,state.position[1]+y,-2.f,i<<24,0.f,.2f});
        RainPackets packets;
        if(packets.capture(vertices.data(),unsigned(vertices.size()/3),10.,.6f))
            packets.sample(10.,state.position,drops);
    }
#endif
    if(drops.empty())return;
    constexpr unsigned side=1024;
    constexpr float width=2*kWaterSplashReach,cell=width/side;
    const HostTarget* target;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        const auto& tiles=dev->host.underwaterArchive.tiles.window;
        drops.erase(std::remove_if(drops.begin(),drops.end(),[&](const WaterSplash& d){
            const auto at=tiles.sample(d.x,d.y,d.z);
            if(at.kind&&std::abs(at.surface-d.z)>.75f)return true;
            const float hash=std::sin(d.x*12.9898f+d.y*78.233f)*43758.5453f;
            return hash-std::floor(hash)>=share;
        }),drops.end());
        if(drops.empty())return;
        target=hostTarget(dev,frame,"Tideglass drop impacts",side,side,VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    if(!target)return;
    float rows[256][4]{};
    for(unsigned i=0;i<2;++i)rows[0][i]=std::floor((state.position[i]-kWaterSplashReach)/cell)*cell;
    rows[0][2]=1/width;rows[0][3]=kWaterSplashReach;
    HostPass pass;
    pass.name="Tideglass drop impacts";pass.target=target;
    pass.vertexCode=tideglass_splash_vert_spv;pass.vertexBytes=sizeof tideglass_splash_vert_spv;
    pass.code=tideglass_splash_frag_spv;pass.bytes=sizeof tideglass_splash_frag_spv;
    pass.blend.blendEnable=VK_TRUE;pass.blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE;
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT;
    pass.rows=rows;
    for(size_t start=0;start<drops.size();start+=255){
        const unsigned n=unsigned(std::min<size_t>(255,drops.size()-start));
        for(unsigned i=0;i<n;++i){
            const auto& d=drops[start+i];
            rows[i+1][0]=d.x;rows[i+1][1]=d.y;rows[i+1][2]=d.z;rows[i+1][3]=d.age;
        }
        pass.rowCount=n+1;pass.vertexCount=n*3;pass.clearTarget=!start;pass.loadTarget=start!=0;
        if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return;
    }
    ground.rings={target->view,true};std::copy_n(rows[0],4,ground.ringArea);
    static std::atomic<bool> reported{false};
    if(!reported.exchange(true))logf("TIDEGLASS native rain impacts drawn count=%u",unsigned(drops.size()));
    record(cb,"NORTHLIGHT_TIDEGLASS_NATIVE_RAIN_IMPACTS");
}
