#pragma once
#include "world_local_lights.h"
#include "local_light_selection.h"
#include "native_light_snapshot.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif

namespace NorthlightEquipmentLights {
enum class SceneSources { WorldFixtures, All };
// Native capture has its own bound, independent of the total fixed and carried light budget.
inline constexpr unsigned Capacity=128,MemoBanks=64,MaxReadsPerFrame=64,BackgroundReads=32;
inline constexpr float LifeSeconds=.25f,FadeSeconds=.10f,MaxRadius=NorthlightLocalLights::NativeMaxRadius,MaxDistance=NorthlightLocalLightSelection::VisibilityEnd+MaxRadius;
inline constexpr unsigned FreshMilliseconds=100;
// A stock model light needs all three attenuation rows, even for one slot.
inline constexpr unsigned BankFirst=17,BankRows=11,BankEnd=BankFirst+BankRows;
// Unknown state retains a bounded backend-read budget. Proven mirror state
// costs no backend calls, so early draws cannot starve later sources.
struct CaptureBudget {
    unsigned candidates=0,actorCandidates=0,reads=0,actorReads=0,backgroundReads=0,cached=0,readLimited=0,domainRejected=0,decoded=0,rejected=0;
    void nextFrame(){*this={};}
    bool take(bool actor,bool known){
        ++candidates;if(actor)++actorCandidates;
        if(known){++cached;return true;}
        if(reads>=MaxReadsPerFrame||(!actor&&backgroundReads>=BackgroundReads)){++readLimited;return false;}
        ++reads;if(actor)++actorReads;else ++backgroundReads;return true;
    }
};
// Borrow only getter-proven constants under the draw's existing gate.
template<class Mirror> inline bool cachedBank(const Mirror* mirror){
    if(!mirror||!mirror->heldByThisThread()||!mirror->active()||!mirror->depthKnown)return false;
    for(unsigned i=2;i<6;++i)if(!mirror->vsFloatKnown[i])return false;
    for(unsigned i=BankFirst;i<BankEnd;++i)if(!mirror->vsFloatKnown[i])return false;
    return true;
}
template<class Mirror> inline bool cachedTerrainBank(const Mirror* mirror){
    if(!mirror||!mirror->heldByThisThread()||!mirror->active()||!mirror->depthKnown)return false;
    for(unsigned i=0;i<8;++i)if(!mirror->vsFloatKnown[i])return false;
    for(unsigned i=28;i<37;++i)if(!mirror->vsFloatKnown[i])return false;
    return true;
}
struct Native {float position[3]{},color[3]{},attenuation[3]{};};
// c17..20 = diffuse, c21..24 = VIEW-space position, c25..27 = the
// constant/linear/quadratic denominator. Layout is admitted only by the proof.
namespace Detail {
inline bool finiteTransform(const float* inverseView,const float* camera){
    if(!inverseView||!camera)return false;
    for(unsigned i=0;i<16;++i)if(!std::isfinite(inverseView[i]))return false;
    for(unsigned i=0;i<3;++i)if(!std::isfinite(camera[i]))return false;
    return true;
}
inline bool decodeSlot(const float* bank,unsigned slot,const float* inverseView,const float* camera,Native& out){
    Native n;
    for(unsigned i=0;i<3;++i){const float p=bank[4*(4+slot)+i];if(!std::isfinite(p)||std::fabs(p)>100000)return false;
        n.color[i]=bank[4*slot+i];n.attenuation[i]=bank[4*(8+i)+slot];
        if(!std::isfinite(n.color[i])||n.color[i]<0||n.color[i]>16||!std::isfinite(n.attenuation[i])||n.attenuation[i]<0||n.attenuation[i]>10000)return false;}
    if(std::max({n.color[0],n.color[1],n.color[2]})<.01f||n.attenuation[0]+n.attenuation[1]+n.attenuation[2]<.001f)return false;
    float d2=0;for(unsigned i=0;i<3;++i){n.position[i]=inverseView[12+i];for(unsigned k=0;k<3;++k)n.position[i]+=bank[4*(4+slot)+k]*inverseView[4*k+i];
        if(!std::isfinite(n.position[i])||std::fabs(n.position[i])>=100000)return false;const float d=n.position[i]-camera[i];d2+=d*d;}
    if(d2>MaxDistance*MaxDistance)return false;out=n;return true;
}
} // namespace Detail
inline bool decode(const float* bank,unsigned slot,const float* inverseView,const float* camera,Native& out){
    return bank&&slot<4&&Detail::finiteTransform(inverseView,camera)&&Detail::decodeSlot(bank,slot,inverseView,camera,out);
}
inline void decodeBank(const float* bank,unsigned count,const float* inverseView,const float* camera,Native (&values)[4],bool (&valid)[4]){
    std::fill_n(valid,4,false);
    if(!bank||!count||count>4||!Detail::finiteTransform(inverseView,camera))return;
    for(unsigned slot=0;slot<count;++slot)valid[slot]=Detail::decodeSlot(bank,slot,inverseView,camera,values[slot]);
}
// Call only after admission has established finite inputs.
inline void decodeBankFast(const float* bank,unsigned count,const float* inverseView,const float* camera,Native (&values)[4],bool (&valid)[4]){
    std::fill_n(valid,4,false);
    if(!bank||!count||count>4||!Detail::finiteTransform(inverseView,camera))return;
    for(unsigned i=0;i<count;++i){
        const auto* c=bank+4*i;
        if(c[0]<.01f&&c[1]<.01f&&c[2]<.01f)continue;
        valid[i]=Detail::decodeSlot(bank,i,inverseView,camera,values[i]);
    }
}
inline float distance2(const float* a,const float* b){float d=0;for(unsigned k=0;k<3;++k){const float v=a[k]-b[k];d+=v*v;}return d;}
inline bool hueClose(const float* a,const float* b){const float ap=std::max({a[0],a[1],a[2]}),bp=std::max({b[0],b[1],b[2]});
    if(!(ap>0&&bp>0))return false;for(unsigned k=0;k<3;++k)if(std::fabs(a[k]/ap-b[k]/bp)>.08f)return false;return true;}
inline bool sameEmitter(const float* position,const float* rgb,const float* other,const float* colour,float radius=1.f){
    return distance2(position,other)<radius*radius&&hueClose(rgb,colour);
}
inline bool sameAttenuation(const Native& source,const float* denominator){
    for(unsigned k=0;k<3;++k)if(std::fabs(source.attenuation[k]-denominator[k])>1e-4f*std::max(1.f,denominator[k]))return false;
    return true;
}
inline bool positionAndAttenuation(const Native& source,const float* position,const float* denominator){
    return distance2(source.position,position)<.25f*.25f&&sameAttenuation(source,denominator);
}
using StaticLightIndex=std::vector<std::pair<float,size_t>>;
inline StaticLightIndex indexStaticLights(const std::vector<NorthlightLocalLights::Light>& lights){
    StaticLightIndex index;
    index.reserve(lights.size());
    for(size_t i=0;i<lights.size();++i)
        if(std::isfinite(lights[i].position[0]))index.emplace_back(lights[i].position[0],i);
    std::sort(index.begin(),index.end());
    return index;
}
// An immutable X index narrows all three duplicate checks. The window
// includes both boundaries and is deliberately wider than the 0.005-yard
// ownership tolerance. The caller still applies its exact 3D test.
template<class Matches>
inline bool anyStaticLightNear(float x,const std::vector<NorthlightLocalLights::Light>& lights,
                               const StaticLightIndex* index,const Matches& matches){
    if(index&&std::isfinite(x)){
        // The immutable authored lights retain their original order in the
        // renderer. Look up only candidates within the duplicate radius in X.
        const double low=double(x)-.25,high=double(x)+.25;
        const auto first=std::lower_bound(index->begin(),index->end(),low,
            [](const auto& entry,double bound){return entry.first<bound;});
        for(auto it=first;it!=index->end()&&it->first<=high;++it)
            if(matches(lights[it->second]))return true;
        return false;
    }
    for(const auto& l:lights)if(matches(l))return true;
    return false;
}
inline bool staticDuplicate(const Native& n,const std::vector<NorthlightLocalLights::Light>& lights,
                            const StaticLightIndex* index=nullptr){
    const auto matches=[&](const NorthlightLocalLights::Light& l){
        return distance2(n.position,l.position)<.25f*.25f&&NorthlightLocalLights::valid(l)&&hueClose(n.color,l.diffuse);
    };
    return anyStaticLightNear(n.position[0],lights,index,matches);
}
// Fit the native denominator to the existing compact linear-light batch.
// A range of at most 12 yards and peak <= 1 bound this experimental addition;
// this is an artistic local-light approximation, not an exact native falloff.
inline NorthlightLocalLights::Light light(const Native& n,std::uint64_t id,float gain){
    NorthlightLocalLights::Light l{};std::copy_n(n.position,3,l.position);std::copy_n(n.color,3,l.diffuse);
    l.sourceId=0xfec0000000000000ull|id;l.kind=2;return NorthlightLocalLights::nativeTransport(l,n.attenuation,gain);
}
// Conservative XY filter for the two-yard search. Integer truncation puts
// points less than two yards apart in the same or adjacent bins. Wrapping
// can only add candidates. Iterate the original slots in ascending order to
// preserve ambiguous matches and ties. The exact 3D tests still decide.
struct DrawBins {
    static constexpr unsigned Words=(Capacity+31)/32,Mask=31;
    using Bits=std::array<std::uint32_t,Words>;
    std::array<Bits,Mask+1> axes[2]{};
    bool ready=false,haveVictim=false;
    float eye[3]{},distance=-1;
    unsigned victim=0;
    std::uint32_t time=0;
    bool knowsVictim(const float* camera,std::uint32_t now)const{
        return haveVictim&&now==time&&camera&&!std::memcmp(eye,camera,sizeof eye);
    }
    static bool valid(const float* p){
        return std::fabs(p[0])<=100000.f&&std::fabs(p[1])<=100000.f&&std::fabs(p[2])<=100000.f;
    }
    static unsigned bin(float x){return unsigned(int(x*.5f))&Mask;}
    void insert(unsigned i,const float* p){
        const auto bit=std::uint32_t(1)<<(i%32);
        for(unsigned a=0;a<2;++a)axes[a][bin(p[a])][i/32]|=bit;
    }
    void erase(unsigned i,const float* p){
        // A changed position or age can affect the next eviction.
        haveVictim=false;
        const auto keep=~(std::uint32_t(1)<<(i%32));
        for(unsigned a=0;a<2;++a)axes[a][bin(p[a])][i/32]&=keep;
    }
    template<class Slots> bool build(const Slots& entries,unsigned count){
        haveVictim=false;
        for(auto& axis:axes)axis={};
        for(unsigned i=0;i<count;++i){
            const auto* p=entries[i].source.position;
            if(!valid(p))return false;
            insert(i,p);
        }
        ready=true;
        return true;
    }
    Bits nearby(const float* p)const{
        Bits bits;
        const auto x=bin(p[0]),y=bin(p[1]);
        for(unsigned i=0;i<Words;++i){
            const auto span=[&](unsigned a,unsigned b){
                return axes[a][(b-1)&Mask][i]|axes[a][b][i]|axes[a][(b+1)&Mask][i];
            };
            bits[i]=span(0,x)&span(1,y);
        }
        return bits;
    }
    static unsigned next(const Bits& bits,unsigned start,unsigned count){
        if(start>=count)return count;
        unsigned word=start/32;
        auto v=bits[word]&(~std::uint32_t(0)<<(start%32));
        while(!v){
            if(++word>=Words)return count;
            v=bits[word];
        }
#if defined(_MSC_VER) && !defined(__clang__)
        unsigned long i;_BitScanForward(&i,v);
#else
        const unsigned i=unsigned(__builtin_ctz(v));
#endif
        return word*32+i;
    }
};
struct Tracker {
    DrawBins bins;
    bool indexedDraws=false;
    unsigned indexedQueries=0,indexedVisits=0;
    // AttachedLightShadows: non-fixture scene emitters (held torches, weapon glows) become cube candidates.
    bool attachedShadows=false;
    void setAttachedShadows(bool enabled,NorthlightLocalLightSelection::Tracker& selection){
        // The soft cap can retain the previous light for a fade even when a new
        // publication is available. Drop its shadow request, preserving the fade.
        if(attachedShadows&&!enabled)for(unsigned i=0;i<selection.count;++i){
            auto& light=selection.entries[i].light;
            if(light.flags&NorthlightLocalLights::Attached)light.flags=0;
        }
        attachedShadows=enabled;
    }
    struct Entry {
        Native source;std::uint64_t id=0;std::uint32_t seen=0;float gain=0;std::uint64_t nativeId=0;std::uint32_t flags=0,fixtureTag=0;std::array<float,3> emitterOffset{};
        // Draw capture can advance a held item's pose before the next selection.
        std::array<float,3> publishedPosition{};bool published=false,pendingDraw=false;
    };
    std::array<Entry,Capacity> entries{};unsigned count=0,banks=0,backgroundBanks=0,bankDuplicates=0,observed=0,duplicates=0,dropped=0;std::uint64_t serial=0;std::uint32_t updated=0;
    struct Bank {std::array<std::array<float,9>,4> sources{};unsigned count=0;};
    std::array<Bank,MemoBanks> frameBanks{};
    std::array<std::uint32_t,MemoBanks> frameFingerprints{};
    static_assert(MemoBanks==64);
    std::array<std::uint64_t,MemoBanks> bankBuckets{};
    std::array<float,44> lastOrderedBank{};
    unsigned lastOrderedPoints=0,orderedBankDuplicates=0;
    std::array<NorthlightLocalLights::Light,Capacity> output{};unsigned outputCount=0;
    std::array<std::uint64_t,Capacity> suppressed{};unsigned suppressedCount=0;
    void reset(){count=outputCount=suppressedCount=0;updated=0;nextFrame();}
    struct SearchSample {
        unsigned queries=0,visits=0,observed=0,dropped=0,banks=0;
    } lastSearch;
    void nextFrame(){
        lastSearch={indexedQueries,indexedVisits,observed,dropped,banks};
        bins.ready=false;indexedQueries=indexedVisits=0;banks=backgroundBanks=bankDuplicates=observed=duplicates=dropped=0;lastOrderedPoints=orderedBankDuplicates=0;bankBuckets.fill(0);}
    bool admit(const float* bank,unsigned points=4,bool actor=true){
        return fastBanks&&points==4?admitImpl<true>(bank,4,actor):admitImpl<false>(bank,points,actor);
    }
    // Set on the render owner before the first admission of a frame.
    bool fastBanks=false;
    template<bool Fast> bool admitImpl(const float* bank,unsigned points,bool actor){
        if(!bank||!points||points>4)return false;
        // The last valid input is still in the ring. Consecutive model sections
        // often use the same registers and can bypass sorting and lookup.
        const size_t orderedBytes=(40+points)*sizeof(float);
        if(lastOrderedPoints==points&&!std::memcmp(lastOrderedBank.data(),bank,orderedBytes)){
            ++orderedBankDuplicates;++bankDuplicates;return false;
        }
        Bank key;key.count=points;
        // Unused point slots and colour/position .w components are not inputs
        // to the proven native lighting expression. Slot order is irrelevant.
        if constexpr(Fast){
            bool invalid=false;
            for(unsigned i=0;i<4;++i){
                auto& s=key.sources[i];
                std::memcpy(s.data(),bank+4*i,3*sizeof(float));
                std::memcpy(s.data()+3,bank+16+4*i,3*sizeof(float));
                for(unsigned k=0;k<3;++k)s[6+k]=bank[4*(8+k)+i];
                for(float v:s)invalid|=!std::isfinite(v);
            }
            if(invalid)return false;
        }else{
            for(unsigned i=0;i<points;++i)for(unsigned k=0;k<3;++k){auto& s=key.sources[i];s[k]=bank[4*i+k];s[3+k]=bank[4*(4+i)+k];s[6+k]=bank[4*(8+k)+i];}
            for(unsigned i=0;i<points;++i)for(float v:key.sources[i])if(!std::isfinite(v))return false;
            std::sort(key.sources.begin(),key.sources.begin()+points);
        }
        // Zero and subnormal values share a tag because the game's FP mode
        // may compare them as equal. Matches still need the full comparison.
        const auto fingerprintWord=[](const float& value){
            std::uint32_t bits;std::memcpy(&bits,&value,sizeof bits);
            return (bits&0x7f800000u)?bits:0u;
        };
        std::uint32_t fingerprint=points;
        for(unsigned i=0;i<points;++i){
            const auto& source=key.sources[i];
            const auto rgb=fingerprintWord(source[0]),x=fingerprintWord(source[3]);
            const auto y=fingerprintWord(source[4]),z=fingerprintWord(source[5]);
            const auto term=(rgb<<1)^(x<<2)^(y<<3)^(z<<4);
            if constexpr(Fast)fingerprint+=term*16777619u;
            else fingerprint=(fingerprint^term)*16777619u;
        }
        lastOrderedPoints=points;
        std::memcpy(lastOrderedBank.data(),bank,orderedBytes);
        const auto bucket=[](std::uint32_t hash){return (hash^(hash>>8)^(hash>>16)^(hash>>24))&(MemoBanks-1);};
        auto& matches=bankBuckets[bucket(fingerprint)];
        // Each bit names one resident ring slot. Hash collisions and equal
        // fingerprints are resolved without changing the FIFO eviction order.
        for(std::uint64_t pending=matches;pending;pending&=pending-1){
#if defined(_MSC_VER) && !defined(__clang__)
            unsigned long index=0;
            if(!_BitScanForward(&index,static_cast<unsigned long>(pending))){
                _BitScanForward(&index,static_cast<unsigned long>(pending>>32));
                index+=32;
            }
            const unsigned i=unsigned(index);
#else
            const unsigned i=unsigned(__builtin_ctzll(pending));
#endif
            if(frameFingerprints[i]!=fingerprint)continue;
            const auto& entry=frameBanks[i];
            if(entry.count!=points)continue;
            if constexpr(Fast){
                // The fingerprint is commutative. Match each exact slot once,
                // including identical lights that appear multiple times.
                unsigned used=0;
                for(unsigned j=0;j<points;++j){
                    unsigned k=0;
                    while(k<points&&((used&(1u<<k))||key.sources[j]!=entry.sources[k]))++k;
                    if(k==points)break;
                    used|=1u<<k;
                }
                if(used!=(1u<<points)-1)continue;
                ++bankDuplicates;return false;
            }else if(std::equal(key.sources.begin(),key.sources.begin()+points,entry.sources.begin())){
                ++bankDuplicates;return false;
            }
        }
        const unsigned slot=banks++%MemoBanks;
        const auto bit=std::uint64_t{1}<<slot;
        if(banks>MemoBanks)bankBuckets[bucket(frameFingerprints[slot])]&=~bit;
        matches|=bit;
        frameFingerprints[slot]=fingerprint;frameBanks[slot]=key;if(!actor)++backgroundBanks;return true;
    }
    const Entry* observe(const Native& n,std::uint32_t now,const std::vector<NorthlightLocalLights::Light>& fixed,const float* camera=nullptr,std::uint64_t nativeId=0,std::uint32_t flags=0,std::uint32_t fixtureTag=0,const StaticLightIndex* fixedIndex=nullptr){
        ++observed;if(staticDuplicate(n,fixed,fixedIndex)){++duplicates;return nullptr;}
        // A native id can identify a light that moved arbitrarily far.
        // Scene updates and publication can also reorder or replace slots.
        const bool indexed=indexedDraws&&!nativeId&&count>=48&&DrawBins::valid(n.position)&&
            (bins.ready||bins.build(entries,count));
        if(indexed)return observeLocal<true>(n,now,camera,0,flags,fixtureTag);
        bins.ready=false;
        return observeLocal<false>(n,now,camera,nativeId,flags,fixtureTag);
    }
    // Specialize both loops. A runtime test inside the linear walk hurts
    // unaccelerated devices even if the spatial filter is always disabled.
    template<bool indexed> const Entry* observeLocal(const Native& n,std::uint32_t now,const float* camera,
                                                     std::uint64_t nativeId,std::uint32_t flags,std::uint32_t fixtureTag){
        DrawBins::Bits local;
        if constexpr(indexed){local=bins.nearby(n.position);++indexedQueries;}
        const auto next=[&](unsigned i){
            if constexpr(indexed)return DrawBins::next(local,i,count);
            else return i;
        };
        if(!nativeId){Entry* match=nullptr;bool ambiguous=false;
            for(unsigned i=next(0);i<count;i=next(i+1))if(entries[i].nativeId&&positionAndAttenuation(n,entries[i].source.position,entries[i].source.attenuation)){
                if(match){ambiguous=true;break;}match=&entries[i];}
            if(match&&!ambiguous){
                if(indexed){
                    const unsigned i=unsigned(match-entries.data());
                    bins.erase(i,match->source.position);bins.insert(i,n.position);
                }
                match->source=n;match->seen=now;return match;
            }
        }
        unsigned at=count;float best=4.f;
        for(unsigned i=next(0);i<count;i=next(i+1)){
            if constexpr(indexed)++indexedVisits;
            if(nativeId&&entries[i].nativeId==nativeId){at=i;break;}
            const float d=distance2(n.position,entries[i].source.position);
            if((nativeId&&entries[i].nativeId)||d>=best)continue;
            // A missed bank can move a running character beyond the one-yard
            // match radius. Extend it only for a recent, compatible old bank.
            const auto age=std::uint32_t(now-entries[i].seen);
            if(d>=1.f&&(nativeId||entries[i].nativeId||!age||age>FreshMilliseconds||
                !sameAttenuation(n,entries[i].source.attenuation)))continue;
            if(hueClose(n.color,entries[i].source.color)){at=i;best=d;}}
        if(at==count){
            if(count==Capacity){
                unsigned worst=0;bool stale=false;float farthest=-1;
                if(indexed&&bins.knowsVictim(camera,now)){
                    worst=bins.victim;farthest=bins.distance;
                }else{
                    for(unsigned i=0;i<count;++i){if(std::uint32_t(now-entries[i].seen)>=unsigned(LifeSeconds*1000)){worst=i;stale=true;break;}
                        if(camera){const float d=distance2(camera,entries[i].source.position);
                            if(d>farthest||(d==farthest&&std::lexicographical_compare(entries[worst].source.position,entries[worst].source.position+3,entries[i].source.position,entries[i].source.position+3))){farthest=d;worst=i;}}}
                    if(indexed&&camera&&!stale){
                        bins.haveVictim=true;bins.time=now;bins.victim=worst;bins.distance=farthest;
                        std::memcpy(bins.eye,camera,sizeof bins.eye);
                    }
                }
                // New candidates rank by distance, regardless of draw order;
                // only an already displayed incumbent receives the churn bias.
                const float d2=camera?distance2(camera,n.position):0.f;
                const float reach=std::sqrt(d2)+1.f;
                const bool closer=entries[worst].gain>0?reach*reach<farthest:
                    d2<farthest||(d2==farthest&&std::lexicographical_compare(n.position,n.position+3,entries[worst].source.position,entries[worst].source.position+3));
                if(!stale&&(!camera||!closer)){++dropped;return nullptr;}
                at=worst;
                if(indexed)bins.erase(at,entries[at].source.position);
                entries[at]={n,++serial,now,0,nativeId,flags,fixtureTag};
            }else entries[count++]={n,++serial,now,0,nativeId,flags,fixtureTag};
        }
        else{
            if(indexed)bins.erase(at,entries[at].source.position);
            entries[at].source=n;entries[at].seen=now;if(nativeId){entries[at].nativeId=nativeId;entries[at].flags=flags;entries[at].fixtureTag=fixtureTag;}}
        if(indexed)bins.insert(at,n.position);
        entries[at].pendingDraw=!nativeId;
        return &entries[at];
    }
    void observeScene(const NorthlightNativeLights::Snapshot& scene,std::uint32_t now,const std::vector<NorthlightLocalLights::Light>& fixed,const float* camera,const uint64_t* claimed=nullptr,unsigned claimedCount=0,const StaticLightIndex* fixedIndex=nullptr,SceneSources sources=SceneSources::All){
        bins.ready=false;
        const bool fixturesOnly=sources==SceneSources::WorldFixtures;
        const auto owned=[&](uint64_t id){return claimed&&std::binary_search(claimed,claimed+claimedCount,id);};
        // A live preset change must retire held and anonymous lights even if
        // this snapshot is missing. Keep the fixture's ID, fade and cube slot.
        for(unsigned i=0;i<count;++i)if((fixturesOnly&&!entries[i].fixtureTag)||(entries[i].nativeId&&owned(entries[i].nativeId))){
            entries[i].seen=now-unsigned(LifeSeconds*1000);entries[i].gain=0;
        }
        if(!scene.valid||!NorthlightNativeLights::wellFormed(scene))return;
        // Draw banks have no identity and may contain the previous animated
        // hue. Adopt only an unambiguous scene source with the same position
        // and denominator; colour must not leave a second 250 ms light behind.
        if(!fixturesOnly)for(unsigned i=0;i<count;++i)if(!entries[i].nativeId){
            const auto& source=entries[i].source;const NorthlightNativeLights::Point* match=nullptr;bool ambiguous=false;
            for(unsigned j=0;j<scene.count;++j){const auto& point=scene.lights[j];
                if(!positionAndAttenuation(source,point.position,point.attenuation))continue;
                if(match){ambiguous=true;break;}match=&point;
            }
            if(!match||ambiguous)continue;
            const auto end=entries.begin()+count;
            if(std::find_if(entries.begin(),end,[&](const Entry& e){return e.nativeId==match->id;})==end)entries[i].nativeId=match->id;
            else{entries[i].seen=now-unsigned(LifeSeconds*1000);entries[i].gain=0;}
        }
        for(unsigned i=0;i<count;++i)if(entries[i].nativeId){
            const auto end=scene.lights.begin()+scene.count;
            const auto p=std::find_if(scene.lights.begin(),end,[&](const auto& light){return light.id==entries[i].nativeId;});
            // The bounded reader reports observations, not deletions. A fresh
            // draw can sustain this identity through an omitted scene sample.
            if(owned(entries[i].nativeId)||(p!=end&&((fixturesOnly&&!(p->flags&NorthlightNativeLights::WorldFixture))||
                std::max({p->color[0],p->color[1],p->color[2]})<.01f))){
                entries[i].seen=now-unsigned(LifeSeconds*1000);entries[i].gain=0;
            }
        }
        for(unsigned i=0;i<scene.count;++i){const auto& p=scene.lights[i];
            if(fixturesOnly&&!(p.flags&NorthlightNativeLights::WorldFixture))continue;
            if(owned(p.id))continue;
            if(std::max({p.color[0],p.color[1],p.color[2]})<.01f||p.attenuation[0]+p.attenuation[1]+p.attenuation[2]<.001f||distance2(p.position,camera)>MaxDistance*MaxDistance)continue;
            Native n;std::copy_n(p.position,3,n.position);std::copy_n(p.color,3,n.color);std::copy_n(p.attenuation,3,n.attenuation);
            // Store provenance independently of the current held-light shadow switch.
            // The next bounded scene scan can omit a still-lit item.
            const bool fixture=(p.flags&(NorthlightNativeLights::WorldFixture|NorthlightNativeLights::MenuFixture))!=0;
            const auto flags=fixture?NorthlightLocalLights::CastShadow:NorthlightLocalLights::NativeSceneEmitter;
            observe(n,now,fixed,camera,p.id,flags,fixture?p.reserved:0u,fixedIndex);
            for(unsigned j=0;j<count;++j)if(entries[j].nativeId==p.id){std::copy_n(p.emitterOffset,3,entries[j].emitterOffset.begin());break;}
        }
        // A draw can have reported the new hue before the scene snapshot
        // updates its existing identity. Retire that anonymous duplicate.
        for(unsigned i=0;i<count;++i)if(!entries[i].nativeId)
            for(unsigned j=0;j<count;++j)if(entries[j].nativeId&&entries[j].seen==now&&
               distance2(entries[i].source.position,entries[j].source.position)<.25f*.25f&&hueClose(entries[i].source.color,entries[j].source.color)){
                entries[i].seen=now-unsigned(LifeSeconds*1000);entries[i].gain=0;break;
            }
        // A placed source may publish at its luminous-volume centroid, while
        // native draw constants still contain the original bulb/nozzle point.
        for(unsigned i=0;i<count&&claimedCount;++i)if(!entries[i].nativeId)
            for(unsigned j=0;j<scene.count;++j)if(owned(scene.lights[j].id)&&positionAndAttenuation(entries[i].source,scene.lights[j].position,scene.lights[j].attenuation)){
                entries[i].seen=now-unsigned(LifeSeconds*1000);entries[i].gain=0;break;}
    }
    const Entry* fixture(std::uint64_t source)const{
        if((source>>52)!=0xfec)return nullptr;
        for(unsigned i=0;i<count;++i)if((0xfec0000000000000ull|entries[i].id)==source&&entries[i].fixtureTag&&entries[i].flags==NorthlightLocalLights::CastShadow)return &entries[i];
        return nullptr;
    }
    void publish(std::uint32_t now,const std::vector<NorthlightLocalLights::Light>* fixed=nullptr,
                 const StaticLightIndex* fixedIndex=nullptr,bool previousDraws=false){
        bins.ready=false;
        const float dt=updated?std::min(float(std::uint32_t(now-updated))*.001f,.1f):0;updated=now;outputCount=suppressedCount=0;
        for(unsigned i=0;i<count;){auto& e=entries[i];const auto age=std::uint32_t(now-e.seen);
            // Some hosts publish before model draws. A long render must not
            // fade a bank before its first publication. Consume it once,
            // without moving its timestamp or reviving it after a pause.
            const bool fresh=previousDraws&&e.pendingDraw&&!e.nativeId&&age<500u;
            e.pendingDraw=false;
            const float target=fresh||age<FreshMilliseconds?1.f:std::clamp((LifeSeconds-float(age)*.001f)/(LifeSeconds-FreshMilliseconds*.001f),0.f,1.f);
            // Scene publication can add a static lamp after this entry was
            // observed. Drop it now, including the local selection's old tail.
            if(fixed&&staticDuplicate(e.source,*fixed,fixedIndex)){suppressed[suppressedCount++]=0xfec0000000000000ull|e.id;++duplicates;entries[i]=entries[--count];continue;}
            const float step=dt/FadeSeconds;e.gain+=std::clamp(target-e.gain,-step,step);
            if(age>=unsigned(LifeSeconds*1000)&&e.gain<=.0001f){suppressed[suppressedCount++]=0xfec0000000000000ull|e.id;entries[i]=entries[--count];continue;}
            e.published=e.gain>.0001f;
            if(e.published){auto l=light(e.source,e.id,e.gain);
                std::copy_n(e.source.position,3,e.publishedPosition.begin());
                // A draw-only emitter also follows this switch. Fixtures always keep their own flags.
                const bool held=!e.nativeId||e.flags==NorthlightLocalLights::NativeSceneEmitter;
                l.flags=attachedShadows&&held?NorthlightLocalLights::CastShadow|NorthlightLocalLights::Attached:e.flags;
                for(unsigned k=0;k<3;++k)l.position[k]+=e.emitterOffset[k];
                output[outputCount++]=l;
            }
            ++i;
        }
    }
};
// The opposite publication transition: an FGL lamp disappears, but its former
// local-selection entry is fading. Its native replacement must not overlap it.
inline void replaceFadingDuplicates(NorthlightLocalLightSelection::Tracker& selection,const NorthlightLocalLights::Light* lights,unsigned count){
    for(unsigned n=0;n<count;++n)for(unsigned i=0;i<selection.count;){const auto& old=selection.entries[i];
        if(old.id!=lights[n].sourceId&&sameEmitter(old.light.position,old.light.diffuse,lights[n].position,lights[n].diffuse,.25f)&&
           std::none_of(lights,lights+count,[&](const auto& live){return live.sourceId==old.id;}))selection.forget(old.id);
        else ++i;}
}
} // namespace NorthlightEquipmentLights
