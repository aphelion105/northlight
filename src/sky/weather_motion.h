#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
#include "surface_frame.h"

namespace NorthlightWeatherMotion {
struct Flow {
    float x=0,y=1,z=0,shiftX=0,shiftY=0;
    float projX=0,projY=0,turnX=0,turnY=0,roll=0,expansion=0;
    // The simulations use screen heights on both axes. Wind uses the storm
    // clock, but image velocity is per real second, independent of intensity.
    void cameraAt(float px,float py,float aspect,float& dx,float& dy)const{
        const float u=px-.5f*aspect,v=py-.5f;
        dx=turnX-roll*v+expansion*u;
        dy=turnY+roll*u+expansion*v;
    }
    // Perspective derivative at the impact point, in screen heights.
    void rainAt(float px,float py,float aspect,float& dx,float& dy)const{
        const float u=px-.5f*aspect,v=py-.5f;
        const float depthTerm=projY>0?2.f*z/projY:0.f;
        dx=x*(projY>0?aspect*projX/projY:1.f)-u*depthTerm;
        dy=y-v*depthTerm;
    }
};
// World shader banks have the same four inverse-view rows on all hosts.
// Surface frames (D3D9 and the linked menu) already carry this layout.
inline NorthlightSurfaceFrame camera(float px,float py,float sign,const float (&inverse)[16]){
    NorthlightSurfaceFrame frame{};
    frame.c[1][0]=px;frame.c[1][1]=py;frame.c[1][2]=sign;
    std::memcpy(frame.c+4,inverse,sizeof inverse);
    return frame;
}
inline NorthlightSurfaceFrame camera(const float (*world)[4]){
    NorthlightSurfaceFrame frame{};
    std::copy_n(world[1],3,frame.c[1]);
    std::memcpy(frame.c+4,world+3,4*sizeof(frame.c[0]));
    return frame;
}
struct Tracker {
    Flow flow;
    float previousForward[3]={},previousRight[3]={},previousEye[3]={};
    double previous=0;bool started=false;
    unsigned windKind=~0u,windHeading=~0u,windStrength=~0u;
    float windVelocity[3]={};
    static float dot(const float* a,const float* b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
    void update(const NorthlightSurfaceFrame& frame,unsigned kind,unsigned heading,unsigned strength,bool respond,double time,float intensity=1.f){
        const float* right=frame.c[4];const float* up=frame.c[5];const float* eye=frame.c[7];
        const float px=std::abs(frame.c[1][0]),py=std::abs(frame.c[1][1]);
        if(!std::isfinite(time)||!std::isfinite(px)||!std::isfinite(py)||!std::isfinite(dot(eye,eye))||
           !std::isfinite(dot(right,right))||!std::isfinite(dot(up,up))||!std::isfinite(dot(frame.c[6],frame.c[6]))){
            *this={};return;
        }
        const float dt=started?float(time-previous):0.f;
        intensity=std::isfinite(intensity)?std::clamp(intensity,0.f,1.f):0.f;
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
        flow={};
        flow.x=dot(velocity,right)/scale;flow.y=-dot(velocity,up)/scale;flow.z=dot(velocity,forward)/scale;
        flow.projX=px;flow.projY=py;
        // Project the previous centre ray and the camera translation onto
        // a representative weather plane eight yards ahead. Subtract the
        // current axes first to keep a stationary, rounded pose drift-free.
        float travel[3],aim[3],bank[3];
        for(unsigned i=0;i<3;++i){
            travel[i]=eye[i]-previousEye[i];
            aim[i]=previousForward[i]-forward[i];
            bank[i]=previousRight[i]-right[i];
        }
        const float maxTravel=40.f*dt;
        const bool valid=px>0&&py>0&&dot(forward,forward)>.6f&&dot(right,right)>.6f&&dot(up,up)>.6f;
        if(respond&&valid&&dt>0&&dt<.25f&&dot(previousForward,forward)>.6f&&
           dot(previousRight,right)>.6f&&dot(travel,travel)<maxTravel*maxTravel){
            constexpr float distance=8.f;
            const float focal=.5f*py;
            for(unsigned i=0;i<3;++i)aim[i]-=travel[i]/distance;
            auto speed=[dt](float step){return std::clamp(step/dt,-3.f,3.f);};
            flow.turnX=speed(focal*dot(aim,right));
            flow.turnY=speed(-focal*dot(aim,up));
            flow.roll=speed(-dot(bank,up));
            flow.expansion=speed(dot(travel,forward)/distance);
            flow.shiftX=flow.turnX*dt;flow.shiftY=flow.turnY*dt;
        }
        for(unsigned i=0;i<3;++i){previousForward[i]=forward[i];previousRight[i]=frame.c[4][i];previousEye[i]=frame.c[7][i];}
        previous=time;started=valid;
    }
};
}
