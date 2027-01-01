#include "point_light_shadow.h"
#include "point_shadow_masks.h"
#include "point_shadow_schedule.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <iostream>
#include <random>
using namespace NorthlightPointShadow;
int main(){
    NorthlightLocalLights::Light light={{-9533,40,71},{1,.8f,.4f},1,12,123,1,1};
    // A soft per-frame cap must not freeze a light or supersede invalidation.
    assert(!spreadRefresh(0,8000,9000000,false,false,34,33));
    assert(!spreadRefresh(3,2047,3999999,false,false,34,33));
    assert(spreadRefresh(3,2048,0,false,false,33,33));
    assert(spreadRefresh(3,0,4000000,false,false,65,33));
    assert(!spreadRefresh(3,2048,0,false,false,66,33));
    assert(!spreadRefresh(3,2048,0,false,true,33,33));
    assert(!spreadRefresh(3,2048,0,true,false,33,33));
    assert(spreadRefresh(3,2048,0,false,false,10,0));
    {
        float matrices[6][16];
        for(unsigned f=0;f<6;++f)assert(faceMatrix(light.position,CubeNear,light.attenuationEnd,f,matrices[f],256));
        using namespace NorthlightLocalShadowSignature;
        Record item;item.low={-9530,40,71};item.high={-9529,40.5f,71.5f};item.content.triangles=1;
        Records records{item};item.terrain=true;records.push_back(item);
        Digest prior[6],ground[6],next[6],after[6];
        faceContent(records,light,matrices,prior,ground);
        records.back().content.triangles=2;
        faceContent(records,light,matrices,next,after);
        unsigned changed=0;
        for(unsigned f=0;f<6;++f){assert(prior[f]==next[f]);changed+=ground[f]!=after[f];}
        assert(changed==1);
        item.low.x=1000;item.high.x=1001;records.push_back(item);
        faceContent(records,light,matrices,prior,ground);
        for(unsigned f=0;f<6;++f)assert(prior[f]==next[f]&&ground[f]==after[f]);
    }
    {
        FaceDigests a{},b{};b[2].triangles=1;
        assert(matchingFaces(true,63,equalFaces(a,b),63)==59);
        assert(!matchingFaces(false,63,63,63));
        assert(matchingFaces(true,62,61,59)==56);
        LiveFace deps;auto capture=std::make_shared<int>(7);
        std::vector<unsigned> list{0};auto owner=[&](unsigned){return capture;};
        assert(!deps.matches(list,owner));deps.remember(list,owner);
        assert(deps.matches(list,owner)&&capture.use_count()==1);
        capture.reset();capture=std::make_shared<int>(7);assert(!deps.matches(list,owner));
        list.resize(LiveFace::Limit+1);deps.remember(list,owner);assert(!deps.matches(list,owner));
    }
    RefreshSchedule schedule;
    assert(schedule.due(100,light,7,1000,false));
    schedule.commit(100,light,7);
    assert(!schedule.due(100,light,7,1000,false));
    assert(!schedule.due(132,light,7,256,false));
    assert(schedule.due(133,light,7,256,false));
    // An explicit small interval must not disable the crowd's reuse floor.
    for(unsigned interval:{0u,3u,33u}){
        assert(!schedule.due(132,light,7,256,false,interval));
        assert(schedule.due(133,light,7,256,false,interval));
    }
    assert(!schedule.due(149,light,7,1000,false,50));
    assert(schedule.due(150,light,7,1000,false,50));
    assert(!schedule.due(102,light,7,255,false,3));
    assert(schedule.due(103,light,7,255,false,3));
    assert(schedule.due(101,light,7,255,false));
    assert(schedule.due(101,light,8,1000,false));
    assert(schedule.due(101,light,7,1000,true));
    auto changed=light;changed.sourceId++;assert(schedule.due(101,changed,7,1000,false));
    changed=light;changed.position[0]+=.01f;assert(schedule.due(101,changed,7,1000,false));
    changed=light;changed.attenuationEnd+=.1f;assert(schedule.due(101,changed,7,1000,false));
    {
        auto native=light;native.sourceId=0xfec0000000000001ull;native.kind=2;
        auto moved=native;moved.position[0]+=.035f;
        assert(smallNativeCubeMotion(native,moved)&&!sameCube(native,moved));
        assert(!smallNativeCubeMotion(light,moved));
        moved.attenuationEnd+=.01f;assert(!smallNativeCubeMotion(native,moved));
        moved=native;moved.position[0]+=.2f;assert(!smallNativeCubeMotion(native,moved));
        native.attenuationEnd=moved.attenuationEnd=1.f;moved.position[0]=native.position[0]+.02f;
        assert(!smallNativeCubeMotion(native,moved));
    }
    changed=light;changed.diffuse[0]=.5f;assert(!schedule.due(101,changed,7,1000,false));
    changed=light;changed.attenuationStart+=.5f;changed.flags^=NorthlightLocalLights::CastShadow;
    assert(!schedule.due(101,changed,7,1000,false)&&schedule.due(133,changed,7,1000,false));
    // A failed partial update must never expose/reuse a half-old cube.
    schedule.invalidate();assert(schedule.due(101,light,7,1000,false));
    schedule.commit(UINT32_MAX-10,light,7);
    assert(!schedule.due(21,light,7,1000,false));
    assert(schedule.due(22,light,7,1000,false));
    unsigned updates=0,reuses=0;
    schedule.invalidate();
    for(uint32_t now=0;now<1000;now+=11){
        if(schedule.due(now,light,7,1000,false)){++updates;schedule.invalidate();schedule.commit(now,light,7);}
        else ++reuses;
    }
    assert(updates==31&&reuses==60);
    assert(holdSmallCube(false,100,5,0,250,1000));
    assert(!holdSmallCube(false,100,5,1,250,1000));
    assert(holdSmallCube(false,100,6,1,250,1000));
    assert(!holdSmallCube(false,100,5,0,251,1000));
    assert(!holdSmallCube(false,100,5,0,0,1000));
    assert(!holdSmallCube(false,100,5,0,20,0));
    assert(!holdSmallCube(false,200,5,0,250,1000));
    assert(!holdSmallCube(true,100,5,0,250,1000));
    assert(holdSmallMovingCube(false,65,5,0,250,1000,33));
    assert(!holdSmallMovingCube(false,66,5,0,250,1000,33));
    assert(!holdSmallMovingCube(false,40,5,0,251,1000,33));
    assert(!holdSmallMovingCube(true,40,5,0,250,1000,33));
    assert(!holdSmallMovingCube(false,100,5,0,250,1000,400));
    assert(holdSmallMovingCube(false,149,5,0,1000,1000,33,true));
    assert(!holdSmallMovingCube(false,150,5,0,1000,1000,33,true));
    assert(!holdSmallMovingCube(true,100,5,0,1000,1000,33,true));
    assert(!holdSmallMovingCube(false,100,6,0,1000,1000,33,true));
    assert(!holdSmallMovingCube(false,100,5,0,0,1000,33,true));
    {
        // 44 visible moving emitters at a 100 ms frame interval. All cubes
        // start complete. The exhausted budget may defer only alternate slots.
        constexpr unsigned lights=44, frames=12, cadence=100;
        unsigned redraws[2]={};
        for(unsigned overload=0;overload<2;++overload){
            std::array<RefreshSchedule,lights> cubes{};
            std::array<bool,lights> held{};
            for(unsigned slot=0;slot<lights;++slot){
                auto native=light;native.position[0]=0;native.sourceId=0xfec0000000000000ull+slot;
                cubes[slot].commit(0,native,1);
            }
            for(unsigned frame=1;frame<=frames;++frame){
                unsigned frameRedraws=0;
                for(unsigned slot=0;slot<lights;++slot){
                    auto& cube=cubes[slot];auto current=cube.light;current.position[0]=.02f*frame;
                    const unsigned now=frame*cadence;
                    assert(cube.due(now,current,1,1280,false));
                    held[slot]=smallNativeCubeMotion(cube.light,current)&&
                        holdSmallMovingCube(held[slot],now-cube.updatedAt,frame,slot,1000,1000,33,overload!=0);
                    if(!held[slot]){cube.commit(now,current,1);++frameRedraws;}
                }
                assert(frameRedraws==lights/(1+overload));
                redraws[overload]+=frameRedraws;
            }
        }
        std::cout<<"crowd point faces: "<<6*redraws[0]<<" -> "<<6*redraws[1]<<'\n';
    }
    float matrices[6][16];
    for(unsigned face=0;face<6;++face)assert(faceMatrix(light.position,.1f,light.attenuationEnd,face,matrices[face]));
    std::mt19937 rng(118);std::uniform_real_distribution<float> offset(-15,15),extent(0,.5f);
    size_t visibleChecks=0,referenceChecks=0;
    for(unsigned trial=0;trial<12000;++trial){
        float low[3],high[3];for(unsigned i=0;i<3;++i){low[i]=light.position[i]+offset(rng);high[i]=low[i]+extent(rng);}
        const auto mask=faceMask(low,high,true,matrices);
        assert(faceMask(low,high,false,matrices)==63);
        for(unsigned face=0;face<6;++face){
            assert(bool(mask&(1u<<face))==!clipReject(low,high,matrices[face]));++referenceChecks;
            // Independent homogeneous projection of interior and corner points:
            // every sampled point inside this face must retain the whole AABB.
            for(unsigned sample=0;sample<9;++sample){
                double clip[4]={};
                for(unsigned column=0;column<4;++column){clip[column]=matrices[face][12+column];
                    for(unsigned row=0;row<3;++row){double p=sample==8?(double(low[row])+high[row])*.5:(sample&(1u<<row))?high[row]:low[row];
                        clip[column]+=p*matrices[face][4*row+column];}}
                if(clip[0]>=-clip[3]&&clip[0]<=clip[3]&&clip[1]>=-clip[3]&&clip[1]<=clip[3]&&clip[2]>=0&&clip[2]<=clip[3]){
                    assert(mask&(1u<<face));++visibleChecks;
                }
            }
        }
    }
    float badLow[3]={NAN,0,0},high[3]={1,1,1};assert(faceMask(badLow,high,true,matrices)==63);
    assert(visibleChecks>1000);
    // 0.3.151 usable vs complete: a stale (cycling) schedule is due but its cube stays usable.
    {RefreshSchedule r;assert(!r.usable&&!r.complete);r.commit(5,light,7);assert(r.usable&&r.complete&&!r.due(5,light,7,1000,false));
     r.stale();assert(r.usable&&!r.complete&&r.due(5,light,7,1000,false));r.invalidate();assert(!r.usable&&!r.complete);}
    // Balanced face groups: disjoint, all six, at most n per group, ceil(6/n) groups, deterministic.
    unsigned partitions=0;
    for(unsigned n=0;n<=7;++n)for(unsigned trial=0;trial<200;++trial){
        unsigned weights[6];for(auto& w:weights)w=unsigned(rng()%3000);if(trial==0)for(auto& w:weights)w=0;
        unsigned masks[6],again[6];const unsigned groups=partitionFaces(n,weights,masks),per=n<1?1:n>6?6:n;
        assert(groups==(6+per-1)/per&&partitionFaces(n,weights,again)==groups);
        unsigned all=0;for(unsigned g=0;g<groups;++g){assert(masks[g]&&!(all&masks[g])&&unsigned(__builtin_popcount(masks[g]))<=per&&masks[g]==again[g]);all|=masks[g];}
        assert(all==63);if(per==6)assert(groups==1&&masks[0]==63);++partitions;}
    {unsigned crowd[6]={900,800,700,600,5,0},masks[6];
     // Crowds sit in the horizontal faces: the heavy faces are spread, never paired as +X/-X, +Y/-Y.
     assert(partitionFaces(3,crowd,masks)==2);unsigned load[2]={};for(unsigned g=0;g<2;++g)for(unsigned f=0;f<6;++f)if(masks[g]&(1u<<f))load[g]+=crowd[f];
     assert(std::max(load[0],load[1])<=1600&&std::max(load[0],load[1])<1500+700); /* naive (+X,-X,+Y)/(-Y,+Z,-Z): 2400/605 */
     assert(partitionFaces(2,crowd,masks)==3);for(unsigned g=0;g<3;++g)assert(__builtin_popcount(masks[g]&15)<=2&&!((masks[g]&3)==3));
     unsigned zero[6]={};assert(partitionFaces(2,zero,masks)==3&&masks[0]==(1u|8u)&&masks[1]==(2u|16u)&&masks[2]==(4u|32u));}
    // Face cycle: ceil(6/n) masks in order; completion only after the last; inactive = all six.
    {FaceCycle c;unsigned w[6]={};assert(!c.active()&&c.mask()==63&&c.advance());
     c.start(2,w,1234,9);assert(c.active()&&c.count==3&&c.startedAt==1234&&c.generation==9);unsigned seen=0;
     for(unsigned i=0;i<3;++i){const unsigned m=c.mask();assert(m&&!(seen&m));seen|=m;assert(c.advance()==(i==2));}
     assert(seen==63&&!c.active()&&c.mask()==63);c.start(6,w,1,1);assert(c.count==1&&c.mask()==63&&c.advance());
     c.start(1,w,1,1);assert(c.count==6);c.reset();assert(!c.active());}
    // Shared scheduling (point_shadow_schedule.h): the D3D9 renderPointShadow/renderPointShadows decisions.
    {using namespace NorthlightPointShadow;
     const NorthlightShadowRefreshBudget open(0,{}),spent(1,std::chrono::seconds(1));
     assert(!open.exhausted()&&spent.exhausted());
     RefreshSchedule prior;prior.commit(100,light,7);
     auto input=[&]{HoldInput in;in.previous=&prior;in.now=140;in.refreshMs=0;in.replayCount=1000;in.frame=5;in.slot=0;in.screenArea=250;in.fullArea=1000;return in;};
     {
      auto gear=light;gear.flags|=NorthlightLocalLights::Attached;
      gear.sourceId=0xfec0000000000001ull;
      RefreshSchedule map;map.commit(100,gear,7);
      auto in=input();in.previous=&map;
      auto update=[&]{return heldUpdate(in,gear,7,false,3);};
      for(unsigned frame=1;frame<=5;++frame){
          in.frame=frame;unsigned draws=0;
          for(in.slot=0;in.slot<24;++in.slot)draws+=update()==HeldUpdate::Refresh;
          assert(draws==4||draws==5);
      }
      in.frame=1;in.slot=0;
      assert(update()==HeldUpdate::Reuse);
      in.now=166;assert(update()==HeldUpdate::Refresh);
      map.updatedAt=0xfffffff0u;in.now=25;assert(update()==HeldUpdate::Reuse);
      assert(heldUpdate(in,gear,7,true,3)==HeldUpdate::Refresh);
      assert(heldUpdate(in,gear,8,false,3)==HeldUpdate::Refresh);
      assert(heldUpdate(in,gear,7,false,0)==HeldUpdate::Default);
      in.lightChanged=true;assert(update()==HeldUpdate::Refresh);
      in.smallMotion=true;gear.position[1]+=.02f;assert(update()==HeldUpdate::Reuse);
      gear.position[1]+=.03f;assert(update()==HeldUpdate::Refresh);
      gear=map.light;++gear.sourceId;assert(update()==HeldUpdate::Refresh);
      gear=map.light;++gear.attenuationEnd;assert(update()==HeldUpdate::Refresh);
      gear=map.light;map.stale();assert(update()==HeldUpdate::Refresh);
      in.replayCount=255;assert(update()==HeldUpdate::Default);
      in.replayCount=256;in.refreshMs=66;assert(update()==HeldUpdate::Default);
      in.refreshMs=0;gear=light;assert(update()==HeldUpdate::Default);
     }
     // Grouped and indirect hosts have no one-draw-per-caster replay count.
     // Physical slots must survive a reorder, a new arrival and packing
     // across the 8-wide and 32-wide material paths.
     {
      std::array<NorthlightLocalLights::Light,MaxLights> lamps{};
      for(unsigned i=0;i<lamps.size();++i){
          lamps[i]=light;
          lamps[i].sourceId=0xfec0000000000001ull+i;
          if(i<HeldLimit)lamps[i].flags|=NorthlightLocalLights::Attached;
      }
      HeldCubeBatch plan;
      auto prepare=[&](unsigned time,unsigned count=37,unsigned budget=3){
          plan.prepare(lamps.data(),count,time,0,budget);
          std::array<bool,MaxLights> used{},drawn{};
          for(unsigned i=0;i<plan.count;++i){
              assert(plan.draw[i]<count&&!drawn[plan.draw[i]]);
              drawn[plan.draw[i]]=true;
          }
          for(unsigned i=0;i<count;++i){
              const unsigned slot=plan.physical[i];
              assert(slot<count&&!used[slot]);used[slot]=true;
              const auto& old=plan.history[slot];
              if(!drawn[i]){
                  assert(heldEmitter(lamps[i])&&old.complete&&old.usable&&old.light.sourceId==lamps[i].sourceId);
                  assert(time-old.updatedAt<66);
              }else if(old.usable)assert(sameCube(lamps[i],old.light)&&old.updatedAt==time);
          }
          return plan.count;
      };
      assert(prepare(100)==37);
      std::swap(lamps[0],lamps[20]);
      lamps[0].position[1]+=.02f;
      assert(prepare(116)==18);
      assert(plan.physical[0]==20&&plan.history[20].updatedAt==100);
      assert(plan.history[20].light.position[1]!=lamps[0].position[1]);
      lamps[0].position[1]+=.03f;
      lamps[2].sourceId+=1000;
      prepare(132);
      assert(plan.history[plan.physical[0]].updatedAt==132);
      assert(plan.history[plan.physical[2]].updatedAt==132);
      assert(prepare(198)==37); // every deadline expired
      plan.reset();assert(prepare(200)==37);
      assert(prepare(201,7)==7);
      assert(prepare(202,24)==24);
      plan.contiguous(24); // failure to allocate individual clear views
      for(unsigned i=0;i<24;++i)assert(plan.physical[i]==i&&!plan.history[i].usable);
      assert(prepare(203,24)==24);
      assert(prepare(204,24,0)==24);
      assert(prepare(205,0)==0);
      std::mt19937 shuffleSeed(101);
      for(unsigned i=0;i<100;++i){
          std::shuffle(lamps.begin(),lamps.end(),shuffleSeed);
          prepare(208+i*8,1+i%48);
      }
     }
     // period: 33 ms from 256 replays, else the configured interval; age is now-updatedAt.
     {auto in=input();assert(holdDecision(in,open).period==33&&holdDecision(in,open).age==40);
      in.replayCount=255;assert(holdDecision(in,open).period==0);in.refreshMs=50;assert(holdDecision(in,open).period==50);
      in.replayCount=256;in.refreshMs=10;assert(holdDecision(in,open).period==33);}
     // budget hold: only an exhausted budget, once, within period+33 ms.
     {auto in=input();in.replayCount=256;in.screenArea=0; /* adaptive off: area 0 never holds */
      assert(!holdDecision(in,open).hold&&holdDecision(in,spent).hold&&!holdDecision(in,spent).adaptive);
      in.previouslyHeld=true;assert(!holdDecision(in,spent).hold);
      in.previouslyHeld=false;in.now=100+33+33;assert(!holdDecision(in,spent).hold);in.now=100+65;assert(holdDecision(in,spent).hold);}
     // adaptive hold of a small unchanged cube (alternating slots), never with adaptive refresh off or a changed light.
     {auto in=input();in.now=200;in.adaptiveRefresh=true;
      auto h=holdDecision(in,open);assert(h.hold&&h.adaptive&&!h.adaptiveMotion);
      in.slot=1;assert(!holdDecision(in,open).hold);in.slot=0;
      in.adaptiveRefresh=false;assert(!holdDecision(in,open).hold);in.adaptiveRefresh=true;
      in.lightChanged=true;assert(!holdDecision(in,open).hold);}
     // adaptive moving hold (small native motion), crowd overload extends the window; the short hold needs age<period.
     {auto native=light;native.sourceId=0xfec0000000000001ull;prior.commit(100,native,7);
      auto in=input();in.now=165;in.adaptiveRefresh=in.adaptiveMotionEnabled=in.smallMotion=in.lightChanged=true;in.screenArea=250;in.replayCount=1000;
      auto h=holdDecision(in,open);assert(h.hold&&h.adaptive&&h.adaptiveMotion);
      in.adaptiveMotionEnabled=false;in.now=120;assert(!holdDecision(in,open).adaptive); /* motion hold disabled: the bare small-motion rule needs age<period */
      in.replayCount=300;in.refreshMs=0;assert(holdDecision(in,open).hold&&!holdDecision(in,open).adaptive); /* age 20 < 33 */
      in.now=240;in.adaptiveMotionEnabled=true;assert(!holdDecision(in,open).adaptiveMotion&&holdDecision(in,spent).adaptiveMotion); /* age 140: only the overloaded window */
      prior.commit(100,light,7);}
     // face cycling 1..6: a changed or unusable cube takes all six; an unchanged usable one cycles ceil(6/n) groups.
     for(unsigned n=1;n<=6;++n){RefreshSchedule s;FaceCycle c;unsigned w[6]={};
      auto pick=chooseFaces(s,c,n,w,false,true,10,7);assert(!pick.cycling&&pick.faces==63&&!s.usable&&!c.active()); /* not usable yet */
      s.commit(10,light,7);
      pick=chooseFaces(s,c,n,w,true,true,50,7);assert(!pick.cycling&&pick.faces==63&&!s.usable);s.commit(10,light,7);
      pick=chooseFaces(s,c,n,w,false,false,50,7);assert(!pick.cycling&&pick.faces==63);s.commit(10,light,7);
      pick=chooseFaces(s,c,n,w,false,true,50,7);
      if(n==6){assert(!pick.cycling&&pick.faces==63&&!s.usable);continue;}
      assert(pick.cycling&&c.active()&&c.startedAt==50&&s.usable&&!s.complete&&pick.faces==c.mask()&&pick.faces!=63&&c.count==(6+n-1)/n);}
     // cold-cube cap: 1 with >=256 replays (and replays on), else 2; a cold cube over the cap is deferred.
     assert(coldCubeLimit(true,256)==1&&coldCubeLimit(true,1000)==1&&coldCubeLimit(true,255)==2&&coldCubeLimit(false,1000)==2&&coldCubeLimit(true,0)==2);
     assert(!deferCold(false,5,1)&&!deferCold(true,0,1)&&deferCold(true,1,1)&&!deferCold(true,1,2)&&deferCold(true,2,2));
     // attached inner radius: only for an Attached light, scaled from percent.
     {auto held=light;assert(attachedInner(held,40)==0.f);held.flags|=NorthlightLocalLights::Attached;
      assert(attachedInner(held,40)==40*.01f&&attachedInner(held,0)==0.f&&attachedInner(held,200)==200*.01f);}
    }
    // Static face content: non-terrain records inside the sphere, per face (the batch predicate).
    {using namespace NorthlightLocalShadowSignature;NorthlightLocalLights::Light lamp=light;lamp.position[0]=lamp.position[1]=lamp.position[2]=0;lamp.attenuationEnd=10;
     float m[6][16];for(unsigned face=0;face<6;++face)assert(faceMatrix(lamp.position,.1f,lamp.attenuationEnd,face,m[face]));
     auto record=[](NorthlightGI::Vec3 lo,NorthlightGI::Vec3 hi,uint32_t seed,bool terrain=false){Record r;r.low=lo;r.high=hi;Hasher h;h.word(seed);r.content=h.finish(1);r.terrain=terrain;return r;};
     Records records={record({4,-.5f,-.5f},{5,.5f,.5f},1),record({-5,-.5f,-.5f},{-4,.5f,.5f},2),record({-.5f,-.5f,6},{.5f,.5f,7},3),
                      record({4,-.5f,-.5f},{5,.5f,.5f},4,true),record({30,0,0},{31,1,1},5),record({2,2,2},{3,3,3},6)};
     Digest base[6];faceContent(records,lamp,m,base);
     assert(base[0].triangles==2&&base[1].triangles==1&&base[4].triangles==2); /* +X: 1 and the +x+y+z corner box; terrain and the far box never count */
     unsigned withCorner=0;for(unsigned f=0;f<6;++f)withCorner+=!clipReject(&records[5].low.x,&records[5].high.x,m[f]);
     unsigned total=0;for(const auto& d:base)total+=unsigned(d.triangles);assert(total==1+1+1+withCorner);
     auto swapped=records;std::reverse(swapped.begin(),swapped.end());Digest same[6];faceContent(swapped,lamp,m,same);for(unsigned f=0;f<6;++f)assert(same[f]==base[f]);
     auto changed=records;changed[0]=record({4,-.5f,-.5f},{5,.5f,.5f},99);Digest after[6];faceContent(changed,lamp,m,after);
     for(unsigned f=0;f<6;++f)assert((after[f]!=base[f])==bool(!clipReject(&records[0].low.x,&records[0].high.x,m[f])));
     changed=records;changed[3].content.words[0]^=1;changed[4].content.words[0]^=1;faceContent(changed,lamp,m,after);for(unsigned f=0;f<6;++f)assert(after[f]==base[f]); /* terrain/outside: no rebuild */
     NorthlightGI::Vec3 bad={NAN,0,0};assert(!recordOutsideSphere(bad,{1,1,1},lamp)); /* invalid boxes fail open */
     const FaceClip projection(m);
     assert(staticCasterFaces(projection,lamp,bad,{1,1,1})==63);
     assert(staticCasterFaces(projection,lamp,{2,2,2},{3,3,3})==((1u<<0)|(1u<<2)|(1u<<4)));
     assert(!staticCasterFaces(projection,lamp,{8,8,8},{9,9,9}));
     // D3D11 placement bounds and Vulkan triangle bounds both preserve input
     // order through a partial final range, a serial pass and buffer reuse.
     {
         NorthlightJobs::System jobs;
         std::vector<uint8_t> expected,masks;
         const auto classify=[&](size_t i){
             const auto& r=records[i%records.size()];
             return staticCasterFaces(projection,lamp,r.low,r.high);
         };
         constexpr size_t count=4099;
         for(size_t i=0;i<count;++i)expected.push_back(uint8_t(classify(i)));
         assert(classifyMasks(nullptr,count,1024,masks,classify)&&masks==expected);
         assert(jobs.startWithWorkers(3));
         std::fill(masks.begin(),masks.end(),255);
         assert(classifyMasks(&jobs,count,1024,masks,classify)&&masks==expected);
         assert(classifyMasks(&jobs,1,1024,masks,classify)&&masks.size()==1&&masks[0]==expected[0]);
         assert(!classifyMasks(&jobs,SIZE_MAX,1024,masks,classify)&&masks.empty());
     }
     // LocalShadowPS keeps a fragment iff |offset|^2 <= R^2, offset rebuilt from the face clip
     // position in float (x+h*w, y-h*w, w). Every kept fragment's record meets the digest sphere,
     // and the digest margin is tight (1%).
     {std::uniform_real_distribution<float> coordinate(-12,12);unsigned kept=0;const float h=1.f/256;
      for(unsigned trial=0;trial<200000;++trial){const float q[3]={coordinate(rng),coordinate(rng),coordinate(rng)};
        for(unsigned face=0;face<6;++face){float c[4];for(unsigned col=0;col<4;++col)c[col]=q[0]*m[face][col]+q[1]*m[face][4+col]+q[2]*m[face][8+col]+m[face][12+col];
            if(c[3]<.1f||std::fabs(c[0])>c[3]||std::fabs(c[1])>c[3]||c[2]<0||c[2]>c[3])continue; /* not rasterized in this face */
            const float o[3]={c[0]+h*c[3],c[1]-h*c[3],c[3]};
            if(lamp.attenuationEnd*lamp.attenuationEnd-(o[0]*o[0]+o[1]*o[1]+o[2]*o[2])<0)continue;++kept;
            const NorthlightGI::Vec3 point{q[0],q[1],q[2]};
            assert(!recordOutsideSphere(point,point,lamp,FaceContentSphereMargin));
            assert(staticCasterFaces(projection,lamp,point,point)&(1u<<face));}}
      assert(kept>10000);}
     assert(!recordOutsideSphere({10.05f,0,0},{11,1,1},lamp,FaceContentSphereMargin)&&recordOutsideSphere({10.2f,0,0},{11,1,1},lamp,FaceContentSphereMargin));
     // staleFaces: content, not the generation, decides; unknown records keep the generation rule.
     bool known[6]={true,true,true,true,true,true},unknown[6]={};uint64_t serial[6]={7,7,7,7,7,7};Digest none[6];
     assert(staleFaces(base,known,serial,base,8)==0);           /* a mesh commit elsewhere: no face redrawn */
     faceContent(changed=records,lamp,m,after);changed[2]=record({-.5f,-.5f,6},{.5f,.5f,7},77);faceContent(changed,lamp,m,after);
     assert(staleFaces(base,known,serial,after,8)==(1u<<4));  /* only +Z */
     assert(staleFaces(base,known,serial,nullptr,8)==63); /* records lost at a commit: redraw */
     assert(staleFaces(none,unknown,serial,nullptr,7)==0&&staleFaces(none,unknown,serial,nullptr,8)==63&&staleFaces(none,unknown,serial,base,8)==63);}
    // Renderer protocol (world_point_rendering.inl renderPointShadow) for one lamp over frames:
    // faces drawn per frame, commit time, and the capture-skip prediction (due).
    unsigned cycleFrames=0;
    for(unsigned n:{6u,4u,3u,2u,1u}){RefreshSchedule sched;FaceCycle cycle;unsigned weights[6]={};bool cacheValid=false;auto lamp=light;
        auto frame=[&](uint32_t now,bool fresh,unsigned& faces)->bool{ /* false: reused, nothing drawn */
            const bool lightChanged=sched.light.sourceId!=lamp.sourceId||sched.light.attenuationEnd!=lamp.attenuationEnd||std::memcmp(sched.light.position,lamp.position,12);
            faces=0;if(!fresh)return false;
            if(!sched.due(now,lamp,7,1000,!cacheValid||lightChanged))return false;
            const bool cycling=n<6&&sched.usable&&!lightChanged&&cacheValid;
            faces=63;if(cycling){if(!cycle.active())cycle.start(n,weights,now,7);faces=cycle.mask();sched.stale();}else{cycle.reset();sched.invalidate();}
            for(unsigned f=0;f<6;++f)if(faces&(1u<<f))weights[f]=f<4?100:1;
            cacheValid=true;
            if(cycling&&!cycle.advance())return true;
            sched.commit(cycling?cycle.startedAt:now,lamp,7);return true;};
        unsigned faces=0;assert(frame(0,true,faces)&&faces==63&&sched.complete); /* first light: all six in one frame */
        assert(!frame(10,true,faces)); /* within 33 ms */
        uint32_t now=40;unsigned seen=0,frames=0;
        do{assert(frame(now,true,faces)&&faces&&!(seen&faces));seen|=faces;++frames;++now;
            if(seen!=63){assert(!sched.complete&&sched.usable&&sched.due(now,lamp,7,1000,false)); /* prediction stays true */
                unsigned before=cycle.next;assert(!frame(now,false,faces)&&faces==0&&cycle.next==before);++now;}} /* no replays: no progress */
        while(seen!=63);
        assert(frames==(6+n-1)/n&&sched.complete&&sched.updatedAt==40&&!sched.due(40+32,lamp,7,1000,false)&&sched.due(40+33,lamp,7,1000,false));
        cycleFrames+=frames;
        if(n<6){now=200;assert(frame(now,true,faces)&&faces!=63);lamp.position[0]+=.5f; /* moved mid-cycle: all six at once */
            assert(frame(now+1,true,faces)&&faces==63&&sched.complete&&!cycle.active());}
    }
    assert(cycleFrames==1+2+2+3+6);
    std::cout<<"point face cycles passed: "<<partitions<<" balanced partitions; 6 = one frame of 63; prediction due while incomplete; no progress without replays; moved light redraws six; per-face content digests\n";
    std::cout<<"point schedule passed: source/map-resource/generation/position/range changes, failure, wrap; "
             <<updates<<" complete updates + "<<reuses<<" reuses at 91 input frames; "
             <<referenceChecks<<" legacy face decisions and "<<visibleChecks<<" visible-point enclosure checks\n";
}
