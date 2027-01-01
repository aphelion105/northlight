#include "weather_lens.h"
#include "weather_sand_lens.h"
#include "weather_lens_heat.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>

using namespace NorthlightWeatherLens;
static Drop drop(float x,float y,bool snow=false){Drop p;p.x=p.previousX=x;p.y=p.previousY=y;(snow?p.snow:p.water)=.0001f;p.age=1;p.life=100;p.seed=.1234f;return p;}
static double mass(const State& s){double total=0;for(unsigned i=0;i<s.count;++i)total+=s.drops[i].mass();return total;}
// Compare identical storms with and without camera response. Measure the
// coordinates sent to the renderer, including small pinned beads.
struct Positions {float bead,flake,grit,veil;};
static Positions yawSample(int fps,bool enabled,float rate){
    NorthlightWeatherMotion::Tracker camera[3];
    State rain,snow;
    NorthlightWeatherSand::State sand;
    rain.primed=snow.primed=sand.primed=true;
    rain.count=snow.count=sand.count=1;
    rain.aspect=snow.aspect=sand.aspect=2;
    rain.drops[0]=drop(1,.5f);rain.drops[0].water=.000009f;
    snow.drops[0]=drop(1,.5f,true);
    sand.specks[0]={1,.5f,0,0,.005f,1,100,.9f};
    NorthlightSurfaceFrame view{};
    view.c[1][0]=1;view.c[1][1]=2;view.c[1][2]=1;view.c[5][2]=1;
    for(int i=0;i<=fps/2;++i){
        const double time=double(i)/fps;
        const float a=rate*float(time);
        view.c[4][0]=view.c[6][1]=std::cos(a);
        view.c[6][0]=std::sin(a);view.c[4][1]=-view.c[6][0];
        for(unsigned k=0;k<3;++k)camera[k].update(view,k+1,0,0,enabled,time,0);
        rain.advance(time,0,false,0,2,1,true,camera[0].flow);
        snow.advance(time,0,true,0,2,1,true,camera[1].flow);
        sand.advance(time,0,2,1,camera[2].flow);
    }
    assert(rain.count==1&&snow.count==1&&sand.count>=1);
    assert(rain.drops[0].x==1&&rain.drops[0].tail()==0);
    return {rain.drops[0].visualX,snow.drops[0].visualX,sand.specks[0].x,sand.driftX};
}
static Positions yawDelta(int fps,float rate){
    const auto on=yawSample(fps,true,rate),off=yawSample(fps,false,rate);
    const Positions delta{on.bead-off.bead,on.flake-off.flake,on.grit-off.grit,on.veil-off.veil};
    std::printf("Yaw %.2f rad/s at %d Hz, shift in screen heights: bead %.5f, snow %.5f, grit %.5f, veil %.5f\n",
                rate,fps,delta.bead,delta.flake,delta.grit,delta.veil);
    return delta;
}
static void cameraResponse(){
    for(float rate:{-1.f,1.f}){
        const auto ref=yawDelta(60,rate);
        assert(ref.bead*rate<-.004f&&ref.flake*rate<-.05f&&ref.grit*rate<-.05f&&ref.veil*rate<-.2f);
        for(int fps:{30,144}){
            const auto v=yawDelta(fps,rate);
            assert(std::abs(v.bead-ref.bead)<.0001f&&std::abs(v.flake-ref.flake)<.0002f);
            assert(std::abs(v.grit-ref.grit)<.0002f&&std::abs(v.veil-ref.veil)<.0002f);
        }
    }
    const auto still=yawDelta(60,0);
    assert(still.bead==0&&still.flake==0&&still.grit==0&&still.veil==0);
    float world[7][4]{};
    world[1][0]=world[1][2]=world[3][0]=world[4][2]=world[5][1]=1;world[1][1]=2;
    const auto start=NorthlightWeatherMotion::camera(world);
    float inverse[16];std::memcpy(inverse,world+3,sizeof inverse);
    const auto layer=NorthlightWeatherMotion::camera(1,2,1,inverse);
    assert(!std::memcmp(layer.c,start.c,sizeof start.c));
    for(unsigned kind:{1u,2u,3u}){
        NorthlightWeatherMotion::Tracker camera;
        camera.update(start,kind,0,0,true,0);
        auto view=start;
        view.c[7][0]=.4f;view.c[7][1]=.4f;view.c[7][2]=.2f;
        camera.update(view,kind,0,0,true,.1);
        assert(camera.flow.turnX<0&&camera.flow.turnY>0&&camera.flow.expansion>0);
        float left,y,right;
        camera.flow.cameraAt(.5f,.5f,2,left,y);
        camera.flow.cameraAt(1.5f,.5f,2,right,y);
        assert(left<right&&y>0);
        camera.update(start,kind,0,0,true,1);
        assert(!camera.flow.turnX&&!camera.flow.turnY&&!camera.flow.expansion);
        view.c[7][0]=100;
        camera.update(view,kind,0,0,true,1.01);
        assert(!camera.flow.turnX&&!camera.flow.turnY&&!camera.flow.expansion);
        view.c[7][0]=NAN;
        camera.update(view,kind,0,0,true,1.02);
        camera.update(start,kind,0,0,true,1.03);
        assert(!camera.flow.turnX&&!camera.flow.turnY&&!camera.flow.roll);
        view=start;
        view.c[5][2]=view.c[6][1]=std::cos(.1f);
        view.c[6][2]=std::sin(.1f);view.c[5][1]=-view.c[6][2];
        camera.update(view,kind,0,0,true,1.13);
        assert(camera.flow.turnY>.9f&&camera.flow.turnX==0);
        camera.update(start,kind,0,0,false,1.23);
        assert(!camera.flow.turnX&&!camera.flow.turnY&&!camera.flow.roll);
        view=start;
        view.c[4][0]=view.c[5][2]=std::cos(.1f);
        view.c[4][2]=std::sin(.1f);view.c[5][0]=-view.c[4][2];
        camera.update(view,kind,0,0,true,1.33);
        camera.flow.cameraAt(.5f,.5f,2,left,y);assert(y<0);
        camera.flow.cameraAt(1.5f,.5f,2,right,y);assert(y>0);
    }

    // Vertex and register paths describe the same particle and coating.
    Particle p{1,.4f,.02f,.1f,.003f,.5f,.7f,.25f,2,.8f};
    float rows[12][4]{};
    Vertex quad[6];
    p.write(rows);p.quad(quad,1080,2);
    for(const auto& v:quad){
        assert(std::abs(v.u*2-v.dx-rows[0][0])<1e-6f&&std::abs(v.v-v.dy-rows[0][1])<1e-6f);
        assert(v.radius==rows[1][0]&&v.tail==rows[1][1]&&v.bend==rows[1][2]&&v.snow==rows[1][3]);
        assert(v.opacity==rows[2][0]&&v.seed==rows[2][1]&&v.shape==rows[2][2]&&v.angle==rows[2][3]);
    }
    Parameters::sand(.8f,2,1,.25f,-.2f).write(rows);
    assert(rows[10][0]==2&&rows[10][1]==.8f&&rows[10][2]==2&&rows[10][3]==1);
    assert(rows[11][0]==0&&rows[11][1]==.8f&&rows[11][2]==.25f&&rows[11][3]==-.2f);
    Parameters::glass(.4f,2,.7f,.6f).write(rows);
    assert(rows[10][0]==0&&rows[11][0]==.6f&&rows[11][1]==0&&rows[11][2]==0&&rows[11][3]==0);
}
static void rainImpacts(){
    // The contact patch grows, overshoots, then retracts. Advancing the
    // animation never creates water or changes the rest radius.
    for(unsigned hz:{30u,60u,120u,240u})for(bool channels:{false,true}){
        State s;s.primed=true;s.spawn(false,false,{},1);
        auto& p=s.drops[0];
        p.x=p.visualX=p.previousX=.5f;p.y=p.visualY=p.previousY=.4f;
        p.seed=1; // High adhesion holds this impact in place.
        const float initial=p.water,r=p.radius();
        assert(p.age==0&&p.opacity()==0&&p.visualRadius<.3f*r&&r<p.pinRadius());
        float peak=0,lastOpacity=0;
        for(unsigned i=0;i<=hz/3;++i){
            const double now=double(i)/hz;
            s.advance(now,0,false,0,1,1,channels);
            assert(s.count==1&&p.water==initial&&p.tail()==0&&p.opacity()>=lastOpacity);
            assert(p.visualRadius<1.17f*r);
            lastOpacity=p.opacity();peak=std::max(peak,p.visualRadius/r);
            s.particles(channels,[&](const Particle& part){
                if(now>0&&now<.05)assert(part.opacity>0&&part.opacity<.6f&&part.shape<1&&part.ice==-1);
                if(now>.25)assert(part.opacity==1&&part.ice==0&&std::abs(part.radius-r)<1e-6f);
            });
        }
        assert(peak>1.12f);
    }
    State s;s.primed=true;s.count=2;
    auto& host=s.drops[0];host=drop(.5f,.5f);host.water=.0004f;
    s.drops[1]=drop(.501f,.5f);s.drops[1].age=0;s.drops[1].seed=.93f;
    const auto total=mass(s);
    s.advance(0,0,false,0,1);
    assert(s.count==2&&host.opacity()==1);
    s.advance(.085,0,false,0,1);
    assert(s.count==1&&s.merges==1&&host.age>1&&host.opacity()==1);
    assert(std::abs(mass(s)-total)<1e-9&&s.mergeFades[0].opacity==0);
    host.visualX+=.10f;s.updateContacts();
    assert(s.mergeFades[0].opacity==0); // No second highlight on separation.
    for(int i=0;i<=100;++i){
        Drop d;d.seed=float(i)*.01f;
        // The channel cannot turn a vertical fall into a repeated S curve.
        assert(std::abs(d.bend(.58f))<=.0055f);
        assert(3.f*d.frequency()*std::abs(d.bend(.58f))<.035f);
    }
}
static void wetRunoff(){
    // A wet pane still takes water from a moving bead. Compare equal paths
    // at different tick rates and sizes, without replenishment from pickups.
    for(float scale:{.25f,1.f,3.f}){
        float reference=0;
        for(int hz:{30,60,120,240}){
            Drop p=drop(.5f,.1f);p.seed=.31f;p.water=.0004f*scale*scale;
            const float total=p.mass();
            for(int i=0;i<hz;++i){
                const float head=p.water,width=p.wetRadius;
                p.leaveFilm(.30f/hz,scale,1.f);
                assert(p.water<head && p.water>0 && p.wetRadius>0);
                if(i)assert(p.wetRadius<width);
                assert(std::abs(p.mass()-total)<total*3e-6f);
            }
            assert(p.filmWater>.65f*total && p.filmWater<.8f*total);
            if(reference)assert(std::abs(p.water/total-reference)<1e-5f);
            reference=p.water/total;
        }
    }
    // A pre-existing trail must account for the same water as a live run.
    State warm;
    for(unsigned i=0;i<64;++i)warm.spawn(false,true,{},1);
    unsigned trails=0;
    for(unsigned i=0;i<warm.count;++i){
        const auto& p=warm.drops[i];if(!p.runLength)continue;
        Drop replay=p;replay.water=p.mass();replay.filmWater=replay.wetRadius=0;
        replay.leaveFilm(p.runLength,1,1);
        assert(std::abs(replay.water-p.water)<p.mass()*1e-6f);
        assert(std::abs(replay.wetRadius-p.wetRadius)<p.radius()*1e-6f);
        ++trails;
    }
    assert(trails>0);
    // Inspect the radius actually sent to the lens shader, including the
    // interval where the remaining wet footprint is wider than the head.
    State s;s.primed=true;s.spawnDebt=-1000;s.count=1;
    auto& p=s.drops[0];p=drop(.5f,.1f);p.seed=.31f;p.water=.0004f;p.vy=.15f;
    float last=.02f;bool shrank=false,spent=false;
    for(int f=0;f<=600;++f){
        s.advance(f/60.,1,false,0,1);
        if(!s.count)break;
        assert(std::abs(p.mass()-.0004f)<1e-9f);
        s.particles(true,[&](const Particle& part){
            const float head=part.radius*(part.ice<0?2+part.ice:1.f);
            assert(head<=last+1e-7f);last=head;
            if(!shrank&&part.y>=.35f){
                assert(head<.014f && head>.009f && part.opacity>.9f);
                shrank=true;
            }
            if(head==0 && part.opacity>0){
                assert(p.water==0 && part.tail>0 && p.y<1);
                spent=true;
            }
        });
    }
    assert(shrank && spent && !s.count);
}

