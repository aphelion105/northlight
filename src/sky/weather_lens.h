#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#if defined(__SSE2__) || defined(_M_X64)
#include <xmmintrin.h>
#endif
#include "weather_lens_clock.h"
#include "weather_lens_frame.h"
#include "weather_motion.h"
#include "weather_state.h"

// Bounded lens-space water/snow masses. No heap, GPU history or game particles.
namespace NorthlightWeatherLens {
constexpr unsigned Capacity=192;
constexpr unsigned MergeCapacity=56,VisibleCapacity=224,MaxVertices=VisibleCapacity*6;
struct Drop {
    float x=0,y=0,water=0,snow=0,vx=0,vy=0,age=0,life=8,seed=0,previousX=0,previousY=0,runLength=0;
    // A drying stroke no longer collects beads. Reuse its merge count slot.
    union { float joins=0; float glideSpeed; };
    float visualX=0,visualY=0,visualRadius=0,visualSnow=0,shape=0,shapeTarget=0;
    // Keep deposited film separate from the water and ice carried by the head.
    float filmWater=0,wetRadius=0,dryAge=-1;
    static constexpr float settleTime=.60f;
    // Integral of (1 - t)^2. The contact line enters at its current speed
    // and reaches zero speed and acceleration at the end of the glide.
    static float glideTime(float age){
        const float t=std::min(age/settleTime,1.f);
        return (settleTime/3.f)*t*(3.f+t*(t-3.f));
    }
    static float remainingHead(float age){
        const float u=std::max(0.f,1.f-age/settleTime);
        return u*u*(2.6f-1.6f*u);
    }
    // A wet head has a spherical cap. As it drains, its height / footprint
    // radius falls with the remaining fraction of its original area. For a
    // spherical cap with aspect h, the lateral rim normal is 2h/(1+h*h).
    static constexpr float depositedWidthRatio=.68f;
    float lensShape(float phase,float radius)const{
        // Keep the original crystal at rest. Dampen only the phase change
        // during a merge, once per particle on every backend.
        if(phase>=0)return seed*16.f+.4f*(shape-seed*16.f);
        if(shape<0)return shape; // Water donor's contact plane.
        if(water>0&&age<impactEnd&&dryAge<0)return .66f+.34f*easeIn(age/.16f);
        const float head=radius*(phase+2.f);
        const float fill=std::min(1.f,depositedWidthRatio*head/wetRadius);
        const float h=fill*fill;
        return 2.f*h/(1.f+h*h);
    }
    float dryingTime()const{return 1.8f+1.4f*seed;}
    // Radius retreats per screen height travelled. On wet glass the
    // contact line loses less to adhesion, but the thicker moving cap
    // also sheds a fraction of its remaining water into the channel.
    static constexpr float sheddingRate=1.65f;
    float filmRate(float r,float wetness)const{
        return (.074f+.038f*seed)*(1.f-.91f*wetness)+sheddingRate*wetness*r;
    }
    // Implicit midpoint for dr/ds = -filmRate(r). The signed step also
    // reconstructs a pre-existing trail without a second loss model.
    float retreat(float r,float distance,float wetness)const{
        return distance*filmRate(r,wetness)/(1.f+.5f*sheddingRate*wetness*distance);
    }
    // The width of the visible film follows the draining cap more slowly.
    // Do not keep the widest point of a past merger for the entire run.
    static float filmWidth(float width,float distance,float wetness){
        const float half=.25f*sheddingRate*wetness*distance;
        return width*std::max(0.f,1.f-half)/(1.f+half);
    }
    float headMass()const{return water+snow;}
    float mass()const{return headMass()+filmWater;}
    float radius()const{return std::sqrt(std::max(headMass(),0.f));}
    float iceFraction()const{return snow/std::max(headMass(),1e-12f);}
    void leaveFilm(float distance,float size,float wetness){
        // Mass is measured as radius squared. A strip swept along the glass
        // takes more water from a broad head than from a narrow one.
        const float r=std::sqrt(water);
        wetRadius=filmWidth(std::max(wetRadius,depositedWidthRatio*r),distance,wetness);
        const float loss=std::min(r,size*retreat(r/size,distance,wetness));
        const float deposited=std::min(water,loss*(2*r-loss));
        water-=deposited;filmWater+=deposited;
    }
    // Contact-line adhesion varies across the glass. Some wet spots can hold
    // a visible dome until another impact adds enough water to release it.
    float pinRadius()const{return .0028f+.0035f*seed+.031f*std::max(0.f,seed-.47f);}
    float trailLimit(float relativeRadius)const{
        return std::clamp((.04f+relativeRadius*19.f)*(.48f+seed),.025f,.38f);
    }
    float tailForSpeed(float speed)const{
        if(dryAge>=0)return runLength+glideSpeed*glideTime(dryAge);
        const float length=(snow==0||filmWater>0)?runLength:std::max(runLength,std::min(.54f,speed*.30f*joins));
        return water/std::max(headMass(),1e-12f)*length;
    }
    float tail()const{return tailForSpeed(std::sqrt(vx*vx+vy*vy));}
    float angle()const{return std::atan2(vx,vy);}
    // Broad, shallow variation in adhesion. The wind and camera still set
    // the direction of travel. Keep the same frequency in rainGlass.
    float frequency()const{return .95f+1.15f*seed;}
    float bend(float tailLength)const{return std::sin(seed*19.f)*std::min(.0055f,(dryAge>=0?runLength:tailLength)*.08f);}
    // Same lens-fixed channel as rain_lens.hlsli, used by motion and collection.
    float channel(float along)const{
        const float phase=along*frequency()+seed*11.f;
        const float wave=std::abs((phase-std::floor(phase))*2.f-1.f);
        return wave*wave*(3.f-2.f*wave);
    }
    // Collection follows the tapered wet channel in rainGlass, without
    // the pixel filter used to resolve its edges at low resolutions.
    float channelWidth(float r,float wave,float t)const{
        return r*(.26f+.075f*seed+.16f*wave)*(1.f-.60f*t);
    }
    // Reserve room for the final glide, including the steepest possible bend
    // of the painted channel. Near an edge the available glass limits travel.
    float edgeSpeedScale(float time,float margin,float aspect)const{
        const float dx=vx*time,dy=vy*time;
        if(std::min({visualX-margin,aspect-margin-visualX,visualY-margin,1.f-margin-visualY})
           >=std::abs(dx)+std::abs(dy))return 1.f;
        const float slope=3.f*frequency()*std::abs(bend(runLength));
        float scale=1.f;
        auto fit=[&](float room,float step){if(step>0)scale=std::min(scale,std::max(0.f,room)/step);};
        fit(visualX-margin,-dx+slope*std::abs(dy));fit(aspect-margin-visualX,dx+slope*std::abs(dy));
        fit(visualY-margin,-dy+slope*std::abs(dx));fit(1.f-margin-visualY,dy+slope*std::abs(dx));
        return scale;
    }
    void advanceDrying(float dt){
        const float oldAge=dryAge;
        dryAge+=dt;
        if(oldAge>=settleTime)return;
        // previousX/Y hold the last running position. Reconstruct the tip from
        // this fixed point so roundoff and frame cadence cannot drag the film.
        const float speed=std::hypot(vx,vy),distance=glideSpeed*glideTime(dryAge);
        float dx=0,dy=0;
        if(speed>0 && distance>0){
            const float ux=vx/speed,uy=vy/speed,along=previousX*ux+previousY*uy;
            const float cross=bend(runLength)*(channel(along+distance)-channel(along));
            dx=ux*distance+uy*cross;dy=uy*distance-ux*cross;
        }
        x=visualX=previousX+dx;y=visualY=previousY+dy;
        const float ratio=remainingHead(dryAge)/remainingHead(oldAge);
        const float left=water*ratio*ratio;
        filmWater+=water-left;water=left;
    }
    // Real seconds, independent of storm speed. A fresh impact spreads
    // into a low cap, overshoots, then retracts to its equilibrium footprint.
    static constexpr float impactPeak=.075f,impactEnd=.22f;
    static float easeIn(float t){t=std::min(t,1.f);return t*t*(3.f-2.f*t);}
    float footprint()const{
        if(age<impactPeak)return .20f+.96f*easeIn(age/impactPeak);
        return 1.16f-.16f*easeIn((age-impactPeak)/(impactEnd-impactPeak));
    }
    float opacity()const{
        const float arrival=snow>0?std::min(1.f,age*4):easeIn(age/.095f);
        return arrival*std::clamp((life-age)*1.5f,0.f,1.f);
    }
    void primeVisual(){if(visualRadius>0||dryAge>=0)return;visualX=x;visualY=y;visualRadius=radius();visualSnow=iceFraction();shape=shapeTarget=seed*16;}
};
struct State {
    std::array<Drop,Capacity> drops{};
    // These are optical copies. The combined live head owns all physical mass.
    enum class Part { Film, Neck, WaterHead, IceHead };
    static constexpr float drainTime=.28f;
    struct MergeFade {
        Part kind;
        float x,y,targetX,targetY,radius;
        union {float wetRadius;float dryingTime;};
        float tail,vx,vy,seed;
        union {float shape;unsigned receiver;};
        float phase,opacity,age;
        bool film()const{return kind==Part::Film||kind==Part::Neck;}
        float lifetime()const{return film()?dryingTime:kind==Part::IceHead?.35f:drainTime;}
    };
    std::array<MergeFade,MergeCapacity> mergeFades{};
    unsigned fadeCount=0;
    unsigned count=0,merges=0;
    uint32_t random=0x9e3779b9;
    NorthlightWeatherLensClock clock;
    float aspect=1,spawnDebt=0,size=1,frost=0;
    bool primed=false;
    void clear(){
        // Spawn overwrites each slot. Discard the live ranges, including
        // detached film and fading copies of snowflakes.
        count=fadeCount=merges=0;
        spawnDebt=frost=0;clock={};primed=false;
    }
    float noise(){random^=random<<13;random^=random>>17;random^=random<<5;return float(random>>8)*(1.f/16777216);}
    void spawn(bool snowing,bool wetStart=false,const NorthlightWeatherMotion::Flow& forces={},float wetness=0.f){
        // Two pairs of running beads can each need three extra visible parts
        // after their live heads join. Leave space before adding fresh rain.
        const unsigned reserve=!snowing&&wetness>0?6u:0u;
        if(count==Capacity||count+fadeCount+reserve>=VisibleCapacity)return;
        auto& p=drops[count++];p={};p.x=noise()*aspect;p.y=noise();p.seed=noise();
        p.previousX=p.x;p.previousY=p.y;
        const float q=noise(),spread=noise();
        // Restore the pre-film size distribution for streaming water. Keep
        // the smaller spray when the user has switched off rivulets.
        const float spray=q<.58f?.0014f+.0026f*spread:q<.95f?.0040f+.0043f*spread:.0083f+.0053f*spread;
        const float stream=q<.52f?.0022f+.0040f*spread:q<.91f?.0062f+.0078f*spread:.0140f+.0080f*spread;
        const float rainRadius=spray*(1.f-wetness)+stream*wetness;
        // Powder, single crystals and occasional aggregates have different thaw times.
        const float snowRadius=q<.48f?.0030f+.0028f*spread:q<.92f?.0058f+.0045f*spread:.0103f+.007f*spread;
        const float radius=(snowing?snowRadius:rainRadius)*size;
        (snowing?p.snow:p.water)=radius*radius;p.vx=snowing?(noise()-.5f)*.006f:0.f;
        p.life=snowing?12+14*noise():5+7*noise();p.age=.3f+noise()*p.life*.35f;
        if(wetStart&&!snowing&&rainRadius>p.pinRadius()+.001f){
            float dx,dy;forces.rainAt(p.x,p.y,aspect,dx,dy);
            p.vx=.13f*dx;p.vy=.13f*dy;
            p.runLength=p.trailLimit(rainRadius)*(.15f+.85f*noise())*std::min(1.f,std::hypot(dx,dy));
            // The seeded radius is the bead visible now. Reconstruct the mass
            // it already spent on this pre-existing section of wet glass.
            constexpr float maxGain=.65f;
            const float midpoint=rainRadius*(1.f+.5f*maxGain);
            p.runLength=std::min(p.runLength,maxGain*rainRadius/p.filmRate(midpoint,wetness));
            const float earlierRadius=radius-size*p.retreat(rainRadius,-p.runLength,wetness);
            p.wetRadius=Drop::filmWidth(Drop::depositedWidthRatio*earlierRadius,p.runLength,wetness);
            p.filmWater=earlierRadius*earlierRadius-p.water;
        }
        p.primeVisual();
        // Only the pre-existing population starts on already wet glass.
        if(primed&&!snowing){
            p.life-=p.age;p.age=0;
            p.visualRadius=radius*p.footprint();
        }
    }
    MergeFade& capturePart(Part kind,const Drop& p,float tail){
        auto& f=mergeFades[fadeCount++];
        f={kind,p.visualX,p.visualY,p.visualX,p.visualY,p.visualRadius,{p.wetRadius},tail,
           p.vx,p.vy,p.seed,{p.shape},p.visualSnow,p.opacity(),0};
        if(f.film()){f.radius=std::max(f.radius,p.wetRadius);f.dryingTime=p.dryingTime();}
        return f;
    }
    // A donor follows the live receiver until their surfaces have coalesced.
    // Keep references valid when the packed array moves or absorbs a head.
    void moveReceiver(unsigned from,unsigned to){
        for(unsigned k=0;k<fadeCount;++k){
            auto& f=mergeFades[k];
            if((f.kind==Part::WaterHead||f.kind==Part::Neck)&&f.receiver==from)f.receiver=to;
        }
    }
    void removeDrop(unsigned i){
        moveReceiver(i,Capacity);
        --count;
        if(i!=count){drops[i]=drops[count];moveReceiver(count,i);}
    }
    static float transfer(float t){t=std::min(t/drainTime,1.f);return t*t*(3.f-2.f*t);}
    void updateContacts(){
        for(unsigned k=0;k<fadeCount;++k){
            auto& f=mergeFades[k];
            if(f.kind!=Part::WaterHead && f.kind!=Part::Neck)continue;
            if(f.receiver>=count)continue;
            const auto& p=drops[f.receiver];
            if(f.kind==Part::WaterHead){
                f.targetX=p.visualX;f.targetY=p.visualY;
                // Once swallowed, the donor cannot reappear if the receiver
                // accelerates away from the contact point.
                const float left=1.f-transfer(f.age);
                if(left*std::hypot(f.x-f.targetX,f.y-f.targetY)+f.radius*std::sqrt(left)<=p.visualRadius)
                    f.opacity=0;
                continue;
            }
            // Lay film only under the travelling donor. Its tip stops where
            // the donor finished draining, even as the receiver keeps running.
            const float t=transfer(f.age);
            f.vx=(f.x-p.visualX)*t;f.vy=(f.y-p.visualY)*t;
            f.tail=std::hypot(f.vx,f.vy);
            if(f.age>=drainTime)f.receiver=Capacity;
        }
    }
    bool keepContact(const Drop& host,const Drop& donor,float hostTail,float donorTail,
                     bool headHit,float jointX,float jointY,bool pinHost,bool liquid,unsigned receiver){
        const bool pinDonor=liquid&&donorTail>0;
        const unsigned needed=1+unsigned(pinHost)+2*unsigned(pinDonor);
        if(fadeCount+needed>MergeCapacity||count-1+fadeCount+needed>VisibleCapacity)return false;
        if(pinHost)capturePart(Part::Film,host,hostTail);
        float donorFilmRadius=0;
        if(pinDonor){
            auto& film=capturePart(Part::Film,donor,donorTail);
            // A short stroke still fits under the incoming dome. Only its
            // deposited film remains at that spot as the dome slides away.
            const float exposed=std::min(1.f,donorTail/std::max(donor.visualRadius,1e-8f));
            film.radius*=exposed;
            donorFilmRadius=film.radius;
        }

        if(liquid&&!headHit){
            const float a=host.angle(),ux=std::sin(a),uy=std::cos(a);
            const float up=std::clamp((jointX-donor.visualX)*ux+(jointY-donor.visualY)*uy,0.f,hostTail);
            const float along=jointX*ux+jointY*uy;
            const float side=host.bend(hostTail)*(host.channel(along-up)-host.channel(along));
            jointX+=side*uy-up*ux;jointY-=side*ux+up*uy;
        }
        if(pinDonor){
            auto& f=capturePart(Part::Neck,donor,0);
            f.receiver=headHit?receiver:Capacity;
            f.radius=donorFilmRadius;
            f.dryingTime=donor.dryingTime();
            if(!headHit){
                f.vx=f.x-jointX;f.vy=f.y-jointY;f.tail=std::hypot(f.vx,f.vy);
            }
        }
        auto& f=capturePart(donor.visualSnow>.002f?Part::IceHead:Part::WaterHead,donor,0);
        f.targetX=jointX;f.targetY=jointY;
        if(f.kind==Part::WaterHead)f.receiver=liquid&&headHit?receiver:Capacity;
        return true;
    }
    template<bool Grouped=true> void merge(bool rivulets=true){
        if(count<2){if(count)drops[0].primeVisual();return;}
        // Pairwise work is bounded by the 192-bead limit.
        std::array<float,Capacity> radii,tails,bends,axisX,axisY;
        auto measure=[&](unsigned i){const auto& p=drops[i];radii[i]=p.radius();
            if(!rivulets){tails[i]=0;return;}
            // Inactive beads cannot collect. Pure ice and a water bead
            // without a channel have no trail, even when moving.
            if(p.dryAge>=0||p.age<Drop::impactPeak||p.water==0||(p.snow==0&&p.runLength==0)){
                tails[i]=axisX[i]=axisY[i]=bends[i]=0;
                return;
            }
            const float speed=std::sqrt(p.vx*p.vx+p.vy*p.vy);tails[i]=p.tailForSpeed(speed);bends[i]=p.bend(tails[i]);
            axisX[i]=speed>1e-6f?p.vx/speed:0;axisY[i]=speed>1e-6f?p.vy/speed:1;};
#if defined(__SSE2__) || defined(_M_X64)
        // A swept head can hit anywhere between the last two positions.
        // Include the complete channel, its bend and the bead radius in
        // both axial and lateral directions, even for a diagonal tail.
        std::array<float,Capacity> left,right,top,bottom;
        auto bounds=[&](unsigned i){
            const auto& p=drops[i];
            const float pad=2.f*radii[i]+(rivulets?std::abs(bends[i]):0.f)+.00001f;
            const float x=p.x-(rivulets?axisX[i]*tails[i]:0.f);
            const float y=p.y-(rivulets?axisY[i]*tails[i]:0.f);
            left[i]=std::min({p.x,p.previousX,x})-pad;
            right[i]=std::max({p.x,p.previousX,x})+pad;
            top[i]=std::min({p.y,p.previousY,y})-pad;
            bottom[i]=std::max({p.y,p.previousY,y})+pad;
        };
        auto overlaps=[&](unsigned i,unsigned j){
            const auto x=_mm_and_ps(_mm_cmple_ps(_mm_loadu_ps(&left[j]),_mm_set1_ps(right[i])),
                                    _mm_cmpge_ps(_mm_loadu_ps(&right[j]),_mm_set1_ps(left[i])));
            const auto y=_mm_and_ps(_mm_cmple_ps(_mm_loadu_ps(&top[j]),_mm_set1_ps(bottom[i])),
                                    _mm_cmpge_ps(_mm_loadu_ps(&bottom[j]),_mm_set1_ps(top[i])));
            return _mm_movemask_ps(_mm_and_ps(x,y));
        };
#endif
        for(unsigned i=0;i<count;++i){
            drops[i].primeVisual();measure(i);
#if defined(__SSE2__) || defined(_M_X64)
            if constexpr(Grouped)bounds(i);
#endif
        }
        auto inTrail=[&](unsigned head,unsigned bead){
            if(tails[head]<=0)return false;
            const auto& a=drops[head];const auto& b=drops[bead];const float dx=b.x-a.x,dy=b.y-a.y;
            const float up=-dx*axisX[head]-dy*axisY[head];
            if(up<0||up>tails[head]+radii[bead])return false;
            const float cross=dx*axisY[head]-dy*axisX[head];
            if(std::abs(cross)>radii[head]+radii[bead]+std::abs(bends[head]))return false;
            const float t=std::clamp(up/tails[head],0.f,1.f);
            const float start=a.x*axisX[head]+a.y*axisY[head];
            const float wave=a.channel(start-std::min(up,tails[head]));
            const float width=a.channelWidth(radii[head],wave,t);
            return std::abs(cross-bends[head]*(wave-a.channel(start)))<width+radii[bead];
        };
        for(unsigned i=0;i<count;++i)for(unsigned j=i+1;j<count;){
            if(drops[i].dryAge>=0||drops[i].age<Drop::impactPeak)break;
#if defined(__SSE2__) || defined(_M_X64)
            if constexpr(Grouped){
                // Skip only the disjoint prefix. A merge can change both
                // boxes and swap the last drop into j before the next test.
                static constexpr unsigned char first[]={4,0,1,0,2,0,1,0,3,0,1,0,2,0,1,0};
                while(j+4<=count){
                    const auto mask=overlaps(i,j);
                    if(mask){j+=first[mask];break;}
                    j+=4;
                }
                if(j==count)break;
            }
#endif
            auto& a=drops[i];auto& b=drops[j];
            // Do not swallow a fresh impact before its contact patch opens.
            if(b.dryAge>=0||b.age<Drop::impactPeak){++j;continue;}
            const float dx=a.previousX-b.previousX,dy=a.previousY-b.previousY,r=radii[i]+radii[j];
            const float vx=a.x-b.x-dx,vy=a.y-b.y-dy;
            const float endX=dx+vx,endY=dy+vy;
            const bool separated=(dx>r&&endX>r)||(dx<-r&&endX<-r)||(dy>r&&endY>r)||(dy<-r&&endY<-r);
            bool headHit=false;
            if(!separated){const float v2=vx*vx+vy*vy;
                const float t=v2>1e-12f?std::clamp(-(dx*vx+dy*vy)/v2,0.f,1.f):0;
                const float cx=dx+t*vx,cy=dy+t*vy;headHit=cx*cx+cy*cy<r*r;}
            const bool trailA=!headHit&&inTrail(i,j),trailB=!headHit&&inTrail(j,i);
            if(!headHit&&!trailA&&!trailB){++j;continue;}
            const bool liquid=a.snow+b.snow==0 && a.visualSnow<=.002f && b.visualSnow<=.002f;
            // The heavier carried head survives. Equal beads prefer the
            // established channel, then a stable identity across array swaps.
            const bool heavierB=b.headMass()!=a.headMass()?b.headMass()>a.headMass():
                tails[j]!=tails[i]?tails[j]>tails[i]:b.seed!=a.seed?b.seed<a.seed:
                b.y!=a.y?b.y>a.y:b.x<a.x;
            const bool reverse=liquid?heavierB:trailB;
            // A light runner can sweep up smaller beads with its wet tail.
            // Brushing a heavier remote head only wets the crossing point.
            if(liquid&&!headHit && !(reverse?trailB:trailA)){++j;continue;}
            const Drop& host=reverse?b:a;const Drop& donor=reverse?a:b;
            const float ma=host.headMass(),mb=donor.headMass(),total=ma+mb;
            if(!(total>0)){++j;continue;}
            const float jointX=liquid?host.visualX:headHit?(host.x*ma+donor.x*mb)/total:host.x;
            const float jointY=liquid?host.visualY:headHit?(host.y*ma+donor.y*mb)/total:host.y;
            const float hostTail=tails[reverse?j:i],donorTail=tails[reverse?i:j];
            // Picking up a bead does not cut a new end into the old channel.
            // Only a second stream meeting it at an angle makes a fork.
            const float dot=host.vx*donor.vx+host.vy*donor.vy;
            const float cross=host.vx*donor.vy-host.vy*donor.vx;
            const bool fork=liquid&&headHit&&hostTail>0&&donorTail>0&&std::abs(cross)>.20f*dot;
            if(!keepContact(host,donor,hostTail,donorTail,headHit,jointX,jointY,fork,liquid,i)){++j;continue;}
            if(reverse)std::swap(a,b);
            if(liquid && headHit){
                // Surface adhesion keeps the receiving tangent dominant.
                // Bound the donor impulse even when a tiny bead moves fast.
                const float share=mb/total,dx=b.vx-a.vx,dy=b.vy-a.vy;
                const float speed=std::hypot(a.vx,a.vy);
                const float gain=.45f*share*std::min(1.f,std::max(speed,.06f)/std::max(std::hypot(dx,dy),1e-8f));
                if(hostTail>0&&!fork&&speed>1e-6f){
                    // Only accept momentum along the channel. Rotating the
                    // head here would swing the entire wet path sideways.
                    const float scale=std::max(1.f-.45f*share,1.f+gain*(dot/(speed*speed)-1.f));
                    a.vx*=scale;a.vy*=scale;
                }else{
                    a.vx+=gain*dx;a.vy+=gain*dy;
                    // Deflect only real momentum. Two resting drops must
                    // not rotate sideways for a frame before gravity acts.
                    const float ux=a.vx,uy=a.vy;
                    const float skew=std::abs(a.vy*dx-a.vx*dy)/std::max(speed*speed,.0001f);
                    const float side=(2.f*noise()-1.f)*.46f*share/(1.f+skew);
                    a.vx+=uy*side;a.vy-=ux*side;
                    a.runLength=0;
                }
            }else if(!liquid){
                a.x=jointX;a.y=jointY;
                a.vx=(a.vx*ma+b.vx*mb)/total;a.vy=(a.vy*ma+b.vy*mb)/total;
            }
            if(a.snow+b.snow>0)a.shapeTarget+=.5f+.7f*mb/total;
            a.previousX=a.x;a.previousY=a.y;
            a.water+=b.water;a.filmWater+=b.filmWater;a.snow+=b.snow;
            // Keep the receiver's age. A fresh arrival must not replay its
            // impact animation on the whole stream or extinguish the head.
            if(liquid)a.life=a.age+std::max(a.life-a.age,b.life-b.age);
            else{a.age=std::min(a.age,b.age);a.life=std::max(a.life,b.life);}
            a.joins=std::min(4.f,a.joins+b.joins+1);
            if(!liquid){a.runLength=std::max(a.runLength,b.runLength);a.wetRadius=std::max(a.wetRadius,b.wetRadius);}
            measure(i);
            moveReceiver(j,i);removeDrop(j);radii[j]=radii[count];tails[j]=tails[count];
            if(rivulets){bends[j]=bends[count];axisX[j]=axisX[count];axisY[j]=axisY[count];}++merges;
#if defined(__SSE2__) || defined(_M_X64)
            if constexpr(Grouped){
                bounds(i);
                if(j<count)bounds(j);
            }
#endif
        }
    }
    void advance(double seconds,float intensity,bool snowing,float heat,float imageAspect,float sizeScale=1.f,bool rivulets=true,const NorthlightWeatherMotion::Flow& forces={}){
        if(!std::isfinite(seconds)||seconds<0)return;
        if(!std::isfinite(imageAspect)||imageAspect<.25f||imageAspect>8)return;
        // The pass is skipped in dry weather. Check the real gap before
        // the motion clock limits the simulation step to a tenth of a second.
        if(clock.started&&seconds-clock.previous>NorthlightWeather::kHoldSeconds)clear();
        intensity=std::isfinite(intensity)?std::clamp(intensity,0.f,1.f):0;
        heat=std::isfinite(heat)?std::clamp(heat,0.f,1.f):0;
        // During a continuous transition, incoming rain thaws the remaining ice.
        if(!snowing)heat=std::max(heat,intensity);
        sizeScale=std::isfinite(sizeScale)?std::clamp(sizeScale,.25f,3.f):1.f;
        if(size!=sizeScale){const float scale=sizeScale/size,gain=scale*scale;
            for(unsigned i=0;i<count;++i){drops[i].water*=gain;drops[i].filmWater*=gain;drops[i].snow*=gain;drops[i].visualRadius*=scale;drops[i].wetRadius*=scale;}
            for(unsigned i=0;i<fadeCount;++i){auto& f=mergeFades[i];f.radius*=scale;if(!f.film())f.wetRadius*=scale;}size=sizeScale;}
        if(aspect!=imageAspect){const float gain=imageAspect/aspect;
            for(unsigned i=0;i<count;++i){drops[i].x*=gain;drops[i].visualX*=gain;drops[i].previousX*=gain;}
            for(unsigned i=0;i<fadeCount;++i){mergeFades[i].x*=gain;mergeFades[i].targetX*=gain;}
            aspect=imageAspect;}
        if(clock.started&&seconds==clock.previous)return;
        const double before=clock.elapsed,oldTime=clock.previous;const bool started=clock.started;
        clock.advance(seconds,intensity);
        const float motion=float(clock.elapsed-before);
        const float dt=started?float(std::clamp(seconds-oldTime,0.,.1)):0;
        const float wetness=(!snowing&&rivulets)?intensity:0.f;
        if(!primed){
            // Different storms start with different glass coverage. Replays with the same clock are repeatable.
            if(!snowing){random^=uint32_t(std::fmod(seconds*1000.,4294967296.));if(!random)random=1;}
            for(unsigned i=0,n=35+unsigned(80*intensity);i<n;++i)spawn(snowing,rivulets,forces,wetness);
            primed=true;
        }
        // Melting transfers mass, so the same flake becomes a wet bead and runs.
        // A warm contact line retreats by a distance per second. Fine crystals
        // disappear first, while larger clusters retain an icy core.
        const float meltDepth=dt*heat*(.006f+.008f*heat)*size;
        const float relax=1-std::exp(-dt*5),joinedRelax=1-std::exp(-dt*2),visualEase=1-std::exp(-dt*9),speedGain=dt>0?motion/dt:0;
        // Keep space for the next junctions without evicting visible heads.
        // Only detached, older film dries faster under sustained load. The
        // first part of the transfer and live channels keep their own clocks.
        const unsigned room=std::min(MergeCapacity-fadeCount,VisibleCapacity-count-fadeCount);
        const float pressure=std::max(0.f,1.f-float(room)/(MergeCapacity*.5f));
        const float filmStep=dt+std::min(.2f,6.f*dt)*pressure*pressure;
        for(unsigned i=0;i<fadeCount;){
            auto& f=mergeFades[i];f.age+=(f.film()&&f.age>drainTime)?filmStep:dt;
            if(f.age>=f.lifetime()||(!rivulets&&f.film()))f=mergeFades[--fadeCount];else ++i;
        }
        for(unsigned i=0;i<count;){
            auto& p=drops[i];
            if(p.dryAge>=0){
                p.advanceDrying(dt);
                if(!rivulets||p.dryAge>=p.dryingTime()){removeDrop(i);continue;}
                ++i;continue;
            }
            p.primeVisual();p.age+=dt;
            if(p.snow>0&&meltDepth>0){
                const float core=std::max(0.f,std::sqrt(p.snow)-meltDepth*(.86f+.28f*p.seed));
                const float solid=std::min(p.snow,core*core);
                p.water+=p.snow-solid;p.snow=solid;
            }
            float fraction=p.iceFraction(),radius=p.radius();
            // Surface tension holds the small beads. A larger mass depins and drains.
            const float pin=p.pinRadius();
            // Once released, a bead slides on wet glass until the small remaining
            // meniscus spreads into the film. Fresh, pinned beads stay round.
            const float sliding=rivulets&&p.runLength>0&&p.filmWater>0?.48f:0.f;
            const float relative=radius/size;
            const float midRadius=sliding?std::max(0.f,relative-p.retreat(relative,.5f*motion*std::hypot(p.vx,p.vy),wetness)):relative;
            const float mobile=std::clamp((midRadius-pin)*330.f+.17f*p.joins,sliding,1.f);
            const float waterSpeed=mobile*(.065f+std::min(.19f,midRadius*8.f))*(.8f+.4f*p.seed);
            const float looseIce=fraction*std::clamp(1.45f-2.25f*p.seed,0.f,1.f);
            const float drift=.025f*looseIce+waterSpeed*(1-fraction);
            const float gust=drift==0?1.f:1+.22f*std::sin(float(before+motion*.5f)*.47f+p.seed*2);
            float dx=forces.x,dy=forces.y;
            if(fraction<1.f){
                forces.rainAt(p.x,p.y,aspect,dx,dy);
                dx+=(forces.x-dx)*fraction;dy+=(forces.y-dy)*fraction;
            }
            float cameraX,cameraY;
            forces.cameraAt(p.x,p.y,aspect,cameraX,cameraY);
            // Scale the target once so lens speed follows real time even
            // when the weather clock changes speed during a storm.
            const float slip=.32f*mobile*(1-fraction)+.24f*looseIce;
            const float response=speedGain>0?slip/speedGain:0.f;
            const float target=drift*dy*gust+response*cameraY;
            const float targetX=drift*dx*gust+response*cameraX
                +(looseIce==0?0.f:std::sin(float(clock.elapsed)*1.3f+p.seed*19.f)*.009f*looseIce);
            const float oldVx=p.vx,oldVy=p.vy;
            p.previousX=p.x;p.previousY=p.y;
            const bool joined=p.joins>0 && fraction==0;
            const float ease=joined?joinedRelax:relax,dragIntegral=ease*(joined?.5f:.2f);
            p.x+=(targetX*dt+(p.vx-targetX)*dragIntegral)*speedGain;p.vx+=(targetX-p.vx)*ease;
            p.y+=(target*dt+(p.vy-target)*dragIntegral)*speedGain;p.vy+=(target-p.vy)*ease;
            bool reachedEdge=false;
            if(rivulets&&(mobile>0||p.runLength>0)&&p.water>p.snow){
                const float dx=p.x-p.previousX,dy=p.y-p.previousY,distance=std::hypot(dx,dy);
                if(distance>0){
                    const float ux=dx/distance,uy=dy/distance,along=p.previousX*ux+p.previousY*uy;
                    const float limit=p.trailLimit(radius/size);
                    const float turn=std::abs(oldVx*p.vy-oldVy*p.vx)/std::max(.0001f,oldVx*p.vx+oldVy*p.vy);
                    float remaining=p.runLength;
                    if(p.joins>0 && p.snow==0 && p.visualSnow<=.002f && remaining>0){
                        // Estimate how far the rear would slide on this curve
                        // from curvature (turn / distance) and stroke length.
                        // Subdivide before it moves across the wetted width.
                        // A length limit moves the tapered rear continuously.
                        // Only a change of heading leaves a separate deposit.
                        if(turn*remaining*remaining>distance*p.wetRadius &&
                           fadeCount<MergeCapacity && count+fadeCount<VisibleCapacity){
                            auto& film=capturePart(Part::Film,p,remaining);
                            film.vx=oldVx;film.vy=oldVy;remaining=0;
                        }
                    }else{
                        remaining/=1.f+2.f*turn;
                    }
                    // Bound the stroke even when the fade pool has no room
                    // for a detached film. Never truncate an existing path.
                    p.runLength=std::max(remaining,std::min(limit,remaining+distance));
                    const float cross=p.bend(p.runLength)*(p.channel(along+distance)-p.channel(along));
                    p.x+=uy*cross;p.y-=ux*cross;
                    // A small head reaching the frame boundary spreads the remaining
                    // water at the last point on the glass, in any flow direction.
                    if(p.snow==0 && radius<.011f*size){
                        const float x=std::clamp(p.x,std::min(p.previousX,radius),std::max(p.previousX,aspect-radius));
                        const float y=std::clamp(p.y,std::min(p.previousY,radius),std::max(p.previousY,1.f-radius));
                        reachedEdge=x!=p.x||y!=p.y;
                        if(reachedEdge){
                            const float clipped=std::hypot(x-p.previousX,y-p.previousY);
                            p.runLength=std::min(p.runLength,remaining+clipped);p.x=x;p.y=y;
                        }
                    }
                    p.leaveFilm(std::hypot(p.x-p.previousX,p.y-p.previousY),size,wetness);
                    radius=p.radius();fraction=p.iceFraction();
                }
            }
            if(!rivulets){p.runLength=0;p.wetRadius=0;}
            p.visualX+=p.x-p.previousX;p.visualY+=p.y-p.previousY;
            // Pinned beads and adhered crystals can flex without moving
            // their contact point, merging neighbours or depositing a trail.
            const float flex=p.runLength>0?0.f:std::min(.012f,2.f*radius)*
                ((1.f-mobile)*(1.f-fraction)+fraction-looseIce);
            p.visualX+=(p.x-p.visualX+flex*std::clamp(cameraX,-1.f,1.f))*visualEase;
            p.visualY+=(p.y-p.visualY+flex*std::clamp(cameraY,-1.f,1.f))*visualEase;
            if(!p.joins&&p.snow==0&&p.age-dt<Drop::impactEnd)p.visualRadius=radius*p.footprint();
            else p.visualRadius+=(radius-p.visualRadius)*visualEase;
            p.visualSnow+=(fraction-p.visualSnow)*visualEase;
            p.shape+=(p.shapeTarget-p.shape)*visualEase;
            const float tail=rivulets?p.tail():0;
            if(rivulets&&p.snow==0&&p.wetRadius>0&&tail>0){
                const float glide=Drop::settleTime/3.f;
                const bool nearEdge=radius<.011f*size &&
                    (reachedEdge||p.edgeSpeedScale(speedGain*(glide+dt),radius,aspect)<1.f);
                if(radius<=size*std::max(.0018f,.70f*pin)||nearEdge||p.age+.70f>=p.life){
                    p.runLength=tail;p.dryAge=0;p.visualSnow=0;
                    p.previousX=p.x=p.visualX;p.previousY=p.y=p.visualY;
                    // Convert the storm clock to real seconds once. Later camera
                    // turns cannot redirect water already spread on the glass.
                    const float speedScale=speedGain*(nearEdge?p.edgeSpeedScale(speedGain*glide,radius,aspect):1.f);
                    p.glideSpeed=std::hypot(p.vx,p.vy)*speedScale;
                    ++i;continue;
                }
            }
            if(p.y-radius-tail>1||p.y+radius+tail<0||p.x+radius+tail<0||p.x-radius-tail>aspect||p.age>=p.life){removeDrop(i);continue;}++i;
        }
        spawnDebt+=dt*(snowing?22:85)*intensity*(.45f+.55f*std::clamp(-forces.z,0.f,1.f));
        for(unsigned n=0;n<12&&spawnDebt>=1;++n){spawn(snowing,false,forces,wetness);spawnDebt-=1;}
        spawnDebt=std::min(spawnDebt,1.f);if(snowing||rivulets)merge(rivulets);
        updateContacts();
        float snowMass=0;if(snowing)for(unsigned i=0;i<count;++i)if(drops[i].y<1)snowMass+=drops[i].snow;
        const float targetFrost=snowing?std::clamp(snowMass/(aspect*.0035f),0.f,1.f)*(.15f+.85f*intensity):0;
        const float coldLoad=targetFrost*(1.f-heat)*(1.f-heat);
        const float frostRate=coldLoad>frost?.8f:.5f+heat*3.f;
        frost+=(coldLoad-frost)*(1-std::exp(-dt*frostRate));
    }
    template<class Emit> void drawContact(const MergeFade& f,Emit& emit)const{
        const float t=std::min(1.f,f.age/f.lifetime()),ease=t*t*(3.f-2.f*t);
        Drop material;material.seed=f.seed;material.shape=f.kind==Part::IceHead?f.shape:0.f;material.vx=f.vx;material.vy=f.vy;
        if(f.film()){
            material.dryAge=0;material.glideSpeed=0;material.runLength=f.tail;
            // At contact the stripe still has its incoming width. Its edges
            // recede on the same drying curve as a naturally exhausted drop.
            const float width=f.radius*(1.f-.55f*ease);
            material.wetRadius=width;
            const float growth=std::min(1.f,f.age/.14f);
            const float neck=f.kind==Part::Neck?growth*growth*(3.f-2.f*growth):1.f;
            emit(material,f.x,f.y,width,-2.f,f.opacity*(1.f-ease)*neck);
            return;
        }
        const bool ice=f.kind==Part::IceHead;
        // Drain projected area as the smaller bead is pulled into the
        // receiver. A linear radius loss used to erase its dome too early.
        const float radius=ice?f.radius:f.radius*std::sqrt(1.f-ease);
        const float x=f.x+(f.targetX-f.x)*ease,y=f.y+(f.targetY-f.y)*ease;
        float opacity=ice?1.f-ease:std::min(1.f,(1.f-ease)*8.f);
        if(!ice&&f.receiver<count){
            // A submerged cap has no independent rim or highlight. Hide it
            // by the fraction of its diameter still outside the receiving cap.
            const float dx=x-f.targetX,dy=y-f.targetY,distance=std::hypot(dx,dy);
            const float host=drops[f.receiver].visualRadius;
            const float contact=(distance-host)/std::max(radius,1e-8f);
            opacity*=Drop::easeIn(std::max(0.f,.5f+.5f*contact));
            // The local positive axis points out of the receiver. Pack the
            // signed contact distance outside the normal [0,1] rim range.
            material.vx=dx;material.vy=dy;
            material.shape=std::min(-1.f,contact-3.f);
            if(f.wetRadius==0&&f.age>0){
                // The contracting bead's own quad bridges the exposed gap.
                const float reach=std::max(0.f,distance-.75f*host);
                material.dryAge=material.glideSpeed=0;
                material.runLength=std::min(4.f*radius,reach)*std::min(1.f,t*6.f);
            }
        }
        material.wetRadius=f.wetRadius>0?f.wetRadius:Drop::depositedWidthRatio*f.radius;
        emit(material,x,y,radius,ice?f.phase:-1.f,f.opacity*opacity);
    }
    template<class Emit> void visibleParticles(Emit&& emit)const{
        // Film underneath moving water, contracting heads above their junction.
        for(unsigned i=0;i<fadeCount;++i)if(mergeFades[i].film())drawContact(mergeFades[i],emit);
        for(unsigned i=0;i<count;++i){const auto& p=drops[i];
            float opacity=p.opacity();
            float radius=p.visualRadius>0?p.visualRadius:p.radius();
            float phase=p.visualRadius>0?p.visualSnow:p.iceFraction();
            if(p.wetRadius>0 && phase<=.002f){
                float head=radius,filmRadius=p.wetRadius;
                if(p.age<Drop::impactEnd)filmRadius=std::min(filmRadius,head);
                if(p.dryAge>=0){
                    head*=Drop::remainingHead(p.dryAge);
                    const float t=p.dryAge/p.dryingTime();
                    const float dried=t*t*(3.f-2.f*t);
                    // The sides of the wet stripe recede as the glass dries.
                    // Its centerline stays registered to the original path.
                    filmRadius*=1.f-.55f*dried;
                    opacity*=1.f-dried;
                }
                // Negative phase stores head / channel radius minus two. This
                // keeps the film visible with zero head using the same quad.
                radius=std::max(head,filmRadius);
                phase=head/radius-2.f;
            }
            if(p.water>0&&p.age<Drop::impactEnd&&phase==0)phase=-1.f;
            emit(p,p.visualRadius>0?p.visualX:p.x,p.visualRadius>0?p.visualY:p.y,radius,phase,opacity);
        }
        for(unsigned i=0;i<fadeCount;++i)if(!mergeFades[i].film())drawContact(mergeFades[i],emit);
    }
    template<class Emit> void particles(bool rivulets,Emit&& emit)const{
        visibleParticles([&](const Drop& p,float x,float y,float r,float fraction,float opacity){
            const float tail=rivulets?p.tail():0;
            emit(Particle{x,y,std::clamp(r,.001f,.05f),tail,p.bend(tail),fraction,opacity,p.seed,p.lensShape(fraction,r),p.angle()});
        });
    }
    unsigned vertices(Vertex* output,unsigned height,bool rivulets=true)const{
        unsigned used=0;
        particles(rivulets,[&](const Particle& p){p.quad(output+used,height,aspect);used+=6;});
        return used;
    }
};
}
