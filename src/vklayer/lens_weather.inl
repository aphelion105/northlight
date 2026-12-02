// Included after the effect host, inside the Vulkan layer's namespace.
#include "lens_snow_frag.h"
#include "lens_frost_frag.h"
#include "lens_sand_frag.h"
#include "lens_sand_coating_frag.h"
#include "../generated/weather_texture_data.h"

void freeSnowSandLens(Device* dev) {
    auto& lens=dev->snowSandLens;
    for(auto* art:{&lens.snowArt,&lens.frostArt,&lens.sandArt})hostFreeImmutable(dev,*art);
}

HostTexture lensArt(Device* dev,VkCommandBuffer cb,HostImmutableTexture& art,const unsigned char* pixels,
                    uint32_t width,uint32_t height,bool wrap=false) {
    if(!art.tried&&!hostCreateImmutableR8(dev,art,pixels,width,height,1,wrap)){
        logf("WEATHERLENS material unavailable (%ux%u)",width,height);
        return {};
    }
    return hostImmutableTexture(dev,cb,art,"weather material upload");
}

bool drawSnowSandLens(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                      NorthlightWeather::Kind kind,float intensity,const nlvk::AoSettings& settings,
                      const HostTarget& mask,double now) {
    using namespace NorthlightWeatherArt;
    auto& weather=dev->snowSandLens;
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
    if(weather.previous>0&&now-weather.previous>NorthlightWeather::kHoldSeconds){
        weather.snow={};weather.sand={};weather.motion={};
    }
    weather.previous=now;
    const bool sand=kind==NorthlightWeather::Kind::Sand;
    const float size=sand?settings.sandLensSize:settings.snowLensSize;
    const float particleGain=sand?settings.sandLensStrength:(settings.snowLens?settings.snowLensStrength:0.f);
    const float frostGain=settings.snowFrost?settings.snowFrostStrength:0.f;
    const float aspect=float(frame.world.key.w)/frame.world.key.h;
    if(state.camera){
        NorthlightSurfaceFrame view{};
        view.c[1][0]=state.projection.px;view.c[1][1]=state.projection.py;view.c[1][2]=1.f;
        std::memcpy(view.c[4],state.inverseView,sizeof state.inverseView);
        weather.motion.update(view,unsigned(kind),settings.weatherWindDirection,settings.weatherWindStrength,
                              settings.weatherCameraMotion,now);
    }
    if(sand)weather.sand.advance(now,intensity,aspect,size,weather.motion.flow);
    else {
        if(environment.heat>0.f&&!weather.heatLogged){
            logf("SNOWLENS fire heat=%.3f map=%s",environment.heat,state.map);
            weather.heatLogged=true;
        }
        weather.snow.advance(now,intensity,true,environment.heat,aspect,size,true,weather.motion.flow);
    }

    const float visibility=.35f+.65f*intensity;
    const float frost=sand?0.f:weather.snow.frost*visibility*frostGain;
    float rows[NorthlightEffectRegisters::Rows][4]{};
    rows[10][1]=visibility*particleGain;rows[10][2]=aspect;rows[10][3]=intensity;
    rows[11][0]=frost;rows[11][1]=std::clamp(rows[10][1],0.f,1.f);
    HostPass pass;
    pass.rows=rows;pass.rowCount=12;pass.textures[5]={mask.view};pass.blend=hostBlendAlpha();
    auto drawFrost=[&]{
        if(frost<=0.f)return false;
        const auto texture=lensArt(dev,cb,weather.frostArt,kFrostTexels,kFrostWidth,kFrostHeight);
        if(!texture.view)return false;
        rows[11][0]=frost;  // After particle batches, c11 belongs to the frost pass again.
        HostPass coating;
        coating.name="snow frost";coating.code=lens_frost_frag_spv;coating.bytes=sizeof lens_frost_frag_spv;
        coating.rows=rows;coating.rowCount=12;coating.blend=hostBlendAlpha();
        coating.textures[0]=pass.textures[0];coating.textures[1]=texture;coating.textures[5]=pass.textures[5];
        const bool ok=hostDraw(dev,cb,frame,coating);
        if(ok&&!weather.frostLogged){logf("FROST active amount=%.3f",frost);weather.frostLogged=true;}
        return ok;
    };
    bool drawn=false;
    if(sand){
        if(particleGain<=0.f)return false;
        pass.textures[4]=lensArt(dev,cb,weather.sandArt,kNoiseTexels,kNoiseWidth,kNoiseHeight,true);
        if(!pass.textures[4].view)return false;
        pass.name="sand coating";pass.code=lens_sand_coating_frag_spv;pass.bytes=sizeof lens_sand_coating_frag_spv;
        drawn=hostDraw(dev,cb,frame,pass);
    }else{
        if(particleGain<=0.f&&frost<=0.f)return false;
        const auto* scene=hostSceneCopy(dev,cb,frame);
        if(!scene)return false;
        pass.textures[0]={scene->view,true};
        if(particleGain<=0.f)return drawFrost();
        pass.textures[2]=lensArt(dev,cb,weather.snowArt,kSnowTexels,kSnowWidth,kSnowHeight);
        if(!pass.textures[2].view)return drawFrost();
    }

    pass.name=sand?"sand lens":"snow lens";
    pass.code=sand?lens_sand_frag_spv:lens_snow_frag_spv;
    pass.bytes=sand?sizeof lens_sand_frag_spv:sizeof lens_snow_frag_spv;
    pass.vertexCode=WeatherLens_vert_spv;pass.vertexBytes=sizeof WeatherLens_vert_spv;
    unsigned row=11,batches=0;
    bool ok=true;
    auto flush=[&]{
        pass.rowCount=row;pass.vertexCount=(row-11)*2;
        if(ok&&pass.vertexCount){ok=hostDraw(dev,cb,frame,pass);if(ok)++batches;}
        row=11;
    };
    auto particle=[&](float x,float y,float radius,float tail,float bend,float snow,float opacity,float seed,float shape,float angle){
        if(row+3>NorthlightEffectRegisters::Rows)flush();
        rows[row][0]=x;rows[row][1]=y;
        auto* flow=rows[row+1];flow[0]=radius;flow[1]=tail;flow[2]=bend;flow[3]=snow;
        auto* state=rows[row+2];state[0]=opacity;state[1]=seed;state[2]=shape;state[3]=angle;
        row+=3;
    };
    if(sand){
        for(unsigned i=0;i<weather.sand.count;++i){
            const auto& p=weather.sand.specks[i];
            const float opacity=std::min(1.f,p.age*5.f)*std::clamp((p.life-p.age)*2.f,0.f,1.f);
            particle(p.x,p.y,p.radius,0.f,0.f,0.f,opacity,p.seed,0.f,0.f);
        }
    }else{
        weather.snow.visibleParticles([&](const NorthlightWeatherLens::Drop& p,float x,float y,float radius,float snow,float opacity){
            const float tail=p.tail();
            particle(x,y,std::clamp(radius,.001f,.05f),tail,p.bend(tail),snow,opacity,p.seed,p.shape,p.angle());
        });
    }
    flush();
    bool& logged=sand?weather.sandLogged:weather.snowLogged;
    if(batches&&!logged){logf("%s active intensity=%.3f batches=%u",sand?"SANDLENS":"SNOWLENS",intensity,batches);logged=true;}
    return drawFrost()||drawn||batches>0;
}
