// Included by tideglass_surface.inl inside the Vulkan layer's namespace.
#include "tideglass_sky_memory.h"
#include "tideglass_sky_extend.h"

// The colours of the visible sky by height, away from and towards the sun, kept for reflections of sky outside the picture.
// Outside a render pass, once per recording. Null: the shaders take the fog colour.
const HostTarget* rememberTideglassSky(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const float (&surfaceRows)[96][4],
                                       const HostTarget& surface,const HostTarget& opaque,const HostTarget& scene,const HostTarget& neutral){
    constexpr unsigned Sides=2,Heights=8;
    auto& memory=dev->host.tideglassSky;
    const auto frameId=worldFrame();
    bool known;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        // The kept colours are only in order while every world pass goes through one queue.
        if(!dev->host.worldQueues.shared())return nullptr;
        for(auto* image:{&memory.sky,&memory.update})
            if(!hostDeviceTarget(dev,*image,Sides,Heights,VK_FORMAT_R16G16B16A16_SFLOAT))return nullptr;
        if(memory.recording.cb==cb&&memory.recording.frame==frameId)return &memory.sky;
        memory.recording={};
        known=memory.map[0]&&!std::strcmp(memory.map,state.map);
    }
    if(!known){
        HostPass clear;
        clear.name="Tideglass sky clear";clear.target=&memory.sky;
        clear.code=tideglass_surface_neutral_frag_spv;clear.bytes=sizeof tideglass_surface_neutral_frag_spv;
        clear.clearTarget=true;clear.blend.colorWriteMask=0;
        if(!hostDraw(dev,cb,frame,clear,nlvk::Family::Tideglass))return nullptr;
    }
    float rows[47][4];
    std::memcpy(rows,surfaceRows,sizeof rows);
    rows[46][0]=0;rows[46][1]=1.f/state.projection.farZ;rows[46][2]=rows[46][3]=0;
    HostPass pass;
    std::fill(std::begin(pass.textures),std::end(pass.textures),HostTexture{neutral.view});
    pass.name="Tideglass sky memory";pass.code=tideglass_sky_memory_spv;pass.bytes=sizeof tideglass_sky_memory_spv;
    pass.rows=rows;pass.rowCount=std::size(rows);pass.target=&memory.update;
    pass.textures[0]={surface.view};pass.textures[1]={opaque.view};pass.textures[2]={scene.view};pass.textures[3]={memory.sky.view};
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return nullptr;
    pass.name="Tideglass sky extend";pass.code=tideglass_sky_extend_spv;pass.bytes=sizeof tideglass_sky_extend_spv;
    pass.target=&memory.sky;pass.textures[3]={memory.update.view};
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return nullptr;
    std::lock_guard<std::mutex> guard(hostLock);
    memory.recording.cb=cb;memory.recording.frame=frameId;
    std::snprintf(memory.recording.map,sizeof memory.recording.map,"%s",state.map);
    if(!memory.logged){memory.logged=true;logf("TIDEGLASS remembered sky active map=%s",state.map);}
    return &memory.sky;
}

// The colours count as kept only once the commands that wrote them were submitted.
template<class HasCommand> void tideglassSkyOnSubmit(Device* dev,const HasCommand& hasCommand,VkResult result){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    std::lock_guard<std::mutex> guard(hostLock);
    auto& memory=dev->host.tideglassSky;
    if(!memory.recording.cb||!hasCommand(memory.recording.cb))return;
    if(result==VK_SUCCESS)std::copy_n(memory.recording.map,sizeof memory.map,memory.map);
    memory.recording={};
}
