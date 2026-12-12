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

bool drawWeatherLens(Device* dev,VkCommandBuffer cb,HostFrame& f,const nlvk::FrameState& state,
                  const nlvk::AoSettings& settings,NorthlightWeather::Kind kind,float intensity,const HostTarget& mask){
    using NorthlightWeather::Kind;
    const bool snowy=kind==Kind::Snow,sandy=kind==Kind::Sand;
    const float aspect=float(f.world.key.w)/f.world.key.h;
    const float exposure=.35f+.65f*intensity;
    const double now=GetTickCount64()*.001;
    auto& weather=dev->weatherLens;
    std::lock_guard<std::mutex> guard(weather.lock);
    nlvk::LensEnvironment environment;
    if(state.camera){
        if(!weather.worldTried){
            weather.worldTried=true;
            const auto cache=std::filesystem::path(layerDir).parent_path()/"world-cache";
            try{weather.world=std::make_unique<nlvk::LensWeatherWorld>(NorthlightFiles::pathUtf8(cache));}
            catch(const std::system_error&){logf("WEATHERLENS could not start the environment worker");}
        }
        if(weather.world)environment=weather.world->update(state.map,state.position,uint64_t(now*1000.));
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
        NorthlightSurfaceFrame view{};
        view.c[1][0]=state.projection.px;view.c[1][1]=state.projection.py;view.c[1][2]=1;
        std::memcpy(view.c[4],state.inverseView,sizeof state.inverseView);
        weather.motion.update(view,unsigned(kind),settings.weatherWindDirection,settings.weatherWindStrength,settings.weatherCameraMotion,now,intensity);
    }
    const bool channels=snowy||settings.rainRivulets;
    if(sandy)sand.advance(now,intensity,aspect,settings.sandLensSize,weather.motion.flow);
    else{
        const float heat=snowy?environment.heat:0;
        if(heat>0&&!weather.heatLogged){logf("SNOWLENS fire heat=%.3f map=%s",heat,state.map);weather.heatLogged=true;}
        lens.advance(now,intensity,snowy,heat,aspect,snowy?settings.snowLensSize:settings.rainLensSize,channels,weather.motion.flow);
    }
    const HostTarget* scene=nullptr;
    auto sampleScene=[&]{
        if(sandy)return true;
        if(!scene)scene=hostSceneCopy(dev,cb,f);
        return scene!=nullptr;
    };
    float rows[NorthlightEffectRegisters::Rows][4]{};
    rows[0][1]=1.f/f.world.key.h;rows[10][0]=sandy?2.f:0.f;
    rows[10][1]=exposure*(sandy?settings.sandLensStrength:snowy?settings.snowLensStrength:settings.rainLensStrength);
    rows[10][2]=aspect;rows[10][3]=intensity;
    HostPass p;
    p.rows=rows;p.textures[4]={mask.view};p.blend=hostBlendAlpha();
    // Sand has no scene sample. Its fullscreen program also supports frost,
    // so keep the unused scene descriptor valid without a colour copy.
    p.textures[0]={mask.view,true};
    auto coating=[&](float frost){
        if(!sampleScene())return false;
        HostPass film=p;if(scene)film.textures[0]={scene->view,true};
        film.name=sandy?"sand veil":"frost coating";
        film.code=lens_deposit_frag_spv;film.bytes=sizeof lens_deposit_frag_spv;
        film.vertexCode=nullptr;film.vertexCount=3;film.weatherArt=true;film.rowCount=12;
        rows[11][0]=frost;rows[11][1]=sandy?rows[10][1]:0.f;
        rows[11][2]=sand.driftX;rows[11][3]=sand.driftY;
        return hostDraw(dev,cb,f,film);
    };
    bool drawn=sandy&&coating(0);
    p.name=sandy?"sand grains":snowy?"snow lens":"rain lens";
    p.code=sandy?lens_grit_frag_spv:lens_rain_frag_spv;
    p.bytes=sandy?sizeof lens_grit_frag_spv:sizeof lens_rain_frag_spv;p.weatherArt=sandy;
    p.vertexCode=WeatherLens_vert_spv;p.vertexBytes=sizeof WeatherLens_vert_spv;
    unsigned row=11;
    bool ok=true;
    auto flush=[&]{
        p.rowCount=row;p.vertexCount=(row-11)*2;
        if(ok&&p.vertexCount){
            ok=sampleScene();
            if(ok){
                if(scene)p.textures[0]={scene->view,true};
                ok=hostDraw(dev,cb,f,p);drawn|=ok;
            }
        }
        row=11;
    };
    auto append=[&](float x,float y,float radius,float tail,float bend,float ice,float opacity,float seed,float detail,float angle){
        if(!ok||opacity<=0)return;
        if(row+3>NorthlightEffectRegisters::Rows)flush();
        if(!ok)return;
        rows[row][0]=x;rows[row][1]=y;
        float* flow=rows[row+1];flow[0]=radius;flow[1]=tail;flow[2]=bend;flow[3]=ice;
        float* shape=rows[row+2];shape[0]=opacity;shape[1]=seed;shape[2]=detail;shape[3]=angle;row+=3;
    };
    if(sandy){
        for(unsigned i=0;i<sand.count;++i){
            const auto& g=sand.specks[i];append(g.x,g.y,g.radius,0,0,0,g.opacity(),g.seed,0,0);
        }
    }else if(!snowy||(settings.snowLens&&settings.snowLensStrength>0)){
        lens.visibleParticles([&](const NorthlightWeatherLens::Drop& drop,float x,float y,float radius,float ice,float opacity){
            const float tail=channels?drop.tail():0;
            append(x,y,std::clamp(radius,.001f,.05f),tail,drop.bend(tail),ice,opacity,drop.seed,drop.lensShape(ice,radius),drop.angle());
        });
    }
    flush();
    const float frost=snowy&&settings.snowFrost?lens.frost*settings.snowFrostStrength*exposure:0.f;

    bool& logged=sandy?weather.sandLogged:snowy?weather.snowLogged:weather.rainLogged;
    if(drawn&&!logged){logf("%s active intensity=%.3f",sandy?"SANDLENS":snowy?"SNOWLENS":"RAINLENS",intensity);logged=true;}
    if(frost>0&&coating(frost)){
        if(!weather.frostLogged){logf("FROST active amount=%.3f",frost);weather.frostLogged=true;}
        drawn=true;
    }
    return drawn;
}
