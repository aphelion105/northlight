// Included after the effect host, inside the Vulkan layer namespace.
struct LensWeather {float rain=0,snow=0,sand=0;};

// Only replace the lens input. Fog and terrain keep their own recording proofs.
LensWeather lensWeather(LensWeather draws,const nlvk::FrameState& state,const nlvk::AoSettings& s,bool sampledColor){
    using namespace NorthlightX64World;
    using NorthlightWeather::Kind;
    if(s.debug||!state.camera||!s.weatherMemory||!(s.rainLens||s.snowLens||s.snowFrost||s.sandLens))return draws;
    const auto get=static_cast<bool(*)(uintptr_t,void*,size_t)>(NorthlightX64World::read);
    const auto climate=readWorldWeather(get,worldImage());
    if(!climate.valid)return draws;
    return {sampledColor&&climate.kind==Kind::Rain?climate.intensity:0.f,
            sampledColor&&climate.kind==Kind::Snow?climate.intensity:0.f,
            climate.kind==Kind::Sand?climate.intensity:0.f};
}

void ensureLensWorld(LensWeatherState& weather){
    if(!weather.worldTried){
        weather.worldTried=true;
        const auto cache=std::filesystem::path(layerDir).parent_path()/"world-cache";
        try{weather.world=std::make_unique<nlvk::LensWeatherWorld>(NorthlightFiles::pathUtf8(cache));}
        catch(const std::system_error&){logf("WEATHERLENS could not start the environment worker");}
    }
}

