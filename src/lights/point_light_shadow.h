#pragma once
// Portable point-shadow selection and D3D cube projection. No device APIs.
#include "local_shadow_signature.h"
#include "point_shadow_clip.h"
#include "point_shadow_refresh.h"
#include "local_light_scissor.h"
#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <vector>
namespace NorthlightPointShadow {
// LocalLighting c7-c9. The host supplies the colour used by its direct pass.
inline void receiverRows(float (*rows)[4],const NorthlightLocalLights::Light& light,
                         const float* colour,unsigned resolution){
    const float range=light.attenuationEnd;
    const float start=std::min(light.attenuationStart,range*.9f);
    std::copy_n(light.position,3,rows[7]);rows[7][3]=1.f/std::max(range-start,.05f);
    std::copy_n(colour,3,rows[8]);rows[8][3]=range;
    rows[9][0]=CubeNear;rows[9][1]=range;rows[9][2]=1.f/resolution;rows[9][3]=1.f;
}
// The only temporal quality tradeoff: in a crowd, reuse a *complete* world-space
// cube until 33 ms has elapsed. Never mix faces from different update times,
// except by the explicit PointShadowFacesPerFrame<6 opt-in (FaceCycle below).
// Resource/map invalidation is supplied by the owner. Failed partial updates
// must invalidate before drawing the first face, and commit only after all six.
inline bool sameCube(const NorthlightLocalLights::Light& a,const NorthlightLocalLights::Light& b){
    return a.sourceId==b.sourceId&&a.kind==b.kind&&a.attenuationEnd==b.attenuationEnd&&
           !((a.flags^b.flags)&NorthlightLocalLights::GlassEmitter)&&
           (!(a.flags&NorthlightLocalLights::GlassEmitter)||a.attenuationStart==b.attenuationStart)&&
           a.position[0]==b.position[0]&&a.position[1]==b.position[1]&&a.position[2]==b.position[2];
}
// An identified native emitter may hold its complete previous cube for one
// due frame under budget pressure. Its direct light keeps the current origin.
inline bool smallNativeCubeMotion(const NorthlightLocalLights::Light& previous,
                                  const NorthlightLocalLights::Light& current){
    if((current.sourceId>>52)!=0xfec||previous.sourceId!=current.sourceId||
       previous.attenuationEnd!=current.attenuationEnd)return false;
    const float dx=current.position[0]-previous.position[0];
    const float dy=current.position[1]-previous.position[1];
    const float dz=current.position[2]-previous.position[2];
    const float limit=std::min(.125f,current.attenuationEnd/128.f);
    return dx*dx+dy*dy+dz*dz<=limit*limit;
}
// Exact ordered membership of immutable live terrain. Weak references prevent
// address reuse from matching an expired capture without retaining its payload.
struct LiveFace {
    static constexpr unsigned Limit=8;
    std::weak_ptr<const void> owners[Limit];
    unsigned count=Limit+1;
    template<class List,class Owner>
    bool matches(const List& list,Owner owner)const{
        if(count>Limit||list.size()!=count)return false;
        for(unsigned i=0;i<count;++i){
            const auto prior=owners[i].lock();
            if(!prior||prior.get()!=owner(list[i]).get())return false;
        }
        return true;
    }
    template<class List,class Owner>
    void remember(const List& list,Owner owner){
        const unsigned used=count<=Limit?count:0;
        count=list.size()>Limit?Limit+1:unsigned(list.size());
        const unsigned next=count<=Limit?count:0;
        for(unsigned i=0;i<next;++i)owners[i]=owner(list[i]);
        for(unsigned i=next;i<used;++i)owners[i].reset();
    }
};

// A revision may cover a much larger region than the lamp. Reuse a face
// only after its complete set of contributing layers has been proved.
inline unsigned matchingFaces(bool compatible,unsigned staticMask,unsigned terrainMask,unsigned liveMask){
    return compatible?(staticMask&terrainMask&liveMask&63u):0u;
}
using FaceDigests=std::array<NorthlightLocalShadowSignature::Digest,6>;
inline unsigned equalFaces(const FaceDigests& a,const FaceDigests& b){
    unsigned mask=0;
    for(unsigned f=0;f<6;++f)if(a[f]==b[f])mask|=1u<<f;
    return mask;
}
struct RefreshSchedule {
    bool complete=false;
    bool usable=false; /* every face holds a complete draw of `light` (complete implies usable) */
    uint32_t updatedAt=0;
    uint64_t generation=0;
    NorthlightLocalLights::Light light{};
    void invalidate(){complete=usable=false;}
    // A face cycle in progress: due on every frame until it commits, while the
    // cube (each face complete, of the same light) stays in use.
    void stale(){complete=false;}
    static uint32_t period(size_t replayCount,uint32_t minimumMs=0){
        return std::max(minimumMs,replayCount>=256?33u:0u);
    }
    bool due(uint32_t now,const NorthlightLocalLights::Light& current,uint64_t meshGeneration,
             size_t replayCount,bool invalidated,uint32_t minimumMs=0)const{
        if(invalidated||!complete||generation!=meshGeneration||!sameCube(light,current))return true;
        return uint32_t(now-updatedAt)>=period(replayCount,minimumMs);
    }
    void commit(uint32_t now,const NorthlightLocalLights::Light& current,uint64_t meshGeneration){
        updatedAt=now;light=current;generation=meshGeneration;complete=usable=true;
    }
};
inline bool holdSmallMovingCube(bool previouslyHeld,uint32_t age,uint32_t frame,unsigned slot,long area,uint64_t fullArea,
                               uint32_t period,bool overloadedCrowd=false){
    // Compatible emitter motion is checked before either path. Under crowd
    // pressure a single frame can already exceed the ordinary 66 ms window.
    if(overloadedCrowd)return !previouslyHeld&&age<150&&frame&&area>0&&fullArea&&((frame+slot)&1u);
    return age<std::clamp(period,33u,67u)+33u&&holdSmallCube(previouslyHeld,age,frame,slot,area,fullArea);
}
// 0.3.151 PointShadowFacesPerFrame<6: one refresh of an unchanged light spread
// over ceil(6/n) fresh frames, each face complete when drawn. Groups are
// balanced by the previous update's draws per face (longest first onto the
// lightest group with room; ties by face and group index), since crowds sit in
// the horizontal faces. n>=6 is one group of all six faces: the 0.3.150 path.
inline unsigned partitionFaces(unsigned perFrame,const unsigned (&weights)[6],unsigned (&masks)[6]){
    perFrame=perFrame<1?1:perFrame>6?6:perFrame;const unsigned groups=(6+perFrame-1)/perFrame;
    if(groups==1){masks[0]=63;for(unsigned i=1;i<6;++i)masks[i]=0;return 1;}
    unsigned order[6]={0,1,2,3,4,5},sizes[6]={},load[6]={};
    for(unsigned i=1;i<6;++i)for(unsigned j=i;j>0&&weights[order[j]]>weights[order[j-1]];--j)std::swap(order[j],order[j-1]);
    for(auto& m:masks)m=0;
    if(perFrame==1){for(unsigned i=0;i<6;++i)masks[i]=1u<<order[i];return 6;}
    for(unsigned face:order){unsigned best=groups;
        for(unsigned g=0;g<groups;++g)if(sizes[g]<perFrame&&(best==groups||load[g]<load[best]))best=g;
        masks[best]|=1u<<face;++sizes[best];load[best]+=weights[face]+1;}
    return groups;
}
struct FaceCycle {
    unsigned masks[6]={},count=0,next=0;
    uint32_t startedAt=0;uint64_t generation=0;
    bool active()const{return next<count;}
    void reset(){count=next=0;}
    // The cycle commits as an update of its first frame (time and mesh generation).
    void start(unsigned perFrame,const unsigned (&weights)[6],uint32_t now,uint64_t meshGeneration){
        count=partitionFaces(perFrame,weights,masks);next=0;startedAt=now;generation=meshGeneration;}
    unsigned mask()const{return active()?masks[next]:63u;}
    // One fresh frame drew mask(); true when that completed the cube.
    bool advance(){if(active())++next;return !active();}
};
// Consecutive packets retain their submission order. Unknown or malformed
// bounds disable group rejection, so their original per-packet mask survives.
struct ReplayGroup {
    static constexpr unsigned Width=16;
    float low[3]={},high[3]={};bool valid=true;
    void include(const float* lo,const float* hi,bool known,bool first){
        if(!valid)return;
        if(!known){valid=false;return;}
        for(unsigned axis=0;axis<3;++axis){
            if(!std::isfinite(lo[axis])||!std::isfinite(hi[axis])||lo[axis]>hi[axis]){valid=false;return;}
            low[axis]=first?lo[axis]:std::min(low[axis],lo[axis]);high[axis]=first?hi[axis]:std::max(high[axis],hi[axis]);
        }
    }
    template<class Read> static bool useful(size_t count,Read read){
        // Sample four disjoint groups before indexing a whole frame. Material
        // order can scatter actors across the map, making a group test pure overhead.
        if(count<4*Width)return false;
        ReplayGroup scene;
        double sum=0;
        for(unsigned sample=0;sample<4;++sample){
            const size_t first=((count/Width-1)*sample/3)*Width;
            ReplayGroup group;
            for(size_t i=0;i<Width;++i){const auto& b=read(first+i);group.include(b.low,b.high,b.valid,i==0);}
            if(!group.valid)return false;
            scene.include(group.low,group.high,true,sample==0);
            sum+=group.extent();
        }
        return sum<=2*scene.extent();
    }
    double extent()const{return std::max({double(high[0])-low[0],double(high[1])-low[1],double(high[2])-low[2]});}

};
// 0.3.151 static cube faces keyed on content (world_mesh_plan.cpp records), not
// on the mesh generation. LocalShadowPS stores no fragment beyond attenuationEnd
// (a caster out of range can never shadow a lit surface: the attenuation there is
// exactly 0), so a face holds exactly the in-range fragments of the triangles in the records
// that meet the light sphere and are not clip-rejected by the face. The digest
// sphere is 1% larger than the shader's (float reconstruction margin): an extra
// record only causes an extra redraw. Order-independent like the min-depth faces.
// Same sphere arithmetic as NorthlightReplayBounds::outsideSphere.
static constexpr float FaceContentSphereMargin=1.01f;
inline bool recordOutsideSphere(const NorthlightGI::Vec3& lo,const NorthlightGI::Vec3& hi,const NorthlightLocalLights::Light& l,float scale=1){
    const float low[3]={lo.x,lo.y,lo.z},high[3]={hi.x,hi.y,hi.z};
    const double radius=double(l.attenuationEnd)*scale;
    if(!std::isfinite(radius)||radius<0)return false;double distance=0;
    for(unsigned k=0;k<3;++k){if(!std::isfinite(l.position[k])||!std::isfinite(low[k])||!std::isfinite(high[k])||low[k]>high[k])return false;
        const double delta=std::max({double(low[k])-l.position[k],double(l.position[k])-high[k],0.});distance+=delta*delta;}
    return distance>radius*radius;
}
// Static content signatures and face-specific draw lists must agree, including
// the guard band for float cancellation at the edge of a light's sphere.
inline unsigned staticCasterFaces(const FaceClip& clip,const NorthlightLocalLights::Light& light,
                                  const NorthlightGI::Vec3& low,const NorthlightGI::Vec3& high){
    if(recordOutsideSphere(low,high,light,FaceContentSphereMargin))return 0;
    const float lo[]={low.x,low.y,low.z},hi[]={high.x,high.y,high.z};
    return clip.mask(lo,hi,true);
}
inline void faceContent(const NorthlightLocalShadowSignature::Records& records,const NorthlightLocalLights::Light& l,
                        const float (&matrices)[6][16],NorthlightLocalShadowSignature::Digest (&out)[6],
                        NorthlightLocalShadowSignature::Digest* terrain=nullptr){
    for(auto& digest:out)digest={};
    if(terrain)for(unsigned face=0;face<6;++face)terrain[face]={};
    if(records.empty())return;
    const FaceClip clip(matrices);
    for(const auto& r:records){
        if(r.terrain&&!terrain)continue;
        const unsigned mask=staticCasterFaces(clip,l,r.low,r.high);
        auto* target=r.terrain?terrain:out;
        for(unsigned face=0;face<6;++face)if(mask&(1u<<face))target[face].add(r.content);
    }
}
// Faces whose recorded static content (digest, known, generation) differs from
// `current` (null: records unknown, so any generation change counts).
inline unsigned staleFaces(const NorthlightLocalShadowSignature::Digest (&stored)[6],const bool (&known)[6],const uint64_t (&serial)[6],
                           const NorthlightLocalShadowSignature::Digest* current,uint64_t generation){
    unsigned mask=0;
    for(unsigned face=0;face<6;++face)if(NorthlightLocalShadowSignature::needsRefresh(known[face],stored[face],serial[face],
        current!=nullptr,current?current[face]:NorthlightLocalShadowSignature::Digest{},generation))mask|=1u<<face;
    return mask;
}
inline bool intersectsSphereAABB(const NorthlightLocalLights::Light& l,const float* lo,const float* hi) {
    if(!NorthlightLocalLights::valid(l)||!lo||!hi)return false;
    double squared=0;
    for(int i=0;i<3;++i){
        if(!std::isfinite(lo[i])||!std::isfinite(hi[i])||lo[i]>hi[i])return false;
        double d=l.position[i]<lo[i]?lo[i]-l.position[i]:l.position[i]>hi[i]?l.position[i]-hi[i]:0;
        squared+=d*d;
    }
    return squared<=double(l.attenuationEnd)*l.attenuationEnd;
}
inline constexpr unsigned MaxLights=128;
// Held emitters move with a pose and can invalidate six faces every frame.
// The cap is inside the total budget. Remaining slots still admit fixed lamps.
inline constexpr unsigned HeldLimit=24;
inline bool heldEmitter(const NorthlightLocalLights::Light& l){
    return (l.flags&NorthlightLocalLights::Attached)!=0;
}
struct Picks {std::array<int,MaxLights> index{};unsigned count=0;};
// Reserve all matching cubes before assigning misses. A newly selected light
// must never evict a valid cube needed by a lower-ranked pick this frame.
struct CubeBindings {
    unsigned slot[MaxLights]{};
    bool hit[MaxLights]{};
};
template<class Matches>
inline CubeBindings bindCubes(unsigned picks,unsigned capacity,Matches matches){
    CubeBindings result;
    bool used[MaxLights]{};
    // Both counts come from Picks. Storage can outlive a reduction in picks.
    for(unsigned i=0;i<picks;++i){
        unsigned slot=i;
        if(used[i]||!matches(i,i)){
            for(slot=0;slot<capacity;++slot)if(!used[slot]&&slot!=i&&matches(i,slot))break;
            if(slot==capacity)continue;
        }
        result.slot[i]=slot;
        result.hit[i]=used[slot]=true;
    }
    unsigned next=0;
    for(unsigned i=0;i<picks;++i)if(!result.hit[i]){
        while(used[next])++next;
        result.slot[i]=next++;
    }
    return result;
}
inline bool eligible(const NorthlightLocalLights::Light& l){
    // Keep explicit exclusions, but do not discard a nearby torch merely
    // because its influence is smaller than five yards. Cubes use a .1 near plane.
    if((l.flags&(NorthlightLocalLights::CandlePulse|NorthlightLocalLights::RequiresNative))||l.attenuationEnd<=.11f)return false;
    return (l.flags&NorthlightLocalLights::CastShadow)!=0;
}
inline bool visible(const NorthlightLocalLights::Light& l,const NorthlightLocalLightScissor::View* view){
    if(!NorthlightLocalLightScissor::Enabled||!view||!view->valid)return true;
    const std::array<std::array<float,4>,1> sphere={{{l.position[0],l.position[1],l.position[2],l.attenuationEnd}}};
    return NorthlightLocalLightScissor::batchRect(*view,sphere,1).area()!=0;
}
inline Picks selectMany(const NorthlightLocalLights::Light* lights,size_t count,const float* camera,unsigned limit,
                        const std::array<uint64_t,MaxLights>& previous={},float maxCameraDistance=48,bool firstOnly=false,
                        const NorthlightLocalLightScissor::View* view=nullptr,
                        const NorthlightLocalLightScissor::Rect* projected=nullptr,unsigned heldLimit=MaxLights){
    Picks out;limit=std::min(limit,MaxLights);std::array<double,MaxLights> scores{};
    if(!limit||!lights||!camera||!std::isfinite(maxCameraDistance)||maxCameraDistance<=0)return out;
    for(int i=0;i<3;++i)if(!std::isfinite(camera[i]))return out;
    auto historyEnd=previous.end();std::array<uint64_t,MaxLights> history;
    if(!firstOnly){while(historyEnd!=previous.begin()&&historyEnd[-1]==0)--historyEnd;
        if(historyEnd-previous.begin()>8){std::copy(previous.begin(),historyEnd,history.begin());std::sort(history.begin(),history.begin()+(historyEnd-previous.begin()));}}
    unsigned held=0;
    for(size_t i=0;i<count;++i){
        const auto& l=lights[i];if(!eligible(l))continue;
        const bool attached=heldEmitter(l);
        if(attached&&!heldLimit)continue;
        if(!NorthlightLocalLights::valid(l)||l.attenuationEnd<=.11f)continue;
        double distance2=0;for(int k=0;k<3;++k){double d=l.position[k]-camera[k];distance2+=d*d;}
        // The shadow budget covers receivers near the camera, including wide lights
        // whose centre is farther away but whose influence sphere reaches them.
        const double reach=double(maxCameraDistance)+l.attenuationEnd;
        if(distance2>reach*reach)continue;
        // Apply the same conservative visibility test as the draw pass before
        // spending a slot. A wholly offscreen cube cannot correct any pixel.
        if(projected?!projected[i].area():!visible(l,view))continue;
        // Apparent influence weighted by brightness, bounded at the source.
        const double color=std::min(16.f,std::max(l.diffuse[0],std::max(l.diffuse[1],l.diffuse[2])));
        if(color<.005f)continue;
        if(firstOnly){out.index[0]=int(i);out.count=1;return out;}
        // Zero is a valid authored ID; trailing empty slots historically made it an incumbent.
        const auto historyCount=historyEnd-previous.begin();
        const bool incumbent=(!l.sourceId&&historyEnd!=previous.end())||(historyCount>8?std::binary_search(history.begin(),history.begin()+historyCount,l.sourceId):std::find(previous.begin(),historyEnd,l.sourceId)!=historyEnd);
        const double score=color*double(l.attenuationEnd)*l.attenuationEnd/(1+distance2)*(incumbent?1.25:1.);
        if(out.count==limit&&(score<scores[limit-1]||(score==scores[limit-1]&&l.sourceId>lights[out.index[limit-1]].sourceId)))continue;
        unsigned at=0,end=out.count;
        while(at<end){const unsigned mid=at+(end-at)/2;
            if(scores[mid]>score||(scores[mid]==score&&lights[out.index[mid]].sourceId<l.sourceId))at=mid+1;else end=mid;}
        if(at>=limit)continue;
        // Keep the best held lights even when a brighter one arrives late.
        // Replacing a held light must never displace a lower ranked lamp.
        if(attached&&held==heldLimit){
            unsigned endHeld=out.count;
            while(endHeld>at&&!heldEmitter(lights[out.index[endHeld-1]]))--endHeld;
            if(endHeld==at)continue;
            end=endHeld-1;
        }else{
            end=std::min(out.count,limit-1);
            if(out.count==limit)held-=heldEmitter(lights[out.index[end]]);
            held+=attached;
            if(out.count<limit)++out.count;
        }
        for(unsigned j=end;j>at;--j){out.index[j]=out.index[j-1];scores[j]=scores[j-1];}
        out.index[at]=int(i);scores[at]=score;
        // Capture prediction consumes existence only; it never uses a ranked list.
        if(firstOnly)return out;
    }
    return out;
}
// Smoothstep fade over the outer band of PointShadowDistance so walking across the cutoff never pops 0<->1.
inline float distanceFade(const NorthlightLocalLights::Light& l,const float* camera,float maxCameraDistance){
    if(!camera||!std::isfinite(maxCameraDistance)||maxCameraDistance<=0)return 0.f;
    double distance2=0;for(int k=0;k<3;++k){if(!std::isfinite(camera[k]))return 0.f;const double d=l.position[k]-camera[k];distance2+=d*d;}
    const double reach=double(maxCameraDistance)+l.attenuationEnd;
    if(distance2>=reach*reach)return 0.f;
    const double width=std::min(12.,double(maxCameraDistance)*.25);
    const double inner=reach-width;
    if(inner<=0||distance2<=inner*inner)return 1.f;
    const double t=std::clamp((reach-std::sqrt(distance2))/width,0.,1.);
    return float(t*t*(3.-2.*t));
}
// Fade an outgoing correction before handing its cube slot to a new source.
// The configured limit remains a hard bound, including during transitions.
struct SelectionTracker {
    static constexpr float FadeMs=200.f;
    // An off-screen source keeps its slot (and so its drawn cube) this long: turning the camera back is not a cold start.
    static constexpr uint32_t HoldMs=3000;
    struct Entry {uint64_t id=0;float gain=0;bool occupied=false;bool hidden=false;uint32_t hiddenAt=0;};
    struct Slot {int index=-1;float gain=0;};
    std::array<Entry,MaxLights> entries{};
    uint32_t updatedAt=0;bool initialized=false;
    std::vector<NorthlightLocalLights::Light> last;NorthlightLocalLightScissor::View lastView{};   // the last update's sources and view
    void reset(){entries={};initialized=false;last.clear();}
    // Only a source already on screen without its shadow has to fade it in. One that turns into view needs all of it at once.
    bool wasOnScreen(uint64_t id)const{
        for(const auto& l:last)if(l.sourceId==id)
            return std::max({l.diffuse[0],l.diffuse[1],l.diffuse[2]})>=.005f&&visible(l,&lastView);
        return false;
    }
    // Missing a draw while hidden cannot expose an unshadowed receiver.
    void defer(unsigned slot){if(!entries[slot].hidden)entries[slot].gain=0;}
    std::array<Slot,MaxLights> update(const NorthlightLocalLights::Light* lights,size_t count,const float* camera,
                                    unsigned limit,uint32_t now,const NorthlightLocalLightScissor::View* view=nullptr,float maxCameraDistance=48,
                                    const NorthlightLocalLightScissor::Rect* projected=nullptr,unsigned heldLimit=MaxLights){
        limit=std::min(limit,MaxLights);
        const float step=initialized?std::min(uint32_t(now-updatedAt),100u)/FadeMs:1.f;
        updatedAt=now;initialized=true;
        if(!limit){entries={};last.clear();return {};}
        std::array<uint64_t,MaxLights> previous{};unsigned n=0;
        for(const auto& e:entries)if(e.occupied)previous[n++]=e.id;
        const auto picks=selectMany(lights,count,camera,limit,previous,maxCameraDistance,false,view,projected,heldLimit);
        std::array<uint64_t,MaxLights> desired;
        if(picks.count>8){for(unsigned i=0;i<picks.count;++i)desired[i]=lights[picks.index[i]].sourceId;std::sort(desired.begin(),desired.begin()+picks.count);}
#if defined(_WIN32) && defined(__i386__)
        // Visible, wanted slots survive both the cap adjustment and any hidden
        // eviction below. An index hit proves the exact source is resident.
        bool retainedIndex[MaxLights]={};
#endif
        std::array<Slot,MaxLights> out{};bool wanted[MaxLights]={};unsigned resident=0;
        for(unsigned slot=0;slot<MaxLights;++slot){auto& e=entries[slot];if(!e.occupied)continue;
            int index=-1;
            for(size_t i=0;lights&&i<count;++i)if(lights[i].sourceId==e.id){index=int(i);break;}
            // Never subtract stale light from a source absent from LocalDirect.
            if(index<0||!NorthlightLocalLights::valid(lights[index])||!eligible(lights[index])){e={};continue;}
            // Off screen: its subtraction is scissored away, so hold the slot until HoldMs or a shortage, ready to return in full.
            if(projected?!projected[index].area():!visible(lights[index],view)){
                e.gain=distanceFade(lights[index],camera,maxCameraDistance);
                if(!e.hidden){e.hidden=true;e.hiddenAt=now;}
                if(now-e.hiddenAt>HoldMs){e={};continue;}
                out[slot]={index,e.gain};++resident;continue;
            }
            e.hidden=false;
            if(picks.count>8)wanted[slot]=std::binary_search(desired.begin(),desired.begin()+picks.count,e.id);
            else for(unsigned i=0;i<picks.count;++i)if(lights[picks.index[i]].sourceId==e.id){wanted[slot]=true;break;}
#if defined(_WIN32) && defined(__i386__)
            if(wanted[slot]&&unsigned(index)<MaxLights)retainedIndex[index]=true;
#endif
            const float target=wanted[slot]?distanceFade(lights[index],camera,maxCameraDistance):0.f;
            e.gain=e.gain<target?std::min(target,e.gain+step):std::max(target,e.gain-step);
            if(!wanted[slot]&&e.gain<=0){e={};continue;}
            out[slot]={index,e.gain};++resident;
        }
        // Fading and hidden cubes consume the same slots as visible ones.
        const auto attached=[&](unsigned slot){return heldEmitter(lights[out[slot].index]);};
        unsigned held=0;
        for(unsigned slot=0;slot<MaxLights;++slot)if(entries[slot].occupied)held+=attached(slot);
        const auto evict=[&](unsigned slot){
            held-=attached(slot);entries[slot]={};out[slot]={};--resident;
        };
        for(unsigned slot=MaxLights;slot&&held>heldLimit;){
            --slot;if(entries[slot].occupied&&!wanted[slot]&&attached(slot))evict(slot);
        }
        for(unsigned slot=MaxLights;slot&&resident>limit;){
            --slot;if(entries[slot].occupied&&!wanted[slot])evict(slot);
        }
        for(unsigned i=0;i<picks.count;++i){const int index=picks.index[i];
#if defined(_WIN32) && defined(__i386__)
            if(projected&&unsigned(index)<MaxLights&&retainedIndex[index])continue;
#endif
            bool retained=false;for(const auto& e:entries)if(e.occupied&&e.id==lights[index].sourceId){retained=true;break;}
            if(retained)continue;
            const bool needsHeld=heldEmitter(lights[index])&&held>=heldLimit;
            if(resident>=limit||needsHeld){
                unsigned oldest=MaxLights;
                for(unsigned slot=0;slot<MaxLights;++slot)if(entries[slot].occupied&&entries[slot].hidden&&(!needsHeld||attached(slot))&&
                    (oldest==MaxLights||now-entries[slot].hiddenAt>now-entries[oldest].hiddenAt))oldest=slot;
                if(oldest==MaxLights)continue;
                evict(oldest);
            }
            unsigned slot=0;while(entries[slot].occupied)++slot;
            const float target=distanceFade(lights[index],camera,maxCameraDistance);
            const float gain=wasOnScreen(lights[index].sourceId)?std::min(step,target):target;
            entries[slot]={lights[index].sourceId,gain,true};out[slot]={index,gain};++resident;held+=attached(slot);
        }
        if(lights)last.assign(lights,lights+count);else last.clear();
        lastView=view?*view:NorthlightLocalLightScissor::View{};
        return out;
    }
};
inline int select(const std::vector<NorthlightLocalLights::Light>& lights,const float* camera,uint64_t previousSourceId=0,float maxCameraDistance=48){
    const auto p=selectMany(lights.data(),lights.size(),camera,1,{previousSourceId},maxCameraDistance);
    return p.count?p.index[0]:-1;
}
} // namespace NorthlightPointShadow
