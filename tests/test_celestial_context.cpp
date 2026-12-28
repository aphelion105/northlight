#include "celestial_context.h"
#include "moon_cloud_field.h"
#include "caustic_cloud_light.h"
#include <cassert>
#include <cstdio>
#include <limits>
#include <vector>
using namespace NorthlightCelestial;
static Snapshot scene(float sunZ,float moonZ) {
    Snapshot s;s.dayFraction=.5f;
    for(int i=0;i<3;++i) {
        float z=i==0?sunZ:moonZ;
        s.bodies[i].center[0]=12*std::sqrt(1-z*z);
        s.bodies[i].center[2]=12*z;
        s.bodies[i].color=0xffffffff;s.bodies[i].texture=1;s.bodies[i].size=1;
    }
    return s;
}
int main() {
    const float camera[3]={},direct[3]={.7f,.6f,.4f};Context c;
    auto s=scene(.8f,-.8f);assert(decode(s,camera,direct,c));
    assert(c.sunWeight==1&&c.moonWeight==0&&c.sunColor[0]==direct[0]);
    s=scene(-.8f,.8f);assert(decode(s,camera,direct,c));
    assert(c.sunWeight==0&&c.moonWeight==1&&c.moonColor[0]==direct[0]);
    float last=-1;int energyCases=0;
    for(int i=0;i<=2000;++i) {
        const float z=-.1f+i*.0001f;s=scene(z,.8f);assert(decode(s,camera,direct,c));
        assert(c.sunWeight>=last);if(last>=0)assert(c.sunWeight-last<.002f);last=c.sunWeight;
        for(int j=0;j<3;++j)assert(std::fabs(c.sunColor[j]+c.moonColor[j]-direct[j])<1e-6f);
        ++energyCases;
    }
    s=scene(-.8f,-.8f);assert(decode(s,camera,direct,c));assert(c.sunWeight==0&&c.moonWeight==0);
    s=scene(.04f,.8f);Context origin;assert(decode(s,camera,direct,origin));
    const float translated[3]={-12000,2300,500};
    for(int j=0;j<3;++j){s.skyCamera[j]=translated[j];for(auto& b:s.bodies)b.center[j]+=translated[j];}
    assert(decode(s,translated,direct,c));
    for(int j=0;j<3;++j)assert(std::fabs(c.sun.direction[j]-origin.sun.direction[j])<1e-4f);
    assert(std::fabs(c.sunWeight-origin.sunWeight)<1e-4f);
    {const float trailing[3]={translated[0]+7,translated[1],translated[2]};Context t;assert(decode(s,trailing,direct,t));} /* 0.3.200: several frames of travel are accepted */
    Context sentinel;c.dayFraction=-123;sentinel=c;
    assert(!decode(s,camera,direct,c));assert(c.dayFraction==sentinel.dayFraction);
    s=scene(.8f,-.8f);s.dayFraction=std::numeric_limits<float>::quiet_NaN();assert(!decode(s,camera,direct,c));
    s=scene(.8f,-.8f);s.bodies[0].center[0]+=5;assert(!decode(s,camera,direct,c));
    s=scene(.8f,-.8f);s.bodies[1].texture=0;assert(!decode(s,camera,direct,c));
    s=scene(.8f,.8f);s.bodies[0].color=0x00ffffff;assert(decode(s,camera,direct,c));assert(c.sunWeight==0&&c.moonWeight==1);
    s=scene(.8f,-.8f);s.dayFraction=0;assert(decode(s,camera,direct,c));
    s.dayFraction=std::nextafter(1.f,0.f);assert(decode(s,camera,direct,c));
    // Logged midnight failure: native billboard alpha varies by zone, although
    // the moon is at z=.81 and the authored direct-light budget is unchanged.
    // The extension must keep a solid disc and stable lighting in all cases.
    unsigned appearanceCases=0;
    for(unsigned alpha=0;alpha<256;++alpha){
        s=scene(-.1714f,.81f);s.dayFraction=13.f/(24*60);
        s.bodies[0].color=s.bodies[1].color=(alpha<<24)|((255-alpha)*0x010101u);
        assert(decode(s,camera,direct,c));
        assert(c.moon.alpha==float(alpha)/255);
        applyRendererPolicy(c,direct);
        assert(c.moon.alpha==1&&c.sunWeight==0&&c.moonWeight==1);
        for(unsigned k=0;k<3;++k)assert(c.moonColor[k]==direct[k]&&c.sunColor[k]==0);
        assert(c.moon.tint[0]==.94f&&c.moon.tint[1]==.97f&&c.moon.tint[2]==1);
        // Daytime allocation, below-horizon rejection and energy conservation
        // use the displayed orbit, including a source raised by the renderer-owned orbit.
        for(float z:{-.1f,0.f,.02f,.04f,.08f,.8f}){
            c.sun.direction[2]=z;applyRendererPolicy(c,direct);
            assert(c.sunWeight>=0&&c.moonWeight>=0&&std::fabs(c.sunWeight+c.moonWeight-1)<1e-6f);
            for(unsigned k=0;k<3;++k)assert(std::fabs(c.sunColor[k]+c.moonColor[k]-direct[k])<1e-6f);
            ++appearanceCases;
        }
    }
    s=scene(-.1f,-.1f);assert(decode(s,camera,direct,c));applyRendererPolicy(c,direct);
    assert(c.sunWeight==0&&c.moonWeight==0); // both under the horizon: no light, the game's own stays (authoredFill)
    // The light follows the visible share of the disc: whole over the 1.9 deg fade, none under the horizon, even between.
    {const float radius=.05f,r=std::sin(radius);
     assert(discVisibility(r+NativeFadeSine,radius)==1&&discVisibility(-r,radius)==0&&discVisibility(-1,radius)==0);
     assert(discVisibility(0,0)==0&&discVisibility(NAN,radius)==0);
     float previous=0;
     for(int i=0;i<=1000;++i){const float z=-r+(2*r+NativeFadeSine)*i/1000.f,v=discVisibility(z,radius);
         assert(v>=0&&v<=1&&v+1e-6f>=previous&&v-previous<.01f);previous=v;}
     assert(std::fabs(discVisibility(NativeFadeSine*.5f,radius)-.5f)<.02f); // the centre on the fade's middle: half
     Context both;both.sun.direction[2]=.5f;both.moon.direction[2]=.5f;both.sun.angularRadius=both.moon.angularRadius=radius;
     applyRendererPolicy(both,direct);assert(both.sunWeight==1&&both.moonWeight==0); // the sun first, the moon takes the rest
     both.sun.direction[2]=NativeFadeSine*.5f;applyRendererPolicy(both,direct);
     assert(both.sunWeight>.45f&&both.sunWeight<.55f&&std::fabs(both.sunWeight+both.moonWeight-1)<1e-6f);}
    const float black[3]={};c.moon.direction[2]=.81f;applyRendererPolicy(c,black);
    for(float v:c.moonColor)assert(v==0); // no invented light when zone budget is zero
    // Sky-only frames use current native snapshots and the SAME native placement as
    // world lighting. Missing world passes do not resurrect native appearance
    // or freeze the body. Intermittent world reads must agree with sky reads.
    float previousMoonZ=.81f;
    for(unsigned frame=0;frame<6000;++frame){
        const double seconds=frame/60.;
        const float moonZ=.81f-float(seconds)*.00002f;
        s=scene(-.1714f,moonZ);s.dayFraction=float((2*3600+seconds)/86400.);s.bodies[1].color=((frame%3==0?0u:frame%3==1?14u:255u)<<24)|0x525252u;
        Context sky;assert(decode(s,camera,direct,sky));
        resolveRendererSky(sky,direct);
        assert(sky.moon.alpha==1&&sky.moonWeight==1);
        assert(std::fabs(sky.moon.direction[2]-previousMoonZ)<.001f);
        previousMoonZ=sky.moon.direction[2];
        if(frame%7==0){
            Context world;assert(decode(s,camera,direct,world));
            resolveRendererSky(world,direct);
            assert(world.moon.alpha==sky.moon.alpha&&world.moonWeight==sky.moonWeight);
            for(unsigned k=0;k<3;++k)assert(std::fabs(world.moon.direction[k]-sky.moon.direction[k])<1e-6f);
        }
    }
    // Native geometry survives effects toggles at all clocks, azimuths and sizes.
    // In particular the moon may cycle independently of the daily solar clock.
    for(unsigned minute=0;minute<1440;++minute){
        const float angle=float(minute)*.01f;
        s=scene(std::sin(angle)*.8f,std::cos(angle)*.8f);s.dayFraction=float(minute/1440.);
        for(auto& body:s.bodies){const float horizontal=body.center[0];body.center[0]=horizontal*std::cos(angle);body.center[1]=horizontal*std::sin(angle);}
        for(float nativeSize:{0.f,.5f,1.f,1.75f,3.5f,12.f}){
            s.bodies[0].size=nativeSize;s.bodies[1].size=12.f-nativeSize;
            Context native;assert(decode(s,camera,direct,native));Context sky=native;
            const auto result=resolveRendererSky(sky,direct);assert(result.valid);
            assert(sky.sun.angularRadius==native.sun.angularRadius&&sky.moon.angularRadius==native.moon.angularRadius);
            for(unsigned k=0;k<3;++k){
                assert(sky.sun.direction[k]==native.sun.direction[k]&&sky.moon.direction[k]==native.moon.direction[k]);
                assert(sky.sun.nativeAppearance&&sky.sun.tint[k]==native.sun.tint[k]&&sky.sun.nativeTint[k]==native.sun.tint[k]);
                assert(result.sun.direction[k]==native.sun.direction[k]&&result.moon.direction[k]==native.moon.direction[k]);
                assert(sky.sunColor[k]+sky.moonColor[k]<=direct[k]+1e-6f&&std::fabs(sky.sunColor[k]+sky.moonColor[k]-direct[k]*(sky.sunWeight+sky.moonWeight))<1e-6f); // never more than the zone's light
            }
            Context world=sky;resolveRendererSky(world,direct);
            assert(std::memcmp(&sky,&world,sizeof sky)==0);
        }
    }
    // The Expansion01 skybox owns the lunar appearance and keeps the native solar orbit.
    s=scene(-.8f,.8f);
    s.skybox=0x10000;s.skyboxWeight=1.f;
    Context outland;assert(decode(s,camera,direct,outland));
    const auto outlandOrbit=resolveRendererSky(outland,direct,true,"Expansion01");
    assert(outlandOrbit.valid&&!outland.lunarBody&&!outland.nativePlanets);
    assert(outlandOrbit.sun.direction[2]<-.79f&&outland.sun.alpha==0&&outland.sunWeight==0);
    assert(outland.moon.alpha==0&&outland.moonWeight==0&&outland.moonColor[0]==0);
    s=scene(.8f,.8f);s.skybox=0x10000;s.skyboxWeight=1.f;
    assert(decode(s,camera,direct,outland));
    resolveRendererSky(outland,direct,true,"Expansion01");
    assert(outland.sun.alpha==0&&outland.sunWeight==1&&outland.sunColor[0]==direct[0]);
    assert(outland.moonWeight==0&&outland.moonColor[0]==0);

    // HD skyboxes disable the native billboard with black RGB, not zero solar energy.
    c.sun.nativeAppearance=true;std::fill_n(c.sun.nativeTint,3,0.f);
    applyRendererPolicy(c,direct);assert(!luminousAppearance(c.sun));
    assert(c.sun.tint[0]>.9f&&c.sun.emission>1&&c.sun.nativeTint[0]==0);
    c.dayFraction=-1;const auto before=c;
    assert(!resolveRendererSky(c,direct).valid);
    assert(std::memcmp(&before,&c,sizeof c)==0);
    // Read protocol and partial/changed data fail closed; caller value unchanged.
    std::vector<unsigned char> memory(0x388);s=scene(.8f,-.8f);
    std::memcpy(memory.data()+4,&s.dayFraction,4);
    std::memcpy(memory.data()+0x18,s.skyCamera,12);std::memcpy(memory.data()+0x328,s.bodies,96);
    Snapshot copied;int reads=0;
    auto reader=[&](uintptr_t address,void* dst,size_t size){assert(address==0xd38b00&&size==memory.size());++reads;std::memcpy(dst,memory.data(),size);return true;};
    assert(readSnapshot(reader,copied));assert(reads==2&&decode(copied,camera,direct,c));
    auto torn=[&](uintptr_t address,void* dst,size_t size){reader(address,dst,size);memory[4]^=1;return true;};
    copied.dayFraction=-123;assert(!readSnapshot(torn,copied));assert(copied.dayFraction==-123);
    assert(!readSnapshot([](uintptr_t,void*,size_t){return false;},copied));
    size_t count=0;auto table=signatures(count);
    auto codeReader=[&](uintptr_t address,void* dst,size_t size){for(size_t i=0;i<count;++i)if(table[i].address==address){assert(size==table[i].size);std::memcpy(dst,table[i].bytes,size);return true;}return false;};
    assert(verifyCode(codeReader));
    for(size_t bad=0;bad<count;++bad) {
        auto changed=[&](uintptr_t address,void* dst,size_t size){bool ok=codeReader(address,dst,size);if(address==table[bad].address)static_cast<unsigned char*>(dst)[0]^=1;return ok;};
        assert(!verifyCode(changed));
    }
    Context clock;
    assert(!fromWorldClock(-1.f,"Kalimdor",clock));
    assert(!fromWorldClock(0.f,"Expansion01",clock));
    assert(!fromWorldClock(-1.f,"Expansion01",clock,true));
    assert(fromWorldClock(.778f,"Expansion01",clock,true));
    const auto solar=resolveRendererSky(clock,direct,true,"Expansion01");
    assert(solar.valid&&clock.clockOnly&&!clock.nativePlanets&&!clock.lunarBody);
    assert(clock.sunWeight>0&&clock.sun.alpha==0&&clock.moonWeight==0&&clock.moon.alpha==0);
    for(float day:{.441169f,22.5f/24}){
        assert(fromWorldClock(day,"Kalimdor",clock)&&clock.clockOnly);
        auto defaultClock=clock;
        const auto defaultOrbit=resolveRendererSky(defaultClock,direct,false,"Kalimdor");
        const auto foreverOrbit=resolveRendererSky(clock,direct,true,"Kalimdor");
        assert(defaultOrbit.valid&&foreverOrbit.valid);
        assert(std::abs(defaultOrbit.sun.elevation-foreverOrbit.sun.elevation)>1);
        assert(std::abs(defaultOrbit.moon.elevation-foreverOrbit.moon.elevation)>1);
        assert(std::abs(clock.sun.angularRadius-NorthlightForeverSky::sunRadius(day))<1e-6f);
        assert(std::abs(clock.moon.angularRadius-NorthlightForeverSky::moonRadius(day))<1e-6f);
        assert(clock.moon.angularRadius!=defaultClock.moon.angularRadius);
    }
    assert(clock.sunWeight==0&&clock.moonWeight>.99f);
    assert(belowHorizonFade(clock)==0&&belowHorizonFade(Context{})==0);
    Context gap;
    assert(fromWorldClock(.84878f,"Northrend",gap));
    assert(resolveRendererSky(gap,direct,true,"Northrend").valid);
    assert(belowHorizonFade(gap)>.8f&&probeDirectWeight(gap)==0);
    assert(probeDirectWeight(Context{})==1&&probeDirectWeight(clock)>.99f);
    auto rising=gap;
    rising.moonWeight=.25f;
    assert(probeDirectWeight(rising)==.25f&&belowHorizonFade(rising)==0);
    gap.sun.direction[2]=-std::sin(gap.sun.angularRadius)-.5f*NativeFadeSine;
    assert(std::abs(belowHorizonFade(gap)-.5f)<1e-5f);
    gap.moon.direction[2]=std::numeric_limits<float>::quiet_NaN();
    assert(belowHorizonFade(gap)==0);
    Context sunrise;assert(fromWorldClock(.26f,"Azeroth",sunrise));
    resolveRendererSky(sunrise,direct,true,"Azeroth");
    assert(sunrise.sun.angularRadius>sunrise.sun.nativeAngularRadius);
    NorthlightMoonClouds::Field field;
    std::copy_n(clock.moon.direction,3,field.moon);
    field.layer[1]=520.f;
    const float eye[]={-934.91f,-3730.06f,9.2f};
    assert(field.transmission(eye)==1.f);
    field.layer[0]=1.f;
    assert(field.transmission(eye)<.01f);
    const auto thick=NorthlightCaustics::cloudGain(field.layer,eye,field.moon);
    assert(thick>=.15f&&thick<.16f);
    assert(NorthlightCaustics::cloudGain(100,"Azeroth",0.,eye,field.moon)==thick);
    assert(NorthlightCaustics::cloudGain(0,"Azeroth",0.,eye,field.moon)==1.f);
    const float below[]={0,0,-1};
    assert(NorthlightCaustics::cloudGain(field.layer,eye,below)==1.f);
    field.layer[0]=.55f;
    float darkest=1.f,brightest=0.f;
    for(int y=0;y<32;++y)for(int x=0;x<32;++x){
        const float surface[]={eye[0]+48*x,eye[1]+48*y,eye[2]};
        const float t=field.transmission(surface);
        darkest=std::min(darkest,t);brightest=std::max(brightest,t);
        const float wrapped[]={surface[0]+NorthlightMoonClouds::TileYards,surface[1],surface[2]};
        assert(std::abs(field.transmission(wrapped)-t)<.0001f);
    }
    assert(darkest<.2f&&brightest>.9f);
    const float aboveCloud[]={eye[0],eye[1],600.f};
    assert(field.transmission(aboveCloud)==1.f);
    std::printf("{\"energy_continuity_cases\":%d,\"appearance_alpha_cases\":%u,\"sky_only_frames\":6000,\"native_orbit_cases\":1440,\"native_placement_size_cases\":8640,\"signature_mutations_rejected\":%zu,\"translation_invariance\":true,\"malformed_and_torn_reads_rejected\":true}\n",energyCases,appearanceCases,count);
}