static void groupedContacts(){
    // A crossing head or a diagonal trail may be the only candidate in
    // any lane. The last bead swaps into its slot and must be retested.
    for(unsigned lane=0;lane<4;++lane)for(bool trail:{false,true}){
        State s;
        s.count=14;
        for(unsigned j=0;j<s.count;++j)s.drops[j]=drop(.03f*j,.1f);
        auto& host=s.drops[0];
        host=drop(.6f,.6f);
        if(trail){
            host.runLength=.18f;host.seed=0;host.vx=host.vy=.2f;
        }else{
            host.previousX=host.previousY=.4f;
        }
        s.drops[5+lane]=drop(.5f,.5f);
        s.drops[s.count-1]=drop(.6f,.6f);
        const double before=mass(s);
        s.merge(trail);
        assert(s.count==12&&s.merges==2&&std::abs(mass(s)-before)<1e-9);
        assert(host.water>.00029f);
    }
}

// Compare the exact merger order, including last-bead swaps and channels
// left by receding snow. Both D3D quads and Vulkan rows come from Particle.
static void checkContactOrder(){
    unsigned merges=0;
    for(unsigned trial=0;trial<512;++trial){
        State s;
        s.random^=trial*33941u;
        s.aspect=trial%3==0?.45f:trial%3==1?1.7778f:3.5f;
        const unsigned n=trial%7==0?Capacity:2+trial%(Capacity-1);
        for(unsigned i=0;i<n;++i){
            s.spawn(s.noise()<.27f,true,{},1);
            auto& p=s.drops[i];
            p.vx=.8f*(s.noise()-.5f);p.vy=.8f*(s.noise()-.5f);
            const float dt=.15f*s.noise();
            p.previousX=p.x-p.vx*dt;p.previousY=p.y-p.vy*dt;
            if(i%11==1)p.age=.001f;
            if(i%19==2&&p.runLength>0)p.dryAge=.05f;
            if(i%13==3&&p.snow>0){p.water=p.snow*.5f;p.snow-=p.water;p.joins=2;}
        }
        State reference=s;
        for(bool trails:{true,false,true}){
            s.merge(trails);reference.merge<false>(trails);
            assert(s.count==reference.count&&s.merges==reference.merges&&s.fadeCount==reference.fadeCount);
            assert(!std::memcmp(s.drops.data(),reference.drops.data(),s.count*sizeof(Drop)));
            std::array<Particle,VisibleCapacity> expected{};
            unsigned count=0,read=0;
            reference.particles(trails,[&](const Particle& p){assert(count<expected.size());expected[count++]=p;});
            s.particles(trails,[&](const Particle& p){
                assert(read<count&&!std::memcmp(&p,&expected[read],sizeof p));++read;
            });
            assert(read==count);
        }
        merges+=s.merges;
    }
    assert(merges>1000);
}

