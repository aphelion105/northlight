// northlight-test: requires=cxx
#include "equipment_lights.h"
#include "equipment_light_proof.h"
#include "local_light_selection.h"
#include "quality_settings.h"
#include "frame_parity_clock.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <limits>
#include <sstream>
#include <cstdio>
#include <cstring>
#if defined(__SSE2__)
#include <xmmintrin.h>
#endif
using namespace NorthlightEquipmentLights;
static_assert(NorthlightFrameParityClock::milliseconds(0)==1000);
static_assert(NorthlightFrameParityClock::milliseconds(282)==5700);
static_assert(NorthlightFrameParityClock::milliseconds(290)==5833);
static_assert(NorthlightFrameParityClock::counter(60,10000000)-NorthlightFrameParityClock::counter(0,10000000)==10000000);
static_assert(NorthlightFrameParityClock::counter(282,10000000)-NorthlightFrameParityClock::counter(281,10000000)==166667);
static std::array<float,16> identity(){std::array<float,16> m{};m[0]=m[5]=m[10]=m[15]=1;return m;}
static void bankDecodeParity(){
    auto matrix=identity();float camera[]={-8565,1011,95},bank[44]{};
    for(unsigned i=0;i<3;++i)matrix[12+i]=camera[i];
    for(unsigned slot=0;slot<4;++slot){bank[slot*4]=.2f+slot;bank[slot*4+1]=.4f;bank[slot*4+2]=.8f;
        bank[4*(4+slot)]=float(slot);bank[4*(4+slot)+1]=-3;bank[4*(4+slot)+2]=4;
        bank[32+slot]=1;bank[36+slot]=.2f;bank[40+slot]=.01f;}
    const auto check=[&](unsigned count){
        Native values[4],expected[4];std::memset(values,0xa5,sizeof values);std::memcpy(expected,values,sizeof values);
        bool valid[4]={true,true,true,true};decodeBank(bank,count,matrix.data(),camera,values,valid);
        for(unsigned slot=0;slot<4;++slot){const bool accepted=count<=4&&slot<count&&decode(bank,slot,matrix.data(),camera,expected[slot]);
            assert(valid[slot]==accepted);assert(!std::memcmp(values+slot,expected+slot,sizeof(Native)));}
    };
    for(unsigned count=0;count<=5;++count)check(count);
    // Mutate every input, including ignored W components and all finite/range
    // boundaries. Rejected outputs retain their caller's bytes.
    for(unsigned group=0;group<3;++group){float* input=group==0?bank:group==1?matrix.data():camera;
        const unsigned size=group==0?44:group==1?16:3;
        for(unsigned i=0;i<size;++i){const float saved=input[i];
            for(float bad:{NAN,INFINITY,-INFINITY,-0.f,0.f,-1.f,16.f,10000.f,100000.f}){
                input[i]=bad;for(unsigned count=1;count<=4;++count)check(count);}
            input[i]=saved;
        }
    }
    for(unsigned trial=0;trial<128;++trial){const float a=float(trial)*.017f,s=std::sin(a),c=std::cos(a);
        matrix[0]=matrix[5]=c;matrix[1]=s;matrix[4]=-s;for(unsigned count=1;count<=4;++count)check(count);}
    Native values[4];bool valid[4]={true,true,true,true};decodeBank(nullptr,4,matrix.data(),camera,values,valid);
    for(bool v:valid)assert(!v);
    decodeBank(bank,4,nullptr,camera,values,valid);for(bool v:valid)assert(!v);
    decodeBank(bank,4,matrix.data(),nullptr,values,valid);for(bool v:valid)assert(!v);
}
static void bankMemoParity(){
    Tracker tracker;
    float onePoint[41]{};
    onePoint[0]=1;onePoint[40]=.1f;
    assert(tracker.admit(onePoint,1)&&!tracker.admit(onePoint,1));
    assert(tracker.orderedBankDuplicates==1);
    onePoint[1]=-0.f;assert(!tracker.admit(onePoint,1));
    onePoint[3]=17;assert(!tracker.admit(onePoint,1)); // Ignored W.
    onePoint[1]=NAN;assert(!tracker.admit(onePoint,1));
    assert(tracker.banks==1&&tracker.bankDuplicates==3&&tracker.orderedBankDuplicates==1);
    onePoint[1]=-0.f;assert(!tracker.admit(onePoint,1));
    assert(tracker.orderedBankDuplicates==2);
    tracker.nextFrame();assert(tracker.admit(onePoint,1)&&!tracker.orderedBankDuplicates);

    // Equal fingerprints must still compare all points. Push the oldest
    // canonical bank out of the ring, even if it was read again in between.
    tracker.nextFrame();float twoPoints[44]{};twoPoints[4]=1000;
    for(unsigned i=0;i<MemoBanks;++i){twoPoints[2]=float(i);assert(tracker.admit(twoPoints,2));}
    twoPoints[2]=0;assert(!tracker.admit(twoPoints,2));
    twoPoints[2]=float(MemoBanks);assert(tracker.admit(twoPoints,2));
    twoPoints[2]=0;assert(tracker.admit(twoPoints,2));
    assert(tracker.banks==MemoBanks+2&&tracker.bankDuplicates==1);

#if defined(__SSE2__)
    const auto csr=_mm_getcsr();
    _mm_setcsr(csr|0x0040); // Treat denormal inputs as zero, as the client may.
    tracker.nextFrame();onePoint[16]=0.f;assert(tracker.admit(onePoint,1));
    volatile float tiny=std::numeric_limits<float>::denorm_min();
    onePoint[16]=tiny;
    assert(tracker.admit(onePoint,1)==(tiny!=0.f));
    _mm_setcsr(csr);
#endif
}
static void checkDrawBins(){
    Tracker linear,grid;
    grid.indexedDraws=true;
    std::vector<NorthlightLocalLights::Light> fixed;
    float eye[3]={-2,0,9};
    unsigned rng=71321,queries=0;
    auto roll=[&]() {rng=1664525u*rng+1013904223u;return rng;};
    const auto slot=[](const Tracker& owner,const Tracker::Entry* p){
        return p?unsigned(p-owner.entries.data()):Capacity;
    };
    for(unsigned i=0;i<32000;++i){
        std::uint32_t now=0xffffff00u+(i/400)*11;
        if(i%1537==0){
            queries+=grid.indexedQueries;
            linear.nextFrame();grid.nextFrame();
            eye[1]+=1.f;
        }
        if(i%1051==17){linear.publish(now);grid.publish(now);}
        if(i==15901){linear.reset();grid.reset();}
        Native lamp{};
        for(unsigned j=0;j<3;++j){
            lamp.position[j]=float(int(roll()%130)-65);
            lamp.color[j]=.5f+.25f*float(roll()%3);
            lamp.attenuation[j]=float(j+1);
        }
        const unsigned id=i%121==0?1+i%19:0;
        if(i%5==1&&linear.count){
            lamp=linear.entries[roll()%linear.count].source;
            const float dx[]={.01f,-.2f,.25f,-1.f,1.99999f,-2.f,2.f,-63.f,64.f};
            lamp.position[i%3]+=dx[roll()%9];
        }
        if(i%1024==3)lamp.position[1]=100001.f;
        const auto* camera=i%317?eye:nullptr;
        auto a=linear.observe(lamp,now,fixed,camera,id);
        auto b=grid.observe(lamp,now,fixed,camera,id);
        assert(slot(linear,a)==slot(grid,b));
        assert(linear.serial==grid.serial&&linear.count==grid.count&&linear.dropped==grid.dropped);
        for(unsigned j=0;j<grid.count;++j){
            const auto& l=linear.entries[j];const auto& r=grid.entries[j];
            assert(l.id==r.id&&l.nativeId==r.nativeId&&l.seen==r.seen&&l.gain==r.gain);
            assert(!std::memcmp(&l.source,&r.source,sizeof l.source));
        }
    }
    assert(queries>20000);
}

