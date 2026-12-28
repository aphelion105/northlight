#include "expansion_atmosphere.h"
#include "celestial_context.h"
#include "celestial_disc.h"
#include "settings_schema.h"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <limits>

int main(){
    using namespace NorthlightExpansionAtmosphere;
    unsigned cases=0;
    // The offset dome must sample the same gradient as a screen-space ray.
    NorthlightForever::SkyKey gradient{};
    for(unsigned i=0;i<8;++i)for(unsigned c=0;c<3;++c)gradient.color[i][c]=float(i+c);
    constexpr float heights[]={.866025f,.5f,.258819f,.087156f,0.f,-.1f};
    for(unsigned i=0;i<6;++i){
        float rgb[3];
        NorthlightForever::skyAtHeight(gradient,heights[i],rgb);
        for(unsigned c=0;c<3;++c)assert(std::abs(rgb[c]-float(i+c))<1e-5f);
        if(i==5)continue;
        NorthlightForever::skyAtHeight(gradient,(heights[i]+heights[i+1])*.5f,rgb);
        for(unsigned c=0;c<3;++c)assert(std::abs(rgb[c]-float(i+c)-.5f)<1e-5f);
    }
    float ends[3];
    NorthlightForever::skyAtHeight(gradient,1.f,ends);assert(ends[0]==0.f);
    NorthlightForever::skyAtHeight(gradient,-1.f,ends);assert(ends[0]==5.f);
    assert(NorthlightForever::fogAnisotropy(.9f)==.9f);
    assert(NorthlightForever::fogAnisotropy(.9f,true)==.68f);
    assert(NorthlightForever::fogAnisotropy(-.6f,true)==-.6f);
    float fog[38][4]={};
    fog[15][0]=.2f;fog[15][2]=.4f;fog[12][0]=1.f;fog[0][0]=.02f;
    NorthlightForever::rainAmbient(fog,0.f);
    assert(fog[15][0]==.2f&&fog[15][1]==0.f&&fog[15][2]==.4f);
    NorthlightForever::rainAmbient(fog,1.f);
    const float luma=.2126f*.2f+.0722f*.4f;
    for(unsigned c=0;c<3;++c)assert(std::abs(fog[15][c]-luma)<1e-6f);
    assert(fog[12][0]==1.f&&fog[0][0]==.02f);
    for(const auto& p:Profiles)for(unsigned minute=0;minute<1440;minute+=5)for(float storm:{0.f,.5f,1.f}){
        auto f=at(p.map,p.zone,float(minute)/1440,storm);assert(f.valid&&f.skyValid);
        for(const auto& band:f.sky.color)for(float channel:band)assert(std::isfinite(channel)&&channel>=0&&channel<=1);
        float c[38][4];NorthlightForever::constants(f,c,1200,1);
        for(const auto& row:c)for(float v:row)assert(std::isfinite(v));
        const float ground=NorthlightForever::sigma(f,100,150,150),high=NorthlightForever::sigma(f,100,1150,150);
        assert(ground>0&&high>=0&&high<ground);
        assert(std::fabs(ground-NorthlightForever::sigma(f,100,3150,3150))<1e-7);
        if(storm==0){const auto wet=at(p.map,p.zone,float(minute)/1440,1);assert(NorthlightForever::sigma(wet,100,150,150)>ground);assert(std::memcmp(f.sky.color,wet.sky.color,sizeof f.sky.color));}
        ++cases;
    }
    auto density=[](const char* map,uint32_t zone){return NorthlightForever::sigma(at(map,zone,.5f,0),100,0,0);};
    assert(density("Expansion01",3521)>density("Expansion01",3518));
    assert(density("Northrend",3711)>density("Northrend",67));
    assert(density("Northrend",210)>density("Northrend",4395));
    assert(!at("Azeroth",3521,.5f,0).valid&&!at("Expansion01",3430,.5f,0).valid);
    assert(!at("Northrend",0,.5f,0).valid&&!at("Northrend",65,-1,0).valid);
    assert(!at("Northrend",65,std::numeric_limits<float>::quiet_NaN(),0).valid);
    const auto hellfire=at("Expansion01",3483,.5f,0),netherstorm=at("Expansion01",3523,.5f,0);
    const auto dragonblight=at("Northrend",65,.5f,0),dark=at("Northrend",65,0,0);
    assert(hellfire.sky.color[0][0]>hellfire.sky.color[0][2]&&netherstorm.sky.color[0][2]>netherstorm.sky.color[0][0]);
    assert(dragonblight.sky.color[0][2]>dragonblight.sky.color[0][0]&&dark.sky.color[0][2]<dragonblight.sky.color[0][2]);
    assert(hellfire.sky.color[6][0]==0&&dragonblight.sky.color[6][0]==1);
    // Cached parent-zone boundary: bilinear density, continuity, no camera-height dependence.
    NorthlightRegionalFog::Region region;NorthlightRegionalFog::Tile tile;tile.x=tile.y=32;
    for(unsigned y=0;y<16;++y)for(unsigned x=0;x<16;++x)tile.zones[y*16+x]=x<8?3518:3521;
    region.tiles.push_back(tile);
    float pos[3]={float(NorthlightRegionalFog::WorldZero-(512+8)*NorthlightRegionalFog::ChunkSize),float(NorthlightRegionalFog::WorldZero-(512+8)*NorthlightRegionalFog::ChunkSize),100};
    const float regionDirect[]={.8f,.6f,.4f},regionAmbient[]={.15f,.2f,.3f};
    const auto middle=sample(region,"Expansion01",pos,.5f,0,regionDirect,regionAmbient);
    for(unsigned c=0;c<3;++c){assert(middle.direct[c]==regionDirect[c]);assert(middle.ambient[c]==regionAmbient[c]);}
    assert(middle.skyValid);
    const auto nagrand=at("Expansion01",3518,.5f,0),zangarmarsh=at("Expansion01",3521,.5f,0);
    for(unsigned band=0;band<8;++band)for(unsigned c=0;c<3;++c)
        assert(std::fabs(middle.sky.color[band][c]-(nagrand.sky.color[band][c]+zangarmarsh.sky.color[band][c])*.5f)<1e-6f);
    const float expected=(density("Expansion01",3518)+density("Expansion01",3521))*.5f;
    assert(std::fabs(NorthlightForever::sigma(middle,100,0,0)-expected)<1e-5);
    pos[1]-=.001f;const auto right=sample(region,"Expansion01",pos,.5f,0,regionDirect,regionAmbient);pos[1]+=.002f;const auto left=sample(region,"Expansion01",pos,.5f,0,regionDirect,regionAmbient);
    assert(std::fabs(NorthlightForever::sigma(right,100,0,0)-NorthlightForever::sigma(left,100,0,0))<1e-6);
    for(unsigned y=0;y<16;++y)for(unsigned x=8;x<16;++x)region.tiles[0].zones[y*16+x]=3430;
    const auto edge=sample(region,"Expansion01",pos,.5f,0,regionDirect,regionAmbient);
    assert(edge.skyValid&&std::fabs(edge.sky.color[0][0]-nagrand.sky.color[0][0])<1e-6f);
    pos[1]-=NorthlightRegionalFog::ChunkSize;
    assert(!sample(region,"Expansion01",pos,.5f,0,regionDirect,regionAmbient).skyValid);

    // The polar sky must meet the native sea fog without changing the zenith,
    // direct light or volumes. Sweep both sides of dawn, dusk and midnight.
    for(auto& zone:region.tiles[0].zones)zone=65;
    const float sea[]={.47f,.63f,.56f},rain[]={.21f,.31f,.42f};
    auto polar=[&](float day,const float* fog){
        return sample(region,"Northrend",pos,day,0,regionDirect,regionAmbient,fog);
    };
    auto previousSky=polar(1439.f/1440,sea);
    for(unsigned minute=0;minute<1440;++minute){
        const float day=float(minute)/1440;
        const auto plain=polar(day,nullptr),matched=polar(day,sea);
        assert(matched.skyValid&&std::memcmp(matched.layer,plain.layer,sizeof plain.layer)==0);
        assert(std::memcmp(matched.direct,plain.direct,sizeof plain.direct)==0);
        assert(std::memcmp(matched.ambient,plain.ambient,sizeof plain.ambient)==0);
        for(unsigned band=0;band<8;++band)for(unsigned c=0;c<3;++c){
            const auto v=matched.sky.color[band][c];
            assert(std::fabs(v-previousSky.sky.color[band][c])<.025f);
            if(band<2||band>5||(minute>=480&&minute<=1080))assert(v==plain.sky.color[band][c]);
            if((band==4||band==5)&&(minute<360||minute>=1200))assert(std::fabs(v-sea[c])<1e-6f);
        }
        previousSky=matched;
    }
    const float bad[]={.3f,std::numeric_limits<float>::quiet_NaN(),.1f};
    const auto fallback=polar(0,bad),plain=polar(0,nullptr);
    assert(std::memcmp(&fallback.sky,&plain.sky,sizeof plain.sky)==0);
    NorthlightForever::Transition blend;
    auto prior=blend.update(polar(0,sea),"Northrend",pos,0);
    for(int tick=1;tick<=90;++tick){
        const auto next=blend.update(polar(0,rain),"Northrend",pos,tick/30.);
        for(unsigned c=0;c<3;++c){
            const float a=prior.sky.color[4][c],b=next.sky.color[4][c];
            assert(b<=a&&b>=rain[c]&&a-b<.03f);
        }
        prior=next;
    }
    for(unsigned c=0;c<3;++c)assert(std::fabs(prior.sky.color[4][c]-rain[c])<.001f);

    using namespace NorthlightForeverSky;
    assert(std::fabs(evaluate(.5).sun.elevation-65)<1e-4);
    assert(std::fabs(evaluate(0).moon.elevation-55)<1e-4);
    assert(evaluate(19.95/24).sun.elevation<0&&NorthlightCelestialOrbit::evaluateNative(19.95/24).sun.elevation>0);
    assert(evaluate(21.5/24).moon.elevation>0&&NorthlightCelestialOrbit::evaluateNative(21.5/24).moon.elevation<0);
    assert(!evaluate(-1).valid&&!evaluate(1).valid&&!evaluate(NAN).valid);
    for(unsigned second=0;second<86400;second+=10){auto o=evaluate(double(second)/86400);assert(o.valid);
        for(const auto& b:{o.sun,o.moon}){float norm=0;for(float x:b.direction){assert(std::isfinite(x));norm+=x*x;}assert(std::fabs(norm-1)<1e-6);}
        assert(sample(SunScale,double(second)/86400)>=1&&sample(SunScale,double(second)/86400)<=2);
        assert(sample(MoonScale,double(second)/86400)>=1&&sample(MoonScale,double(second)/86400)<=1.5f);
    }
    const auto before=evaluate(1-1e-8),after=evaluate(0);assert(std::fabs(before.sun.direction[2]-after.sun.direction[2])<1e-6);
    assert(std::fabs(radius(std::atan(1.f/24),2)-std::atan(2.f/24))<1e-7);
    NorthlightCelestial::Snapshot snap;snap.dayFraction=.5f;
    for(auto& b:snap.bodies){b.center[0]=12;b.texture=1;b.size=.6f;b.baseSize=1;b.color=0xffffffff;}
    float camera[3]={},direct[3]={1,1,1};NorthlightCelestial::Context native,imported;
    assert(NorthlightCelestial::decode(snap,camera,direct,native));imported=native;
    NorthlightCelestial::resolveRendererSky(native,direct,false);
    assert(native.sun.direction[0]==1&&native.sun.angularRadius==native.sun.nativeAngularRadius);
    NorthlightCelestial::resolveRendererSky(imported,direct,true);
    assert(std::fabs(imported.sun.direction[2]-std::sin(65.f*3.14159265f/180))<1e-6);
    assert(std::fabs(imported.sun.angularRadius-std::atan(.506736f/24))<1e-7);
    assert(imported.sunWeight==1&&imported.moonWeight==0);
    const auto once=imported;NorthlightCelestial::resolveRendererSky(imported,direct,true);
    assert(imported.sun.angularRadius==once.sun.angularRadius); // never accumulate enlargement
    const NorthlightCelestialProfiles::Profile appearance;
    for(unsigned minute=0;minute<1440;++minute){
        NorthlightCelestial::Context dragon=once,kalimdor=native,azeroth=native;
        dragon.dayFraction=kalimdor.dayFraction=azeroth.dayFraction=float(minute)/1440;
        const auto northern=NorthlightCelestial::resolveRendererSky(dragon,direct,true,"Northrend");
        const auto western=NorthlightCelestial::resolveRendererSky(kalimdor,direct,true,"Kalimdor");
        const auto eastern=NorthlightCelestial::resolveRendererSky(azeroth,direct,true,"Azeroth");
        for(auto* sky:{&dragon,&kalimdor,&azeroth})NorthlightCelestialProfiles::apply(appearance,direct,*sky);
        for(unsigned c=0;c<3;++c){
            assert(northern.sun.direction[c]==western.sun.direction[c]&&northern.sun.direction[c]==eastern.sun.direction[c]);
            assert(northern.moon.direction[c]==western.moon.direction[c]&&northern.moon.direction[c]==eastern.moon.direction[c]);
        }
        auto sameDisc=[](const NorthlightCelestial::Body& a,const NorthlightCelestial::Body& b){
            assert(a.angularRadius==b.angularRadius&&a.emission==b.emission&&a.alpha==b.alpha);
            assert(!std::memcmp(a.tint,b.tint,sizeof a.tint));
            NorthlightCelestialDisc::Disc first,second;
            const bool visible=NorthlightCelestialDisc::prepare(a.direction,a.tint,a.alpha,a.angularRadius,first);
            assert(visible==NorthlightCelestialDisc::prepare(b.direction,b.tint,b.alpha,b.angularRadius,second));
            if(visible)assert(first.tangentRadius==second.tangentRadius);
        };
        sameDisc(dragon.sun,kalimdor.sun);sameDisc(dragon.sun,azeroth.sun);
        sameDisc(dragon.moon,kalimdor.moon);sameDisc(dragon.moon,azeroth.moon);
    }

    // Apply the imported curve once. Native animation/base changes must not
    // resize this mode; all three Azeroth continents share the resolved radii.
    unsigned sizeCases=0;
    for(float nativeSize:{.3f,1.f,3.f})for(float baseSize:{.5f,1.f,1.75f})for(float day:{0.f,.25f,.5f,.875f}){
        snap.dayFraction=day;for(auto& b:snap.bodies){b.size=nativeSize;b.baseSize=baseSize;}
        assert(NorthlightCelestial::decode(snap,camera,direct,native));imported=native;
        NorthlightCelestial::resolveRendererSky(native,direct,false);
        assert(std::fabs(native.sun.angularRadius-std::atan(nativeSize/24))<1e-7);
        NorthlightCelestial::resolveRendererSky(imported,direct,true);
        const float sunScale=day==0||day==.25f||day==.875f?2.f:1.f;
        const float moonScale=day==0?1.f:1.5f;
        assert(std::fabs(imported.sun.angularRadius-std::atan(.506736f*sunScale/24))<1e-7);
        assert(std::fabs(imported.moon.angularRadius-std::atan(1.75f*moonScale/24))<1e-7);
        for(const char* map:{"Azeroth","Kalimdor","Northrend"}){
            auto continent=native;NorthlightCelestial::resolveRendererSky(continent,direct,true,map);
            assert(continent.sun.angularRadius==imported.sun.angularRadius&&continent.moon.angularRadius==imported.moon.angularRadius&&continent.lunarBody);
        }
        const auto fixed=imported;NorthlightCelestial::resolveRendererSky(imported,direct,true);
        assert(imported.sun.angularRadius==fixed.sun.angularRadius&&imported.moon.angularRadius==fixed.moon.angularRadius);
        ++sizeCases;
    }

    using namespace NorthlightSettings;
    auto docs=factoryDocuments();const auto active=configOf(docs,"");assert(active.quality.celestialStyle==0);
    auto fields=schema(docs,docs,active,"");const Field* style=nullptr;for(const auto& f:fields)if(f.key=="CelestialStyle")style=&f;
    assert(style&&style->kind=="enum"&&style->options=="Default,Forever"&&style->apply==ApplyMode::FrameBoundary);
    auto changed=applyChanges(docs,fields,style->id()+"\tForever\n");const auto next=configOf(changed,"");assert(next.quality.celestialStyle==1);
    assert(liveQualityUpdate(active.quality,next.quality).celestialStyle==1);
    assert(giRequestChanged(active.quality,next.quality,active.celestial,next.celestial));
    auto restored=applyChanges(changed,fields,style->id()+"\t@factory\n");assert(configOf(restored,"").quality.celestialStyle==0);
    bool rejected=false;try{applyChanges(docs,fields,style->id()+"\tunknown\n");}catch(...){rejected=true;}assert(rejected);
    for(const auto* text:{"Forever","forever","1"}){Document doc(std::string("[Quality]\nCelestialStyle=")+text);assert(qualityOf(doc,"").celestialStyle==1);}
    assert(canonicalOption("0","Default,Forever")=="Default"&&canonicalOption("1","Default,Forever")=="Forever");
    std::printf("PASS %u biome/time/weather cases, 1440 matched orbit and disc samples, %u reused-size cases, zone seams, native mode and live settings\n",cases,sizeCases);
}
