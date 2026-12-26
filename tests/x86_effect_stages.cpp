// The benchmark driver prepends the hidden D3D9 device fixture.
#include "world_probe_atlas.h"
#include "hdr_frame.h"
namespace NorthlightStream { unsigned long long nowNs(){return 0;} }
template<class... Args> void logf(const char*,Args...){}
#include "world_update_profile.h"

// Match the byte sizes of a two-source fog volume with an imported medium.
// This isolates key construction and comparison from volume integration.
using Profile=NorthlightWorldUpdateProfile;
#if defined(NORTHLIGHT_BENCH_SCALAR_KEY)
using Key=Profile::U;
#else
using Key=Profile::VolumeKey;
#endif
static __attribute__((noinline)) Key volumeInputs(const unsigned char* p){
#if defined(NORTHLIGHT_BENCH_SCALAR_KEY)
    Key key=Profile::HashSeed;
#else
    Key key=Profile::volumeSeed();
#endif
    for(unsigned size:{12,480,12,12,4,1,1,8,8,8,24,12,12,8,4,1,2,1,48,4,4,4,4,112,16,8,8}){
        Profile::hash(key,p,size);
        p+=size;
    }
    return key;
}

template<class F> void measure(const char* label,int count,F f){
    double values[13];for(auto& t:values){
        const auto start=std::chrono::steady_clock::now();
        for(int i=0;i<count;++i)f(i);
        t=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count()/count;
    }
    std::sort(values+2,values+13);
    printf("%s_us=%.6f\n",label,values[7]);fflush(stdout);
}
#include "weather_lens.h"
#include "local_light_batches.h"
#include "point_light_shadow.h"
#include "replay_bounds.h"
#include <random>

static void weather(){
    using namespace NorthlightWeatherLens;
    for(bool snow:{false,true}){
        State warm{};
        for(int i=0;i<450;++i)warm.advance(i/60.,1.f,snow,0,16.f/9);
        State state{};
        measure(snow?"snow":"rain",540,[&](int i){
            if(!i)state=warm;
            state.advance((450+i)/60.,1.f,snow,0,16.f/9);
        });
        printf("check weather %d %u %u %.8g\n",int(snow),state.count,state.fadeCount,state.drops[0].x);
    }
}

static void lights(){
    namespace S=NorthlightLocalLightScissor;
    namespace B=NorthlightLocalLightBatches;
    namespace L=NorthlightLocalLightSelection;
    std::mt19937 gen(3498);
    float iv[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},pr[3]={.7f,1.1f,1},cam[3]={};
    auto v=S::view(iv,pr,.1f,3.5f,3840,2160);
    for(unsigned count:{32u,128u}){
        NorthlightPointShadow::SelectionTracker tracker;
        L::Selection lights{};
        lights.count=count;
        for(unsigned i=0;i<count;++i){
            auto& l=lights.sources[i];
            l.position[0]=int(gen()%64)-32;l.position[1]=int(gen()%40)-20;l.position[2]=15+gen()%31;
            l.diffuse[0]=.5;l.attenuationStart=1;l.attenuationEnd=8;l.sourceId=i+1;l.kind=2;l.flags=2;
            lights.position[i]={l.position[0],l.position[1],l.position[2],8};
            lights.fog[i][0]=float(i%3);
        }
        S::Rect projected[L::Slots],fog[L::Slots/L::FogBatchSize],direct[L::Slots/L::DirectBatchSize];
        unsigned sum=0;
        measure(count==32?"lights_32":"lights_128",500,[&](int n){
            if(!n)tracker.reset();
            v.eye[0]=(n%30)*.01;cam[0]=float(v.eye[0]);
            auto selected=lights;
#ifdef NORTHLIGHT_BENCH_PROJECTED
            B::arrange(selected,v,projected);
            B::projectedBatches(selected,projected,fog,direct);
            auto picks=tracker.update(selected.sources.data(),count,cam,count,n*16,&v,48,projected);
#else
            B::arrange(selected,v);
            S::pairedBatchRects<4>(v,selected.position,count,fog,direct,&selected.fog);
            auto picks=tracker.update(selected.sources.data(),count,cam,count,n*16,&v);
#endif
            sum+=fog[n%(count/4)].area()+direct[n%(count/8)].area()+picks[n%count].index+1;
        });
        printf("check lights %u %u\n",count,sum);
    }
    for(BYTE type:{BYTE(D3DDECLTYPE_UBYTE4N),BYTE(D3DDECLTYPE_FLOAT4)}){
        NorthlightActorDeformation::Program program;
        program.inputs={{0,0,0},{1,1,0},{2,2,0}};
        NorthlightDrawSnapshot::Mesh mesh;
        mesh.vertexCount=2048;
        auto& stream=mesh.streams[0];stream.stride=36;stream.bytes.resize(36*mesh.vertexCount);
        D3DVERTEXELEMENT9 decl[]={{0,0,2,0,0,0},{0,12,type,0,1,0},{0,28,5,0,2,0},{0xff,0,17,0,0,0}};
        for(unsigned i=0;i<mesh.vertexCount;++i){
            auto* p=stream.bytes.data()+36*i;
            float xyz[]={float(int(gen()%32)-16),float(i%89),float(i%11)};
            std::memcpy(p,xyz,12);
            for(int j=0;j<4;++j){
                float w=(gen()%100)*.01f;
                if(type==D3DDECLTYPE_FLOAT4)std::memcpy(p+12+4*j,&w,4);
                else p[12+j]=uint8_t(gen());
                p[28+j]=uint8_t(gen()%39);
            }
        }
        unsigned sum=0;
        measure(type==D3DDECLTYPE_FLOAT4?"m2_float":"m2_byte",100,[&](int n){
            stream.bytes[1]=uint8_t(n);
            NorthlightReplayBounds::SkinEnvelope skin;
            assert(skin.addMesh(program,mesh,decl,4));
            sum+=unsigned(skin.usedBones+skin.sumHigh*4096);
        });
        printf("check mesh %u %u\n",unsigned(type),sum);
    }
}

