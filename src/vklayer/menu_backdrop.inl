// Menu backdrop recognition (plan slice 4, step 8): is this glue frame (character select, login) a menu backdrop, and which
// scene, camera and lighting does it have? Mirrors D3D11's proof (d3d11_addon.cpp, the frame.backdropModel and
// frame.backdropProof blocks). Included before passBegun. Lighting and precipitation
// share the proof but have independent settings.
//
// Draw time (direct draws, glue frames only): a draw at the full viewport of its framebuffer
//  - of the Model class and with a camera projection in its row block is the backdrop's model draw: it gives the camera
//    and the colour and depth targets; the same draw's vertex rows c0..c30 give the lighting when they pass
//    NorthlightMenuBackdrop::lighting (the layer has no separate actor class: the lighting proof itself picks the draw);
//  - that samples an image tagged Backdrop (weather_textures.inl) gives the scene key.
// Frame end (updateFrameState, once per world pass): a glue frame (WorldRead::Scene) with all three, the scene draw on the
// model draw's targets, is a proven backdrop. The textured draw carries no projection, so the camera never comes from it.

// The viewport, framebuffer and command buffer of this thread's recording, as the draw hooks see them.
thread_local struct MenuTrack {VkCommandBuffer cb=VK_NULL_HANDLE;VkFramebuffer fb=VK_NULL_HANDLE;VkViewport viewport{};bool hasViewport=false;} menuTrack;

void menuBackdropPass(VkCommandBuffer cb,VkFramebuffer fb){
    if(!menuBackdropWanted.load(std::memory_order_relaxed))return;
    if(menuTrack.cb!=cb)menuTrack={cb,fb,{},false};
    else menuTrack.fb=fb;
}
void menuBackdropBegin(VkCommandBuffer cb,const VkCommandBufferBeginInfo* info){
    if(!menuBackdropWanted.load(std::memory_order_relaxed))return;
    // A secondary continues the render pass of its inheritance info; a primary gets its framebuffer at CmdBeginRenderPass.
    const bool inherits=(info->flags&VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT)&&info->pInheritanceInfo;
    menuTrack={cb,inherits?info->pInheritanceInfo->framebuffer:VK_NULL_HANDLE,{},false};
}
void menuBackdropViewport(VkCommandBuffer cb,const VkViewport& viewport){
    if(!menuBackdropWanted.load(std::memory_order_relaxed))return;
    if(menuTrack.cb!=cb)menuTrack={cb,VK_NULL_HANDLE,{},false};
    menuTrack.viewport=viewport;menuTrack.hasViewport=true;
}

namespace {
// The model draw's rows: the projection at row 19 (c2) and the lighting from vertex c0..c30 (rows 17..47), read like the live
// projection (updateLiveProjection): set 3 binding 0 holds the per-draw record (the block's start at +152), binding 1 the rows.
// objectLock held.
struct MenuRows {bool camera=false,lit=false;nlvk::Projection projection;NorthlightMenuBackdrop::Light light{};};
MenuRows menuDrawRows(Device* dev,VkDescriptorSet set3,uint32_t firstInstance){
    MenuRows out;
    const auto set=dev->sets.find(set3);
    if(!set3||set==dev->sets.end())return out;
    const SetBinding *records=nullptr,*rows=nullptr;
    for(const auto& b:set->second){if(b.binding==0)records=&b;if(b.binding==1)rows=&b;}
    if(!records||!rows)return out;
    const unsigned char* record=bufferBytes(dev,records->buffer,records->offset+VkDeviceSize(firstInstance)*160+152,4);
    if(!record)return out;
    uint32_t block;std::memcpy(&block,record,4);
    float native[31][4];
    const unsigned char* bytes=bufferBytes(dev,rows->buffer,rows->offset+(VkDeviceSize(block)+17)*16,sizeof native);
    if(!bytes)return out;
    std::memcpy(native,bytes,sizeof native);
    out.camera=nlvk::projectionAt(&native[ProjectionRow-17][0],out.projection);
    out.lit=out.camera&&NorthlightMenuBackdrop::lighting(native,out.light);
    return out;
}
}

