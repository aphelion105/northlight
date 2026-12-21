// Menu precipitation and backdrop snow lens (plan slice 4, step 9). Included after lens_weather.inl.
// Runs on proven backdrop frames (both inline glue passes via menuBackdropGluePass and the GPU fixture's pass),
// gated on ScreenWeather, Weather and Effects.

HostTexture hostMenuSnowArt(Device* dev,VkCommandBuffer cb){
    auto& state=dev->host.menuSnowArt;
    {
        std::lock_guard<std::mutex> g(hostLock);
        if(!state.tried){
            using namespace NorthlightWeatherArt;
            std::vector<const uint8_t*> levels;
            const uint8_t* ptr=kSnowTexels;
            uint32_t w=kSnowWidth,h=kSnowHeight;
            for(;;){
                levels.push_back(ptr);
                if(w==1&&h==1)break;
                ptr+=size_t(w)*h;w=std::max(1u,w/2);h=std::max(1u,h/2);
            }
            if(hostCreateImmutable(dev,state,levels.data(),uint32_t(levels.size()),kSnowWidth,kSnowHeight,1,VK_FORMAT_R8_UNORM,1,false)){
                VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
                sc.minFilter=sc.magFilter=VK_FILTER_LINEAR;
                sc.mipmapMode=levels.size()>1?VK_SAMPLER_MIPMAP_MODE_LINEAR:VK_SAMPLER_MIPMAP_MODE_NEAREST;
                sc.addressModeU=sc.addressModeV=sc.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                sc.maxLod=float(levels.size()-1);
                if(dev->CreateSampler(dev->handle,&sc,nullptr,&state.wrap)!=VK_SUCCESS)state.wrap=VK_NULL_HANDLE;
            }
        }
    }
    return hostImmutableTexture(dev,cb,state,nlvk::Family::ScreenWeather,"menu snow art upload");
}

HostTexture hostMenuRoofArt(Device* dev,VkCommandBuffer cb){
    auto& state=dev->host.menuRoofArt;
    {
        std::lock_guard<std::mutex> g(hostLock);
        if(!state.tried){
            static constexpr uint8_t neutral=255;
            hostCreateImmutableR8(dev,state,&neutral,1,1,1,false);
        }
    }
    return hostImmutableTexture(dev,cb,state,nlvk::Family::ScreenWeather,"menu roof art upload");
}

HostTexture hostMenuZeroMask(Device* dev,VkCommandBuffer cb){
    auto& state=dev->host.menuZeroMask;
    {
        std::lock_guard<std::mutex> g(hostLock);
        if(!state.tried){
            static constexpr uint8_t zero[4]={0,0,0,0};
            const uint8_t* level=zero;
            hostCreateImmutable(dev,state,&level,1,1,1,1,VK_FORMAT_R8G8B8A8_UNORM,4,false);
        }
    }
    return hostImmutableTexture(dev,cb,state,nlvk::Family::ScreenWeather,"menu zero mask upload");
}

bool drawMenuWeatherFrame(Device* dev,VkCommandBuffer cb,HostFrame& f,const nlvk::AoSettings& s,bool depthBarrierOwned){
    using NorthlightWeather::Kind;
    if(!screenWeatherFamilyOn()||!s.weather||s.debug||!s.live)return false;
    auto& m=dev->weatherLens.menu;
    const unsigned long long frameNow=worldFrame();
    if(m.drawnFrame.exchange(frameNow,std::memory_order_relaxed)==frameNow)return false;
    std::string scene;
    NorthlightWeather::State climate;
    float camRows[NorthlightEffectRegisters::TargetSize+1][4]{};
    NorthlightMenuBackdrop::Light light{};
    bool forcedExposed=false;
    {
        std::lock_guard<std::mutex> lk(m.lock);
        if(!m.proven.load(std::memory_order_relaxed))return false;
        scene=m.scene;climate=m.climate;light=m.light;
        std::memcpy(camRows,m.rows,sizeof camRows);
    }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* overrideClimate=std::getenv("NORTHLIGHT_TEST_MENU_CLIMATE")){
        if(!_stricmp(overrideClimate,"rain")){climate.kind=Kind::Rain;climate.intensity=1.f;climate.blend=1.f;}
        else if(!_stricmp(overrideClimate,"snow")){climate.kind=Kind::Snow;climate.intensity=1.f;climate.blend=1.f;}
    }
    if(std::getenv("NORTHLIGHT_TEST_MENU_BACKDROP")||std::getenv("NORTHLIGHT_TEST_BACKDROP_HASH"))forcedExposed=true;
