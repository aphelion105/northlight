#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

// Lens centres and radii use units of viewport height. All hosts preserve
// the order of the transparent layers, including fading contact patches.
namespace NorthlightWeatherLens {
constexpr unsigned VisibleCapacity=224;
struct Vertex {float x,y,z,w,u,v,dx,dy,radius,tail,bend,snow,opacity,seed,shape,angle;};
static_assert(sizeof(Vertex)==64,"Lens FVF layout");

struct IndexedQuad {Vertex corners[4];};
struct Instance {
    struct Corner {float u,v,dx,dy;};
    Corner corners[4];
    float flow[4],state[4];
};
static_assert(sizeof(IndexedQuad)==4*sizeof(Vertex)&&sizeof(Instance)==96,"Lens input layouts");
constexpr unsigned CornerOrder[]={0,1,2,2,1,3};
inline constexpr auto QuadIndices=[]{
    static_assert(4*VisibleCapacity<=65536);
    std::array<std::uint16_t,VisibleCapacity*6> indices{};
    for(unsigned i=0;i<VisibleCapacity;++i)
        for(unsigned j=0;j<6;++j)indices[6*i+j]=std::uint16_t(4*i+CornerOrder[j]);
    return indices;
}();

struct Particle {
    float x,y,radius,tail,bend,ice,opacity,seed,shape,angle;
    void material(float* flow,float* state)const{
        flow[0]=radius;flow[1]=tail;flow[2]=bend;flow[3]=ice;
        state[0]=opacity;state[1]=seed;state[2]=shape;state[3]=angle;
    }
    void write(float (*rows)[4])const{
        rows[0][0]=x;rows[0][1]=y;rows[0][2]=rows[0][3]=0;
        material(rows[1],rows[2]);
    }
    template<class Emit> void corners(unsigned height,Emit emit)const{
        const float ux=std::sin(angle),uy=std::cos(angle);
        const float extent=ice>.002f?radius*1.7f+1.f/height:radius*1.15f;
        const float width=extent+std::abs(bend);
        for(unsigned i=0;i<4;++i){
            const float across=(i&1)?width:-width,along=(i&2)?extent:-tail-extent;
            emit(i,across*uy+along*ux,along*uy-across*ux);
        }
    }
    void expand(IndexedQuad& q,unsigned height,float aspect)const{
        corners(height,[&](unsigned i,float dx,float dy){
            q.corners[i]={(x+dx)*height-.5f,(y+dy)*height-.5f,0,1,(x+dx)/aspect,y+dy,
                          dx,dy,radius,tail,bend,ice,opacity,seed,shape,angle};
        });
    }
    void expand(Instance& q,unsigned height,float aspect)const{
        corners(height,[&](unsigned i,float dx,float dy){q.corners[i]={(x+dx)/aspect,y+dy,dx,dy};});
        material(q.flow,q.state);
    }
    void quad(Vertex* output,unsigned height,float aspect)const{
        IndexedQuad q;
        expand(q,height,aspect);
        for(unsigned i:CornerOrder)*output++=q.corners[i];
    }
};

// Keep transparent entries in the simulation. Their zero source alpha
// makes the RGB-only lens blend a no-op on every renderer.
struct Batch {
    Particle items[VisibleCapacity];
    unsigned count=0;
    void operator()(const Particle& p){
        if(p.opacity>0&&count<VisibleCapacity)items[count++]=p;
    }
    template<class T> void expand(std::array<T,VisibleCapacity>& output,unsigned height,float aspect)const{
        for(unsigned i=0;i<count;++i)items[i].expand(output[i],height,aspect);
    }
    // Two centres share a row in WeatherLens.vert. An unpaired last
    // particle still takes three rows, just like the linked texture path.
    static constexpr unsigned rowCount(unsigned n){return (n/2)*5+(n%2)*3;}
    static constexpr unsigned rowCapacity(unsigned rows){return (rows/5)*2+(rows%5>=3);}
    void writeRows(float (*output)[4],unsigned first,unsigned n)const{
        for(unsigned i=0;i<n;i+=2){
            auto* rows=output+(i/2)*5;
            items[first+i].write(rows);
            if(i+1<n){
                const auto& b=items[first+i+1];
                rows[0][2]=b.x;rows[0][3]=b.y;
                b.material(rows[3],rows[4]);
            }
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
