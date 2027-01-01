// Character selection is a separate, verified scene. Bind it to the same shadow,
// probe, lighting, AO, atmosphere and bloom passes without inheriting world history.
namespace menulighting {
using Mesh=std::shared_ptr<const MenuGeometryCapture::Mesh>;

bool palette(Device* dev,VkCommandBuffer cb,HostFrame& f,const nlvk::FrameState& state,
             const NorthlightForever::Frame& profile){
    float rows[10][4]{};
    NorthlightMenu::paletteRows(state.projection.px,state.projection.py,
                                reinterpret_cast<const float*>(state.inverseView),profile,rows);
    HostPass pass;
    pass.name="menu sky";pass.code=menu_palette_frag_spv;pass.bytes=sizeof menu_palette_frag_spv;
    pass.textures[0]={f.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.rows=rows;pass.rowCount=std::size(rows);
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    return hostDraw(dev,cb,f,pass,nlvk::Family::Sky);
}

// Geometry owns an immutable BVH packet. Upload at most once per revision, outside the
// scene lock. Pins outlive a scene switch, even for an unsubmitted command buffer.
std::shared_ptr<const DeviceArena> pinMesh(Device* dev,HostFrame& f,const Mesh& mesh)try{
    auto& m=dev->weatherLens.menu;
    std::unique_lock<std::mutex> guard(hostLock);
    if(!m.casters||m.casterMesh.lock()!=mesh){
        guard.unlock();
        const auto packet=packStaticMirror({mesh->shelterKey,{}},*mesh->bvh,false);
        guard.lock();
        auto arena=uploadStaticMirror(dev,packet);
        if(!arena||!arena->faceCount)return {};
        m.casterMesh=mesh;m.casters=std::move(arena);
    }
    auto& pins=f.staticMirrorPins;
    if(std::find(pins.begin(),pins.end(),m.casters)==pins.end())pins.push_back(m.casters);
    return m.casters;
}catch(const std::bad_alloc&){return {};}

bool shadowMap(Device* dev,VkCommandBuffer cb,HostFrame& f,const Mesh& mesh,const nlvk::FrameState& state,
               const nlvk::AoSettings& s,StaticSunFrame& sun){
    const nlvk::CpuFamilyScope scope(nlvk::Family::Shadows);
    const auto casters=pinMesh(dev,f,mesh);
    if(!casters)return false;
    const uint32_t mapSize=s.shadow.sunMapSize();
    const HostTarget* target=nullptr;
    {
        const auto& key=f.world.key;
        std::lock_guard<std::mutex> guard(hostLock);
        target=hostTarget(dev,f,"backdrop shadow",mapSize,mapSize,VK_FORMAT_R32_SFLOAT);
        sun.normals=hostTarget(dev,f,"world normals",std::max(1u,key.w/2),std::max(1u,key.h/2),VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    if(!target||!sun.normals)return false;
    const auto& d=state.lightDirection;
    const float radius=NorthlightShadowCascades::NearRadius;
    const auto basis=NorthlightWorldMath::shadowFrame({},{d[0],d[1],d[2]},radius,mapSize);
    SunRasterRows rows;
    nlvk::sunRowsFromFrame(basis,radius,rows);
    if(!rasterStaticSun(dev,cb,f,*casters,*target,rows,"backdrop shadow"))return false;
    auto& src=sun.sources[0];
    src.mapSize=mapSize;
    NorthlightWorldMath::shadowMatrixFrom(basis,radius,src.nearMatrix);
    std::memcpy(src.nearRows,rows,sizeof src.nearRows);
    std::copy_n(d,3,src.direction);std::copy_n(d,3,src.farDirection);
    for(unsigned i=0;i<3;++i)src.nearOffset[i]=-rows[3][i];
    src.fade[0]=radius*.72f;src.fade[1]=radius*.9f;
    src.strength=s.staticShadows*.01f;src.sunFade=1.f;
    src.nearMap=target;src.mapsReady=true;
    return true;
}

enum Drawn : unsigned {Sky=1,Shadow=2,Bounce=4,Contact=8,Fog=16,Bloom=32};

unsigned draw(Device* dev,VkCommandBuffer cb,HostFrame& f,const nlvk::AoSettings& s,const Mesh& mesh,
              const nlvk::FrameState& state,const NorthlightMenu::Environment& environment,bool authored,bool skyPalette){
    const bool shadows=s.staticShadows&&shadowsFamilyOn()&&mesh;
    const bool probes=s.gi.on&&s.gi.strength&&mesh;
    const bool bloom=s.bloom&&s.bloomStrength>0&&!s.noBloom;
    const bool fog=authored&&s.worldFog;
    const bool ao=s.strength>0.f;
    unsigned drawn=0;
    if(authored&&skyPalette&&s.celestialEffects&&palette(dev,cb,f,state,environment.atmosphere))drawn|=Sky;
    if(!shadows&&!probes&&!ao&&!fog){
        if(bloom)drawContactBloomAlone(dev,cb,f,s);
        return drawn;
    }
    const auto* zero=worldLightingTexel(dev,cb,f,NorthlightScreenNeutral::Zero);
    if(!zero)return drawn;
    const nlvk::SkyFrame sky{};
    const NorthlightWeatherEffects::Frame climate{};
    const NorthlightMoonClouds::Field clouds{};
    ProbeGiFrame gi;
    if(probes){
        probeGiRequest(dev,state,s,1.f,{},sky,clouds,{},mesh->bvh);
        gi=probeGiFrame(dev,cb,state,s,float(GetTickCount64()%1000000ull)*.001f);
    }
    const auto* pre=ao||gi.ready?hostSceneCopy(dev,cb,f,nlvk::Family::Other,"menu scene"):nullptr;
    StaticSunFrame sun;
    StaticSunApplyWork work;
    const bool visible=shadows&&shadowMap(dev,cb,f,mesh,state,s,sun)&&
        drawStaticSunVisibility(dev,cb,f,state,s,sky,climate,1.f,*zero,sun,work);
    if(gi.ready&&pre){
        WorldLightingFrame lighting;
        lighting.zero=zero;
        if(drawWorldLighting(dev,cb,f,state,s,sun,gi,sky,climate,1.f,clouds,*zero,lighting)&&lighting.probes&&
           drawLightHistory(dev,cb,f,state,s,sky,lighting)&&
           drawWorldComposite(dev,cb,f,lighting,*pre,{},state.fog)){
            drawn|=Bounce;
            if(visible&&lighting.shadowed)drawn|=Shadow;
        }
    }
    if(visible&&!(drawn&Bounce)&&drawStaticSunResolve(dev,cb,f,state,s,*zero,*zero,sun,work))drawn|=Shadow;
    const bool relit=(drawn&(Shadow|Bounce))!=0;
    const auto* colour=relit||!pre?(ao||bloom?hostSceneCopy(dev,cb,f,nlvk::Family::AoBloom,"menu lit"):nullptr):pre;
    const auto glow=colour&&bloom?sampleContactBloom(dev,cb,f,*colour,s):BloomSample{};
    const float indirect=drawn&Bounce?0.f:NorthlightEffectRegisters::ContactBounce;
    if(ao&&pre&&colour&&drawContactAo(cb,dev,f,state,s,*zero,*zero,nullptr,0,indirect,pre,colour,nullptr,false))drawn|=Contact;
    bool ridge=false;
    if(fog&&drawWorldFog(dev,cb,f,state,s,environment.atmosphere,{*zero,f.depth},*zero,sun,climate,true,
                         environment.celestial,ridge,nullptr,nullptr,nullptr,{1.f,1.f},nullptr,true))drawn|=Fog;
    if(glow.texture&&compositeContactBloom(dev,cb,f,glow,s))drawn|=Bloom;
    return drawn;
}
}

bool drawMenuBackdropPass(Device* dev,VkCommandBuffer cb,const OpenPass& pass,const nlvk::AoSettings& s){
    if(!menuEffectsWanted(s))return false;
    auto& m=dev->weatherLens.menu;
    HostWorld world;
    if(!hostWorld(dev,pass,world)||world.area.offset.x||world.area.offset.y||
       world.area.extent.width!=world.key.w||world.area.extent.height!=world.key.h)return false;
    nlvk::FrameState state;
    std::string scene;
    uint64_t generation;
    bool authored;
    {
        std::lock_guard<std::mutex> g(m.lock);
        if(!m.proven.load(std::memory_order_relaxed))return false;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        if(!getenv("NORTHLIGHT_TEST_MENU_BACKDROP"))
#endif
        if(m.color!=world.colorImage||m.depth!=world.key.depthImage)return false;
        const auto now=worldFrame();
        if(m.drawnFrame.exchange(now,std::memory_order_relaxed)==now)return true;
        scene=m.scene;generation=m.generation;
        authored=m.mood!=unsigned(NorthlightMenu::Mood::Unknown);
        state.projection=m.projection;
        state.camera=state.projectionLive=state.sky=true;
        std::memcpy(state.inverseView,m.rows[3],sizeof state.inverseView);
        std::copy_n(m.light.direction,3,state.lightDirection);
        std::copy_n(m.light.direct,3,state.direct);
        std::copy_n(m.light.ambient,3,state.ambient);
    }
    const auto environment=NorthlightMenu::environment(scene.c_str(),state.ambient,state.direct);
    state.dayFraction=environment.celestial.dayFraction;
    menulighting::Mesh mesh;
    if(s.staticShadows||(s.gi.on&&s.gi.strength)||(s.weather&&environment.weather.blend>0)){
        std::lock_guard<std::mutex> g(m.geometry.lock);
        mesh=m.geometry.update(scene,generation,GetTickCount64());
    }
    const auto& key=mesh?mesh->shelterKey:scene;
    if(key.size()>=sizeof state.map)return false;
    std::memcpy(state.map,key.c_str(),key.size()+1);
    // Keep serial zero. The menu may use light-history shaders, never the world's temporal slots.
    auto* f=hostOpen(dev,cb,pass,true);
    if(!f)return false;
    HostRowScope rowScope(cb);
    hostDepthBarrier(dev,cb,f->world,true);
    unsigned drawn=0;
    if(world.sampledColor&&(world.colorFormat==VK_FORMAT_B8G8R8A8_UNORM||world.colorFormat==VK_FORMAT_R8G8B8A8_UNORM))
        drawn=menulighting::draw(dev,cb,*f,s,mesh,state,environment,authored,NorthlightMenu::wantsSkyPalette(scene));
    drawMenuWeatherFrame(dev,cb,*f,s,mesh,generation);
    hostDepthBarrier(dev,cb,f->world,false);
    if(drawn){
        using namespace menulighting;
        record(cb,fmt("NORTHLIGHT_MENU_LIGHTING_PASS effects=%u",drawn));
        std::lock_guard<std::mutex> g(m.lock);
        if(m.generation==generation&&(drawn&~m.lightingLogged)){
            m.lightingLogged|=drawn;
            logf("MENULIGHTING active scene=%s sky=%d shadows=%d gi=%d ao=%d fog=%d bloom=%d",scene.c_str(),
                 !!(drawn&Sky),!!(drawn&Shadow),!!(drawn&Bounce),!!(drawn&Contact),!!(drawn&Fog),!!(drawn&Bloom));
        }
    }
    return true;
}