// Direct draws (CmdDraw, CmdDrawIndexed). Indirect draws are not looked at.
void menuBackdropDraw(Device* dev,VkCommandBuffer cb,nlvk::DrawClass cls,uint32_t firstInstance){
    if(!menuBackdropWanted.load(std::memory_order_relaxed))return;
    auto& m=dev->weatherLens.menu;
    if(!m.glue.load(std::memory_order_relaxed)||menuTrack.cb!=cb||!menuTrack.fb||!menuTrack.hasViewport)return;
    const auto& b=blobshadow::bind(dev,cb);
    // The bound is per present, so it holds when no frame verdict comes (updateFrameState also resets it).
    if(const auto frame=worldFrame();m.drawFrame.exchange(frame,std::memory_order_relaxed)!=frame)m.draws.store(0,std::memory_order_relaxed);
    if(b.cb!=cb||m.draws.fetch_add(1,std::memory_order_relaxed)>=96)return;
    const VkViewport v=menuTrack.viewport;
    VkImage color=VK_NULL_HANDLE,depth=VK_NULL_HANDLE;
    uint32_t width=0,height=0;
    MenuRows rows;
    MenuBackdropFrame::Hit backdrop{};
    MenuBackdropFrame::Seen seen[8]{};unsigned seenCount=0;
    {
        std::lock_guard<std::mutex> g(objectLock);
        const auto fb=dev->framebuffers.find(menuTrack.fb);
        if(fb==dev->framebuffers.end())return;
        width=fb->second.width;height=fb->second.height;
        for(const VkImageView view:fb->second.views){
            const auto info=dev->views.find(view);
            if(info==dev->views.end())continue;
            if(!color&&(info->second.aspect&VK_IMAGE_ASPECT_COLOR_BIT))color=info->second.image;
            else if(!depth&&(info->second.aspect&VK_IMAGE_ASPECT_DEPTH_BIT))depth=info->second.image;
        }
        // The backdrop fills the target: viewport 0,0,W,H and depth 0..1. The client's viewports carry the D3D9 half-pixel offset
        // (0.4921875 on both axes, as captured), so the origin may be off by up to half a pixel; a flipped viewport starts at the
        // bottom edge.
        const bool full=color&&depth&&v.maxDepth==1.f&&nlvk::sceneViewport(v,width,height);
        if(!full)return;
        if(cls==nlvk::DrawClass::Model)rows=menuDrawRows(dev,b.sets[3],firstInstance);
        auto& t=dev->weatherLens.textures;
        auto& placed=dev->blobShadow.placed;
        const auto sampled=[&](VkImage image){
            const auto found=t.images.find(image);
            if(found==t.images.end())return false;
            const auto& w=found->second;
            // Only a unique scene is evidence. Copy the static catalogue
            // pointer and mood under objectLock before uploads can reuse w.
            if(w.tag==nlvk::weathertex::Tag::Backdrop&&w.scene){
                backdrop={color,depth,w.scene,w.mood};return true;
            }
            if(w.hash&&seenCount<8){
                bool known=false;
                for(unsigned i=0;i<seenCount;++i)known=known||seen[i].hash==w.hash;
                if(!known)seen[seenCount++]={w.hash,w.code,w.width,w.height};
            }
            return false;
        };
        unsigned index=0;
        if(!boundSetHit(placed,b.sets,b.pushed,sampled,index))recordHit(dev,placed,b.sets,firstInstance,sampled);
    }
    std::lock_guard<std::mutex> g(m.lock);
    auto& f=m.frame;
    if(rows.camera&&(!f.camera||f.color!=color||f.depth!=depth)){
        f.color=color;f.depth=depth;f.width=width;f.height=height;f.projection=rows.projection;f.camera=true;f.lit=false;
    }
    if(rows.lit&&f.camera&&f.color==color&&f.depth==depth){f.light=rows.light;f.lit=true;}
    if(backdrop.scene&&f.hitCount<4)f.hits[f.hitCount++]=backdrop;
    for(unsigned i=0;i<seenCount&&f.seenCount<8;++i){
        bool known=false;
        for(unsigned k=0;k<f.seenCount;++k)known=known||f.seen[k].hash==seen[i].hash;
        if(!known)f.seen[f.seenCount++]=seen[i];
    }
}

// When a backdrop scene starts, changes or ends, D3D11's setBackdrop and setBackdropScene reset the lens, sand and motion.
void menuBackdropReset(Device* dev){
    auto& l=dev->weatherLens;
    std::lock_guard<std::mutex> g(l.lock);
    l.drops={};l.sand={};l.motion={};
}

