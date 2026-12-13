#pragma once
#include "weather_lens.h"

// Dust on the lens: positions stay in glass coordinates, independent of scene geometry.
namespace NorthlightWeatherSand {
constexpr unsigned Capacity=128;
struct Speck {float x=0,y=0,vx=0,vy=0,radius=0,age=0,life=0,seed=0;
    float opacity()const{return std::min(1.f,age*5)*std::clamp((life-age)*2,0.f,1.f);}
};
struct State {
    std::array<Speck,Capacity> specks{};unsigned count=0;uint32_t random=0x51a7;
    NorthlightWeatherLensClock clock;float aspect=1,debt=0,sizeScale=1,driftX=0,driftY=0;bool primed=false;
    float noise(){random^=random<<13;random^=random>>17;random^=random<<5;return float(random>>8)*(1.f/16777216);}
    void spawn(float size,bool initial){
        if(count==Capacity)return;auto& p=specks[count++];p={};p.x=noise()*aspect;p.y=noise();p.seed=noise();
        p.radius=(p.seed<.15f?.003f+.009f*noise():.0008f+.0032f*noise())*size;p.life=3+8*noise();p.age=initial?noise()*p.life*.8f:0;
    }
    void advance(double time,float intensity,float imageAspect,float size,const NorthlightWeatherMotion::Flow& flow){
        if(!std::isfinite(time)||!std::isfinite(imageAspect)||imageAspect<=0)return;
        intensity=std::clamp(intensity,0.f,1.f);size=std::clamp(size,.25f,3.f);
        if(sizeScale!=size){for(unsigned i=0;i<count;++i)specks[i].radius*=size/sizeScale;sizeScale=size;}
        if(aspect!=imageAspect){for(unsigned i=0;i<count;++i)specks[i].x*=imageAspect/aspect;aspect=imageAspect;}
        if(clock.started&&time==clock.previous)return;
        const double before=clock.elapsed,previous=clock.previous;const bool started=clock.started;clock.advance(time,intensity);
        const float dt=started?float(std::clamp(time-previous,0.,.1)):0,travel=float(clock.elapsed-before),ease=1-std::exp(-dt*4);
        const float impact=.35f+.65f*std::clamp(-flow.z,0.f,1.f);
        // Periodic texture addressing keeps the gust coordinates precise in long storms.
        const float phase=float(before+.5*travel);
        const float pulse=.75f+.17f*std::sin(phase*1.31f)+.12f*std::sin(phase*2.87f);
        driftX=std::fmod(driftX+travel*flow.x*.32f*pulse+.55f*flow.shiftX,1280.f);
        driftY=std::fmod(driftY+travel*flow.y*.26f*pulse+.55f*flow.shiftY,1280.f);
        if(!primed){for(unsigned i=0,n=unsigned(36+88*intensity*impact);i<n;++i)spawn(size,true);primed=true;}
        for(unsigned i=0;i<count;){auto& p=specks[i];p.age+=dt;
            const float adhesion=std::clamp((p.seed-.42f)*2.7f,0.f,1.f);
            float cameraX,cameraY;
            flow.cameraAt(p.x,p.y,aspect,cameraX,cameraY);
            const float response=travel>0?(.055f+.215f*adhesion)*dt/travel:0.f;
            const float slip=adhesion*std::clamp((pulse+p.seed-.98f)*2.5f,0.f,1.f);
            const float tx=flow.x*(.045f+.14f*p.seed)*pulse*slip+response*cameraX;
            const float ty=(flow.y*.083f*pulse+.013f)*slip+response*cameraY;
            const float integral=dt>0?ease/(4.f*dt):1.f;
            p.x+=travel*(tx+(p.vx-tx)*integral);p.y+=travel*(ty+(p.vy-ty)*integral);
            p.vx+=(tx-p.vx)*ease;p.vy+=(ty-p.vy)*ease;
            if(p.age>=p.life||p.x<-.02f||p.x>aspect+.02f||p.y<-.02f||p.y>1.02f){specks[i]=specks[--count];continue;}++i;
        }
        debt+=dt*(12+34*intensity)*impact;for(unsigned i=0;i<12&&debt>=1;++i){spawn(size,false);debt-=1;}
        debt=std::min(debt,1.f);
    }
    NorthlightWeatherLens::Parameters parameters(float visibility,float intensity)const{
        return NorthlightWeatherLens::Parameters::sand(visibility,aspect,intensity,driftX,driftY);
    }
    template<class Emit> void particles(Emit&& emit)const{
        for(unsigned i=0;i<count;++i){
            const auto& p=specks[i];
            emit(NorthlightWeatherLens::Particle{p.x,p.y,p.radius,0,0,0,p.opacity(),p.seed,0,0});
        }
    }
    unsigned vertices(NorthlightWeatherLens::Vertex* out,unsigned height)const{
        unsigned used=0;
        particles([&](const NorthlightWeatherLens::Particle& p){p.quad(out+used,height,aspect);used+=6;});
        return used;
    }
};
}