#endif
    if(climate.blend<=0.f||(climate.kind!=Kind::Rain&&climate.kind!=Kind::Snow))return false;
    const bool snow=climate.kind==Kind::Snow;
    bool exposed=forcedExposed;
    if(!exposed){
        menugeom::finish(dev);
        menugeom::poll(dev,scene);
        const auto bvh=menugeom::sceneFor(dev,scene);
        if(!bvh){
            std::lock_guard<std::mutex> lk(m.lock);
            if(!(m.weatherSkipLogged&2)){
                m.weatherSkipLogged|=2;
                logf("MENUWEATHER skipping precipitation on %s: no backdrop geometry BVH yet (counts as sheltered)",scene.c_str());
            }
            return false;
        }
        const float eye[3]={camRows[6][0],camRows[6][1],camRows[6][2]};
        const ULONGLONG now=GetTickCount64();
        std::lock_guard<std::mutex> lk(m.lock);
        if(!m.shelter)m.shelter=std::make_unique<NorthlightWeatherShelter::Worker>();
        exposed=m.shelter->sample(bvh,{eye[0],eye[1],eye[2]},scene.c_str(),now);
        if(!exposed){
            if(!(m.weatherSkipLogged&4)){
                m.weatherSkipLogged|=4;
                logf("MENUWEATHER skipping precipitation on %s: camera sheltered",scene.c_str());
            }
            return false;
        }
    }
    const HostTexture snowArt=hostMenuSnowArt(dev,cb);
    const HostTexture roofArt=hostMenuRoofArt(dev,cb);
    const HostTexture zeroMask=hostMenuZeroMask(dev,cb);
    if((snow&&!snowArt.view)||!roofArt.view||!zeroMask.view)return false;

    static const ULONGLONG epoch=GetTickCount64();
    float seconds=float(double(GetTickCount64()-epoch)*.001);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(std::getenv("NORTHLIGHT_TEST_MENU_BACKDROP")||std::getenv("NORTHLIGHT_TEST_BACKDROP_HASH"))seconds=4.5f;
#endif
    const float particleSize=snow?s.snowFlakeSize:s.rainDropSize;
    float c[16][4]{};
    std::copy_n(camRows[0],4,c[0]);
    std::copy_n(camRows[1],3,c[1]);c[1][3]=seconds;
    c[2][0]=camRows[1][3];c[2][1]=camRows[2][0];
    c[3][0]=climate.blend*(.35f+.65f*climate.intensity);c[3][1]=float(snow);c[3][2]=particleSize-1.f;
    std::memcpy(c[4],camRows[3],64);
    std::copy_n(light.ambient,3,c[8]);
    std::copy_n(light.direct,3,c[9]);
    // c[12] (RoofMap) stays 0 (no roof map on menus).

    const auto shader=snow?(s.menuWeatherPerformance?nlvk::menuSnowPerformance():nlvk::menuSnowQuality())
                          :(s.menuWeatherPerformance?nlvk::menuRainPerformance():nlvk::menuRainQuality());
    if(depthBarrierOwned)hostDepthBarrier(dev,cb,f.world,true);
    HostPass p;
    p.name=snow?"menu snow precipitation":"menu rain precipitation";
    p.code=shader.code;p.bytes=shader.bytes;
    p.rows=c;p.rowCount=13;
    p.textures[nlvk::menuWeather::FinalDepth]={f.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    if(snowArt.view)p.textures[nlvk::menuWeather::SnowMaterial]=snowArt;
    p.textures[nlvk::menuWeather::WeatherRoof]=roofArt;
    p.blend=hostBlendPremultiplied();
    const bool drawn=hostDraw(dev,cb,f,p,nlvk::Family::ScreenWeather);
    if(depthBarrierOwned)hostDepthBarrier(dev,cb,f.world,false);
    if(drawn){
        record(cb,snow?"NORTHLIGHT_MENU_SNOW_PASS":"NORTHLIGHT_MENU_RAIN_PASS");
        std::lock_guard<std::mutex> lk(m.lock);
        if(m.weatherLoggedScene!=scene){
            m.weatherLoggedScene=scene;
            logf("MENUWEATHER active scene=%s kind=%s variant=%s size=%.2f",scene.c_str(),
                 NorthlightWeather::kindName(climate.kind),s.menuWeatherPerformance?"performance":"quality",particleSize);
        }
    }
    // Backdrop snow (or rain) lens with heat 0, using a zero mask so nothing is masked out.
    if((snow&&(s.snowLens||s.snowFrost))||(!snow&&s.rainLens)){
        nlvk::FrameState menuState;   // camera=false -> heat 0 and no world-cache shelter query
        HostTarget maskTarget;maskTarget.view=zeroMask.view;
        if(drawWeatherLens(dev,cb,f,menuState,s,climate.kind,climate.intensity,maskTarget))
            record(cb,snow?"NORTHLIGHT_MENU_SNOW_LENS_PASS":"NORTHLIGHT_MENU_RAIN_LENS_PASS");
    }
    return drawn;
}

void drawMenuWeatherPass(Device* dev,VkCommandBuffer cb,const OpenPass& pass){
    nlvk::AoSettings s;
    {std::lock_guard<std::mutex> g(aoLock);s=aoSettings;}
    if(!screenWeatherFamilyOn()||!s.weather||s.debug||!s.live)return;
    HostFrame* f=hostOpen(dev,cb,pass);
    if(!f){
        auto& m=dev->weatherLens.menu;
        std::lock_guard<std::mutex> lk(m.lock);
        if(!(m.weatherSkipLogged&1)){
            m.weatherSkipLogged|=1;
            logf("MENUWEATHER skipping precipitation: hostWorld failed on backdrop pass rp=%llx fb=%llx",hid(pass.rp),hid(pass.fb));
        }
        return;
    }
    drawMenuWeatherFrame(dev,cb,*f,s,true);
}