// Once per world pass (or inline glue pass via menuBackdropGluePass), with what readWorld reported: judges the glue frame.
void menuBackdropFrame(Device* dev,nlvk::WorldRead read){
    auto& m=dev->weatherLens.menu;
    if(read==nlvk::WorldRead::Ok)m.lastWorldPresent.store(presents.load(std::memory_order_relaxed),std::memory_order_relaxed);
    bool glue=read==nlvk::WorldRead::Scene;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    const char* forcedScene=std::getenv("NORTHLIGHT_TEST_MENU_BACKDROP");
    glue=glue||(read==nlvk::WorldRead::NoClient&&(std::getenv("NORTHLIGHT_TEST_BACKDROP_HASH")||forcedScene));
#endif
    const bool wanted=menuBackdropWanted.load(std::memory_order_relaxed);
    m.glue.store(glue,std::memory_order_relaxed);
    m.draws.store(0,std::memory_order_relaxed);
    bool reset=false;
    uint64_t changed=0;
    {
        std::lock_guard<std::mutex> g(m.lock);
        const bool wasProven=m.proven.load(std::memory_order_relaxed);
        const MenuBackdropFrame f=m.frame;
        m.color=f.color;m.depth=f.depth;
        m.frame=MenuBackdropFrame{};
        if(!glue||!wanted){   // a world frame, or the family is off: no backdrop
            reset=m.proven.exchange(false)||!m.scene.empty();
            m.scene.clear();m.climate={};m.reasonsLogged=0;m.weatherLoggedScene.clear();m.weatherSkipLogged=0;
        }else{
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
            if(forcedScene&&*forcedScene){
                const std::string key=std::string("Menu:")+forcedScene;
                m.proven.store(true,std::memory_order_relaxed);
                m.projection={1.f,16.f/9.f,.2f,2500.f};
                m.light={{0.f,0.f,1.f},{.8f,.8f,.8f},{.4f,.4f,.4f}};
                const uint32_t w=f.width?f.width:320u,h=f.height?f.height:180u;
                NorthlightEffectRegisters::cameraRows({w,h,m.projection.px,m.projection.py,m.projection.nearZ,m.projection.farZ,0.f,1.f,1.f},
                                                      NorthlightMenuBackdrop::viewRows(),m.rows);
                if(key!=m.scene){
                    m.scene=key;m.mood=unsigned(NorthlightMenu::Mood::Day);m.climate=NorthlightMenu::backdropWeather(key);
                    m.reasonsLogged=0;m.weatherLoggedScene.clear();m.weatherSkipLogged=0;reset=true;
                    logf("MENUBACKDROP proven scene=%s mood=day climate=%s target=%ux%u (fixture)",
                         key.c_str(),NorthlightWeather::kindName(m.climate.kind),w,h);
                }
            }else
#endif
            {
            const MenuBackdropFrame::Hit* hit=nullptr;
            for(unsigned i=0;i<f.hitCount&&!hit;++i)if(f.camera&&f.hits[i].color==f.color&&f.hits[i].depth==f.depth)hit=&f.hits[i];
            const unsigned why=!f.camera?1:!f.lit?2:!hit?3:0;
            if(!why){
                const std::string key=std::string("Menu:")+hit->scene;
                m.proven.store(true,std::memory_order_relaxed);
                m.projection=f.projection;m.light=f.light;
                NorthlightEffectRegisters::cameraRows({f.width,f.height,f.projection.px,f.projection.py,f.projection.nearZ,f.projection.farZ,0.f,1.f,1.f},
                                                      NorthlightMenuBackdrop::viewRows(),m.rows);
                if(key!=m.scene){
                    static const char* const moods[]={"unknown","day","night","snow"};
                    m.scene=key;m.mood=hit->mood;m.climate=NorthlightMenu::backdropWeather(key);m.reasonsLogged=0;
                    m.weatherLoggedScene.clear();m.weatherSkipLogged=0;
                    reset=true;
                    logf("MENUBACKDROP proven scene=%s mood=%s climate=%s target=%ux%u projection px=%.4f py=%.4f near=%.3f far=%.1f "
                         "light=(%.3f %.3f %.3f) direct=(%.3f %.3f %.3f) ambient=(%.3f %.3f %.3f)",
                         key.c_str(),moods[std::min(hit->mood,3u)],NorthlightWeather::kindName(m.climate.kind),f.width,f.height,
                         f.projection.px,f.projection.py,f.projection.nearZ,f.projection.farZ,f.light.direction[0],f.light.direction[1],
                         f.light.direction[2],f.light.direct[0],f.light.direct[1],f.light.direct[2],f.light.ambient[0],f.light.ambient[1],
                         f.light.ambient[2]);
                }
            }else{
                m.proven.store(false,std::memory_order_relaxed);
                static const char* const reasons[]={"",
                    "no full-viewport model draw with a camera projection in its rows",
                    "no lighting proof in the model draw's vertex rows (c10..c12)",
                    "no full-viewport draw sampling a backdrop image on the model draw's targets"};
                if(!(m.reasonsLogged&(1u<<why))&&worldFrame()>=m.nextLog){
                    m.reasonsLogged|=1u<<why;m.nextLog=worldFrame()+600;
                    logf("MENUBACKDROP not a backdrop: %s (read=%s model=%d lit=%d scene draws=%u sampled images=%u)",reasons[why],
                         nlvk::worldReadName(read),f.camera?1:0,f.lit?1:0,f.hitCount,f.seenCount);
                }
                // None of the full-viewport draws sampled a catalogue image: say what they did sample, once, so a client whose
                // uploads hash differently from D3D11's can be told apart from a frame that has no backdrop.
                if(!f.hitCount&&!m.identityLogged&&f.seenCount){
                    m.identityLogged=true;
                    for(unsigned i=0;i<f.seenCount;++i)
                        logf("MENUBACKDROP sampled image hash=%016llx format=%u %ux%u (identity code, picked mip)",(unsigned long long)f.seen[i].hash,
                             f.seen[i].code,f.seen[i].width,f.seen[i].height);
                }
            }
            }
        }
        // A dry backdrop, a missing proof or a world frame can skip weather entirely.
        if(reset||wasProven!=m.proven.load(std::memory_order_relaxed)){
            changed=++m.generation;
            m.lightingLogged=0;
        }
    }
    if(changed){
        {
            std::lock_guard<std::mutex> lk(m.geometry.lock);
            m.geometry.beginScene(changed);
        }
        std::lock_guard<std::mutex> guard(hostLock);
        m.casterMesh.reset();m.casters.reset();
    }
    if(reset)menuBackdropReset(dev);
}