static void stormTransitions(){
    // The lens pass does not run during a dry interval. A later storm must
    // start with its own precipitation, including the first visible frame.
    State lens;
    for(unsigned frame=0;frame<=60;++frame)lens.advance(frame/60.,.3f,true,0,16.f/9);
    assert(lens.frost>0&&lens.count>0);
    lens.advance(120,.867f,false,0,16.f/9);
    assert(lens.count>0&&lens.frost==0);
    for(unsigned i=0;i<lens.fadeCount;++i)assert(lens.mergeFades[i].kind!=State::Part::IceHead);
    for(unsigned i=0;i<lens.count;++i)
        assert(lens.drops[i].snow==0&&lens.drops[i].visualSnow==0&&lens.drops[i].water>0);

    // A continuous change from snow to rain keeps the crystal in place
    // while transferring its mass to water, even without a nearby fire.
    State thaw;thaw.primed=true;thaw.count=1;thaw.drops[0]=drop(.5f,.2f,true);
    thaw.advance(0,.3f,true,0,1);
    const double original=mass(thaw);
    thaw.advance(.016,.867f,false,0,1);
    assert(thaw.count==1&&thaw.drops[0].snow>0&&thaw.drops[0].water>0);
    assert(std::abs(mass(thaw)-original)<1e-9);
}

static void checkLensGeometry(){
    constexpr unsigned height=1080;
    constexpr float aspect=16.f/9;
    Batch batch;
    batch(Particle{});
    assert(!batch.count);
    for(unsigned i=0;i<VisibleCapacity;++i){
        const float f=float(i)/VisibleCapacity;
        batch(Particle{f*aspect,1.f-f,.001f+f*.02f,f*.15f,.01f-f*.02f,(i&1)?f:-2.f,
                       i?.5f:.00001f,f,f*2,8.f*f-4});
    }
    assert(batch.count==VisibleCapacity);
    std::array<IndexedQuad,VisibleCapacity> quads;
    std::array<Instance,VisibleCapacity> instances;
    batch.expand(quads,height,aspect);
    batch.expand(instances,height,aspect);
    // Independent six-vertex reference, including half-pixel and trail direction.
    constexpr unsigned xBit[]={0,1,0,0,1,1},yBit[]={0,0,1,1,0,1};
    for(unsigned i=0;i<batch.count;++i){
        const auto& p=batch.items[i];
        const auto& instance=instances[i];
        const float ux=std::sin(p.angle),uy=std::cos(p.angle);
        const float e=p.ice>.002f?p.radius*1.7f+1.f/height:p.radius*1.15f,w=e+std::abs(p.bend);
        for(unsigned j=0;j<6;++j){
            const float across=xBit[j]?w:-w,along=yBit[j]?e:-p.tail-e;
            const float dx=across*uy+along*ux,dy=along*uy-across*ux;
            const Vertex expected{(p.x+dx)*height-.5f,(p.y+dy)*height-.5f,0,1,(p.x+dx)/aspect,p.y+dy,
                                  dx,dy,p.radius,p.tail,p.bend,p.ice,p.opacity,p.seed,p.shape,p.angle};
            const unsigned k=QuadIndices[i*6+j];
            assert(k/4==i&&k%4==xBit[j]+2*yBit[j]);
            assert(!std::memcmp(&quads[i].corners[k%4],&expected,sizeof(Vertex)));
            assert(!std::memcmp(&instance.corners[k%4],&expected.u,sizeof(Instance::Corner)));
            assert(!std::memcmp(instance.flow,&expected.radius,sizeof(instance.flow)));
            assert(!std::memcmp(instance.state,&expected.opacity,sizeof(instance.state)));
        }
    }
    // Uniform batches, including the last odd particle, must fit in c11..c255.
    constexpr unsigned limit=Batch::rowCapacity(256-11);
    static_assert(limit==98);
    for(unsigned n=1;n<=batch.count;++n){
        for(unsigned first=0;first<n;first+=limit){
            float rows[257][4]{};
            const auto used=std::min(n-first,limit),end=11+Batch::rowCount(used);
            assert(end<=256);
            rows[end][0]=-3;
            batch.writeRows(rows+11,first,used);
            assert(rows[end][0]==-3);
            for(unsigned i=0;i<used;++i){
                float ref[3][4];
                batch.items[first+i].write(ref);
                const unsigned pair=11+5*(i/2),offset=2*(i&1);
                assert(!std::memcmp(rows[pair]+offset,ref[0],2*sizeof(float)));
                assert(!std::memcmp(rows[pair+1+offset],ref[1],2*sizeof(ref[1])));
            }
        }
    }
}

