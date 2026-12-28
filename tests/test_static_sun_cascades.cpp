// Native model test of src/vklayer/static_sun_cascades.h: sub-step direction changes reuse the kept map,
// FarShadowInterval renders the far map once per interval, travel and direction steps force a render.
#include "static_sun_cascades.h"
#include "terrain_shadow_reach.h"
#include <sstream>
#include <cstdio>
#include <cstring>
static int failures=0;
#define CHECK(cond) do{if(!(cond)){std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);++failures;}}while(0)
using namespace NorthlightGI;
static nlvk::SunCascadeInput input(unsigned cascade,Vec3 sun,unsigned nearInterval,unsigned farInterval,Vec3 centre=Vec3(100,200,10)){
    nlvk::SunCascadeInput in;in.cascade=cascade;in.center=centre;in.rawSun=sun;
    in.radius=cascade?NorthlightShadowCascades::FarRadius:NorthlightShadowCascades::NearRadius;
    in.nearInterval=nearInterval;in.farInterval=farInterval;return in;
}
int main(){
    const Vec3 sun=normalized(Vec3(.3f,.4f,.8f));
    {   // rows follow the frame: the anchor sits on the snapped origin along each axis
        nlvk::SunCascadeState s;++s.passes;
        const auto p=nlvk::planSunCascade(s,input(0,sun,1,1));
        CHECK(p.render&&p.action=='R'&&p.reason&&!std::strcmp(p.reason,"invalid"));
        const Vec3 x(p.rows[0][0],p.rows[0][1],p.rows[0][2]);
        CHECK(std::fabs(dot(x,x)-1.f/(48.f*48.f))<1e-6f);
        CHECK(std::fabs(p.rows[2][3]-.5f)<1e-6f);
    }
    {   // direction changes smaller than one quantisation step reuse the kept far map
        nlvk::SunCascadeState s;
        s.passes=1;CHECK(nlvk::planSunCascade(s,input(1,sun,1,4)).render);
        const Vec3 drift=normalized(sun+Vec3(1e-5f,0,0));
        nlvk::SunCascadeInput in=input(1,drift,1,4);in.directionSteps=256;
        nlvk::SunCascadeState t;t.passes=1;
        auto first=input(1,sun,1,4);first.directionSteps=256;
        CHECK(nlvk::planSunCascade(t,first).render);
        t.passes=2;const auto again=nlvk::planSunCascade(t,in);
        CHECK(!again.render&&again.action=='U');
    }
    {   // FarShadowInterval=4 renders the far map once in four frames
        nlvk::SunCascadeState s;int renders=0;
        for(unsigned frame=1;frame<=8;++frame){s.passes=frame;renders+=nlvk::planSunCascade(s,input(1,sun,1,4)).render;}
        CHECK(renders==2);
    }
    {   // a step in direction renders at once
        nlvk::SunCascadeState s;auto in=input(1,sun,1,4);in.directionSteps=256;
        s.passes=1;nlvk::planSunCascade(s,in);
        in.rawSun=normalized(Vec3(.5f,.4f,.8f));s.passes=2;
        const auto p=nlvk::planSunCascade(s,in);
        CHECK(p.render&&p.reason&&!std::strcmp(p.reason,"direction"));
    }
    {   // travel beyond the margin renders; within it the kept rows stay
        nlvk::SunCascadeState s;s.passes=1;nlvk::planSunCascade(s,input(1,sun,1,4));
        s.passes=2;auto held=nlvk::planSunCascade(s,input(1,sun,1,4,Vec3(101,200,10)));
        CHECK(!held.render);
        s.passes=3;auto moved=nlvk::planSunCascade(s,input(1,sun,1,4,Vec3(300,200,10)));
        CHECK(moved.render&&moved.reason);
    }
    {   // near interval 1 renders every frame
        nlvk::SunCascadeState s;int renders=0;
        for(unsigned frame=1;frame<=5;++frame){s.passes=frame;renders+=nlvk::planSunCascade(s,input(0,sun,1,4)).render;}
        CHECK(renders==5);
    }
    {   // flight coverage: no terrain data keeps FarRadius; altitude over known ground grows it only within reach
        nlvk::SunCascadeState s;
        auto c=nlvk::sunFarCoverage(s,Vec3(0,0,500));
        CHECK(c.radius==NorthlightShadowCascades::FarRadius);
        s.terrainGround=0.f;s.terrainReach=NorthlightFlightShadow::terrainReach(NorthlightFlightShadow::MaximumRadius);
        c=nlvk::sunFarCoverage(s,Vec3(0,0,500));
        CHECK(c.radius>NorthlightShadowCascades::FarRadius&&c.radius<=NorthlightFlightShadow::MaximumRadius);
        CHECK(s.farRadius==c.radius);
    }
    {   // the cascade log fires once per 600 presents on whichever present runs
        nlvk::SunCascadeState s;
        CHECK(s.logDue(7));CHECK(!s.logDue(300));CHECK(!s.logDue(606));CHECK(s.logDue(607));
    }
    {   // a direction step crossfades over one second; a jump above .002 and a same-direction redraw do not
        const Vec3 a(-.3f,0.f,.954f),b(-.302f,0.f,.954f);   // the GPU fixture's sun and one lattice cell over (a jump of .00186)
        const unsigned steps=512;
        const Vec3 qa=NorthlightWorldMath::quantizeDirection(a,float(steps)),qb=NorthlightWorldMath::quantizeDirection(b,float(steps));
        CHECK(nlvk::sunDirectionChanged(qa,qb)&&!nlvk::sunDirectionJumped(qa,qb,.002f));
        auto frame=[&](nlvk::SunCascadeState& s,Vec3 sun,uint32_t now,bool usable=true){
            ++s.passes;auto in=input(0,sun,1,1);in.directionSteps=steps;in.mapUsable=usable;
            const auto step=nlvk::beginSunCascade(s,in,now);
            nlvk::finishSunCascade(s,0,step,now,step.preserve);return step;
        };
        nlvk::SunCascadeState s;
        frame(s,a,1000);frame(s,a,1100);
        CHECK(!s.fade[0].slot.fading());
        const auto stepped=frame(s,b,1200);
        CHECK(stepped.plan.render&&stepped.preserve);
        CHECK(s.fade[0].slot.fading()&&s.fade[0].slot.weight()==0.f);   // the fade starts at the step: weight 0
        frame(s,b,1700);
        CHECK(s.fade[0].slot.fading()&&std::fabs(s.fade[0].slot.weight()-.5f)<1e-4f);
        frame(s,b,2300);
        CHECK(!s.fade[0].slot.fading()&&s.fade[0].slot.weight()==1.f);   // weight 0 -> 1 over the second
        nlvk::SunCascadeState again;frame(again,a,1000);frame(again,b,1200);frame(again,b,1500);
        CHECK(again.fade[0].slot.fading()&&std::fabs(again.fade[0].slot.weight()-.3f)<1e-4f);   // a re-render does not restart it
        nlvk::SunCascadeState jump;frame(jump,a,1000);frame(jump,normalized(Vec3(-.65f,0.f,.8f)),1100);
        CHECK(!jump.fade[0].slot.fading());
        nlvk::SunCascadeState unusable;frame(unusable,a,1000);frame(unusable,b,1100,false);
        CHECK(!unusable.fade[0].slot.fading());
    }
    {   // the client rotates world command buffers, each with its own frame images: a far map image per frame changes every pass
        // and is never reused, the device's one image is drawn once per FarShadowInterval
        const int frames[4]={},device=0;
        auto renders=[&](bool shared){
            nlvk::SunCascadeState s;const void* kept=nullptr;int count=0;
            for(unsigned pass=1;pass<=8;++pass){
                const void* target=shared?static_cast<const void*>(&device):&frames[pass%4];
                s.passes=pass;auto in=input(1,sun,1,4);in.mapUsable=kept==target;
                count+=nlvk::beginSunCascade(s,in,pass*16).plan.render;kept=target;
            }
            return count;
        };
        CHECK(renders(false)==8);
        CHECK(renders(true)==2);
        // sharing needs world work seen on exactly one queue: unknown or split queues keep per-frame images
        nlvk::WorldQueueWatch watch;int a=0,b=0;
        CHECK(!watch.shared());
        CHECK(watch.observe(&a)&&watch.shared());
        CHECK(!watch.observe(&a)&&watch.shared());
        CHECK(watch.observe(&b)&&!watch.shared());
        CHECK(!watch.observe(&a)&&!watch.observe(&b)&&!watch.shared());
    }
    {   // terrain_radius by zone: a zone with 2048 yields that reach, an unknown zone the default, flight reach widens, a refusal drops to base
        NorthlightRegionalShadow::Table table;std::string error;
        std::istringstream ini("[Kalimdor:1519]\nterrain_radius = 2048\n");
        CHECK(NorthlightRegionalShadow::parse(ini,table,error));
        CHECK(nlvk::terrainProfileReach(table,"Kalimdor",1519)==2048.f);
        CHECK(nlvk::terrainProfileReach(table,"Kalimdor",7)==NorthlightRegionalShadow::DefaultRadius);
        CHECK(nlvk::terrainProfileReach(NorthlightRegionalShadow::Table(),"Azeroth",0)==1120.f);
        NorthlightTerrainReach::State reach;
        CHECK(nlvk::terrainWantedReach(reach,1120.f,0.f,1000)==1120.f);
        CHECK(nlvk::terrainWantedReach(reach,1120.f,1536.f,1100)==1536.f);
        CHECK(nlvk::terrainWantedReach(reach,2048.f,1536.f,1200)==2048.f);
        NorthlightTerrainReach::memoryRefused(reach,2048.f,1300);   // the arena budget refused the extended reach
        CHECK(nlvk::terrainWantedReach(reach,2048.f,0.f,1400)==NorthlightTerrainReach::BaseReach);
        CHECK(nlvk::terrainWantedReach(reach,2048.f,0.f,1300+NorthlightTerrainReach::BackoffMs+1)==2048.f);
    }
    {   // orbiting a close-up player (3 yd) must pull pivotDistance from 12 yd toward 3 yd
        // so the actor detail map stays centred on the player instead of 9 yd past them.
        nlvk::SunCascadeState s;
        for(unsigned step=0;step<24;++step){
            const float angle=float(step)*.3f;
            const float eye[3]={3.f*std::cos(angle),3.f*std::sin(angle),2.f};
            const float fwd[3]={-eye[0],-eye[1],-eye[2]};
            nlvk::sunCascadePivot(s,eye,fwd,true,1000+step*16,"Azeroth");
        }
        CHECK(s.pivotDistance<5.f);
    }
    {   // smooth close-up zoom without orbiting: captured selfAt pulls pivotDistance to the player
        nlvk::SunCascadeState s;
        const float eye[3]={0.f,-2.5f,3.f},player[3]={0.f,0.f,0.f};
        const float fwd[3]={0.f,2.5f,-1.5f};
        nlvk::sunCascadePivot(s,eye,fwd,true,1000,"Azeroth",player);
        CHECK(s.pivotDistance<4.5f&&s.pivotDistance>2.f);
        // ShadowPivotCorrection=0 leaves pivotDistance untouched by selfAt
        nlvk::SunCascadeState off;
        nlvk::sunCascadePivot(off,eye,fwd,false,1000,"Azeroth",player);
        CHECK(off.pivotDistance==12.f);
    }
    std::printf(failures?"static sun cascades: %d failure(s)\n":"static sun cascades: all checks passed\n",failures);
    return failures?1:0;
}
