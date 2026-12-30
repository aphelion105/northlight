#pragma once
#include "particle_lights.h"

namespace NorthlightParticleLights {
// A replay of positively identified emitters. RGB is already weighted by the
// source blend factor. Alpha carries linear camera depth in units of MaxDistance.
// Pick the strongest pixel per tile to bound clustering even for a screen-wide spell.
struct ScreenSamples {
    static constexpr unsigned Width=160,Height=90,Columns=16,Rows=8;
    static_assert(Columns*Rows<=ProbeLimit);
    std::array<Sample,Columns*Rows> samples{};
    unsigned count=0;

    void extract(const uint8_t* pixels,const float* projection,const float* inverseView){
        count=0;
        if(!pixels||!projection||!inverseView)return;
        for(unsigned k=0;k<2;++k)if(!std::isfinite(projection[k])||std::fabs(projection[k])<1e-6f)return;
        for(unsigned row=0;row<Rows;++row)for(unsigned col=0;col<Columns;++col){
            unsigned brightest=0,x=0,y=0;
            for(unsigned j=row*Height/Rows;j<(row+1)*Height/Rows;++j)
                for(unsigned i=col*Width/Columns;i<(col+1)*Width/Columns;++i){
                    const auto* p=pixels+4*(j*Width+i);
                    if(!p[3]||p[3]==255)continue;
                    const unsigned power=std::max({p[0],p[1],p[2]});
                    if(power>brightest){brightest=power;x=i;y=j;}
                }
            if(!brightest)continue;
            const auto* pixel=pixels+4*(y*Width+x);
            const float z=pixel[3]*(MaxDistance/255.f);
            const float dx=((2.f*x+1)/Width-1)*z/projection[0];
            const float dy=(1-(2.f*y+1)/Height)*z/projection[1];
            if(!(dx*dx+dy*dy+z*z<=MaxDistance*MaxDistance))continue;
            Sample& sample=samples[count++];
            for(unsigned i=0;i<3;++i){
                sample.position[i]=inverseView[12+i]+dx*inverseView[i]+dy*inverseView[i+4]+z*inverseView[i+8];
                sample.rgb[i]=pixel[i]/255.f;
            }
        }
    }

    void publish(Frame& particles,const float* camera)const{
        for(unsigned i=0;i<count;++i)particles.observe(samples[i],camera);
    }
};
}
