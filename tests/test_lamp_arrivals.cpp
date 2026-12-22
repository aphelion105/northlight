#include "lamp_arrivals.h"
#include "../src/lights/local_light_selection.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

// A ring of near lamps around the camera and more far ones than the selection holds, seen by a camera that turns.
static std::vector<NorthlightLocalLights::Light> town(){
    std::vector<NorthlightLocalLights::Light> out;
    const auto add=[&](float angle,float distance){
        NorthlightLocalLights::Light l{};
        l.position[0]=std::cos(angle)*distance;l.position[1]=std::sin(angle)*distance;l.position[2]=0;
        l.attenuationStart=1;l.attenuationEnd=5;l.diffuse[0]=l.diffuse[1]=l.diffuse[2]=1;
        l.sourceId=out.size()+1;l.kind=3;l.flags=NorthlightLocalLights::CastShadow;
        out.push_back(l);
    };
    for(int i=0;i<12;++i)add(float(i)*.5236f,20);
    for(int i=0;i<240;++i)add(float(i)*.0262f,100);
    return out;
}
static float dimmest(float degreesPerSecond){
    const auto lights=town();
    NorthlightLocalLightSelection::Tracker tracker;
    nlvk::LampArrivals arrivals;
    float worst=1;
    constexpr float dt=1/120.f;
    for(int frame=0;frame<720;++frame){
        const float yaw=float(frame)*dt*degreesPerSecond*3.14159265f/180,x=std::cos(yaw),y=std::sin(yaw);
        const float inverseView[16]={y,-x,0,0, 0,0,1,0, x,y,0,0, 0,0,0,1},projection[3]={1,1.78f,1};
        const auto view=NorthlightLocalLightScissor::view(inverseView,projection,.2f,.1f,1280,720);
        arrivals.begin(view);
        arrivals.add(lights.data(),lights.size());
        const auto lamps=tracker.update(lights,inverseView+12,64,dt,frame>0,&view,nullptr,0,arrivals.ids.data(),unsigned(arrivals.ids.size()));
        if(frame<120)continue;
        for(unsigned i=0;i<12;++i)if(NorthlightPointShadow::visible(lights[i],&view)){
            float shown=0;
            for(unsigned k=0;k<lamps.count;++k)if(lamps.sources[k].sourceId==lights[i].sourceId)shown=lamps.sources[k].diffuse[0];
            worst=std::min(worst,shown);
        }
    }
    return worst;
}
static void check(bool ok,const char* what,float value){
    std::printf("%s: %.2f\n",what,value);
    if(!ok){std::printf("FAILED\n");std::exit(1);}
}
int main(){
    for(const float speed:{45.f,180.f,360.f,720.f}){
        const float shown=dimmest(speed);
        check(shown>.95f,"dimmest near lamp on screen while turning",shown);
    }
    // A lamp that stays on screen keeps its fade, and the first view has nothing to compare with.
    const auto lights=town();
    const float inverseView[16]={0,-1,0,0, 0,0,1,0, 1,0,0,0, 0,0,0,1},projection[3]={1,1.78f,1};
    const auto view=NorthlightLocalLightScissor::view(inverseView,projection,.2f,.1f,1280,720);
    nlvk::LampArrivals arrivals;
    for(int i=0;i<2;++i){
        arrivals.begin(view);arrivals.add(lights.data(),lights.size());
        check(arrivals.ids.empty(),"arrivals of a still camera",float(arrivals.ids.size()));
    }
    std::puts("lamp arrivals ok");
}