int main(){
    checkLensGeometry();
    stormTransitions();
    groupedContacts();
    checkContactOrder();
    wetRunoff();
    cameraResponse();
    rainImpacts();
    static_assert(sizeof(State)<20480&&sizeof(Vertex)*MaxVertices<96000);
    State merged;merged.primed=true;merged.count=2;merged.drops[0]=drop(.5f,.5f);merged.drops[1]=drop(.515f,.5f);
    const double original=mass(merged);merged.merge();assert(merged.count==1&&merged.merges==1);
    assert(std::abs(mass(merged)-original)<1e-10&&merged.drops[0].radius()>.014f);
    assert(merged.drops[0].x==.5f && merged.drops[0].visualX==.5f);
    assert(merged.drops[0].vx==0 && merged.drops[0].vy==0);
    State trail;trail.primed=true;trail.count=2;trail.drops[0]=drop(.5f,.7f);trail.drops[1]=drop(.5f,.6f);
    trail.drops[0].vy=.2f;trail.drops[0].joins=2;trail.drops[0].runLength=.16f;trail.drops[0].seed=0;
    const double trailMass=mass(trail);trail.merge();assert(trail.count==1&&trail.merges==1);
    assert(std::abs(mass(trail)-trailMass)<1e-10&&trail.drops[0].y==.7f); // Wet path captures a bead without head collision or teleporting.
    State horizontal;horizontal.count=2;horizontal.drops[0]=drop(.7f,.5f);horizontal.drops[1]=drop(.6f,.5f);
    horizontal.drops[0].vx=.2f;horizontal.drops[0].joins=2;horizontal.drops[0].runLength=.16f;horizontal.drops[0].seed=0;
    horizontal.merge();assert(horizontal.count==1&&horizontal.drops[0].x==.7f);
    State independent;independent.primed=true;independent.count=2;independent.drops[0]=drop(.5f,.5f);independent.drops[1]=drop(.505f,.5f);
    independent.advance(0,0,false,0,1,1,false);assert(independent.count==2&&independent.merges==0);
    std::array<Vertex,MaxVertices> isolated{};independent.vertices(isolated.data(),1080,false);for(unsigned i=0;i<12;++i)assert(isolated[i].tail==0);
    independent.advance(1.f/60,0,false,0,1,1,true);assert(independent.count==1&&independent.merges==1);
    State paused;paused.primed=true;paused.count=3;paused.drops[0]=drop(.4f,.5f);paused.drops[1]=drop(.423f,.5f);paused.drops[2]=drop(.415f,.5f);
    paused.advance(0,0,false,0,1);assert(paused.count==2);
    paused.advance(0,0,false,0,1);assert(paused.count==2); // A paused frame must not continue a merge cascade.
    paused.advance(1.f/60,0,false,0,1);assert(paused.count==1);
    State swept;swept.count=2;swept.drops[0]=drop(.5f,.4f);swept.drops[0].y=.6f;swept.drops[0].vy=.2f;swept.drops[1]=drop(.5f,.5f);
    swept.merge();assert(swept.count==1);std::array<Vertex,MaxVertices> vertices{};assert(swept.vertices(vertices.data(),1080)==12);
    assert(vertices[0].tail==0&&vertices[0].snow==0); // No stroke predating the swept contact.
    // A passing head picks up a pinned bead. Between contact and absorption
    // the donor has a visible bridge aimed at the host, in its existing quad.
    {
        State pickup;pickup.primed=true;pickup.count=2;
        auto& host=pickup.drops[0];host=drop(.5f,.5f);host.vy=.17f;host.seed=.18f;
        auto& bead=pickup.drops[1];bead=drop(.516f,.5f);bead.water=.007f*.007f;bead.seed=.94f;
        const double total=mass(pickup);
        pickup.advance(0,0,false,0,1);
        assert(pickup.merges==1 && pickup.fadeCount==1 && pickup.count==1);
        pickup.advance(.08,0,false,0,1);
        unsigned bridges=0;
        pickup.particles(true,[&](const Particle& part){
            if(part.seed!=.94f)return;
            ++bridges;
            assert(part.tail>0 && part.tail<=4*part.radius);
            assert(part.shape<=-1 && part.opacity>0); // Contact plane faces the receiver.
            const float dx=part.x-host.visualX,dy=part.y-host.visualY;
            assert(dx*std::sin(part.angle)+dy*std::cos(part.angle)>0);
            const float area=.007f*.007f*(1.f-State::transfer(.08f));
            assert(std::abs(part.radius*part.radius-area)<1e-9f);
        });
        assert(bridges==1 && std::abs(mass(pickup)-total)<1e-9);
        for(int i=2;i<=5;++i)pickup.advance(.08*i,0,false,0,1);
        assert(pickup.fadeCount==0 && pickup.drops[0].tail()>0 && pickup.merges==1);
    }
    // Opposing wet paths retain their original anchors after the live masses join.
    State fork;fork.primed=true;fork.count=2;
    for(unsigned i=0;i<2;++i){
        auto& p=fork.drops[i];p=drop(.49f+.018f*i,.4f);p.vx=i?-.10f:.10f;p.vy=.15f;
        p.seed=.20f+.15f*i;if(!i)p.water=.012f*.012f;p.runLength=.055f;p.wetRadius=.008f;p.filmWater=.000035f;
    }
    const double forkMass=mass(fork);fork.merge();
    assert(fork.count==1 && fork.merges==1 && fork.fadeCount==4 && std::abs(mass(fork)-forkMass)<1e-10);
    const auto& survivor=fork.drops[0];
    assert(survivor.x==.49f && survivor.visualX==.49f && survivor.vx>.035f && survivor.vy>0);
    const auto right=fork.mergeFades[1];
    auto contactHead=[&](){
        std::array<float,3> head{};
        fork.visibleParticles([&](const Drop& p,float x,float y,float radius,float phase,float){
            if(p.tail()==0 && phase==-1 && p.seed==right.seed)head={x,y,radius};
        });return head;
    };
    const auto contact=contactHead();
    assert(std::abs(contact[0]-.508f)<1e-6f && contact[2]==.01f);
    unsigned films=0;
    for(unsigned frame=0;frame<=420;++frame){
        fork.advance(double(frame)/120,0,false,0,1);
        if(frame==15){
            const auto contracting=contactHead();
            const float t=State::transfer(.125f);
            assert(std::abs(contracting[0]-(contact[0]+(survivor.visualX-contact[0])*t))<1e-6f);
            assert(std::abs(contracting[1]-(contact[1]+(survivor.visualY-contact[1])*t))<1e-6f);
            assert(contracting[2]>0 && contracting[2]<contact[2]);
        }
        if(frame==80){
            fork.visibleParticles([&](const Drop& p,float x,float y,float,float phase,float opacity){
                if(phase!=-2||p.tail()!=.055f)return;
                assert(y==.4f && opacity>.6f && (x==.49f||x==right.x));++films;
            });
            assert(films==2 && contactHead()[2]==0);
        }
    }
    for(unsigned i=0;i<fork.fadeCount;++i){
        const auto& f=fork.mergeFades[i];
        assert(f.kind==State::Part::Film && f.y>.4f); // Only downstream deposits remain.
    }
    // The optical footprint remains on the glass at impact and on a turn.
    // The outlet starts on the host even when it occupies the second slot.
    for(bool reverse:{false,true}){
        State pair;pair.primed=true;pair.count=2;
        auto& runner=pair.drops[reverse?1:0];runner=drop(.5f,.4f);
        runner.seed=.18f;runner.vy=.12f;runner.runLength=.072f;runner.wetRadius=.008f;runner.filmWater=.000035f;
        pair.drops[reverse?0:1]=drop(.501f,.415f);pair.drops[reverse?0:1].water=.007f*.007f;
        const double total=mass(pair);pair.merge();
        const auto& outlet=pair.drops[0];
        assert(pair.count==1 && outlet.y==.4f && outlet.x==.5f && outlet.seed==.18f);
        // A pinned pickup must not introduce two end caps at the joint.
        assert(pair.fadeCount==1&&pair.mergeFades[0].kind==State::Part::WaterHead);
        assert(outlet.vy>.09f && outlet.vx==0 && outlet.runLength==.072f && outlet.wetRadius==.008f);
        assert(outlet.visualY-outlet.tail()==.4f-.072f);
        assert(std::abs(mass(pair)-total)<1e-10);
        // A straight run exhausting its length budget must keep one
        // continuous trail. A real turn must still pin the old branch.
        unsigned atLimit=0;
        bool turned=false;
        for(unsigned frame=0;frame<420 && !turned;++frame){
            const auto prior=outlet;
            NorthlightWeatherMotion::Flow motion;
            if(atLimit>=8)motion.turnX=1;
            pair.advance(double(frame)/120,0,false,0,1,1,true,motion);
            if(atLimit<8){
                assert(outlet.runLength>=prior.runLength);
                if(outlet.runLength>=outlet.trailLimit(outlet.radius()))++atLimit;
                for(unsigned k=0;k<pair.fadeCount;++k)assert(!pair.mergeFades[k].film());
                continue;
            }
            if(outlet.runLength>=prior.runLength)continue;
            for(unsigned k=0;k<pair.fadeCount;++k){
                const auto& f=pair.mergeFades[k];
                if(f.kind==State::Part::Film && f.tail==prior.runLength){
                    assert(f.x==prior.visualX && f.y==prior.visualY && f.vx==prior.vx && f.vy==prior.vy);
                    turned=true;
                }
            }
            assert(turned);
        }
        assert(atLimit==8&&turned);
    }
    // Identical impacts replay identically. Different glass samples bend to
    // either side of the receiver, including with a horizontal rain vector.
    for(bool horizontalFlow:{false,true}){
        auto collide=[&](uint32_t random,bool swap,float incoming,float smallRadius){
            State s;s.primed=true;s.count=2;s.random=random;
            auto& main=s.drops[swap?1:0];auto& small=s.drops[swap?0:1];
            main=drop(.5f,.4f);small=drop(.508f,.4f);
            main.seed=.18f;small.seed=.42f;main.water=.015f*.015f;small.water=smallRadius*smallRadius;
            main.vx=horizontalFlow?.15f:0;main.vy=horizontalFlow?0:.15f;
            small.vx=main.vx+incoming;small.vy=main.vy;
            const auto before=mass(s);s.merge();
            assert(s.count==1 && std::abs(mass(s)-before)<1e-10 && s.drops[0].seed==.18f);
            assert(s.drops[0].x==.5f && s.drops[0].y==.4f);
            return s.drops[0];
        };
        auto left=collide(1,false,0,.01f),right=collide(15872,true,0,.01f);
        auto replay=collide(1,true,0,.01f),tiny=collide(1,true,0,.001f);
        assert(left.vx==replay.vx && left.vy==replay.vy);
        if(horizontalFlow)assert(left.vy>.02f && right.vy<-.02f && left.vx==.15f && std::abs(tiny.vy)<.001f);
        else{
            assert(left.vx<-.02f && right.vx>.02f && left.vy==.15f && std::abs(tiny.vx)<.001f);
            assert(collide(1,true,.10f,.01f).vx>left.vx);
        }
    }
    for(bool swap:{false,true}){
        State s;s.count=2;
        auto& big=s.drops[swap?1:0];auto& runner=s.drops[swap?0:1];
        big=drop(.5f,.5f);big.water=.0004f;big.seed=.6f;
        runner=drop(.5f,.59f);runner.seed=.1f;runner.vy=.15f;runner.runLength=.11f;
        s.merge();assert(s.count==2); // Only the light runner's distant film touches the large bead.
        runner.previousY=runner.y=.519f;s.merge();
        assert(s.count==1 && s.drops[0].seed==.6f && s.drops[0].y==.5f && s.drops[0].vy>0);
    }
    State shortStroke;shortStroke.count=2;
    shortStroke.drops[0]=drop(.4f,.4f);shortStroke.drops[0].water=.0004f;
    shortStroke.drops[1]=drop(.416f,.4f);shortStroke.drops[1].runLength=.002f;
    shortStroke.drops[1].vy=.14f;shortStroke.drops[1].wetRadius=.007f;
    shortStroke.merge();
    assert(shortStroke.fadeCount==3 && shortStroke.mergeFades[0].kind==State::Part::Film);
    assert(shortStroke.mergeFades[0].radius<=.00201f && shortStroke.mergeFades[1].radius==shortStroke.mergeFades[0].radius);
    // A donor still follows its receiver if an unrelated particle expires and
    // the packed array moves the receiver into the freed slot.
    State moving;moving.primed=true;moving.count=3;
    moving.drops[0]=drop(.1f,.1f);moving.drops[0].life=1.003f;moving.drops[0].water=.000001f;
    moving.drops[1]=drop(.5f,.4f);moving.drops[1].water=.0004f;
    moving.drops[2]=drop(.51f,.4f);
    moving.advance(0,0,false,0,1);assert(moving.count==2 && moving.mergeFades[0].receiver==1);
    moving.advance(.01,0,false,0,1);assert(moving.count==1 && moving.mergeFades[0].receiver==0);
    assert(moving.mergeFades[0].targetY==moving.drops[0].visualY);
    // Saturation defers the contact, preserving both inputs until a complete
    // set of optical parts can be reserved. Retrying transfers mass only once.
    State busy;busy.count=2;busy.drops[0]=drop(.4f,.4f);busy.drops[1]=drop(.41f,.4f);
    busy.fadeCount=MergeCapacity;const double busyMass=mass(busy);busy.merge();
    assert(busy.count==2 && busy.merges==0 && mass(busy)==busyMass);
    --busy.fadeCount;busy.merge();busy.merge();
    assert(busy.count==1 && busy.merges==1 && busy.fadeCount==MergeCapacity && mass(busy)==busyMass);
    State clump;clump.count=2;clump.drops[0]=drop(.5f,.5f,true);clump.drops[1]=drop(.51f,.5f,true);clump.merge();
    assert(clump.count==1&&clump.drops[0].snow>.00019f);clump.vertices(vertices.data(),1080);assert(vertices[0].snow==1&&vertices[0].tail==0);
    assert(clump.fadeCount==1&&clump.vertices(vertices.data(),1080)==12);
    assert(std::abs(clump.drops[0].visualRadius-.01f)<1e-6&&clump.drops[0].visualX==.5f);
    const float shapeBefore=clump.drops[0].shape;clump.primed=true;
    clump.advance(0,0,true,0,1);clump.advance(.016,0,true,0,1);
    assert(clump.drops[0].visualRadius>.01f&&clump.drops[0].visualRadius<clump.drops[0].radius());
    assert(clump.drops[0].shape>shapeBefore&&clump.drops[0].shape<clump.drops[0].shapeTarget);
    for(unsigned frame=2;frame<=60;++frame)clump.advance(frame/60.,0,true,0,1);
    assert(clump.fadeCount==0&&std::abs(clump.drops[0].visualRadius-clump.drops[0].radius())<1e-5);
    State faint;faint.count=2;faint.drops[0]=drop(.5f,.5f,true);faint.drops[1]=drop(.51f,.5f,true);faint.drops[1].age=99.99f;
    faint.merge();faint.vertices(vertices.data(),1080);assert(vertices[6].opacity<.02f); // An absorbed fading flake must not flash back to full opacity.
    State cold,hot;cold.primed=hot.primed=true;cold.count=hot.count=1;cold.drops[0]=hot.drops[0]=drop(.5f,.2f,true);
    for(unsigned f=0;f<=360;++f){cold.advance(float(f)/120,0,true,0,1);hot.advance(float(f)/120,0,true,1,1);}
    assert(cold.count==1&&hot.count==1&&cold.drops[0].snow>.000095f&&hot.drops[0].snow<.0000001f);
    assert(std::abs(mass(hot)-.0001)<1e-9&&hot.drops[0].filmWater>0&&hot.drops[0].water>0);
    hot.vertices(vertices.data(),1080);assert(vertices[0].snow<.001f&&vertices[0].tail>0);
    // Put two crystals of different sizes at the same distance from a flame.
    // The smaller one becomes water first; leaving the fire preserves the remaining core.
    State thawing;thawing.primed=true;thawing.count=2;
    thawing.drops[0]=drop(.4f,.18f,true);thawing.drops[1]=drop(.8f,.18f,true);
    thawing.drops[0].snow=.003f*.003f;thawing.drops[1].snow=.018f*.018f;
    const auto initialMass=mass(thawing);
    for(unsigned f=0;f<=30;++f)thawing.advance(f/60.,0,true,1,1);
    const float core=thawing.drops[1].snow;
    assert(thawing.drops[0].snow==0 && core>0 && thawing.drops[1].water>0);
    for(unsigned f=31;f<=60;++f)thawing.advance(f/60.,0,true,0,1);
    assert(thawing.drops[1].snow==core && std::abs(mass(thawing)-initialMass)<1e-9);
    for(unsigned f=61;f<=240;++f)thawing.advance(f/60.,0,true,1,1);
    assert(thawing.drops[0].tail()==0 && thawing.drops[1].snow==0 && thawing.drops[1].tail()>.08f);
    assert(std::abs(mass(thawing)-initialMass)<1e-9);
    // A rivulet spends liquid in proportion to travel. Watch the same head in
    // vertex data, then let it absorb another bead without reclaiming its film.
    State run;run.primed=true;run.count=1;
    auto& head=run.drops[0];head=drop(.5f,.15f);head.water=.0004f;
    State noTrail=run;
    float lastRadius=head.radius(),lastFilm=0;
    for(unsigned frame=0;frame<=180;++frame){
        run.advance(frame/60.,0,false,0,1);
        noTrail.advance(frame/60.,0,false,0,1,1,false);
        assert(head.radius()<=lastRadius && head.filmWater>=lastFilm);
        assert(std::abs(head.mass()-.0004f)<1e-9f);
        lastRadius=head.radius();lastFilm=head.filmWater;
    }
    run.vertices(vertices.data(),1080);
    assert(head.tail()>.1f && vertices[0].radius<.016f && vertices[0].radius>=head.radius());
    assert(noTrail.drops[0].y>head.y && noTrail.drops[0].filmWater==0 && noTrail.drops[0].radius()==.02f);
    run.drops[run.count++]=drop(head.x,head.y);
    const float carried=head.water;
    run.merge();
    assert(run.count==1 && std::abs(head.water-carried-.0001f)<1e-9f && head.filmWater==lastFilm);
    run.advance(3,0,false,0,1,2);
    assert(head.filmWater==lastFilm*4);
    assert(cold.drops[0].filmWater==0 && thawing.drops[0].filmWater==0);
    // Follow the rendered head through exhaustion at several frame rates.
    // The rear of its curved trail must stay on the same spot of glass.
    for(float startY:{.35f,.987f})for(unsigned fps:{30u,60u,120u,240u}){
        State s;s.primed=true;s.count=1;
        auto& p=s.drops[0];p=drop(.5f,startY);p.water=.007f*.007f;p.seed=.21f;
        const float total=p.mass();
        unsigned frame=0;
        float oldX=p.x,oldY=p.y;
        while(p.dryAge<0 && frame<4*fps){
            oldX=p.visualX;oldY=p.visualY;s.advance(double(frame++)/fps,0,false,0,1);
        }
        assert(s.count==1 && p.dryAge==0 && p.water>0 && p.filmWater>0);
        const float entrySpeed=std::hypot(p.visualX-oldX,p.visualY-oldY)*fps;
        const float angle=p.angle(),ux=std::sin(angle),uy=std::cos(angle);
        auto rear=[&](){
            const float length=p.tail(),along=p.visualX*ux+p.visualY*uy;
            const float cross=p.bend(length)*(p.channel(along-length)-p.channel(along));
            return std::array<float,2>{p.visualX-length*ux+cross*uy,p.visualY-length*uy-cross*ux};
        };
        const auto anchor=rear();
        const float initialFilmWidth=p.wetRadius;
        s.vertices(vertices.data(),1080);
        float previousRim=vertices[0].shape;
        assert(previousRim>0 && previousRim<1);
        float speed=entrySpeed,previousAlpha=1,previousHead=p.visualRadius,lastWater=p.water,filmWidth=p.wetRadius;
        bool first=true,sawFilm=false;
        NorthlightWeatherMotion::Flow turn;turn.x=-2;turn.y=-1;turn.turnX=2;
        for(;frame<7*fps && s.count;++frame){
            oldX=p.visualX;oldY=p.visualY;const float oldAge=p.dryAge;
            s.advance(double(frame)/fps,0,false,0,1,1,true,turn);
            if(!s.count)break;
            assert(s.vertices(vertices.data(),1080)==6 && p.angle()==angle);
            const float nextSpeed=std::hypot(p.visualX-oldX,p.visualY-oldY)*fps;
            if(first){
                // The preceding frame averages the speed of a still accelerating
                // drop near the border. Entry uses its instantaneous velocity.
                assert(entrySpeed>.001f && nextSpeed>entrySpeed*.85f && nextSpeed<entrySpeed*1.15f);
                first=false;
            }else assert(nextSpeed<=speed+.00012f);
            speed=nextSpeed;
            const auto back=rear();
            assert(std::hypot(back[0]-anchor[0],back[1]-anchor[1])<2e-6f);
            assert(std::abs(p.mass()-total)<1e-9f && p.water<=lastWater);lastWater=p.water;
            const float head=vertices[0].radius*(2+vertices[0].snow);
            assert(head<=previousHead+1e-8f && p.visualY<1 && p.visualY-startY<.075f);previousHead=head;
            assert(vertices[0].opacity<=previousAlpha && vertices[0].opacity>0);
            assert(vertices[0].shape<=previousRim+1e-6f && vertices[0].shape>=0);
            previousRim=vertices[0].shape;
            previousAlpha=vertices[0].opacity;
            if(p.dryAge>=Drop::settleTime){
                assert(p.water==0 && head==0 && vertices[0].shape==0 && speed<.00012f);
                assert(vertices[0].radius<=filmWidth);filmWidth=vertices[0].radius;
                if(oldAge>=Drop::settleTime){assert(p.visualX==oldX && p.visualY==oldY);sawFilm=true;}
            }
        }
        assert(sawFilm && filmWidth<.5f*initialFilmWidth && previousAlpha<.005f && s.count==0 && s.vertices(vertices.data(),1080)==0);
    }
    float finalY=0;
    for(unsigned fps:{30u,60u,120u,240u}){State s;s.primed=true;s.count=1;s.drops[0]=drop(.5f,.1f);
        for(unsigned f=0;f<=fps;++f)s.advance(float(f)/fps,0,false,0,1);
        if(finalY)assert(std::abs(s.drops[0].y-finalY)<3e-5);finalY=s.drops[0].y;
    }
    for(bool snow:{false,true}){State drift;drift.primed=true;drift.count=1;drift.drops[0]=drop(.3f,.2f,snow);
        NorthlightWeatherMotion::Flow wind;wind.x=1;
        for(unsigned f=0;f<=120;++f)drift.advance(f/60.,0,snow,0,1,1,true,wind);
        assert(drift.drops[0].x>(snow?.305f:.32f)&&std::abs(drift.drops[0].vx)>.01f);
        drift.vertices(vertices.data(),1080);assert(std::abs(vertices[0].angle)>.05f);
        const float x=drift.drops[0].x;drift.advance(2,0,snow,0,1);assert(drift.drops[0].x==x);
    }
    State pattern;pattern.advance(0,1,false,0,16.f/9);assert(pattern.count>80);
    unsigned beads=0,fine=0,heavy=0;
    pattern.visibleParticles([&](const Drop& p,float,float,float width,float,float opacity){
        if(opacity<=0)return;
        if(p.tail()==0)++beads;
        else if(p.tail()>.025f&&width<.010f)++fine;
        else if(p.tail()>.08f&&width>.010f)++heavy;
    });
    assert(beads>20&&fine>=2&&heavy>=2);
    // Count round beads in settled rain, when the initial population has been swept repeatedly.
    State settled;
    NorthlightWeatherMotion::Flow shower;shower.x=.28f;
    for(unsigned frame=0;frame<=720;++frame)settled.advance(frame/60.,1,false,0,16.f/9,1,true,shower);
    unsigned smallRound=0,largeRound=0,channels=0;
    for(unsigned i=0;i<settled.count;++i){
        const auto& p=settled.drops[i];
        if(p.tail()==0&&p.vx==0&&p.vy==0){
            if(p.radius()<.0065f)++smallRound;
            if(p.radius()>=.008f)++largeRound;
        }
        if(p.tail()>.04f)++channels;
    }
    std::printf("Settled rain: %u small round beads, %u larger round beads, %u channels\n",smallRound,largeRound,channels);
    assert(smallRound>=20&&largeRound>=5&&channels>=2);
    // The full-intensity Kharanos view used to leave only round beads and
    // short drying marks. Measure running heads, not already detached film.
    for(unsigned hz:{30u,120u}){
        State rain;
        NorthlightWeatherMotion::Flow down;
        down.x=-.243f;down.y=.912f;down.z=-.438f;down.projX=1.104f;down.projY=1.963f;
        unsigned wetFrames=0,together=0;
        double runningLength=0;
        for(unsigned i=0;i<15*hz;++i){
            rain.advance(400.3104248046875+double(i)/hz,1,false,0,16.f/9,1,true,down);
            if(i<3*hz)continue;
            bool longTrail=false,collecting=false;
            unsigned beads=0;
            assert(rain.count+rain.fadeCount<=VisibleCapacity);
            for(unsigned k=0;k<rain.fadeCount;++k){
                const auto& f=rain.mergeFades[k];
                collecting|=f.kind==State::Part::WaterHead&&f.radius>.003f
                    &&f.opacity>.25f&&f.age<State::drainTime*.8f;
            }
            for(unsigned j=0;j<rain.count;++j){
                const auto& p=rain.drops[j];
                if(p.dryAge>=0)continue;
                const float length=p.tail();
                beads+=length==0&&p.radius()<.0065f;
                longTrail|=length>.15f;
                runningLength+=length;
            }
            wetFrames+=longTrail;
            together+=longTrail&&beads>=20&&collecting;
        }
        // Keep the three states on screen together under sustained load.
        std::printf("Rain %u Hz: beads, moving water and pickups together %u/%u frames, %u merges\n",
                    hz,together,12*hz,rain.merges);
        assert(together>8*hz);
        assert(wetFrames>8*hz);
        assert(runningLength/(12*hz)>1.5);
    }
    State impacts;unsigned fineImpacts=0;float biggestImpact=0;
    for(unsigned i=0;i<1000;++i){
        impacts.count=0;impacts.spawn(false);
        const float radius=impacts.drops[0].radius();
        fineImpacts+=radius<.0041f;biggestImpact=std::max(biggestImpact,radius);
    }
    assert(fineImpacts>530 && biggestImpact>.012f && biggestImpact<.014f);
    // The full storm restores the large heads while the fine spray above
    // remains the distribution when rivulets are disabled.
    unsigned largeImpacts=0;
    for(unsigned i=0;i<1000;++i){
        impacts.count=0;impacts.spawn(false,false,{},1.f);
        const float radius=impacts.drops[0].radius();
        assert(radius>=.00219f && radius<=.02201f);
        largeImpacts+=radius>.014f;
    }
    assert(largeImpacts>50 && largeImpacts<140);
    State otherStorm;otherStorm.advance(1234.125,1,false,0,16.f/9);
    assert(otherStorm.drops[0].x!=pattern.drops[0].x);
    {
        NorthlightSurfaceFrame view{};view.c[1][0]=1;view.c[1][1]=2;view.c[1][2]=1;
        view.c[4][0]=1;view.c[5][2]=1;view.c[6][1]=1;
        NorthlightWeatherMotion::Tracker camera;camera.update(view,1,360,100,true,0);
        float dx,dy;camera.flow.rainAt(1,.5f,2,dx,dy);
        assert(std::abs(dx+9.5f/33.f)<.00001f&&dy==1);
        view.c[4][0]=-1;view.c[6][1]=-1;
        camera.update(view,1,360,100,true,.016);camera.flow.rainAt(1,.5f,2,dx,dy);
        assert(dx>0&&dy==1&&camera.flow.turnX==0); // Opposite heading, cut rebased.
        view.c[4][0]=1;view.c[5][2]=0;view.c[5][1]=1;view.c[6][1]=0;view.c[6][2]=-1;
        camera.update(view,1,360,0,true,.032);camera.flow.rainAt(.3f,.5f,2,dx,dy);
        assert(dx>0&&dy==0);camera.flow.rainAt(1.7f,.5f,2,dx,dy);assert(dx<0);
        // Looking straight down, parallel rain streaks converge towards the centre.
        for(int direction:{-1,1}){
            State water;water.primed=true;water.aspect=2;water.count=2;water.drops[0]=drop(.4f,.3f);
            water.drops[1]=drop(.8f,.3f);water.drops[1].water=.000004f;
            NorthlightWeatherMotion::Tracker turning;
            for(unsigned frame=0;frame<=24;++frame){
                const float a=direction*(frame/60.f);
                view.c[4][0]=std::cos(a);view.c[4][1]=-std::sin(a);
                view.c[5][1]=0;view.c[5][2]=1;view.c[6][0]=std::sin(a);view.c[6][1]=std::cos(a);view.c[6][2]=0;
                turning.update(view,1,360,0,true,frame/60.);
                water.advance(frame/60.,0,false,0,2,1,true,turning.flow);
            }
            std::printf("Yaw %d: moving drop %.4f, pinned bead %.4f\n",direction,water.drops[0].x,water.drops[1].x);
            assert(water.count==2&&(water.drops[0].x-.4f)*direction<-.03f);
            assert(water.drops[1].x==.8f&&water.drops[1].y==.3f&&water.drops[1].tail()==0);
            turning.update(view,1,360,0,false,.42);assert(turning.flow.turnX==0);
        }
    }
    // Live size tuning rescales both phases of an existing mass and future spawns.
    State sized;sized.primed=true;sized.count=1;sized.drops[0]=drop(.5f,.2f,true);
    sized.advance(0,0,true,0,1,2);assert(std::abs(sized.drops[0].radius()-.02f)<1e-6f);
    sized.advance(0,0,true,0,1,1);assert(std::abs(sized.drops[0].radius()-.01f)<1e-6f);
    State small,large;small.advance(0,.5f,false,0,1,.5f);large.advance(0,.5f,false,0,1,2);
    assert(std::abs(mass(large)/mass(small)-16)<1e-4); // Larger collision radii may already merge seeded drops.
    float mean=0,variance=0;for(unsigned i=0;i<pattern.count;++i)mean+=pattern.drops[i].x/pattern.count;
    for(unsigned i=0;i<pattern.count;++i)variance+=(pattern.drops[i].x-mean)*(pattern.drops[i].x-mean)/pattern.count;
    assert(variance>.1f);
    State drizzle,blizzard;
    for(unsigned f=0;f<=360;++f){drizzle.advance(float(f)/60,.1f,true,0,16.f/9);blizzard.advance(float(f)/60,1,true,0,16.f/9);}
    assert(blizzard.frost>.15f&&blizzard.frost>drizzle.frost*2);
    State nearFire=blizzard;
    for(unsigned f=1;f<=120;++f)nearFire.advance(6+f/60.,1,true,1,16.f/9);
    assert(nearFire.frost<blizzard.frost*.01f); // Sustained heat clears wall frost even during snowfall.
    const float frozenEdge=blizzard.frost;
    for(unsigned f=1;f<=180;++f)blizzard.advance(6+float(f)/60,0,true,1,16.f/9);
    assert(blizzard.frost<frozenEdge*.3f); // Fire melts the accumulated edge as well as individual flakes.
    using L=NorthlightLocalLights::Light;std::array<L,128> lights{};float eye[3]={0,0,0};unsigned rays=0;
    {NorthlightSurfaceFrame view{};view.c[1][0]=1.3f;view.c[1][1]=1.95f;view.c[1][2]=-1;view.c[4][1]=1;view.c[5][2]=1;view.c[6][0]=-1;
     NorthlightWeatherMotion::Tracker wind;wind.update(view,1,90,100,true,0);assert(std::abs(wind.flow.x-9.5f/33.f)<.00001f&&std::abs(wind.flow.z)<1e-5f&&wind.flow.y==1);
     wind.update(view,1,90,100,true,.1);wind.update(view,1,270,100,true,.1);assert(wind.flow.shiftX==0);
     const float angle=.15f;view.c[4][0]=-std::sin(angle);view.c[4][1]=std::cos(angle);view.c[6][0]=-std::cos(angle);view.c[6][1]=-std::sin(angle);
     wind.update(view,1,90,100,true,.116);assert(wind.flow.shiftX<0&&wind.flow.z>0);
     wind.update(view,1,90,100,false,.132);assert(wind.flow.shiftX==0&&wind.flow.shiftY==0);
     view.c[6][0]=1;view.c[6][1]=0;view.c[4][0]=0;view.c[4][1]=-1;wind.update(view,1,90,100,true,.148);assert(wind.flow.shiftX==0); // Camera cuts do not create an impulse.
     for(float direction:{-1.f,1.f}){State sideways;sideways.primed=true;sideways.count=1;sideways.drops[0]=drop(.5f,.5f);NorthlightWeatherMotion::Flow f;f.x=direction;f.y=0;
      for(unsigned i=0;i<=60;++i)sideways.advance(i/60.,0,false,0,1,1,true,f);assert((sideways.drops[0].x-.5f)*direction>.02f);assert(std::abs(sideways.drops[0].angle())>1.4f);}}
    auto clear=[&](const float*,const float*){++rays;return false;};
    lights[0]={{1,0,0},{1,.3f,.1f},0,8,1,3,NorthlightLocalLights::FirePulse};
    const float heat=NorthlightWeatherLensHeat::sample(lights,eye,nullptr,clear);assert(heat>.8f&&rays<=2);
    assert(NorthlightWeatherLensHeat::sample(lights,eye,nullptr,[](const float*,const float*){return true;})==0);
    lights[0].flags=0;assert(NorthlightWeatherLensHeat::sample(lights,eye,nullptr,clear)==0); // An orange window is not a fire.
    for(unsigned i=0;i<128;++i)lights[i]={{1+float(i)*.01f,0,0},{1,.3f,.1f},0,8,1+i,3,NorthlightLocalLights::FirePulse};
    rays=0;NorthlightWeatherLensHeat::sample(lights,eye,eye,clear);assert(rays<=2);
    State stress;auto start=std::chrono::steady_clock::now();
    {NorthlightWeatherMotion::Flow front,back;front.z=-1;back.z=1;NorthlightWeatherSand::State incoming,outgoing;
     incoming.advance(0,1,1,1,front);outgoing.advance(0,1,1,1,back);assert(incoming.count>outgoing.count&&incoming.count<=NorthlightWeatherSand::Capacity);
     const float radius=incoming.specks[0].radius,x=incoming.specks[0].x;incoming.advance(0,1,1,2,back);assert(incoming.specks[0].radius==radius*2&&incoming.specks[0].x==x);
     for(float direction:{-1.f,1.f}){NorthlightWeatherSand::State sand;sand.primed=true;sand.count=1;sand.specks[0]={.5f,.5f,0,0,.004f,1,100,.9f};NorthlightWeatherMotion::Flow f;f.x=direction;f.y=0;
      for(unsigned i=0;i<=60;++i)sand.advance(i/60.,0,1,1,f);assert((sand.specks[0].x-.5f)*direction>.01f);}}
    for(float side:{-1.f,1.f}){
        NorthlightWeatherSand::State sand;sand.primed=true;sand.count=2;
        sand.specks[0]={.4f,.3f,0,0,.002f,1,20,.20f};sand.specks[1]={.6f,.3f,0,0,.007f,1,20,.94f};
        NorthlightWeatherMotion::Flow wind;wind.x=side;wind.y=0;
        for(unsigned f=0;f<=60;++f)sand.advance(f/60.,1,1,1,wind);
        assert(sand.specks[0].x==.4f && sand.specks[0].y==.3f);
        assert((sand.specks[1].x-.6f)*side>.04f && sand.driftX*side>.1f);
        const float x=sand.driftX,grit=sand.specks[1].x;wind.x=-side;
        sand.advance(1,1,1,1,wind);assert(sand.driftX==x && sand.specks[1].x==grit);
    }
    for(unsigned f=0;f<12000;++f){stress.advance(float(f)/120,1,f%2400<1200,f%2400>1000?1.f:0.f,16.f/9);assert(stress.count<=Capacity);
        const unsigned n=stress.vertices(vertices.data(),1080);assert(n==(stress.count+stress.fadeCount)*6&&n<=MaxVertices);
        for(unsigned i=0;i<stress.count;++i){const auto& p=stress.drops[i];assert(std::isfinite(p.x+p.y+p.water+p.snow+p.vy)&&p.mass()>0&&p.water>=0&&p.snow>=0);}
    }
    const double us=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count()/12000;
    std::printf("PASS lens masses: merge/sweep conservation, rivulets, snow clumps, fire-to-water, blocked heat, 30..240 FPS, random positions, cap=%u merges=%u stateBytes=%zu vertexBytes=%zu meanCpuUs=%.3f\n",Capacity,stress.merges,sizeof(State),sizeof(vertices),us);
}