static void compareEquipmentBanks(){
    static Tracker before,after;
    after.fastBanks=true;
    const auto matrix=identity();
    float camera[3]{};
    unsigned rng=71321;
    const auto randomValue=[&](){rng=1664525u*rng+1013904223u;return rng;};
    for(unsigned iteration=0;iteration<12000;++iteration){
        if(iteration%600==0){before.nextFrame();after.nextFrame();}
        const auto count=iteration%6?4u:1+randomValue()%3;
        float rows[44]{};
        for(unsigned j=0;j<4;++j){
            rows[j*4]=j==2?.01f:float(randomValue()%277)/278.f;
            rows[j*4+1]=iteration%2?0.f:-0.f;
            rows[16+4*j]=float(randomValue()%91);
            rows[32+j]=.01f;
            if(iteration%5==1)rows[j*4]=0.f;
            if(iteration%5==2)rows[j*4+3]=NAN;
        }
        // Repeat the first source, permute equal and unequal lights, then
        // change one field without changing the position fingerprint.
        if(iteration%7==0){rows[4]=rows[0];rows[20]=rows[16];}
        if(iteration%11==0)rows[randomValue()%44]=INFINITY;
        if(iteration%13==0)rows[randomValue()%44]=NAN;
        const bool actor=iteration%3!=0;
        for(unsigned pass=0;pass<4;++pass){
            if(pass==1)rows[1]=-rows[1];
            if(pass==2){
                for(auto base:{0u,16u})for(unsigned j=0;j<4;++j)
                    std::swap(rows[base+j],rows[base+4*(count-1)+j]);
                for(auto base:{32u,36u,40u})std::swap(rows[base],rows[base+count-1]);
            }
            if(pass==3)rows[41]=.5f;
            const auto admitted=before.admit(rows,count,actor);
            assert(admitted==after.admit(rows,count,actor));
            assert(before.banks==after.banks&&before.backgroundBanks==after.backgroundBanks&&
                before.bankDuplicates==after.bankDuplicates&&before.orderedBankDuplicates==after.orderedBankDuplicates);
            if(!admitted)continue;
            Native a[4],b[4];bool first[4],second[4];
            decodeBank(rows,count,matrix.data(),camera,a,first);
            decodeBankFast(rows,count,matrix.data(),camera,b,second);
            for(unsigned j=0;j<4;++j){
                assert(first[j]==second[j]);
                if(first[j])assert(!std::memcmp(a+j,b+j,sizeof(Native)));
            }
        }
    }
    std::puts("PASS 48000 equipment light bank decisions and decoded values");
}
int main(){
    compareEquipmentBanks();
    checkDrawBins();
    bankDecodeParity();
    bankMemoParity();
    float camera[3]={100,200,300},bank[44]={};auto inv=identity();inv[12]=100;inv[13]=200;inv[14]=300;
    bank[0]=.2f;bank[1]=.4f;bank[2]=.8f;bank[16]=2;bank[17]=-3;bank[18]=4;bank[32]=1;bank[36]=.2f;bank[40]=.01f;
    Native n;assert(decode(bank,0,inv.data(),camera,n));assert(n.position[0]==102&&n.position[1]==197&&n.position[2]==304);
    assert(!decode(bank,4,inv.data(),camera,n));float old=bank[18];bank[18]=1000;assert(!decode(bank,0,inv.data(),camera,n));bank[18]=old;
    old=bank[1];bank[1]=NAN;assert(!decode(bank,0,inv.data(),camera,n));bank[1]=old;
    // Native admission uses the shared visibility sphere, including its fitted
    // radius, rather than the old equipment-only 48-yard cutoff.
    {auto far=std::array<float,44>{};std::copy_n(bank,44,far.begin());far[16]=MaxDistance;far[17]=far[18]=0;
     assert(decode(far.data(),0,inv.data(),camera,n));far[16]=MaxDistance+.01f;assert(!decode(far.data(),0,inv.data(),camera,n));
     far[16]=100;assert(decode(far.data(),0,inv.data(),camera,n));
     for(float bad:{NAN,INFINITY,-INFINITY}){far[16]=bad;assert(!decode(far.data(),0,inv.data(),camera,n));}
     far[16]=100;auto invalid=inv;invalid[0]=NAN;assert(!decode(far.data(),0,invalid.data(),camera,n));}
    assert(decode(bank,0,inv.data(),camera,n));auto l=light(n,1,1);assert(NorthlightLocalLights::valid(l));assert(l.diffuse[2]>l.diffuse[1]&&l.diffuse[1]>l.diffuse[0]);assert(l.attenuationEnd<=12);
    assert(std::fabs(l.diffuse[0]/l.diffuse[2]-.25f)<1e-6f); // Actual animated RGB hue, no item/texture name heuristic.
    // 12340 CM2Light defaults are denominator (0,.7,.03). At one yard
    // the compact fit preserves the native source energy (below its cap),
    // rather than applying the MPQ intensity for a second time.
    Native nativeDefault{};nativeDefault.color[0]=.35f;nativeDefault.color[1]=.14f;nativeDefault.color[2]=.07f;nativeDefault.attenuation[1]=.7f;nativeDefault.attenuation[2]=.03f;
    const auto fittedDefault=light(nativeDefault,3,1);assert(std::fabs(fittedDefault.diffuse[0]-.35f/.73f)<1e-6f);
    assert(std::fabs(fittedDefault.diffuse[1]/fittedDefault.diffuse[0]-.4f)<1e-6f);
    std::vector<NorthlightLocalLights::Light> fixed{l};assert(staticDuplicate(n,fixed));fixed[0].position[0]+=1;assert(!staticDuplicate(n,fixed));
    Tracker t;assert(t.admit(bank));assert(!t.admit(bank));for(unsigned i=1;i<MemoBanks;++i){bank[0]=float(i);assert(t.admit(bank));}bank[0]=100;assert(t.admit(bank));assert(t.banks==MemoBanks+1);
    // A/B/A and unused constants used to fill the bank budget again, starving
    // later character draws although no new native source had been seen.
    Tracker memo;bank[0]=.2f;assert(memo.admit(bank,1,false));bank[0]=.3f;assert(memo.admit(bank,1,false));bank[0]=.2f;assert(!memo.admit(bank,1,false));
    bank[3]=17;bank[4]=99;bank[19]=-11;bank[33]=7;assert(!memo.admit(bank,1,false));assert(memo.banks==2&&memo.bankDuplicates==2);
    std::array<float,44> ordered{};for(unsigned i=0;i<2;++i)for(unsigned k=0;k<3;++k){ordered[4*i+k]=float(i+k+1);ordered[4*(4+i)+k]=float(i+k+10);ordered[4*(8+k)+i]=float(i+k+20);}
    assert(memo.admit(ordered.data(),2));auto swapped=ordered;
    for(unsigned k=0;k<3;++k){std::swap(swapped[k],swapped[4+k]);std::swap(swapped[16+k],swapped[20+k]);std::swap(swapped[4*(8+k)],swapped[4*(8+k)+1]);}
    assert(!memo.admit(swapped.data(),2));
    CaptureBudget budget;
    for(unsigned i=0;i<400;++i)assert(budget.take(false,true));
    assert(budget.cached==400&&!budget.reads&&!budget.readLimited);
    for(unsigned i=0;i<200;++i)budget.take(false,false);
    assert(budget.backgroundReads==BackgroundReads&&budget.reads==BackgroundReads);
    for(unsigned i=0;i<200;++i)budget.take(true,false);
    assert(budget.reads==MaxReadsPerFrame&&budget.actorReads==MaxReadsPerFrame-BackgroundReads);
    assert(budget.take(false,true)); // Native read exhaustion never blocks known current state.
    budget.nextFrame();assert(!budget.reads&&!budget.candidates&&!budget.cached);
    t.nextFrame();assert(t.admit(bank));std::vector<NorthlightLocalLights::Light> none;
    t.observe(n,1000,none);t.observe(n,1000,none);assert(t.count==1);t.publish(1000);t.publish(1050);assert(t.outputCount==1&&t.output[0].diffuse[2]>0);
    const auto id=t.output[0].sourceId;n.position[0]+=.1f;n.color[2]=.6f;n.color[1]=.3f;n.color[0]=.15f;t.observe(n,1060,none);t.publish(1060);assert(t.count==1&&t.output[0].sourceId==id);
    t.publish(1160);t.publish(1260);t.publish(1360);assert(!t.count&&!t.outputCount); // No permanent lights after model/visibility disappears.
    {
        Tracker delayed;
        delayed.publish(1000);
        delayed.observe(n,1010,none);
        delayed.publish(1290,nullptr,nullptr,true);
        assert(delayed.outputCount==1&&delayed.entries[0].gain==1&&delayed.entries[0].seen==1010);
        delayed.publish(1410,nullptr,nullptr,true);
        assert(!delayed.outputCount&&!delayed.count);
        delayed.observe(n,1450,none);
        delayed.publish(1950,nullptr,nullptr,true);
        assert(!delayed.outputCount&&!delayed.count);
        delayed.observe(n,2010,none);
        delayed.publish(2300);
        assert(!delayed.outputCount&&!delayed.count);
    }
    t.reset();t.observe(n,0xfffffff0u,none);t.publish(0xfffffff0u);t.publish(0x20u);assert(t.count==1);t.publish(0x200u);t.publish(0x300u);assert(!t.count); // DWORD wrap.
    for(unsigned i=0;i<Capacity+4;++i){n.position[0]=float(i*2);t.observe(n,2000,none);}assert(t.count==Capacity&&t.dropped==4);
    t.reset();t.observe(n,3000,{light(n,2,1)});assert(!t.count&&t.duplicates==1);
    {
        Native emitter=n;emitter.position[0]=16;emitter.position[1]=32;emitter.position[2]=4;
        auto other=emitter;other.position[0]+=3;
        std::vector<NorthlightLocalLights::Light> authored{light(other,1,1),light(emitter,2,1)};
        const auto indexed=indexStaticLights(authored);
        for(float offset:{-.2501f,-.25f,-.2499f,0.f,.2499f,.25f,.2501f,3.f}){
            auto drawn=emitter;
            drawn.position[0]+=offset;
            assert(staticDuplicate(drawn,authored,&indexed)==staticDuplicate(drawn,authored));
            drawn.position[1]+=.5f;
            assert(!staticDuplicate(drawn,authored,&indexed));
        }
        for(float delta:{-.0051f,-.005f,-.0049f,0.f,.0049f,.005f,.0051f,3.f}){
            auto selected=authored[1];selected.position[0]+=delta;
            const auto matches=[&](const auto& l){
                return l.sourceId==authored[1].sourceId&&distance2(selected.position,l.position)<.005f*.005f;
            };
            const auto expected=matches(authored[1]);
            assert(anyStaticLightNear(selected.position[0],authored,&indexed,matches)==expected);
            assert(anyStaticLightNear(selected.position[0],authored,nullptr,matches)==expected);
        }
        Tracker indexedTracker;
        indexedTracker.observe(emitter,3000,authored,nullptr,0,0,0,&indexed);
        assert(!indexedTracker.count&&indexedTracker.duplicates==1);
    }
    // A closer new source wins a full budget; an almost equal newcomer does
    // not churn the incumbent, and a stale source is immediately replaceable.
    t.reset();for(unsigned i=0;i<Capacity;++i){n.position[0]=camera[0]+20+2*i;t.observe(n,3000,none,camera);}
    n.position[0]=camera[0]+1;t.observe(n,3010,none,camera);bool near=false;for(unsigned i=0;i<t.count;++i)near|=t.entries[i].source.position[0]==n.position[0];assert(near&&t.count==Capacity);
    // Hundreds of first-frame candidates, both draw orders and equal-distance
    // ties: the nearest shared-cap set wins, including a lamp submitted last.
    const Native beforeMany=n;
    for(const auto& eye:std::array<std::array<float,3>,2>{{{{0,0,0}},{{1,3,2}}}}){
        std::vector<std::array<float,3>> places;
        for(int x=-3;x<=3;++x)for(int y=-3;y<=3;++y)for(int z=-3;z<=3;++z)places.push_back({x*2.f,y*2.f,z*2.f});
        const auto ranked=[&](const auto& a,const auto& b){const float da=distance2(a.data(),eye.data()),db=distance2(b.data(),eye.data());return da!=db?da<db:a<b;};
        auto expected=places;std::sort(expected.begin(),expected.end(),ranked);expected.resize(Capacity);std::sort(expected.begin(),expected.end());
        for(bool reverse:{false,true}){Tracker many;if(reverse)std::reverse(places.begin(),places.end());
            for(const auto& p:places){std::copy(p.begin(),p.end(),n.position);many.observe(n,5000,none,eye.data());}
            many.publish(5000);many.publish(5050);assert(many.outputCount==Capacity);
            std::vector<std::array<float,3>> got;for(unsigned i=0;i<many.outputCount;++i){const auto& p=many.output[i].position;got.push_back({p[0],p[1],p[2]});}
            std::sort(got.begin(),got.end());assert(got==expected);
        }
    }
    n=beforeMany;t.reset();
    // Static publication after capture must remove the previous dynamic light
    // AND the selection's already visible/fading entry, in this same frame.
    n.position[0]=camera[0]+2;Tracker publication;publication.observe(n,4000,none);publication.publish(4000);publication.publish(4050);
    NorthlightLocalLightSelection::Tracker pubSelect;pubSelect.update(none,camera,8,.016f,false,nullptr,publication.output.data(),publication.outputCount);
    const auto staticSource=light(n,77,1);std::vector<NorthlightLocalLights::Light> appeared{staticSource};
    const auto appearedIndex=indexStaticLights(appeared);
    publication.publish(4060,&appeared,&appearedIndex);assert(!publication.count&&publication.suppressedCount==1);
    for(unsigned i=0;i<publication.suppressedCount;++i)pubSelect.forget(publication.suppressed[i]);
    auto appearedOut=pubSelect.update(appeared,camera,8,.016f,true);assert(appearedOut.count==1);
    // When FGL removes the source, its native replacement must also remove the
    // old static selection tail instead of adding two versions for .4 seconds.
    publication.observe(n,4070,none);publication.publish(4070);publication.publish(4120);
    replaceFadingDuplicates(pubSelect,publication.output.data(),publication.outputCount);
    auto disappearedOut=pubSelect.update(none,camera,8,.016f,true,nullptr,publication.output.data(),publication.outputCount);assert(disappearedOut.count==1);
    publication.publish(4500);assert(!publication.count&&!publication.outputCount&&publication.suppressedCount==1);
    for(unsigned i=0;i<publication.suppressedCount;++i)pubSelect.forget(publication.suppressed[i]);
    assert(pubSelect.update(none,camera,8,.016f,true).count==0); // No second selection fade after native expiry.
    {Tracker moving;auto wand=n;
     moving.observe(wand,5000,none);moving.publish(5000);moving.publish(5050);
     assert(moving.outputCount==1);const auto id=moving.output[0].sourceId;
     wand.position[0]+=1.25f;moving.observe(wand,5080,none);moving.publish(5080);
     assert(moving.outputCount==1&&moving.output[0].sourceId==id);
     wand.position[0]+=1.25f;moving.observe(wand,5080,none);assert(moving.count==2);
     NorthlightLocalLightSelection::Tracker nearby;
     auto a=moving.output[0],b=a;b.sourceId++;b.position[0]+=.1f;
     const NorthlightLocalLights::Light pair[]{a,b};
     nearby.update(none,camera,8,.016f,false,nullptr,pair,2);
     replaceFadingDuplicates(nearby,pair,2);assert(nearby.count==2);}
    // Additional lights share the original global limit and deterministic sort.
    fixed={l};Tracker e;e.observe(n,4000,none);e.publish(4000);e.publish(4050);
    NorthlightLocalLightSelection::Tracker select;auto out=select.update(fixed,camera,8,.016f,false,nullptr,e.output.data(),e.outputCount);assert(out.count==2);
    NorthlightQuality::Settings settings;assert(settings.equipmentLights);std::vector<std::string> problems;
    assert(NorthlightQuality::preset(NorthlightQuality::Preset::Quality).equipmentLights==1);
    assert(!NorthlightQuality::preset(NorthlightQuality::Preset::Balanced).equipmentLights&&!NorthlightQuality::preset(NorthlightQuality::Preset::Performance).equipmentLights);
    NorthlightQuality::apply({{"EquipmentLights","0",1}},settings,"test",'f',problems,true);assert(!settings.equipmentLights);
    NorthlightQuality::apply({{"EquipmentLights","1",1}},settings,"test",'f',problems,true);assert(settings.equipmentLights==1&&problems.empty());
    assert(!NorthlightEquipmentLightProof::analyze(nullptr,0));
    {
        namespace NL=NorthlightNativeLights;
        NL::Snapshot scene;scene.valid=1;scene.scene=1;scene.count=2;
        auto& lamp=scene.lights[0];lamp.id=0xfea0000000000001ull;
        lamp.flags=NL::RootAnchor|NL::WorldFixture;lamp.reserved=1;
        lamp.color[0]=1;lamp.attenuation[1]=.7f;
        auto& held=scene.lights[1];held=lamp;++held.id;held.position[0]=5;held.flags=0;held.reserved=0;
        Tracker bridge;bridge.attachedShadows=true;
        const float eye[3]={};
        Native anonymous{};anonymous.color[0]=1;anonymous.attenuation[1]=.7f;anonymous.position[0]=10;
        bridge.observe(anonymous,1000,none);
        auto update=[&](unsigned now,SceneSources sources){
            bridge.observeScene(scene,now,none,eye,nullptr,0,nullptr,sources);
            bridge.publish(now);
        };
        update(1000,SceneSources::All);update(1100,SceneSources::All);
        assert(bridge.outputCount==3);
        const auto id=bridge.output[1].sourceId;assert(bridge.fixture(id));
        // Do not wait for a new snapshot to drop equipped and bank-only lights.
        scene.count=0;update(1116,SceneSources::WorldFixtures);
        assert(bridge.outputCount==1&&bridge.output[0].sourceId==id&&bridge.suppressedCount==2);
        scene.count=2;update(1132,SceneSources::WorldFixtures);
        assert(bridge.outputCount==1&&bridge.fixture(id)&&bridge.output[0].sourceId==id);
        lamp.flags=NL::RootAnchor;lamp.reserved=0;
        update(1148,SceneSources::WorldFixtures);
        assert(!bridge.outputCount&&!bridge.fixture(id));
        // A cold start in a capped preset needs no previous equipment frame.
        bridge.reset();bridge.attachedShadows=false;
        lamp.flags=NL::RootAnchor|NL::WorldFixture;lamp.reserved=1;
        update(1200,SceneSources::WorldFixtures);update(1300,SceneSources::WorldFixtures);
        assert(bridge.count==1&&bridge.outputCount==1&&bridge.fixture(bridge.output[0].sourceId));
    }
    {Tracker proof;proof.count=1;auto& entry=proof.entries[0];entry.id=42;entry.nativeId=0xfea0000000000001ull;entry.fixtureTag=2;entry.flags=NorthlightLocalLights::CastShadow;
        assert(proof.fixture(0xfec000000000002aull)==&entry);
        assert(!proof.fixture(42)&&!proof.fixture(0xfea000000000002aull)&&!proof.fixture(0xfec000000000002bull));
        entry.fixtureTag=0;assert(!proof.fixture(0xfec000000000002aull));entry.fixtureTag=2;entry.flags=0;assert(!proof.fixture(0xfec000000000002aull));}
    std::puts("equipment lights: world transform, actual hue, invalid input, bank revisit/order/unused-slot dedup, cached late-bank admission, bounded native fallback, nearest admission, static appears/disappears, movement, fade/TTL, clock wrap, shared selection limit, Quality default and override PASS");
}
