#pragma once
#include "equipment_lights.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>

// Particle history is owned here, independently of native-light and selection fades.
namespace NorthlightParticleLights {
using Light=NorthlightLocalLights::Light;
inline constexpr unsigned ParticleCapacity=8,NativeCapacity=NorthlightEquipmentLights::Capacity,Capacity=NorthlightLocalLightSelection::Capacity;
inline constexpr unsigned Clusters=32,DrawLimit=32,TrianglesPerDraw=16,Tracks=16;
static_assert(Tracks+NativeCapacity<=256,"candidate indices fit in one byte");
// Draws placed per frame (one triangle each). Only a placed draw within MaxDistance
// takes one of the DrawLimit sampling slots: distant particle systems drawn first
// (city torches, fountains) used to fill the slots and leave the player's weapon dark.
inline constexpr unsigned ProbeLimit=128;inline constexpr float MaxDistance=48.f;
inline constexpr unsigned FlashProbeLimit=64,FlashDrawLimit=4;
inline constexpr float SkyMinEnergy=.000012f;
inline constexpr float EmissionTriangleWeights[4][3]={
    {1.f/3,1.f/3,1.f/3},{.6f,.2f,.2f},{.2f,.6f,.2f},{.2f,.2f,.6f}};
// Established glows can miss a draw or a GPU readback while the camera turns.
// Single observations and lightning still have no fade-in or release tail.
inline constexpr float FollowSeconds=.05f,HoldSeconds=.05f,ReleaseSeconds=.05f,MinEnergy=.003f;
enum class ModelEmission : uint8_t { ProvenProduct, MaskedReflection, AddReflection, CutoutAddReflection, RetailGlow };
inline std::array<float,4> reflectionEmission(ModelEmission mode,const std::array<float,4>& tint,
                                               const std::array<float,4>& base,const std::array<float,4>& reflection){
    std::array<float,4> color{0,0,0,tint[3]};
    for(unsigned c=0;c<3;++c){
        switch(mode){
            case ModelEmission::MaskedReflection:
                color[c]=tint[c]*base[c]*(base[3]+2.f*reflection[c]*(1.f-base[3]));
                break;
            case ModelEmission::AddReflection:
                color[c]=tint[c]*base[c]+reflection[c]*reflection[3];
                break;
            case ModelEmission::CutoutAddReflection:
                color[c]=tint[c]*(base[c]+reflection[c]*reflection[3]*(1.f-base[3]));
                break;
            case ModelEmission::RetailGlow:
                color[c]=base[c]*base[3];
                break;
            case ModelEmission::ProvenProduct:
                break;
        }
    }
    return color;
}
struct Sample {float position[3]{},rgb[3]{};float brightest=0;float flashRadius=0;}; // strongest merged sample
struct Cluster {Sample sample;unsigned count=0;};
inline float peak(const float* rgb){return std::max({rgb[0],rgb[1],rgb[2]});}
inline float brightness(const Sample& s){return std::max(s.brightest,peak(s.rgb));}
// One light per place, whatever the hue: a lightning texture's blue, pale blue and
// white samples made seven stacked lights whose sum followed the particle count.
inline bool same(const Sample& a,const Sample& b,float radius=1.25f){
    if(bool(a.flashRadius)!=bool(b.flashRadius))return false;
    if(a.flashRadius)radius=32.f;
    return NorthlightEquipmentLights::distance2(a.position,b.position)<radius*radius;
}
inline bool triangleIndices(unsigned primitive,std::uint64_t triangle,std::uint64_t (&out)[3]){
    if(triangle>UINT32_MAX)return false;
    if(primitive==4){out[0]=triangle*3;out[1]=out[0]+1;out[2]=out[0]+2;}
    else if(primitive==5){out[0]=triangle;out[1]=triangle+1;out[2]=triangle+2;}
    else if(primitive==6){out[0]=0;out[1]=triangle+1;out[2]=triangle+2;}
    else return false;return out[2]<=UINT32_MAX;
}
struct Draw {
    bool indexed=false;std::int32_t base=0;unsigned minimum=0,vertices=0,first=0;
    bool vertex(std::uint64_t relative,std::uint32_t index,std::uint64_t& result)const{
        if(!indexed){result=std::uint64_t(first)+relative;return result<=UINT32_MAX;}
        if(!vertices||index<minimum||std::uint64_t(index)>=std::uint64_t(minimum)+vertices)return false;
        const auto value=std::int64_t(base)+index;if(value<0||std::uint64_t(value)>UINT32_MAX)return false;
        result=std::uint64_t(value);return true;
    }
};
inline void add(Cluster& cluster,const Sample& sample){
    cluster.sample.flashRadius=std::max(cluster.sample.flashRadius,sample.flashRadius);
    const float scale=1.f/float(cluster.count+1);cluster.sample.brightest=std::max(brightness(cluster.sample),brightness(sample));
    for(unsigned k=0;k<3;++k){cluster.sample.position[k]+=(sample.position[k]-cluster.sample.position[k])*scale;
        cluster.sample.rgb[k]+=(sample.rgb[k]-cluster.sample.rgb[k])*scale;}
    ++cluster.count;
}
class Frame {
    std::array<Cluster,Clusters> current_{};unsigned count_=0;
    std::array<Sample,8> sky_{};unsigned skyCount_=0;
    std::array<std::uint64_t,ParticleCapacity> previous_{};unsigned previousCount_=0;std::uint64_t serial_=0;
    struct Track {
        float position[3]{},rgb[3]{};
        std::uint64_t id=0;
        bool seen=false,established=false;
        float flashRadius=0,missing=0;
    };
    std::array<Track,Tracks> tracks_{};unsigned trackCount_=0;
public:
    bool hasFlash()const{if(skyCount_)return true;for(unsigned i=0;i<count_;++i)if(current_[i].sample.flashRadius>0)return true;return false;}
    bool hasLights()const{return count_||outputCount||trackCount_;}
    std::array<Light,Capacity> output{};unsigned outputCount=0;
    std::array<std::uint64_t,ParticleCapacity> immediate{};unsigned immediateCount=0;
    unsigned draws=0,backgroundDraws=0,accepted=0,deferred=0,triangles=0,points=0,dropped=0,probes=0,distant=0,flashDraws=0,flashProbes=0;
    unsigned shaderMiss=0,textureMiss=0,bufferMiss=0,stateMiss=0,geometryMiss=0;
    // stateMiss by the check that refused the draw (PARTICLELIGHT state=...).
    enum State {BlendOp,AlphaTest,ColorWrite,Depth,Sampler,Projection,States};
    std::array<unsigned,States> stateWhy{};
    void refuse(State why){++stateMiss;++stateWhy[why];}
    // Diagnostics: textures particle draws missed, kept until the PARTICLELIGHT line reads them.
    struct TextureMiss {const void* key=nullptr;unsigned seen=0,width=0,height=0,format=0,levels=0,pool=0,usage=0,type=0;};
    std::array<TextureMiss,8> textureMisses{};unsigned textureMissCount=0;
    bool wantsTextureMiss(const void* key)const{
        if(textureMissCount==textureMisses.size())return false;
        for(unsigned i=0;i<textureMissCount;++i)if(textureMisses[i].key==key)return false;return true;
    }
    void missTexture(const TextureMiss& miss){if(wantsTextureMiss(miss.key))textureMisses[textureMissCount++]=miss;}
    void reset(){count_=previousCount_=trackCount_=outputCount=immediateCount=0;nextFrame();}
    void nextFrame(){count_=skyCount_=0;draws=backgroundDraws=accepted=deferred=triangles=points=dropped=probes=distant=flashDraws=flashProbes=0;shaderMiss=textureMiss=bufferMiss=stateMiss=geometryMiss=0;stateWhy={};}
    bool takeFlashProbe(){if(flashProbes==FlashProbeLimit){++dropped;return false;}++flashProbes;return true;}
    void observeSky(const Sample& sample){
        for(unsigned k=0;k<3;++k)if(!std::isfinite(sample.position[k])||!std::isfinite(sample.rgb[k])||sample.rgb[k]<0||sample.rgb[k]>16)return;
        if(peak(sample.rgb)<SkyMinEnergy)return;
        unsigned at=skyCount_;
        if(at==sky_.size()){at=0;for(unsigned i=1;i<skyCount_;++i)if(brightness(sky_[i])<brightness(sky_[at]))at=i;
            if(brightness(sample)<=brightness(sky_[at]))return;}
        else ++skyCount_;
        sky_[at]=sample;
    }
    void projectSky(const float* inverseView,const float* camera){
        for(unsigned i=0;i<skyCount_;++i){auto s=sky_[i];float direction[3]{},norm=0;
            for(unsigned j=0;j<3;++j){
                if(inverseView)for(unsigned k=0;k<3;++k)direction[j]+=s.position[k]*inverseView[k*4+j];
                else direction[j]=s.position[j]; // The source already supplied a world direction.
                norm+=direction[j]*direction[j];
            }
            if(!std::isfinite(norm)||norm<1e-6f)continue;
            for(auto& d:direction)d/=std::sqrt(norm);
            // Skybox units are artistic, not yards. Place its measured direction
            // on a modelled cloud layer 350 yards above the viewer. Horizon bolts
            // are farther (up to 1750 yards) and obey the same inverse-square law.
            const float distance=350.f/std::max(direction[2],.2f);
            for(unsigned k=0;k<3;++k)s.position[k]=camera[k]+direction[k]*distance;
            s.flashRadius=2000.f;observe(s,camera);
        }
        skyCount_=0;
    }
    bool probeBudgetSpent()const{return probes>=ProbeLimit;}
    bool takeProbe(){if(probeBudgetSpent()){++dropped;return false;}++probes;return true;}
    bool drawBudgetSpent(bool particle)const{return draws>=DrawLimit||(!particle&&backgroundDraws>=DrawLimit/2);}
    bool takeDraw(bool particle=true,bool flash=false){if(flash){if(flashDraws>=FlashDrawLimit){++dropped;return false;}++flashDraws;return true;}if(drawBudgetSpent(particle)){++dropped;return false;}++draws;if(!particle)++backgroundDraws;return true;}
    void observe(const Sample& sample,const float* camera){
        for(unsigned k=0;k<3;++k)if(!std::isfinite(sample.position[k])||std::fabs(sample.position[k])>=100000||
            !std::isfinite(sample.rgb[k])||sample.rgb[k]<0||sample.rgb[k]>16||!std::isfinite(camera[k]))return;
        const float cameraDistance=NorthlightEquipmentLights::distance2(sample.position,camera);
        if(!std::isfinite(sample.flashRadius)||sample.flashRadius<0||sample.flashRadius>2000)return;
        const float reach=sample.flashRadius?sample.flashRadius+MaxDistance:MaxDistance;
        const float power=sample.flashRadius?std::min(256.f,sample.flashRadius*.2f):1.f;
        if(peak(sample.rgb)*power<MinEnergy||cameraDistance>reach*reach)return;
        ++points;
        for(unsigned i=0;i<count_;++i)if(same(current_[i].sample,sample)){add(current_[i],sample);return;}
        unsigned at=count_;
        if(at==Clusters){
            float farthest=-1;for(unsigned i=0;i<count_;++i){const float distance=NorthlightEquipmentLights::distance2(current_[i].sample.position,camera);
                if(!current_[i].sample.flashRadius&&distance>farthest){farthest=distance;at=i;}}
            if(farthest<0||(!sample.flashRadius&&cameraDistance>=farthest)){++dropped;return;}
        }else ++count_;
        current_[at]={sample,1};
        // Reserve tracks before ordinary sources can fill the tracking pool.
        // Reordering only the final output was too late in a crowded scene.
        if(sample.flashRadius)while(at&&!current_[at-1].sample.flashRadius){
            std::swap(current_[at],current_[at-1]);--at;
        }
    }
    // The source-linked host supplies its native observations separately.
    void retireDuplicate(const float* position,const float* colour){
        for(unsigned t=0;t<trackCount_;){
            const auto& c=tracks_[t];
            if(!c.flashRadius&&NorthlightEquipmentLights::sameEmitter(c.position,c.rgb,position,colour))
                tracks_[t]=tracks_[--trackCount_];
            else ++t;
        }
    }
    // A discontinuity snaps to the current observations and clears all holds.
    void publish(const Light* native,unsigned nativeCount,const std::vector<Light>& fixed,
                 const float* camera,NorthlightLocalLightSelection::Tracker& selection,float dtSeconds=0){
        const bool continuous=dtSeconds>0&&dtSeconds<=NorthlightLocalLightSelection::MaxGapSeconds;
        const float follow=continuous?1-std::exp(-dtSeconds/FollowSeconds):1.f;
        const auto owned=[&](const float* position,const float* rgb){
            for(const auto& l:fixed)
                if(NorthlightEquipmentLights::sameEmitter(position,rgb,l.position,l.diffuse,.25f))return true;
            // Draw-bank emitters also have stable IDs and calibrated falloff.
            for(unsigned j=0;native&&j<nativeCount&&j<NativeCapacity;++j)
                if(NorthlightEquipmentLights::sameEmitter(position,rgb,native[j].position,native[j].diffuse))return true;
            return false;
        };
        for(unsigned t=0;t<trackCount_;++t)tracks_[t].seen=false;
        for(unsigned i=0;i<count_;++i){
            const auto& s=current_[i].sample;
            if(!s.flashRadius&&owned(s.position,s.rgb))continue;
            // The average colour at the strongest sample's level (at most 1): not the sum of a draw's particles.
            float target[3];for(unsigned k=0;k<3;++k)target[k]=s.rgb[k]/peak(s.rgb)*(s.flashRadius?
                std::min(256.f,s.flashRadius*.2f)*brightness(s):std::min(1.f,.7f*brightness(s)));
            Track* track=nullptr;float best=2.f*2.f;
            for(unsigned t=0;t<trackCount_;++t){auto& c=tracks_[t];if(c.seen)continue;const float d=NorthlightEquipmentLights::distance2(s.position,c.position);
                if(bool(c.flashRadius)==bool(s.flashRadius)&&d<best){track=&c;best=d;}} // hue varies between frames
            if(track){
                track->established=continuous&&!s.flashRadius;
                const float blend=track->established&&NorthlightEquipmentLights::hueClose(track->rgb,target)?follow:1.f;
                for(unsigned k=0;k<3;++k){
                    track->position[k]+=(s.position[k]-track->position[k])*follow;
                    track->rgb[k]+=(target[k]-track->rgb[k])*blend;
                }
            }
            else{
                if(trackCount_<Tracks)track=&tracks_[trackCount_++];
                else{float weakest=INFINITY;for(auto& c:tracks_)if(!c.seen&&peak(c.rgb)<weakest){weakest=peak(c.rgb);track=&c;}
                    if(!track){++dropped;continue;}}
                *track={};track->id=0xfed0000000000000ull|++serial_;
                for(unsigned k=0;k<3;++k){track->position[k]=s.position[k];track->rgb[k]=target[k];}
            }
            track->seen=true;track->flashRadius=s.flashRadius;track->missing=0;
        }
        std::array<Light,Tracks+NativeCapacity> candidates;unsigned count=0;
        for(unsigned t=0;t<trackCount_;){auto& c=tracks_[t];
            float gain=1.f;
            if(!c.seen){
                c.missing+=dtSeconds;
                if(!continuous||c.flashRadius||c.missing>=HoldSeconds+ReleaseSeconds||owned(c.position,c.rgb)){
                    c=tracks_[--trackCount_];continue;
                }
                // Remember an isolated sample for association only. This also
                // detects a recurring source sampled on alternate frames.
                if(!c.established){++t;continue;}
                gain=1.f-std::max(0.f,c.missing-HoldSeconds)/ReleaseSeconds;
            }
            Light l{};for(unsigned k=0;k<3;++k){l.position[k]=c.position[k];l.diffuse[k]=c.rgb[k]*gain;}
            l.attenuationStart=.5f;l.attenuationEnd=2.f+4.f*std::sqrt(std::min(1.f,peak(c.rgb)));l.kind=2;l.sourceId=c.id;
            // Live glows and particles provide light only, regardless of mesh size.
            if(c.flashRadius){l.attenuationEnd=c.flashRadius;l.flags=NorthlightLocalLights::Flash;}
            candidates[count++]=l;++t;
        }
        const unsigned particleCount=count;
        std::array<std::uint64_t,ParticleCapacity> forgotten;unsigned forgottenCount=0;
        for(unsigned i=0;native&&i<nativeCount&&i<NativeCapacity;++i)candidates[count++]=native[i];
        const auto score=[&](const Light& l){return std::sqrt(NorthlightEquipmentLights::distance2(l.position,camera))-l.attenuationEnd;};
        std::array<unsigned char,Tracks+NativeCapacity> order;order[0]=0;
        if(count>1){std::array<float,Tracks+NativeCapacity> scores;
            for(unsigned i=0;i<count;++i){order[i]=static_cast<unsigned char>(i);scores[i]=score(candidates[i]);}
            std::sort(order.begin(),order.begin()+count,[&](unsigned char a,unsigned char b){
                const bool af=candidates[a].flags&NorthlightLocalLights::Flash,bf=candidates[b].flags&NorthlightLocalLights::Flash;
                if(af!=bf)return af;
                return scores[a]!=scores[b]?scores[a]<scores[b]:candidates[a].sourceId<candidates[b].sourceId;});}
        outputCount=immediateCount=0;unsigned flashes=0;
        for(unsigned i=0;i<count&&outputCount<Capacity;++i){const auto& l=candidates[order[i]];
            const bool particle=order[i]<particleCount;if(particle&&immediateCount==ParticleCapacity)continue;
            if(l.flags&NorthlightLocalLights::Flash){if(flashes==2)continue;++flashes;}
            output[outputCount++]=l;
            if(particle)immediate[immediateCount++]=l.sourceId;}
        for(unsigned i=0;i<previousCount_;++i)
            if(std::find(immediate.begin(),immediate.begin()+immediateCount,previous_[i])==immediate.begin()+immediateCount)forgotten[forgottenCount++]=previous_[i];
        if(forgottenCount){std::sort(forgotten.begin(),forgotten.begin()+forgottenCount);selection.forgetSorted(forgotten.data(),forgottenCount);}
        previousCount_=immediateCount;std::copy_n(immediate.begin(),immediateCount,previous_.begin());
    }
};
}
