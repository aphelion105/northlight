#include "point_light_shadow.h"
#include "local_light_selection.h"
#include <cassert>
#include <cstdio>
#include <map>
#include <vector>
using namespace NorthlightPointShadow;
using Light=NorthlightLocalLights::Light;
static Light lamp(uint64_t id,float z=10,float color=1){
    return {{0,0,z},{color,color*.5f,color*.2f},0,6,id,3,NorthlightLocalLights::CastShadow};
}
int main(){
    float camera[3]={},inverse[16]={},projection[3]={1,1,1};
    {
        std::vector<Light> lights;
        for(unsigned kind:{1u,2u,3u}){
            auto small=lamp(kind);small.kind=kind;small.attenuationEnd=5;
            if(kind==1)small.flags|=NorthlightLocalLights::Baked;
            lights.push_back(small);
            assert(NorthlightLocalLights::valid(small)&&eligible(small));
            small.attenuationEnd=.11f;assert(!eligible(small));
            small.attenuationEnd=.12f;assert(eligible(small));
        }
        auto candle=lamp(4);candle.attenuationEnd=32;
        candle.flags|=NorthlightLocalLights::CandlePulse;lights.push_back(candle);
        auto unshadowedWmo=lamp(6);
        unshadowedWmo.kind=1;
        unshadowedWmo.flags=NorthlightLocalLights::Baked;
        assert(NorthlightLocalLights::valid(unshadowedWmo)&&!eligible(unshadowedWmo));
        lights.push_back(unshadowedWmo);
        // Old caches may still request candle shadows; illumination survives.
        assert(selectMany(lights.data(),lights.size(),camera,16).count==3);
        const auto direct=NorthlightLocalLightSelection::select(lights,camera);
        assert(direct.count==lights.size());
        for(unsigned i=0;i<direct.count;++i)assert(direct.color[i][0]>0);
        lights.push_back(lamp(5));
        const auto shadows=selectMany(lights.data(),lights.size(),camera,16);
        assert(shadows.count==4&&lights[shadows.index[0]].sourceId==5);
        SelectionTracker tracker;auto slots=tracker.update(&lights.back(),1,camera,1,100);
        assert(slots[0].index==0);
        lights.back().attenuationEnd=.1f;
        slots=tracker.update(&lights.back(),1,camera,1,116);
        assert(slots[0].index<0); // No stale correction below the cube's near plane.
    }
    for(unsigned i=0;i<16;i+=5)inverse[i]=1;
    auto view=NorthlightLocalLightScissor::view(inverse,projection,.1f,.1f,512,512);assert(view.valid);
    {
        std::vector<Light> lights;
        // Last arrivals displace lower-ranked held lights, never the dim lamp.
        lights.push_back(lamp(100,10,.01f));
        for(unsigned i=0;i<40;++i){
            auto gear=lamp(0xfec0000000000001ull+i,10,float(i+1)/40);
            gear.kind=2;
            gear.flags|=NorthlightLocalLights::Attached;
            lights.push_back(gear);
        }
        const auto all=selectMany(lights.data(),lights.size(),camera,64);
        assert(all.count==41);
        const auto capped=selectMany(lights.data(),lights.size(),camera,64,{},48,false,&view,nullptr,HeldLimit);
        assert(capped.count==25&&capped.index[24]==0);
        for(int i=0;i<24;++i)assert(capped.index[i]==40-i);
        SelectionTracker tracker;
        auto update=[&](unsigned now,unsigned limit){
            auto slots=tracker.update(lights.data(),lights.size(),camera,limit,now,&view,48,nullptr,HeldLimit);
            unsigned held=0,total=0;
            for(const auto& s:slots)if(s.index>=0){
                ++total;
                held+=heldEmitter(lights[s.index]);
            }
            assert(total<=limit&&held<=24);
            return total;
        };
        assert(update(100,64)==25);
        // Fading and off-screen sources still occupy slots while replacements arrive.
        for(int i=1;i<=16;++i)lights[i].diffuse[0]=4;
        assert(update(116,64)==25);
        for(int i=25;i<=40;++i)lights[i].position[0]=100;
        for(unsigned now=132;now<=520;now+=16)update(now,64);
        assert(update(536,64)==25);
        assert(update(552,8)==8);
    }
    {
        namespace S=NorthlightLocalLightScissor;
        SelectionTracker reference,reused;
        for(unsigned frame=0;frame<128;++frame){
            Light lights[32];S::Rect rects[32];
            for(unsigned i=0;i<32;++i){
                auto& light=lights[i];light=lamp(1+(i+frame)%32);
                light.position[0]=float(int((light.sourceId+frame)%64)-32);
                float sphere[]={light.position[0],light.position[1],light.position[2],light.attenuationEnd};
                S::Bounds bounds;S::add(view,sphere,bounds);rects[i]=S::rect(view,bounds);
            }
            const auto before=reference.update(lights,32,camera,16,frame*64,&view);
            const auto after=reused.update(lights,32,camera,16,frame*64,&view,48,rects);
            for(unsigned i=0;i<MaxLights;++i){
                assert(before[i].index==after[i].index&&before[i].gain==after[i].gain);
                assert(reference.entries[i].hidden==reused.entries[i].hidden);
            }
        }
    }
    // Both lamps cross the near plane. One is completely lateral, while
    // the other still touches screen rays despite its offscreen centre.
    for(unsigned axis:{0u,1u})for(float sign:{-1.f,1.f}){
        Light pair[]={lamp(101,.9f,16),lamp(102,.9f)};
        for(auto& light:pair)light.attenuationEnd=1;
        pair[0].position[axis]=sign*3.f;pair[1].position[axis]=sign*1.25f;
        assert(!visible(pair[0],&view)&&visible(pair[1],&view));
        const auto picks=selectMany(pair,2,camera,1,{},48,false,&view);
        assert(picks.count==1&&picks.index[0]==1);
        assert(visible(pair[0],nullptr));
    }
    // Brighter/closer bulbs behind the camera used to exhaust the budget even
    // though the production pass then refused to draw any of their cubes.
    for(unsigned limit:{4u,16u,30u,64u,128u}){
        std::vector<Light> lights;for(unsigned i=0;i<limit;++i)lights.push_back(lamp(i,-10,16));
        for(unsigned i=0;i<limit;++i)lights.push_back(lamp(1000+i));
        const auto old=selectMany(lights.data(),lights.size(),camera,limit);
        for(unsigned i=0;i<old.count;++i)assert(lights[old.index[i]].position[2]<0);
        const auto visiblePicks=selectMany(lights.data(),lights.size(),camera,limit,{},48,false,&view);
        assert(visiblePicks.count==limit);
        for(unsigned i=0;i<visiblePicks.count;++i)assert(lights[visiblePicks.index[i]].sourceId>=1000);
        auto invalid=view;invalid.valid=false;
        const auto fallback=selectMany(lights.data(),lights.size(),camera,limit,{},48,false,&invalid);
        assert(fallback.count==old.count);for(unsigned i=0;i<old.count;++i)assert(fallback.index[i]==old.index[i]);
    }
    // Distance is measured to the influence sphere, including the exact edge.
    for(float range:{8.f,48.f,96.f,192.f}){
        Light edge=lamp(1,range+10);edge.attenuationEnd=10;
        assert(selectMany(&edge,1,camera,16,{},range,false,&view).count==1);
        edge.position[2]+=.01f;
        assert(selectMany(&edge,1,camera,16,{},range,false,&view).count==0);
        edge.position[2]=range+5;
        assert(selectMany(&edge,1,camera,16,{},range,false,&view).count==1);
    }
    {
        SelectionTracker tracker;Light distant=lamp(1,80);distant.attenuationEnd=10;
        assert(tracker.update(&distant,1,camera,16,100,&view)[0].index<0); // default 48
        auto slots=tracker.update(&distant,1,camera,16,116,&view,96);
        assert(slots[0].index==0&&std::fabs(slots[0].gain-.08f)<1e-6f);
        for(unsigned now=132;now<=324;now+=16)slots=tracker.update(&distant,1,camera,16,now,&view,96);
        assert(slots[0].gain==1);
        slots=tracker.update(&distant,1,camera,16,340,&view,8);
        assert(slots[0].index==0&&std::fabs(slots[0].gain-.92f)<1e-6f);
        for(unsigned now=356;now<=548;now+=16)slots=tracker.update(&distant,1,camera,16,now,&view,8);
        for(const auto& slot:slots)assert(slot.index<0);
    }
    // Shadows fade smoothly over the outer distance band instead of popping 0<->1 on a single step.
    for(float range:{8.f,24.f,36.f,48.f,96.f}){
        const float width=std::min(12.f,range*.25f),reach=range+10.f;
        Light l=lamp(42,reach-width);l.attenuationEnd=10;
        SelectionTracker tracker;
        auto slots=tracker.update(&l,1,camera,16,100,&view,range);
        assert(slots[0].index==0&&slots[0].gain==1.f);
        l.position[2]=reach-width*.5f;
        for(unsigned now=116;now<=400;now+=16)slots=tracker.update(&l,1,camera,16,now,&view,range);
        assert(slots[0].index==0&&std::fabs(slots[0].gain-.5f)<1e-3f);
        l.position[2]=reach-.25f;
        for(unsigned now=416;now<=700;now+=16)slots=tracker.update(&l,1,camera,16,now,&view,range);
        assert(slots[0].index==0&&slots[0].gain>0.f&&slots[0].gain<.05f);
        const float nearEdge=slots[0].gain;
        l.position[2]=reach+.25f;
        slots=tracker.update(&l,1,camera,16,716,&view,range);
        assert(slots[0].index<0||(slots[0].gain<=nearEdge));
        l.position[2]=reach-.25f;
        slots=tracker.update(&l,1,camera,16,732,&view,range);
        assert(slots[0].index==0&&slots[0].gain<=nearEdge+1e-4f);
        // Turning a light inside the fade band into view uses its distance-faded gain, not 1.
        SelectionTracker fresh;
        l.position[2]=reach-width*.5f;
        slots=fresh.update(&l,1,camera,16,100,&view,range);
        assert(slots[0].index==0&&std::fabs(slots[0].gain-.5f)<1e-3f);
    }
    {   // Turning back needs full gain on the first successful draw, even
        // if the renderer discarded dynamic faces while the lamp was hidden.
        SelectionTracker tracker;Light front=lamp(7,10),behind=lamp(7,-10);
        std::array<SelectionTracker::Slot,MaxLights> slots{};
        for(uint32_t now=100;now<=400;now+=16)slots=tracker.update(&front,1,camera,4,now,&view);
        assert(slots[0].index==0&&slots[0].gain==1);
        for(uint32_t now=416;now<=1400;now+=16){
            slots=tracker.update(&behind,1,camera,4,now,&view);
            assert(slots[0].index==0&&slots[0].gain==1&&tracker.entries[0].id==7);
            tracker.defer(0);
        }
        slots=tracker.update(&front,1,camera,4,1416,&view);
        assert(slots[0].index==0&&slots[0].gain==1);
        for(uint32_t now=1432;now<=1432+SelectionTracker::HoldMs;now+=16)slots=tracker.update(&behind,1,camera,4,now,&view);
        slots=tracker.update(&behind,1,camera,4,1448+SelectionTracker::HoldMs,&view);
        assert(slots[0].index<0&&!tracker.entries[0].occupied);
        SelectionTracker full;Light pair[]={lamp(8,10),lamp(9,10)};
        for(uint32_t now=100;now<=400;now+=16)full.update(pair,1,camera,1,now,&view);
        pair[0]=lamp(8,-10);
        slots=full.update(pair,2,camera,1,416,&view);
        assert(full.entries[0].id==9&&slots[0].index==1);
    }
    {   // A lamp turning into view is already lit, so its first visible frame needs the whole shadow.
        const Light front=lamp(7,10),behind=lamp(7,-10),other=lamp(8,10);
        const auto slotOf=[](const SelectionTracker& t,uint64_t id){
            unsigned i=0;while(i<MaxLights&&!(t.entries[i].occupied&&t.entries[i].id==id))++i;return i;};
        SelectionTracker dropped;   // the light cap removed it from the list while it was off screen
        for(uint32_t now=100;now<=400;now+=16)dropped.update(&front,1,camera,4,now,&view);
        dropped.update(&other,1,camera,4,416,&view);
        assert(slotOf(dropped,7)==MaxLights);
        const Light both[]={other,front};
        auto slots=dropped.update(both,2,camera,4,432,&view);
        assert(slots[slotOf(dropped,7)].gain==1);
        SelectionTracker expired;   // listed, but off screen for longer than HoldMs
        const Light away[]={other,behind};
        for(uint32_t now=100;now<=200+SelectionTracker::HoldMs;now+=16)expired.update(away,2,camera,4,now,&view);
        assert(slotOf(expired,7)==MaxLights);
        slots=expired.update(both,2,camera,4,216+SelectionTracker::HoldMs,&view);
        assert(slots[slotOf(expired,7)].gain==1);
        SelectionTracker partial;   // turned away before its fade finished
        partial.update(&other,1,camera,4,100,&view);
        partial.update(both,2,camera,1,116,&view);   // no free slot: visible without a shadow
        slots=partial.update(both,2,camera,4,132,&view);
        assert(slots[slotOf(partial,7)].gain<.1f);   // already on screen: fade, do not pop
        partial.update(away,2,camera,4,148,&view);
        slots=partial.update(both,2,camera,4,164,&view);
        assert(slots[slotOf(partial,7)].gain==1);
    }
    unsigned transitions=0;
    for(unsigned limit:{4u,16u,30u,64u,128u}){
        SelectionTracker tracker;std::vector<Light> lights;
        for(unsigned i=0;i<=limit;++i)lights.push_back(lamp(i,10,i==limit?.01f:1.f));
        auto slots=tracker.update(lights.data(),lights.size(),camera,limit,100,&view);
        std::map<uint64_t,float> previous;
        for(const auto& s:slots)if(s.index>=0){assert(s.gain==1);previous[lights[s.index].sourceId]=s.gain;}
        assert(previous.size()==limit&&previous.count(0)); // authored zero is a valid identity
        std::reverse(lights.begin(),lights.end());
        const auto reordered=tracker.update(lights.data(),lights.size(),camera,limit,100,&view);
        for(unsigned i=0;i<MaxLights;++i)if(slots[i].index>=0)
            assert(reordered[i].index>=0&&lights[reordered[i].index].sourceId==tracker.entries[i].id&&reordered[i].gain==1);
        lights.front().diffuse[0]=16; // a competing source overtakes an incumbent
        for(uint32_t now=116;now<=900;now+=16){
            slots=tracker.update(lights.data(),lights.size(),camera,limit,now,&view);
            std::map<uint64_t,float> current;
            for(const auto& s:slots)if(s.index>=0){assert(s.gain>=0&&s.gain<=1);assert(current.emplace(lights[s.index].sourceId,s.gain).second);}
            assert(current.size()<=limit);
            for(const auto& e:previous)assert(std::fabs(e.second-current[e.first])<=.08001f);
            for(const auto& e:current)assert(std::fabs(e.second-previous[e.first])<=.08001f);
            previous=current;++transitions;
        }
        assert(previous[limit]==1); // the new source eventually owns a full correction
        slots=tracker.update(lights.data(),lights.size(),camera,16,916,&view);
        unsigned resident=0;for(const auto& s:slots)resident+=s.index>=0;assert(resident<=16);
        // Capture/resource refusal must restart the fade, never reveal a full
        // correction the moment a deferred cube becomes ready.
        for(unsigned i=0;i<MaxLights;++i)if(slots[i].index>=0)tracker.defer(i);
        slots=tracker.update(lights.data(),lights.size(),camera,16,932,&view);
        for(const auto& s:slots)if(s.index>=0)assert(s.gain<=.08001f);
        lights.clear();slots=tracker.update(nullptr,0,camera,16,948,&view);
        for(const auto& s:slots)assert(s.index<0); // no stale LocalDirect subtraction
        tracker.reset();lights={lamp(0)};
        tracker.update(lights.data(),1,camera,16,UINT32_MAX-7,&view);tracker.defer(0);
        slots=tracker.update(lights.data(),1,camera,16,8,&view);assert(std::fabs(slots[0].gain-.08f)<1e-6f);
    }
    std::printf("PASS visible shadow selection: 8/48/96/192 yard edges and live distance fades, 4/16/30/64/128 limits, %u bounded transitions, identity/order, shrink, capture refusal, missing sources, tick wrap\n",transitions);
}
