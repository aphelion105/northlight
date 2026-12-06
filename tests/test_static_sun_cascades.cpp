// Native model test of src/vklayer/static_sun_cascades.h: sub-step direction changes reuse the kept map,
// FarShadowInterval renders the far map once per interval, travel and direction steps force a render.
#include "static_sun_cascades.h"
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
    std::printf(failures?"static sun cascades: %d failure(s)\n":"static sun cascades: all checks passed\n",failures);
    return failures?1:0;
}
