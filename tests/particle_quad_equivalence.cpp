#include "native_particle_step.h"
#include <cassert>
#include <array>
#include <fstream>
#include <functional>
#include <vector>
namespace Q=NorthlightParticleQuads;
using Q::Ptr;
template<class T> void put(Ptr p,unsigned off,T v){std::memcpy(p+off,&v,sizeof v);}

alignas(4096) static unsigned char reserve[0xe00000];
static void mapClient(const char* filename){
    std::ifstream file(filename,std::ios::binary);
    std::vector<unsigned char> image((std::istreambuf_iterator<char>(file)),{});
    assert(image.size()>0x1000);
    auto* nt=reinterpret_cast<IMAGE_NT_HEADERS32*>(image.data()+reinterpret_cast<IMAGE_DOS_HEADER*>(image.data())->e_lfanew);
    assert(nt->Signature==IMAGE_NT_SIGNATURE&&nt->FileHeader.Machine==IMAGE_FILE_MACHINE_I386);
    // This zero-initialized test region covers the referenced 12340 addresses.
    auto region=reinterpret_cast<Ptr>(0x400000);
    assert(reinterpret_cast<uintptr_t>(reserve)<=0x400000&&reinterpret_cast<uintptr_t>(reserve)+sizeof reserve>=0xdce890);
    auto copy=[&](unsigned addr,unsigned size){
        auto* section=IMAGE_FIRST_SECTION(nt);
        const auto rva=addr-0x400000;
        for(unsigned i=0;i<nt->FileHeader.NumberOfSections;++i){
            if(rva<section[i].VirtualAddress||rva+size>section[i].VirtualAddress+section[i].SizeOfRawData)continue;
            const auto offset=section[i].PointerToRawData+rva-section[i].VirtualAddress;
            assert(offset+size<=image.size());
            std::memcpy(region+rva,image.data()+offset,size);return;
        }
        assert(false);
    };
    copy(0x823cb0,0x9d);copy(0x823130,0xb80);copy(0x821100,0x3e0);
    copy(0x97a390,0x1f0);copy(0x97ea60,0xb0);copy(0x4c1f00,0x220);
    copy(0x984860,0xc6);copy(0x97e730,0x19a);
    copy(0x979330,0x410);copy(0x979e90,0x2a0);
    copy(0x9e30c0,4);copy(0x9e8cd0,4);copy(0x9e1130,4);copy(0x414db0,0x20);
    copy(0x97be80,0x14ea);copy(0x97e580,0x1a1);copy(0x97a2e0,0xaf);copy(0x979d60,0x127);
    copy(0x97a130,0x130);copy(0x4c21b0,0x5d);copy(0x532af0,7);copy(0x4c4df0,0x16);
    copy(0x6f7a60,0x9c);copy(0x5fe800,0x71);copy(0x4c1510,0x80);copy(0x464580,0xb6);
    copy(0x9f1700,0x400);copy(0x9e8d2c,4);copy(0x9e8cf8,4);copy(0xa1e8d4,4);
    copy(0x9e1134,4);copy(0xaa2cec,4);copy(0x9e2ec4,4);copy(0x9e23ac,4);copy(0xa4040c,4);
    copy(0xb2d540,12);copy(0xb2d5b4,0x40);
    copy(0x97acb0,0x142);copy(0x9ea0b4,4);copy(0xa9806c,4);
    copy(0x97dd20,0x267);copy(0x97db80,0x1a0);copy(0x979bb0,0x1a9);copy(0x978b70,0x68);
    copy(0x480fd0,0x60);copy(0x97d7b0,0x6e);copy(0x632050,0x3);copy(0x97d8c0,0x2c0);
    copy(0x97edf0,0xd0);copy(0x97e480,0x100);
    DWORD old;
    assert(VirtualProtect(region,0x590000,PAGE_EXECUTE_READ,&old));
    assert(FlushInstructionCache(GetCurrentProcess(),region,0x590000));
}
static BOOL WINAPI failOnce(HANDLE p,LPCVOID a,SIZE_T n){
    static unsigned calls=0;
    return (++calls&1)?FALSE:FlushInstructionCache(p,a,n);
}
static void compareSteps(HMODULE image){
    namespace S=NorthlightParticleStep;
    assert(!std::strcmp(S::install(nullptr),"unsupported-image-base"));
    NorthlightBlpMipGuard::MemoryOps ops;
    ops.flush=failOnce;
    assert(!std::strcmp(S::install(image,ops),"particle-step-publication-failed"));
    assert(!std::strcmp(S::install(image),"active"));
    assert(!std::strcmp(S::install(image),"already-active"));
    const auto target=[](unsigned site){return reinterpret_cast<S::Step>(site+5+Q::u(reinterpret_cast<Ptr>(site),1));};
    const auto fast=target(0x97acf8);
    assert(fast==target(0x97add0)&&fast==target(0x97ade5));
    const auto original=reinterpret_cast<S::Step>(S::Original);
    static S::Snapshot a,b;
    auto* e=a.emitter;
    unsigned table[]={0x97edf0,0,0,0x632050};
    put(e,0,table);
    put(e,0x34,a.particles);put(e,0x54,a.live);put(e,0x64,a.freeIds);
    assert(S::eligible(e,.05f));
    for(unsigned off:{0x98u,0x6cu,0x134u}){
        put(e,off,0x1000u);assert(!S::eligible(e,.05f));put(e,off,0u);
    }
    assert(!S::eligible(e,0.f)&&!S::eligible(e,-.1f));
    unsigned seed=6751;
    auto next=[&](){return seed=1664525u*seed+1013904223u;};
    const auto scalar=[&](){return int(next()>>8)*0x1p-22f-2.f;};
    unsigned checked=0;
    for(unsigned k=0;k<4096;++k){
        const unsigned n=k==0?S::Snapshot::Limit:1+next()%160;
        for(unsigned off:{0x30u,0x4cu,0x50u,0x5cu})put(e,off,n);
        put(e,0x60,0u);
        put(e,0x134,(k&1u)?0x80000u:0u);
        put(e,0xa4,k%17?1.0f:0.0f);put(e,0xa8,k&2u?0.432f:0.f);
        put(e,0xb4,scalar());put(e,0x168,k&4u?scalar()*13.f:0.f);
        put(e,0x178,k&8u?.43f:0.f);
        for(unsigned off:{0x16cu,0x170u,0x174u,0x200u,0x204u,0x208u})put(e,off,scalar());
        const float dt=k%23?float(1+next()%100)*.001f:0x1p-25f;
        for(unsigned i=0;i<n;++i){
            put(a.live,i*4,n-i-1);
            auto* p=a.particles+i*32;
            put(p,0,i%9?std::abs(scalar()):1.f-0x1p-24f);
            if(i%31==1)put(p,0,-0.75f); // Delayed emission with a zero acceleration cutoff.
            for(unsigned j=4;j<=24;j+=4)put(p,j,scalar());
            if(i%8==0){put(p,16,-0.f);put(p,20,1.e-9f);put(p,24,1.e-8f);}
            if(i%13==0)put(p,16,1u);
            put(p,28,next());
        }
        b.copy(e);
        const auto mxcsr=_mm_getcsr();
        if(k%3==0)_mm_setcsr(mxcsr|0x8040);
        original(b.emitter,dt,1);
        fast(e,dt,1);
        assert((_mm_getcsr()&0xffc0)==((mxcsr|(k%3==0?0x8040:0))&0xffc0));
        _mm_setcsr(mxcsr);
        if(!b.matches(e)){
            unsigned offset=0;
            while(offset<n*32&&a.particles[offset]==b.particles[offset])++offset;
            std::fprintf(stderr,"Particle step mismatch case=%u byte=%u live=%u expected=%u\n",k,offset,Q::u(e,0x50),Q::u(b.emitter,0x50));
            std::abort();
        }
        checked+=n;
    }
    std::printf("PASS particle motion, expiration, free list and live order: %u records\n",checked);
}
static void compareMotionGroups(){
    namespace S=NorthlightParticleStep;
    namespace G=NorthlightParticleGroups;
    namespace M=NorthlightEmitterMotion;
    constexpr unsigned size=192,n=32;
    static S::Snapshot expected;
    unsigned table[]={0x97edf0,0,0,0x632050};
    struct Fixture {
        unsigned char emitter[576],particles[32*n];
        unsigned ids[n],freeIds[n];
    };
    static Fixture fixtures[size];
    auto work=std::make_unique<M::Queue>();
    M::pending=work.get();
    G::block={};G::mode=G::Mode::Audit;
    for(unsigned i=0;i<size;++i){
        auto& f=fixtures[i];auto e=f.emitter;
        put(e,0,table);put(e,0x30,n);put(e,0x34,f.particles);
        put(e,0x50,n);put(e,0x54,f.ids);put(e,0x5c,n);put(e,0x64,f.freeIds);
        put(e,0xa4,.6f);put(e,0xb4,12.25f);put(e,0x168,.1f);
        for(unsigned j=0;j<n;++j){
            f.ids[j]=n-1-j;
            put(f.particles,32*j,j%4==0?.58f:.21f);
            put(f.particles,32*j+16,Q::Vec{1.f,2.f,3.f});
        }
        assert(work->enqueue(e,.05f));
        assert(!work->enqueue(e,.05f));
    }
    expected.copy(fixtures[0].emitter);
    reinterpret_cast<S::Step>(S::Original)(expected.emitter,.05f,1);
    M::beforeStep(fixtures[1].emitter);
    assert(!work->used&&!G::errors);
    for(auto& f:fixtures)assert(expected.matches(f.emitter));
    assert(G::block.motion==size*n&&G::block.motionVerified==size*n);
    assert(work->enqueue(fixtures[0].emitter,.05f));work->flush();
    assert(!work->used);
    std::printf("PASS grouped motion lists=%u particles=%u offloaded=%u errors=%u\n",
                size,G::block.motion,G::block.motionWorkers,G::errors);
    M::pending=nullptr;G::mode=G::Mode::Off;
}
static void compareGroups(HMODULE image){
    namespace G=NorthlightParticleGroups;
    NorthlightM2Workers::lanes=6;
    compareMotionGroups();
    bool overlapMode;
    namespace C=NorthlightCrowd;
    const char* blocked=nullptr;
    auto read=[&](const char* k)->const char*{return blocked&&!std::strcmp(k,blocked)?"0":nullptr;};
    for(unsigned flags=0;flags<8;++flags)assert(C::select(flags&1,flags&2,flags&4,read)==(flags==7));
    for(auto key:{"NORTHLIGHT_CROWD_DEFAULTS","NORTHLIGHT_REPLAY_WORK","NORTHLIGHT_M2_RECEIVER",
                  "NORTHLIGHT_DRAW_PACKETS","NORTHLIGHT_M2_PRODUCER"}){
        blocked=key;
        assert(!C::select(true,true,true,read));
    }
    assert(!C::defaults&&!C::setting(nullptr));
    C::defaults=true;
    assert(!std::strcmp(C::setting(nullptr),"1")&&!std::strcmp(C::setting("0"),"0"));
    assert(G::requested(nullptr,true,overlapMode)==G::Mode::On&&overlapMode);
    assert(G::requested(nullptr,false,overlapMode)==G::Mode::Off&&!overlapMode);
    assert(G::requested("0",true,overlapMode)==G::Mode::Off&&!overlapMode);
    assert(G::requested("audit",true,overlapMode)==G::Mode::Audit&&!overlapMode);
    C::defaults=false;
    assert(G::requested(nullptr,true,overlapMode)==G::Mode::Off&&!overlapMode);
    assert(G::requested("pipeline-rotate",true,overlapMode)==G::Mode::Rotate&&overlapMode);
    assert(G::requested("pipeline-audit",true,overlapMode)==G::Mode::Audit&&overlapMode);
    assert(G::requested("pipeline",true,overlapMode)==G::Mode::On&&overlapMode);
    assert(G::requested("pipeline",false,overlapMode)==G::Mode::Off&&!overlapMode);
    assert(G::requested("pipeline-extra",true,overlapMode)==G::Mode::Off&&!overlapMode);
    assert(!_putenv_s("NORTHLIGHT_PARTICLE_GROUPS","audit"));
    NorthlightBlpMipGuard::MemoryOps ops;
    ops.flush=failOnce;
    assert(!std::strcmp(G::install(image,ops),"emitter-publication-failed"));
    assert(!std::strcmp(G::install(image),"active"));
    assert(!std::strcmp(G::install(image),"already-active"));
    constexpr unsigned size=288,n=36;
    struct Fixture {
        unsigned char e[576],data[32*n],keys[88];
        unsigned ids[n];
    };
    static Fixture fixtures[size];
    static unsigned char elements[size*68],scene[512],model[512];
    unsigned order[size];
    const G::Matrix identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    put(scene,0x38,size);put(scene,0x3c,elements);put(scene,0x84,identity);
    for(unsigned i=0;i<size;++i){
        auto& f=fixtures[i];auto e=f.e;
        order[i]=size-1-i;
        put(elements,i*68,4u);put(elements,i*68+4,model);put(elements,i*68+24,e);
        put(e,0x30,n);put(e,0x34,f.data);put(e,0x50,n);put(e,0x54,f.ids);
        put(e,0x11c,f.keys);put(e,0x118,.5f);put(e,0xa4,1.f);
        put(e,0x124,4u);put(e,12,2u);put(e,16,.25f);put(e,20,.25f);
        put(e,0x130,.8f);put(e,0x144,2.f);put(e,0x140,i%7?.85f:1.f);
        put(e,0x134,0x1000000u|(i%3+1)*4u|(i%5?0:0x200u)|(i%4?0:0x10000u));
        put(e,0x13c,27.f);put(e,0x148,i%4==1?.25f:0.f);
        put(e,0x184,identity);put(e,0x1c4,Q::Vec{float(i),4.f,5.f});
        put(e,0x8c,i%3==2?8u:4u);put(e,0xd4,i&1);put(e,0xac,.2f);
        put(e,0xc0,.25f);put(e,0xc8,.6f);put(e,0xcc,i%2?.1f:0.f);
        for(unsigned j:{0u,44u}){
            put(f.keys,j,0x8f7a5070u);put(f.keys,j+20,3.f);put(f.keys,j+24,.75f);
        }
        for(unsigned j=0;j<n;++j){
            f.ids[j]=n-1-j;
            put(f.data,32*j,j/40.f);put(f.data,32*j+4,Q::Vec{float(j),1.25f,2.f});
            put(f.data,32*j+16,Q::Vec{1.f,2.f,3.f});put(f.data,32*j+28,i*7919+j);
        }
    }
    G::Matrix shared{{.5f,-.5f,0,0,.5f,.5f,0,0,0,0,1.25f,0,1.5f,-2.f,.75f,1}};
    auto data=std::make_unique<G::Storage>();
    for(bool overlap:{false,true})for(auto mode:{G::Mode::Audit,G::Mode::On}){
        G::pipeline=overlap;
        // Cover model, emitter-local and absent frame transforms. The client
        // can change either source while a worker is still expanding a list.
        auto* frame=mode==G::Mode::Audit?shared.bytes():nullptr;
        put(model,0x174,frame);
        G::Pass lists(*data,scene,elements,order,size);
        G::mode=mode;G::block={};
        const auto mxcsr=_mm_getcsr();_mm_setcsr(mxcsr|0x8040);
        assert(lists.fill()&&lists.used==size);
        if(overlap){
            assert(lists.pending&&G::block.frozen==n*size);
            // A client callback is free to mutate live inputs during a job.
            // Workers must use only the immutable snapshot.
            for(auto& f:fixtures){f.keys[0]^=1;f.data[8]^=1;put(f.e,0x144,5.f);}
            auto* seeds=reinterpret_cast<unsigned char*>(0xdce690);
            for(unsigned k=0;k<128;++k)seeds[4*k+3]^=0x80u;
            shared.a[13]+=7.f;
            for(auto& f:fixtures){put(f.e,0x184,7.f);put(f.e,0x1c8,13.f);}
            WaitForThreadpoolWorkCallbacks(lists.pending,FALSE);
            shared.a[13]-=7.f;
            for(unsigned k=0;k<128;++k)seeds[4*k+3]^=0x80u;
            for(auto& f:fixtures){put(f.e,0x184,1.f);put(f.e,0x1c8,4.f);}
            for(auto& f:fixtures){f.keys[0]^=1;f.data[8]^=1;put(f.e,0x144,2.f);}
            for(unsigned i=0;i<size;++i)assert(lists.frozen->lists[i].ready.load(std::memory_order_acquire));
        }
        assert(_mm_getcsr()==(mxcsr|0x8040));
        for(unsigned i=0;i<size;++i){
            auto& l=data->lists[i];
            auto e=fixtures[order[i]].e;
            assert(l.e==e&&l.valid);
            G::Matrix expected;
            G::project(expected,e,frame,lists.view);
            assert(!std::memcmp(&l.projection,&expected,sizeof expected));
            std::memcpy(reinterpret_cast<Ptr>(0xb2d550),&l.projection,64);
            put(reinterpret_cast<Ptr>(0xb2d540),0,lists.normal);
            put(e,0x218,G::initial);
            unsigned char a[36*8*n]{},b[36*8*n]{};
            Q::Vec na{},nb{};
            auto vertex=[&](Ptr p,Q::Vec& normal){
                auto s=l.stride;
                return Q::Vertex{p,s==36?p+12:reinterpret_cast<Ptr>(&normal),p+s-12,p+s-8,s,s==36?36u:0u,s,s,0};
            };
            auto ref=vertex(a,na),out=vertex(b,nb);
            auto view=lists.view.bytes();
            reinterpret_cast<Q::BuildList>(0x97e580)(e,&ref,n,view);
            const auto box=Q::get<Q::Bounds>(e,0x218);
            put(e,0x218,G::initial);put(e,0x1c,0xffffffffu);
            assert(l.matches(out,n,lists.normal,lists.swap));
            auto& f=fixtures[order[i]];
            f.data[8]^=1;assert(!l.matches(out,n,lists.normal,lists.swap));f.data[8]^=1;
            f.keys[0]^=1;assert(!l.matches(out,n,lists.normal,lists.swap));f.keys[0]^=1;
            std::swap(f.ids[0],f.ids[1]);assert(!l.matches(out,n,lists.normal,lists.swap));std::swap(f.ids[0],f.ids[1]);
            if(overlap&&!i){
                auto& gate=lists.frozen->lists[0].ready;
                gate.store(false);
                assert(!lists.consume(e,out,n,view)&&!out.count&&G::block.late==1);
                gate.store(true);lists.read=0;
            }
            assert(lists.consume(e,out,n,view));
            assert(!G::errors&&out.count==ref.count&&!std::memcmp(a,b,sizeof a)&&!std::memcmp(&na,&nb,12));
            assert(!std::memcmp(e+0x218,&box,sizeof box)&&Q::u(e,0x1c)==out.count/Q::u(e,0x8c));
        }
        _mm_setcsr(mxcsr);
        assert(G::block.prepared==n*size&&G::block.emitters==size);
        assert(G::block.verified==(mode==G::Mode::Audit?n*size:0u));
        std::printf("PASS particle group equivalence lists=%u particles=%u offloaded=%u errors=%u\n",
                    size,G::block.prepared,G::block.offloaded,G::errors);
    }
    {
        G::Pass cancel(*data,scene,elements,order,size);
        assert(cancel.fill()&&cancel.pending);
        // Return with queued callbacks, then immediately reuse the storage.
    }
    G::pipeline=false;
    put(elements,68*order[1],5u);
    G::Pass callbacks(*data,scene,elements,order,size);
    assert(callbacks.fill()&&callbacks.used==size-1);
    put(scene,0x3c,static_cast<Ptr>(nullptr));
    assert(!callbacks.fill());
    put(scene,0x3c,elements);
    G::Pass small(*data,scene,elements,order,8);
    assert(!small.fill());
    G::mode=G::Mode::Off;
}
int main(int argc,char** argv){
    assert(argc==2);mapClient(argv[1]);
    const unsigned short cw=0x27f;
    __asm__ volatile("fldcw %0"::"m"(cw));
    _mm_setcsr(0x1f80);
    assert(Q::compatible());
    auto image=reinterpret_cast<HMODULE>(0x400000);
    assert(!std::strcmp(Q::install(nullptr),"unsupported-image-base"));
    auto* cubic=reinterpret_cast<float*>(0x9e8d2c);
    const auto saved=*cubic;
    *cubic=0.f;
    assert(!std::strcmp(Q::install(image),"particle-constant-mismatch"));
    *cubic=saved;
    NorthlightBlpMipGuard::MemoryOps ops;
    ops.flush=failOnce;
    assert(!std::strcmp(Q::install(image,ops),"particle-publication-failed"));
    assert(!std::strcmp(Q::install(image),"active"));
    assert(!std::strcmp(Q::install(image),"already-active"));
    compareSteps(image);
    assert(NorthlightParticleHeads::paired.load());
    // Test the producer boundary and reject a partial block at startup.
    unsigned blocks=0;
    auto observe=[&](const char* msg){
        assert(std::strstr(msg,"frames=13 elapsedNs=1300 waitNs=91"));
        assert(std::strstr(msg,blocks?"paired=1 particles=52":"paired=0 particles=0"));
        ++blocks;
    };
    void (*sink)(const char*)=nullptr;
    NorthlightParticleHeads::paired.store(false);
    for(unsigned f=1;f<32;++f){
        if(NorthlightParticleHeads::paired.load())NorthlightParticleHeads::block.particles+=4;
        NorthlightParticleHeads::present(f,sink,100,7);
    }
    assert(!NorthlightParticleHeads::paired.load());
    std::function<void(const char*)> logger=observe;
    for(unsigned f=32;f<64;++f){
        if(NorthlightParticleHeads::paired.load())NorthlightParticleHeads::block.particles+=4;
        NorthlightParticleHeads::present(f,logger,100,7);
    }
    assert(blocks==2);
    NorthlightParticleHeads::paired.store(true);
    const auto target=[](unsigned site){return reinterpret_cast<Q::BuildList>(site+5+Q::u(reinterpret_cast<Ptr>(site),1));};
    const auto fast=target(0x97e86f);
    assert(reinterpret_cast<uintptr_t>(fast)==reinterpret_cast<uintptr_t>(&Q::dispatch<false>));
    unsigned seed=7363;
    auto random=[&](){seed=seed*1664525u+1013904223u;return seed>>8;};
    auto value=[&](){return float(random())/16777216.f;};
    alignas(64) unsigned char storage[32*16]={},view[64]={},device[1024]={};
    unsigned char e[1024]={},simple[88]={};
    *reinterpret_cast<Ptr*>(0xc5df88)=device;
    put(e,0x11c,simple);
    for(unsigned i=0;i<128;++i)put(reinterpret_cast<Ptr>(0xdce690),4*i,value());
    compareGroups(image);
    assert(Q::verifiedTracks()&&!Q::fullTracks);
    struct Keys {unsigned count;short* times;unsigned values;void* data;};
    short times[]={0,16384,32767},alpha[]={0,27000,12345},cells[]={1,5,7};
    Q::Vec colors[]={{44,25,200},{255,50,80},{11,31,255}};
    float sizes[][2]={{.5f,1.25f},{.9f,.2f},{1.4f,1.5f}};
    Keys color{3,times,3,colors},opacity{3,times,3,alpha},scale{3,times,3,sizes};
    Keys head{3,times,3,cells},tail{};
    put(e,0xd8,&color);put(e,0xdc,&opacity);put(e,0xe0,&scale);
    put(e,0xec,&head);put(e,0xf0,&tail);
    unsigned bad[5]={},tried[5]={};
    for(unsigned k=0;k<90000;++k){
        const bool tracked=k>=72000;
        _mm_setcsr((k&8)?0x9fc0:0x1f80);
        Ptr p=storage;
        const unsigned count=1+(k%16);
        unsigned ids[16];
        put(e,0x34,storage);put(e,0x50,count);put(e,0x54,ids);
        for(unsigned j=0;j<count;++j)ids[j]=count-1-j;
        for(unsigned j=0;j<16;++j)put(view,j*4,value()*2.f-1.f);
        put(e,0x1c4,Q::Vec{value(),-value(),value()});
        const unsigned mode=tracked?4:(k>>1)%4;
        if(tracked){
            head.count=head.values=k%3?3:0;
            color.count=color.values=scale.count=scale.values=opacity.count=opacity.values=k%7?3:1;
            put(e,0xa8,value()*.02f);put(e,0xe4,value());put(e,0xe8,value());
        }
        const unsigned flags=(tracked?(random()&0x900000u):0x1000000u)|(mode==2?8u:mode==3?12u:4u)|(random()&0x30400);
        const unsigned stride=(k&16)?36:24;
        put(device,0x228,(k>>6)&1);
        put(e,0x134,flags);put(e,0x8c,mode==3?8u:4u);
        put(e,0x124,4u);put(e,12,2u);put(e,16,k&256?1.f/7:.25f);put(e,20,k&256?1.f/11:.125f);
        put(e,0xa4,value()*3.f+.01f);put(e,0xac,value()*2.f);
        put(e,0xc0,5.f*value()-2.f);put(e,0xc4,k&32?value():0.f);
        put(e,0xc8,mode?10.f*value()-6.f:0.f);put(e,0xcc,(k&32)&&mode?value():0.f);
        put(e,0x118,k%13?value():0.f);put(e,0x130,value());
        put(e,0x13c,value()*30.f);put(e,0x140,k%5?1.f:value());
        put(e,0x144,value());put(e,0x148,k%3?value():0.f);put(e,0x1ec,value()*3.f);
        for(unsigned j=0;j<88;j+=44){
            put(simple,j,random()|(random()<<24));
            for(unsigned offset:{4u,8u,12u,16u})put(simple,j+offset,int(random()%511)-255);
            put(simple,j+20,value()*2.f);put(simple,j+24,value()-.5f);
            for(unsigned offset:{28u,32u,36u,40u})put(simple,j+offset,int(random()%32));
        }
        if(k>=60000)for(unsigned j:{0u,44u}){
            put(simple,j+4,0);put(simple,j+8,0);put(simple,j+12,0);put(simple,j+32,0);
        }
        put(p,0,k%17?float(Q::f(e,0xa4)*value()):0.f);
        put(p,0x1c,random()<<8);
        for(unsigned j=1;j<=6;++j)put(p,4*j,(mode==2&&k%3==0)?0.f:value()*100.f-50.f);
        for(unsigned j=0;j<16;++j)put(reinterpret_cast<Ptr>(0xb2d550),j*4,value()*2.f-1.f);
        if(!(k%23)){
            put(e,0xc0,0.f);put(e,0xc4,0.f);
            put(p,0,0.f);
            put(e,0x144,0.f);put(e,0x148,0.f);
            for(unsigned j=0;j<16;++j)put(reinterpret_cast<Ptr>(0xb2d550),j*4,0.f);
        }
        for(unsigned j=1;j<count;++j){
            std::memcpy(p+32*j,p,32);
            put(p+32*j,0,j==5&&k<60000?-0.1f:float(Q::f(e,0xa4)*value()));
            put(p+32*j,4,value()*100.f-50.f);
            put(p+32*j,28,random()<<8);
        }
        const Q::Bounds initial{{100,100,100},{-100,-100,-100}};
        std::array<unsigned char,16*8*36+16> a{},b{};
        Q::Vec na{},nb{};
        auto stream=[&](Ptr buf,Q::Vec& normal){
            return Q::Vertex{buf,stride==36?buf+12:reinterpret_cast<Ptr>(&normal),buf+stride-12,buf+stride-8,
                stride,stride==36?36u:0u,stride,stride,0};
        };
        auto ref=stream(a.data(),na),out=stream(b.data(),nb);
        put(e,0x218,initial);
        // Unsupported precision, special geometry and nonstandard layouts
        // must never select the new arithmetic.
        const unsigned short extended=0x37f;
        if(k%47==0)__asm__ volatile("fldcw %0"::"m"(extended));
        assert(Q::compatible()==(k%47!=0));
        if(k%37==0){
            auto altered=out;
            ++altered.uvStride;
            assert(!Q::layout(altered));
        }
        if(k%41==0){
            Q::Geometry geometry;
            put(e,0x134,flags|0x4004u);
            assert(Q::expand(e,p,geometry)<0);
            put(e,0x134,flags);
        }
        if(tracked){
            Q::fullTracks=false;
            assert(!Q::supported(e,ref,count));
            Q::fullTracks=true;
            put(e,0x134,flags|8u);assert(!Q::supported(e,ref,count));put(e,0x134,flags);
            if(k%3==0){put(e,0xc8,0.f);put(e,0xcc,0.f);}
        }
        assert(Q::supported(e,ref,count)==(count>1&&k%47!=0));
        put(e,0x134,flags|32u);assert(!Q::supported(e,ref,count));put(e,0x134,flags);
        reinterpret_cast<Q::BuildList>(0x97e580)(e,&ref,count,view);
        const auto expected=Q::u(e,0x1c);
        const auto box=Q::get<Q::Bounds>(e,0x218);
        put(e,0x218,initial);
        put(e,0x1c,0xffffffffu);
        if(k>=60000&&k%5==0)NorthlightParticleHeads::paired.store(false);
        fast(e,&out,count,view);
        NorthlightParticleHeads::paired.store(true);
        const auto got=Q::u(e,0x1c);
        if(k%47==0)__asm__ volatile("fldcw %0"::"m"(cw));
        assert((_mm_getcsr()&0xffc0)==((k&8)?0x9fc0:0x1f80));
        ++tried[mode];
        if(expected!=got||ref.count!=out.count||a!=b||std::memcmp(&na,&nb,12)||std::memcmp(e+0x218,&box,sizeof box)||
           ref.position-a.data()!=out.position-b.data()||ref.color-a.data()!=out.color-b.data()||
           ref.uv-a.data()!=out.uv-b.data()||(stride==36&&ref.normal-a.data()!=out.normal-b.data())){
            if(bad[mode]++<2){
                for(unsigned j=0;j<a.size();j+=4)if(std::memcmp(a.data()+j,b.data()+j,4))
                    std::printf("  byte=%u native=%.10g candidate=%.10g\n",j,Q::f(a.data(),j),Q::f(b.data(),j));
                unsigned offset=0;while(offset<a.size()&&a[offset]==b[offset])++offset;
                std::printf("DIFF mode=%u case=%u flags=%x stride=%u expected=%u got=%u offset=%u bounds=%d\n",
                  mode,k,flags,stride,expected,got,offset,std::memcmp(e+0x218,&box,sizeof box));
            }
        }
    }
    // Full 16,384-vertex client limit, all heads or head + trail.
    for(unsigned per:{4u,8u}){
        const unsigned n=0x4000/per;
        const unsigned flags=0x1000004u|(per==8?8u:0u);
        std::vector<unsigned char> particles(32*n);
        std::vector<unsigned> keys(n);
        for(unsigned j=0;j<n;++j){
            keys[j]=(j*547)%n;
            std::memcpy(particles.data()+32*j,storage,32);
            put(particles.data(),32*j,float(j*Q::f(e,0xa4)/n));
        }
        put(e,0x134,flags);put(e,0x8c,per);put(e,0x34,particles.data());
        put(e,0x50,n);put(e,0x54,keys.data());put(e,0x140,1.f);
        std::vector<unsigned char> a(36*0x4000+64),b(a.size());
        const auto cursor=[](Ptr x){return Q::Vertex{x,x+12,x+24,x+28,36,36,36,36,0};};
        auto ref=cursor(a.data()),out=cursor(b.data());
        assert(Q::supported(e,ref,n));
        put(e,0x50,n+1);
        assert(!Q::supported(e,ref,n+1));
        put(e,0x50,n);
        const auto init=Q::get<Q::Bounds>(e,0x218);
        reinterpret_cast<Q::BuildList>(0x97e580)(e,&ref,n,view);
        const auto box=Q::get<Q::Bounds>(e,0x218);
        put(e,0x218,init);
        fast(e,&out,n,view);
        assert(a==b&&ref.count==0x4000&&out.count==ref.count);
        assert(!std::memcmp(&box,e+0x218,sizeof box)&&Q::u(e,0x1c)==n);
    }
    for(unsigned i=0;i<5;++i)std::printf("PARTICLE mode=%u mismatches=%u tests=%u\n",i,bad[i],tried[i]);
    return bad[0]||bad[1]||bad[2]||bad[3]||bad[4];
}