// Re-arm glue-frame tracking if the client returned from in-world to character select (no world pass ran).
void menuBackdropPresent(Device* dev,unsigned long long frame){
    if(!menuBackdropWanted.load(std::memory_order_relaxed))return;
    auto& m=dev->weatherLens.menu;
    if(!m.glue.load(std::memory_order_relaxed)&&m.lastWorldPresent.load(std::memory_order_relaxed)+1<frame)
        m.glue.store(true,std::memory_order_relaxed);
}

// Per-glue-frame hook from passEnded when an inline pass is not a learned world pass: judges the backdrop and runs
// menu lighting and weather immediately before the interface pass.
void menuBackdropGluePass(Device* dev,VkCommandBuffer cb,const OpenPass& pass){
    if(!menuBackdropWanted.load(std::memory_order_relaxed)||markerMode!=3||pass.executes)return;
    auto& m=dev->weatherLens.menu;
    const unsigned long long frameNow=worldFrame();
    if(!m.glue.load(std::memory_order_relaxed)||m.glueVerdictFrame.load(std::memory_order_relaxed)==frameNow)return;
    VkImage color=VK_NULL_HANDLE,depth=VK_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> g(objectLock);
        const auto fb=dev->framebuffers.find(pass.fb);
        if(fb==dev->framebuffers.end())return;
        for(const VkImageView view:fb->second.views){
            const auto info=dev->views.find(view);
            if(info==dev->views.end())continue;
            if(!color&&(info->second.aspect&VK_IMAGE_ASPECT_COLOR_BIT))color=info->second.image;
            else if(!depth&&(info->second.aspect&VK_IMAGE_ASPECT_DEPTH_BIT))depth=info->second.image;
        }
    }
    if(!color||!depth)return;
    bool matches=false;
    {
        std::lock_guard<std::mutex> g(m.lock);
        const auto& f=m.frame;
        matches=(f.camera&&f.color==color&&f.depth==depth);
        for(unsigned i=0;i<f.hitCount&&!matches;++i)matches=(f.hits[i].color==color&&f.hits[i].depth==depth);
        if(!matches&&!f.camera&&!f.hitCount&&f.seenCount)matches=true;
    }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    const char* forced=std::getenv("NORTHLIGHT_TEST_MENU_BACKDROP");
    matches=matches||(forced&&*forced);
#endif
    if(!matches)return;
    nlvk::FrameState tmp;
    nlvk::WorldRead r=nlvk::readWorld(tmp,nullptr,false);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(forced&&*forced&&r==nlvk::WorldRead::NoClient)r=nlvk::WorldRead::Scene;
#endif
    if(r!=nlvk::WorldRead::Scene)return;
    m.glueVerdictFrame.store(frameNow,std::memory_order_relaxed);
    menuBackdropFrame(dev,r);
    if(!m.proven.load(std::memory_order_relaxed))return;
    // The UI pass that follows may rely on what the client bound before.
    RestoreState restoreState{dev,cb,{}};
    if(replayEnabled){
        std::lock_guard<std::mutex> g(replayLock);
        if(const char* lost=primaryStateOps(dev,cb,restoreState.ops)){
            std::lock_guard<std::mutex> lk(m.lock);
            if(!(m.weatherSkipLogged&8)){
                m.weatherSkipLogged|=8;
                logf("MENUBACKDROP skipping effects: the primary's state is unknown (%s)",lost);
            }
            return;
        }
    }
    nlvk::AoSettings s;
    {std::lock_guard<std::mutex> g(aoLock);s=aoSettings;}
    drawMenuBackdropPass(dev,cb,pass,s);
}
