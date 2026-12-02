#pragma once
#include <algorithm>
#include <cmath>
#include "surface_frame.h"

namespace NorthlightWeatherMotion {
struct Flow {
    float x=0,y=1,z=0,shiftX=0,shiftY=0;
    float projX=0,projY=0,turnX=0,turnY=0,roll=0;
    // Perspective derivative at the impact point, in screen heights.
    void rainAt(float px,float py,float aspect,float& dx,float& dy)const{
        const float u=px-.5f*aspect,v=py-.5f;
        const float depthTerm=projY>0?2.f*z/projY:0.f;
        dx=x*(projY>0?aspect*projX/projY:1.f)-u*depthTerm;
        dy=y-v*depthTerm;
    }
};
struct Tracker {
    Flow flow;
    float previousForward[3]={},previousRight[3]={},previousEye[3]={};
    double previous=0;bool started=false;
    unsigned windKind=~0u,windHeading=~0u,windStrength=~0u;
    float windVelocity[3]={};
    static float dot(const float* a,const float* b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
    void update(const NorthlightSurfaceFrame& frame,unsigned kind,unsigned heading,unsigned strength,bool respond,double time,float intensity=1.f){
        if(!std::isfinite(time))return;
        const float dt=started?float(std::clamp(time-previous,0.,.1)):0;
        intensity=std::clamp(intensity,0.f,1.f);
        // Mean of the native Rain::InitDrop velocity distribution.
        const float fall=kind==1?28.f+5.f*intensity:kind==2?1.3f:.25f;
        const unsigned normalized=heading==360?(kind==1?180u:45u):heading%360,limited=std::min(strength,300u);
        if(windKind!=kind||windHeading!=normalized||windStrength!=limited){
            const float angle=float(normalized)*.01745329252f;
            const float speed=(kind==1?1.f:kind==2?1.2f:6.f)*limited*.01f;
            windVelocity[0]=std::cos(angle)*speed;windVelocity[1]=std::sin(angle)*speed;windVelocity[2]=-fall;
            windKind=kind;windHeading=normalized;windStrength=limited;
        }
        const float speed=kind==1?.01f+9.49f*intensity:1.f;
        float velocity[3]={windVelocity[0]*speed,windVelocity[1]*speed,-fall};
        const float scale=kind==3?6.f:fall;
        const float sign=frame.c[1][2]<0?-1.f:1.f;
        const float forward[3]={frame.c[6][0]*sign,frame.c[6][1]*sign,frame.c[6][2]*sign};
        const bool continuous=started&&dt>0&&time-previous<.25&&dot(previousForward,forward)>.6f;
        if(kind==1&&respond&&continuous){
            const float* eye=frame.c[7];
            float travel[3];for(unsigned i=0;i<3;++i)travel[i]=(eye[i]-previousEye[i])/dt;
            if(dot(travel,travel)<40.f*40.f)for(unsigned i=0;i<3;++i)velocity[i]-=travel[i];
        }
        flow.x=dot(velocity,frame.c[4])/scale;flow.y=-dot(velocity,frame.c[5])/scale;flow.z=dot(velocity,forward)/scale;
        flow.projX=std::abs(frame.c[1][0]);flow.projY=std::abs(frame.c[1][1]);
        flow.turnX=flow.turnY=flow.roll=0;
        flow.shiftX=flow.shiftY=0;
        // Large view cuts and missing frames rebase the history instead of kicking the lens.
        if(respond&&continuous){
            // Image velocity of the previous view direction, per second at the lens.
            flow.turnX=std::clamp(.5f*flow.projY*dot(previousForward,frame.c[4])/dt,-3.f,3.f);
            flow.turnY=std::clamp(-.5f*flow.projY*dot(previousForward,frame.c[5])/dt,-3.f,3.f);
            flow.roll=std::clamp(-dot(previousRight,frame.c[5])/dt,-3.f,3.f);
            flow.shiftX=std::clamp(dot(previousForward,frame.c[4])*frame.c[1][0]*.5f,-.12f,.12f)*.22f;
            flow.shiftY=std::clamp(-dot(previousForward,frame.c[5])*frame.c[1][1]*.5f,-.12f,.12f)*.22f;
        }
        for(unsigned i=0;i<3;++i){previousForward[i]=forward[i];previousRight[i]=frame.c[4][i];previousEye[i]=frame.c[7][i];}
        previous=time;started=true;
    }
};
}
