// Directional refresh decision: interval formula, split near, far boundary and pull, action.
#include "directional_refresh.h"
#include <cassert>
#include <cstdio>
using namespace NorthlightDirectionalRefresh;
using NorthlightQuality::CascadeAction;
using NorthlightQuality::ShadowMapReuse;
static ShadowMapReuse fresh(unsigned pass){ShadowMapReuse r;float m[16]={};r.begin(2);r.commit(2,pass,m);return r;}
int main(){
    const ShadowMapReuse none;
    // Near interval: actor shadows without a split keep every frame; a split uses NearShadowInterval.
    {Input in;in.actorShadows=true;in.nearInterval=3;
        auto d=decide(in,none,[]{return false;});assert(!d.splitNear&&d.interval==1);
        d=decide(in,none,[]{return true;});assert(d.splitNear&&d.interval==3);
        in.actorShadows=false;d=decide(in,none,[]{assert(false);return true;});assert(!d.splitNear&&d.interval==3);
        in.actorShadows=true;in.nearInterval=1;d=decide(in,none,[]{assert(false);return true;});assert(!d.splitNear&&d.interval==1);}
    // Far interval; reuse inside it, render when due or when a reason is pending.
    {Input in;in.farCascade=true;in.farInterval=4;in.keyValid=true;in.shadowPasses=11;
        const auto r=fresh(10);
        auto d=decide(in,r,[]{return false;});assert(d.interval==4&&!d.pull&&d.action==CascadeAction::Reuse);
        in.reasonPending=true;d=decide(in,r,[]{return false;});assert(d.action==CascadeAction::Render);
        in.reasonPending=false;in.shadowPasses=14;d=decide(in,r,[]{return false;});assert(d.action==CascadeAction::Render);
        in.shadowPasses=11;in.fading=true;d=decide(in,r,[]{return false;});assert(d.action==CascadeAction::Render);
        in.fading=false;in.keyValid=false;d=decide(in,r,[]{return false;});assert(d.action==CascadeAction::Render);}
    // Far boundary pull: aligned present boundary, and age pull after a fresh near render.
    {Input in;in.farCascade=true;in.farInterval=4;in.keyValid=true;in.shadowPasses=11;in.alignFarShadows=true;in.presentFrame=8;
        const auto r=fresh(10);
        auto d=decide(in,r,[]{return false;});
        assert(d.pull==NorthlightFrameParityClock::farShadowBoundary(8,4));
        in.alignFarShadows=false;in.nearInterval=2;in.farInterval=3;in.shadowPasses=12;in.nearRenderedFresh=true;
        d=decide(in,r,[]{return false;});assert(d.pull&&d.action==CascadeAction::Render); /* 12-10+2>3 */
        in.nearRenderedFresh=false;d=decide(in,r,[]{return false;});assert(!d.pull);}
    // Defer: a valid old map kept one frame past its schedule when replays are missing.
    {Input in;in.farCascade=true;in.farInterval=2;in.keyValid=true;in.shadowPasses=12;in.replaysComplete=false;
        auto d=decide(in,fresh(10),[]{return false;});assert(d.action==CascadeAction::Defer);}
    // Split near environment reuse flag; actor-map loss forces a redraw only without a split.
    {Input in;in.actorShadows=true;in.nearInterval=2;in.keyValid=true;in.shadowPasses=11;
        const auto r=fresh(10);
        auto d=decide(in,r,[]{return true;});assert(d.splitNear&&d.action==CascadeAction::Reuse&&d.environmentReuse);
        in.replaysComplete=false;
        d=decide(in,r,[]{return true;});assert(d.action==CascadeAction::Reuse&&!d.environmentReuse);
        in.reasonPending=true;
        d=decide(in,r,[]{return true;});assert(d.action==CascadeAction::Defer&&!d.environmentReuse);
        in.reasonPending=false;in.replaysComplete=true;
        in.actorSkipLost=true;d=decide(in,r,[]{return true;});assert(d.environmentReuse);
        in.nearInterval=1;d=decide(in,r,[]{return true;});assert(!d.splitNear&&d.action==CascadeAction::Render&&!d.environmentReuse);}
    // Slice banding: only a partial, non-diagnostic, unverified redraw with more than one slice.
    assert(sliceBanded(2,true,false,false));assert(!sliceBanded(1,true,false,false));
    assert(!sliceBanded(3,false,false,false));assert(!sliceBanded(3,true,true,false));assert(!sliceBanded(3,true,false,true));
    std::puts("directional refresh ok");
}