int main(int argc,char** argv){
    weather();
    lights();
    using namespace NorthlightGI;
    assert(argc==2); GPU gpu(argv[1]);
    unsigned char data[1024]={};
    Key last=volumeInputs(data);
    unsigned equal=0;
    measure("fog_volume_inputs",20000,[&](int i){
        data[730]=static_cast<unsigned char>(i/2);
        auto next=volumeInputs(data);
        if(last==next)++equal;
        else last=next;
    });
    assert(equal==130001);

    NorthlightHdr::Frame frame; NorthlightHdr::Settings settings;NorthlightStateBlockPool states(gpu.d);
    settings.legacyExpansion=0;
    ok(gpu.d->BeginScene());
    auto prepare=[&](int){ok(frame.prepareLegacy(gpu.d,nullptr,nullptr,nullptr,1920,1080,0,1,settings,&states,false));};
    prepare(0);measure("hdr_inline_prepare",2000,prepare);
    ok(gpu.d->EndScene());
    assert(configureProbeLayout(probeLayoutFor(20)));
    const unsigned n=probeLayout().atlas,slots=n*n*n;
    printf("GI bank side=%u\n",n);
    using Bank=ProbeAtlasDelta::Atlas;
    auto coarse=std::make_shared<const Bank>(slots);
    for(unsigned count:{1u,32u,256u}){
        Bank banks[]={Bank(slots),Bank(slots)};
        for(unsigned j=0;j<count;++j)for(unsigned b=0;b<2;++b){
            auto& e=banks[b][slots-1-j];e.occupied=e.probe.valid=true;
            auto p=std::make_shared<ProbeLocalVisibility>();p->planes[0][1]=b?0x3c00:0;
            e.probe.localVisibility=p;
        }
        NorthlightWorldProbeAtlas atlas;
        auto check=[](HRESULT hr,const char*){return SUCCEEDED(hr);};
        assert(atlas.create(gpu.d,[](uint64_t){return true;},check,[](const char*,auto...){}));
        uint64_t serial=1;
        NorthlightWorldProbeAtlas::UploadWork initial;
        assert(atlas.upload("A",banks[0],coarse,1,initial,check,true,serial));
        ProbeAtlasDelta delta[2];
        for(unsigned b=0;b<2;++b)delta[b].compare(1,"A",banks[1-b],coarse.get(),"A",banks[b],coarse.get());
        std::string label="gi_upload_"+std::to_string(count);
        measure(label.c_str(),100,[&](int i){
            const unsigned b=1-i%2;
            auto& d=delta[b];d.baseSerial=serial;
            NorthlightWorldProbeAtlas::UploadWork work;
            assert(atlas.upload("A",banks[b],coarse,2,work,check,true,++serial,&d));
            assert(work.channelBytes[6]);
        });
        measure(("gi_compare_"+std::to_string(count)).c_str(),100,[&](int i){
            const unsigned b=1-i%2;
            delta[b].compare(1,"A",banks[1-b],coarse.get(),"A",banks[b],coarse.get());
            assert(delta[b].visibility);
        });
        atlas.releaseTextures();
    }
}