bool drawWeatherLens(Device* dev,VkCommandBuffer cb,HostFrame& f,const nlvk::FrameState& state,
                  const nlvk::AoSettings& settings,NorthlightWeather::Kind kind,float intensity,const HostTarget& mask){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::ScreenWeather);
    using NorthlightWeather::Kind;
    const bool snowy=kind==Kind::Snow,sandy=kind==Kind::Sand;
    const float aspect=float(f.world.key.w)/f.world.key.h;
    const float exposure=.35f+.65f*intensity;
    const double now=fixtureClockMs()*.001;
    auto& weather=dev->weatherLens;
    std::unique_lock<std::mutex> guard(weather.lock);
    nlvk::LensEnvironment environment;
    if(state.camera){
        ensureLensWorld(weather);
        if(weather.world){
            environment=weather.world->update(state.map,state.position,uint64_t(now*1000.));
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
            if(environment.exposure==nlvk::LensExposure::Checking&&getenv("NORTHLIGHT_TEST_FROST_WARMUP")){
                for(unsigned waited=0;waited<500&&environment.exposure==nlvk::LensExposure::Checking;++waited){
                    Sleep(1);
                    environment=weather.world->update(state.map,state.position,uint64_t(now*1000.));
                }
            }
#endif
        }
        using nlvk::LensExposure;
        if(environment.exposure!=LensExposure::Checking&&weather.exposure!=environment.exposure){
            weather.exposure=environment.exposure;
            const char* status=weather.exposure==LensExposure::Outdoors?"outdoors":
                weather.exposure==LensExposure::Sheltered?"sheltered":"cache unavailable";
            logf("WEATHERLENS exposure=%s map=%s",status,state.map);
        }
        if(environment.exposure==LensExposure::Checking||environment.exposure==LensExposure::Sheltered)return false;
    }
    auto& lens=weather.drops;auto& sand=weather.sand;
    const auto& clock=sandy?sand.clock:lens.clock;
    if(clock.started&&now-clock.previous>NorthlightWeather::kHoldSeconds){
        if(sandy)sand={};else lens={};
        weather.motion={};
    }
    if(state.camera){
        const auto view=NorthlightWeatherMotion::camera(state.projection.px,state.projection.py,1,state.inverseView);
        weather.motion.update(view,unsigned(kind),settings.weatherWindDirection,settings.weatherWindStrength,settings.weatherCameraMotion,now,intensity);
    }else weather.motion={};
    const bool channels=snowy||settings.rainRivulets;
    if(sandy)sand.advance(now,intensity,aspect,settings.sandLensSize,weather.motion.flow);
    else{
        const float heat=snowy?environment.heat:0;
        if(heat>0&&!weather.heatLogged){logf("SNOWLENS fire heat=%.3f map=%s",heat,state.map);weather.heatLogged=true;}
        lens.advance(now,intensity,snowy,heat,aspect,snowy?settings.snowLensSize:settings.rainLensSize,channels,weather.motion.flow);
    }
    // Snapshot everything owned by the shared simulation before recording
    // commands for this frame. In particular no draw callback holds its lock.
    const float visibility=exposure*(sandy?settings.sandLensStrength:snowy?settings.snowLensStrength:settings.rainLensStrength);
    const float frost=snowy&&settings.snowFrost?lens.frost*settings.snowFrostStrength*exposure:0.f;
    const auto params=sandy?sand.parameters(visibility,intensity):
        NorthlightWeatherLens::Parameters::glass(visibility,aspect,intensity,frost);
    NorthlightWeatherLens::Batch batch;
    if(sandy)sand.particles(batch);
    else if(!snowy||(settings.snowLens&&settings.snowLensStrength>0))lens.particles(channels,batch);
    bool& logged=sandy?weather.sandLogged:snowy?weather.snowLogged:weather.rainLogged;
    const bool logLens=!logged,logFrost=frost>0&&!weather.frostLogged;
    guard.unlock();
    const HostTarget* scene=nullptr;
    auto sampleScene=[&]{
        if(sandy)return true;
        if(!scene)scene=hostSceneCopy(dev,cb,f,nlvk::Family::ScreenWeather);
        return scene!=nullptr;
    };
    float rows[NorthlightEffectRegisters::Rows][4]{};
    rows[0][1]=1.f/f.world.key.h;
    params.write(rows);
    HostPass p;
    p.rows=rows;p.textures[4]={mask.view};p.blend=hostBlendAlpha();
    // Sand has no scene sample. Its fullscreen program also supports frost,
    // so keep the unused scene descriptor valid without a colour copy.
    p.textures[0]={mask.view,true};
    auto coating=[&]{
        if(!sampleScene())return false;
        HostPass film=p;if(scene)film.textures[0]={scene->view,true};
        film.name=sandy?"sand veil":"frost coating";
        film.code=lens_deposit_frag_spv;film.bytes=sizeof lens_deposit_frag_spv;
        film.vertexCode=nullptr;film.vertexCount=3;film.weatherArt=true;film.rowCount=12;
        params.write(rows);
        return hostDraw(dev,cb,f,film,nlvk::Family::ScreenWeather);
    };
    bool drawn=sandy&&coating();
    p.name=sandy?"sand grains":snowy?"snow lens":"rain lens";
    p.code=sandy?lens_grit_frag_spv:lens_rain_frag_spv;
    p.bytes=sandy?sizeof lens_grit_frag_spv:sizeof lens_rain_frag_spv;p.weatherArt=true;
    p.vertexCode=WeatherLens_vert_spv;p.vertexBytes=sizeof WeatherLens_vert_spv;
    constexpr unsigned first=11,capacity=NorthlightWeatherLens::Batch::rowCapacity(NorthlightEffectRegisters::Rows-first);
    static_assert(capacity>0);
    if(batch.count&&sampleScene()){
        if(scene)p.textures[0]={scene->view,true};
        for(unsigned i=0;i<batch.count;i+=capacity){
            const auto count=std::min(batch.count-i,capacity);
            batch.writeRows(rows+first,i,count);
            p.rowCount=first+batch.rowCount(count);p.vertexCount=count*6;
            if(!hostDraw(dev,cb,f,p,nlvk::Family::ScreenWeather))break;
            drawn=true;
        }
    }
    if(drawn&&logLens){
        std::lock_guard<std::mutex> lock(weather.lock);
        if(!logged){logf("%s active intensity=%.3f",sandy?"SANDLENS":snowy?"SNOWLENS":"RAINLENS",intensity);logged=true;}
    }
    if(frost>0&&coating()){
        if(logFrost){
            std::lock_guard<std::mutex> lock(weather.lock);
            if(!weather.frostLogged){logf("FROST active amount=%.3f",frost);weather.frostLogged=true;}
        }
        drawn=true;
    }
    return drawn;
}
