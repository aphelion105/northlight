#pragma once
#include <algorithm>
#include <cmath>

// Lens centres and radii use units of viewport height. D3D expands a
// particle on the CPU. Both Vulkan hosts send its three rows to WeatherLens.vert.
namespace NorthlightWeatherLens {
struct Vertex {float x,y,z,w,u,v,dx,dy,radius,tail,bend,snow,opacity,seed,shape,angle;};
static_assert(sizeof(Vertex)==64,"Lens FVF layout");

struct Particle {
    float x,y,radius,tail,bend,ice,opacity,seed,shape,angle;
    void write(float (*rows)[4])const{
        rows[0][0]=x;rows[0][1]=y;rows[0][2]=rows[0][3]=0;
        rows[1][0]=radius;rows[1][1]=tail;rows[1][2]=bend;rows[1][3]=ice;
        rows[2][0]=opacity;rows[2][1]=seed;rows[2][2]=shape;rows[2][3]=angle;
    }
    void quad(Vertex* output,unsigned height,float aspect)const{
        const float ux=std::sin(angle),uy=std::cos(angle);
        const float extent=ice>.002f?radius*1.7f+1.f/height:radius*1.15f;
        const float width=extent+std::abs(bend);
        constexpr unsigned corners[6][2]={{0,0},{1,0},{0,1},{0,1},{1,0},{1,1}};
        for(const auto& c:corners){
            const float across=c[0]?width:-width,along=c[1]?extent:-tail-extent;
            const float dx=across*uy+along*ux,dy=along*uy-across*ux;
            *output++={(x+dx)*height-.5f,(y+dy)*height-.5f,0,1,(x+dx)/aspect,y+dy,
                       dx,dy,radius,tail,bend,ice,opacity,seed,shape,angle};
        }
    }
};

// c10 is shared by the particles and the fullscreen coating. The stock
// layer reuses c11 for particles, then restores it before drawing frost.
struct Parameters {
    float lens[4],coating[4];
    static Parameters glass(float visibility,float aspect,float intensity,float frost){
        return {{0,visibility,aspect,std::isfinite(intensity)?std::clamp(intensity,0.f,1.f):0.f},
                {frost,0,0,0}};
    }
    static Parameters sand(float visibility,float aspect,float intensity,float driftX,float driftY){
        auto p=glass(visibility,aspect,intensity,0);
        p.lens[0]=2;
        p.coating[1]=std::clamp(visibility,0.f,1.f);
        p.coating[2]=driftX;p.coating[3]=driftY;
        return p;
    }
    void write(float (*rows)[4])const{
        std::copy_n(lens,4,rows[10]);std::copy_n(coating,4,rows[11]);
    }
};
}
