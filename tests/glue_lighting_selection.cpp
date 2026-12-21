#include <windows.h>
#include <cassert>
#include <array>
#include <cstring>
#include <fstream>
#include <vector>
#include "glue_lighting_selection.h"
#include "native_m2_sort.h"
#include "native_m2_palette.h"
#include "native_more_lights.h"
#include "native_render_math.h"
#include "native_engine_mode.h"

template<class T> T& at(void* p,unsigned offset){return *reinterpret_cast<T*>(static_cast<unsigned char*>(p)+offset);}
struct alignas(4) Block:std::array<unsigned char,1024>{};
static unsigned lightStayFlushes=0,lightStayProtects=0;
static unsigned moreFlushes=0;
static BOOL WINAPI moreFailPublishFlushOnce(HANDLE p,LPCVOID a,SIZE_T n){return ++moreFlushes==2?FALSE:FlushInstructionCache(p,a,n);}
static BOOL WINAPI lightStayFailFlushOnce(HANDLE p,LPCVOID a,SIZE_T n){return ++lightStayFlushes==1?FALSE:FlushInstructionCache(p,a,n);}
static BOOL WINAPI lightStayFailRestoreOnce(LPVOID p,SIZE_T n,DWORD value,PDWORD old){return ++lightStayProtects==2?FALSE:VirtualProtect(p,n,value,old);}
static BOOL WINAPI lightStayFailProtect(LPVOID,SIZE_T,DWORD,PDWORD){return FALSE;}
alignas(4096) static unsigned char clientReserve[0xd00000];
extern "C" __attribute__((naked)) void invoke(void*,void*,void*,void*){
    __asm__ volatile("push %ebp; mov %esp,%ebp; push %esi; mov 8(%ebp),%esi; mov 12(%ebp),%ecx; push 16(%ebp); call *20(%ebp); pop %esi; pop %ebp; ret");
}
extern "C" __attribute__((naked)) void invokeGather(void*,void*){
    __asm__ volatile("push %esi; push %edi; mov 12(%esp),%esi; mov 16(%esp),%eax; mov $0x820464,%ecx; call *%ecx; pop %edi; pop %esi; ret");
}
static void verifyM2Palette(){
    namespace P=NorthlightM2Palette;
    const auto image=reinterpret_cast<HMODULE>(0x400000);
    auto* entry=reinterpret_cast<P::Ptr>(P::Start);
    const auto signature=entry[0];
    entry[0]^=1;assert(!std::strcmp(P::install(image),"palette-layout-mismatch"));entry[0]=signature;
    NorthlightBlpMipGuard::MemoryOps ops;
    ops.flush=lightStayFailFlushOnce;
    assert(!std::strcmp(P::install(image,ops),"palette-publication-failed"));
    assert(signature==entry[0]);lightStayFlushes=0;
    Block renderer{},section{},model{},data{};
    at<void*>(renderer.data(),0x90)=section.data();
    at<void*>(renderer.data(),0x60)=model.data();
    at<void*>(renderer.data(),0x48)=data.data();
    std::array<unsigned short,160> table{};
    at<void*>(data.data(),0x7c)=table.data();
    alignas(16) std::array<unsigned char,64*300+16> pose{};
    // Stop at the unlock. Compare the entire bank, including both guards.
    auto* stop=reinterpret_cast<P::Ptr>(P::End);
    const auto saved=*stop;
    using Bank=std::array<unsigned char,4096+16>;
    std::vector<Bank> reference(4096);
    LONGLONG elapsed[2]={};
    for(unsigned fast=0;fast<2;++fast){
        if(fast){
            assert(!std::strcmp(P::install(image),"active"));
            assert(!std::strcmp(P::install(image),"already-active"));
        }
        *stop=0xc3;
        assert(FlushInstructionCache(GetCurrentProcess(),stop,1));
        unsigned seed=223766;
        const auto random=[&](){seed=1664525u*seed+1013904223u;return seed;};
        for(unsigned i=0;i<reference.size();++i){
            auto* p=pose.data()+4*(i%4);
            at<void*>(model.data(),0x98)=p;
            for(unsigned k=0;k<300*16;++k)at<unsigned>(p,4*k)=random();
            constexpr unsigned special[]={0,0x80000000u,1,0x80000001u,0x7f800000u,0xff800000u,0x7fc00000u,0xff800123u};
            std::memcpy(p,special,sizeof special);
            for(auto& id:table)id=static_cast<unsigned short>(random()%300);
            const auto off=i%65;
            table[off]=0;
            at<unsigned short>(section.data(),12)=i%76;
            at<unsigned short>(section.data(),14)=off;
            Bank bank;bank.fill(0xbb);
            const auto prev=_mm_getcsr();_mm_setcsr((i&1)?0x9fc0:0x1f80);
            invokeGather(renderer.data(),bank.data()+4*((i>>2)%4));
            _mm_setcsr(prev);
            if(!fast)reference[i]=bank;
            else assert(reference[i]==bank);
        }
        at<unsigned short>(section.data(),12)=72;
        Bank bank{};
        LARGE_INTEGER start,end;
        QueryPerformanceCounter(&start);
        for(unsigned k=0;k<100000;++k)invokeGather(renderer.data(),bank.data());
        QueryPerformanceCounter(&end);
        elapsed[fast]=end.QuadPart-start.QuadPart;
        *stop=saved;
    }
    std::printf("M2_PALETTE_PASS cases=4096 exact=1 rollback=1 warm72BoneRatio=%.2f\n",double(elapsed[0])/double(elapsed[1]));
}
namespace Workers=NorthlightM2Workers;
static thread_local Workers::Ptr selected=nullptr;
static Workers::Ptr __cdecl getSelected(){return selected;}
static void __cdecl setSelected(Workers::Ptr p){selected=p;}
static Workers::Precision expected;
static unsigned starts=0,waits=0;
__attribute__((force_align_arg_pointer)) static void __fastcall beginMT(void*,unsigned,void(__cdecl* task)(Workers::Ptr),Workers::Ptr p){
    ++starts;task(p);
}
static void __fastcall endMT(void*){++waits;}
template<bool Simple>
__attribute__((force_align_arg_pointer)) static void __fastcall recordModel(Workers::Ptr model,unsigned,Workers::Ptr view,
    const float* white,const float* black,float alpha,float alpha2){
    assert(bool(at<unsigned>(model,0x10)&0x1000)==Simple);
    auto scene=at<Workers::Ptr>(model,0x28);
    assert(view==scene+0x84&&selected==scene&&Workers::root(model));
    const Workers::Precision now;
    assert(expected.cw==now.cw&&((expected.mxcsr^now.mxcsr)&~63u)==0);
    assert(alpha==1&&alpha2==1);
    for(int i=0;i<3;++i)assert(white[i]==1&&black[i]==0);
    assert(InterlockedIncrement(&at<LONG>(model,0x30))==1);
    at<unsigned>(model,0x3c)=at<unsigned>(scene,0x14);
}
extern "C" __attribute__((naked)) void invokeWorkers(void*,void*){
    __asm__ volatile("push %esi; mov 8(%esp),%ecx; mov 12(%esp),%esi; fldz; fld1; mov $0x821ad1,%eax; call *%eax; pop %esi; ret");
}
static void verifyM2Workers(){
    const auto image=reinterpret_cast<HMODULE>(0x400000);
    auto* entry=reinterpret_cast<Workers::Ptr>(0x821ad1);
    if(Workers::availableLanes()>=3){
        entry[0]^=1;assert(!std::strcmp(Workers::install(image),"animation-caller-mismatch"));entry[0]^=1;
        NorthlightBlpMipGuard::MemoryOps ops;
        ops.flush=lightStayFailFlushOnce;
        assert(!std::strcmp(Workers::install(image,ops),"animation-publication-failed"));
        lightStayFlushes=0;
        assert(!std::strcmp(Workers::install(image),"active"));
        assert(!std::strcmp(Workers::install(image),"already-active"));
    }else assert(!std::strcmp(Workers::install(image),"limited-affinity"));

    // Keep the original odd-lane iterator and replace only the external
    // callbacks in the test image. Count each claimed tree exactly once.
    auto stub=[](unsigned address,auto fn){
        auto p=reinterpret_cast<Workers::Ptr>(address);p[0]=0xe9;
        const auto offset=reinterpret_cast<unsigned>(fn)-address-5;
        std::memcpy(p+1,&offset,4);
        assert(FlushInstructionCache(GetCurrentProcess(),p,5));
    };
    stub(0x81bfa0,&beginMT);stub(0x81bfd0,&endMT);
    stub(0x47cbf0,&setSelected);stub(0x47cc10,&getSelected);
    stub(0x82e140,&recordModel<true>);stub(0x82f0f0,&recordModel<false>);
    *reinterpret_cast<unsigned char*>(0x821bee)=0xc3;
    assert(FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(0x821bee),1));
    Block scene{};
    std::array<unsigned char,0x1014> cache{};
    selected=scene.data();
    at<void*>(cache.data(),0x1010)=selected;
    at<unsigned>(selected,0x14)=42;
    expected=Workers::Precision();
    Block foreign{};
    at<void*>(selected,0x28)=foreign.data();
    assert(!Workers::queue.collect(selected));
    const bool patched=Workers::lanes!=0;
    Workers::lanes=4;
    for(unsigned size:{0u,1u,11u,126u,255u,257u,1024u,8192u,10001u}){
        using Model=std::array<unsigned,32>;
        std::vector<Model> models(size);
        at<void*>(selected,0x28)=size?models.data():nullptr;
        unsigned roots=0;
        for(unsigned n=0;n<size;++n){
            auto m=models[n].data();
            at<unsigned>(m,0x10)=(n%2?0x1000:0)|1;
            at<void*>(m,0x28)=selected;
            at<void*>(m,0x44)=n+1<size?models[n+1].data():nullptr;
            if(n%7==3)at<void*>(m,0x48)=models[0].data();
            else ++roots;
        }
        const unsigned before=starts;
        if(patched)invokeWorkers(cache.data(),selected);
        else Workers::dispatch(cache.data(),0,selected);
        assert(starts==waits&&starts==before+unsigned(roots<Workers::Minimum||roots>Workers::Limit));
        for(auto& m:models)assert(at<unsigned>(m.data(),0x30)==unsigned(!at<void*>(m.data(),0x48)));
    }
    selected=nullptr;
    puts("M2_WORKERS_PASS exactOnce=1 attachments=1 precision=1 context=1 fallback=1 rollback=1");
}
static unsigned sortProtects=0;
static BOOL WINAPI sortFailSecondRestore(LPVOID p,SIZE_T n,DWORD value,PDWORD old){
    return ++sortProtects==5?FALSE:VirtualProtect(p,n,value,old);
}
static void verifyM2Sort(){
    namespace Sort=NorthlightM2Sort;
    auto image=reinterpret_cast<HMODULE>(0x400000);
    auto* flags=reinterpret_cast<unsigned char*>(0x81ca80);
    auto* texture=reinterpret_cast<unsigned char*>(0x47bf20);
    assert(Sort::verifiedMaterials());
    flags[0]^=1;assert(!Sort::verifiedMaterials());flags[0]^=1;
    texture[0]^=1;assert(!Sort::verifiedMaterials());texture[0]^=1;
    auto* entry=reinterpret_cast<unsigned char*>(0x81ef30);
    entry[0]^=1;assert(!std::strcmp(Sort::install(image),"sort-layout-mismatch"));entry[0]^=1;
    auto* call=reinterpret_cast<unsigned char*>(0x822fdd);
    call[3]^=1;assert(!std::strcmp(Sort::install(image),"sort-caller-mismatch"));call[3]^=1;
    NorthlightBlpMipGuard::MemoryOps ops;
    ops.flush=lightStayFailFlushOnce;
    assert(!std::strcmp(Sort::install(image,ops),"sort-publication-failed"));
    assert(reinterpret_cast<uintptr_t>(call)+5+Sort::word(call,1)==Sort::Native);
    lightStayFlushes=0;
    ops.flush=FlushInstructionCache;ops.protect=sortFailSecondRestore;
    assert(!std::strcmp(Sort::install(image,ops),"sort-publication-failed"));
    for(uintptr_t site:{0x822fddu,0x822ff0u,0x823003u,0x81fae7u})
        assert(site+5+Sort::word(reinterpret_cast<Sort::Ptr>(site),1)==Sort::Native);
    assert(!Sort::materialKeys);
    assert(!std::strcmp(Sort::install(image,{},true),"active"));
    assert(!std::strcmp(Sort::install(image),"already-active"));
    assert(Sort::materialKeys);
    const auto draw=reinterpret_cast<Sort::Heap>(reinterpret_cast<uintptr_t>(call)+5+Sort::word(call,1));
    assert(draw==&Sort::drawLists);
    for(uintptr_t site:{0x822ff0u,0x823003u})
        assert(site+5+Sort::word(reinterpret_cast<Sort::Ptr>(site),1)==reinterpret_cast<uintptr_t>(&Sort::completed));
    const auto test=&Sort::dispatch;
    NorthlightM2Workers::lanes=4;
    Block scene{},data{},materials{};
    Block models[23]{},effects[4]{},shared[4]{},batches[7]{},emitters[4]{};
    for(unsigned i=0;i<23;++i)at<void*>(models[i].data(),0x2c)=shared[i%4].data();
    for(unsigned i=0;i<4;++i){
        at<void*>(shared[i].data(),0x150)=data.data();
        at<unsigned>(effects[i].data(),0x2c)=i%2;
        at<unsigned>(effects[i].data(),0x194)=i;
        at<unsigned>(emitters[i].data(),0xd0)=i;
    }
    at<void*>(data.data(),0x74)=materials.data();
    for(unsigned i=0;i<7;++i)at<unsigned short>(batches[i].data(),12)=i%3;
    unsigned seed=71201;
    auto random=[&](){seed=seed*1664525u+1013904223u;return seed>>8;};
    using Record=std::array<unsigned,17>;
    unsigned lists=0;
    for(unsigned count:{0u,1u,63u,64u,65u,255u,1024u,8193u,Sort::Order::Limit,Sort::Order::Limit+1,Sort::Capacity,Sort::Capacity+1}){
        std::vector<Record> elements(count);
        at<unsigned>(scene.data(),0x38)=count;
        at<void*>(scene.data(),0x3c)=elements.data();
        for(unsigned mode=0;mode<5;++mode){
            *reinterpret_cast<unsigned*>(0xaf5898)=(mode&1)?0x4000:0;
            for(unsigned i=0;i<count;++i){
                auto* p=elements[i].data();
                const bool equal=mode==0;
                at<unsigned>(p,0)=mode==3&&(i%3)?4:0;
                at<void*>(p,4)=models[equal?0:random()%23].data();
                at<unsigned>(p,8)=equal?0:random()&5;
                const unsigned depths[]={0u,0x80000000u,1u,0x80000001u,0x7f800000u,0xff800000u};
                at<float>(p,16)=equal?0.f:float(int(random()%57)-29);
                if(mode==2)at<unsigned>(p,16)=depths[i%6];
                if(mode==4&&i==0)at<unsigned>(p,16)=0x7fc00000;
                at<unsigned>(p,0x24)=equal?0:random()%5-2;
                at<void*>(p,0x28)=batches[equal?0:random()%7].data();
                at<void*>(p,0x2c)=materials.data();
                at<void*>(p,0x30)=mode==1&&i%2?nullptr:effects[equal?0:random()%4].data();
                at<unsigned>(p,0x40)=equal?0:i/3;
                // Distinct blend modes exercise real particle comparisons
                // without invoking a texture callback outside the test image.
                at<void*>(p,0x18)=emitters[i%3].data();
            }
            if(mode!=3&&count==8193){
                for(unsigned middle:{0u,1u,count}){
                    std::vector<unsigned> a(count),b(middle),c(count);
                    for(unsigned i=0;i<count;++i)a[i]=count-1-i,c[i]=i;
                    for(unsigned i=0;i<middle;++i)b[i]=count-1-i;
                    auto x=a,y=b,z=c;
                    const auto heap=reinterpret_cast<Sort::Heap>(Sort::Native);
                    auto opaque=reinterpret_cast<Sort::Compare>(Sort::Opaque);
                    auto trans=reinterpret_cast<Sort::Compare>(Sort::Transparent);
                    heap(opaque,x.data(),count,scene.data());
                    heap(trans,y.data(),middle,scene.data());
                    heap(trans,z.data(),count,scene.data());
                    at<unsigned>(scene.data(),0x68)=middle;at<void*>(scene.data(),0x6c)=b.data();
                    at<unsigned>(scene.data(),0x78)=count;at<void*>(scene.data(),0x7c)=c.data();
                    const auto pairs=Sort::pairs;
                    draw(opaque,a.data(),count,scene.data());
                    assert(a==x&&b==y&&c==z);
                    assert(Sort::pairs==pairs+unsigned(middle!=1&&mode!=4));
                    lists+=3;
                }
            }
            for(uintptr_t pass:{Sort::Opaque,Sort::Transparent,Sort::Additive}){
                if(mode==3&&pass!=Sort::Additive)continue;
                std::vector<unsigned> reference(count);
                for(unsigned i=0;i<count;++i)reference[i]=count-1-i;
                auto actual=reference;
                auto cmp=reinterpret_cast<Sort::Compare>(pass);
                reinterpret_cast<Sort::Heap>(Sort::Native)(cmp,reference.data(),count,scene.data());
                test(cmp,actual.data(),count,scene.data());
                assert(reference==actual);
                ++lists;
                if(pass==Sort::Opaque&&count>=64&&count<=Sort::Order::Limit){
                    const unsigned hits=Sort::order.hits;
                    const auto rerun=[&]{
                        for(unsigned i=0;i<count;++i)reference[i]=count-1-i;
                        actual=reference;
                        reinterpret_cast<Sort::Heap>(Sort::Native)(cmp,reference.data(),count,scene.data());
                        test(cmp,actual.data(),count,scene.data());
                        assert(reference==actual);
                        ++lists;
                    };
                    rerun();
                    if(count==65){
                        assert(Sort::order.hits==hits+1);
                        // Move records to a different allocation and number
                        // them in reverse, preserving logical input order.
                        auto moved=elements;
                        for(unsigned i=0;i<count;++i){
                            moved[i]=elements[count-1-i];
                            reference[i]=i;
                        }
                        actual=reference;
                        at<void*>(scene.data(),0x3c)=moved.data();
                        reinterpret_cast<Sort::Heap>(Sort::Native)(cmp,reference.data(),count,scene.data());
                        test(cmp,actual.data(),count,scene.data());
                        assert(reference==actual&&Sort::order.hits==hits+2);
                        ++lists;
                        at<void*>(scene.data(),0x3c)=elements.data();
                    }
                    if(!mode&&count==Sort::Order::Limit)assert(Sort::order.length==0);
                    at<unsigned>(elements[2].data(),8)^=4;rerun();
                    at<unsigned>(elements[2].data(),8)^=4;rerun();
                    at<unsigned>(effects[0].data(),0x194)^=8;rerun();
                    at<unsigned>(effects[0].data(),0x194)^=8;rerun();
                    if(!mode){
                        // Changing only the section priority invalidates a
                        // native tie, with every saved prefix unchanged.
                        Block other{};
                        at<unsigned short>(other.data(),14)=1;
                        at<void*>(elements[3].data(),0x2c)=other.data();
                        rerun();
                        at<void*>(elements[3].data(),0x2c)=materials.data();rerun();
                    }
                }
            }
        }
        if(count==65){
            unsigned invalid[65]={};invalid[64]=count;
            assert(!Sort::sort<Sort::Opaque>(invalid,count,scene.data()));
        }
    }
    // A group can contain several blend types and true ties. Match the
    // client's permutation, even for wrapping and unaligned texture values.
    const auto additive=reinterpret_cast<Sort::Compare>(Sort::Additive);
    const auto heap=reinterpret_cast<Sort::Heap>(Sort::Native);
    const unsigned textureIds[]={0,1,3,4,0x7ffffffcu,0x80000000u,0x80000004u,0xfffffffcu,0xffffffffu};
    std::array<Block,128> particles{};
    for(unsigned count:{64u,65u,1025u,10800u,Sort::Order::Limit,Sort::Order::Limit+1}){
        std::vector<Record> entries(count);
        at<unsigned>(scene.data(),0x38)=count;
        at<void*>(scene.data(),0x3c)=entries.data();
        std::vector<unsigned> input(count);
        for(unsigned mode=0;mode<10;++mode){
            for(unsigned i=0;i<particles.size();++i){
                auto* e=particles[i].data();
                at<unsigned>(e,0xd0)=mode==6?0xffffffffu:mode==7?4096u:mode==8?4095u:mode<3?1u:random()%5;
                at<unsigned>(e,0xd4)=mode<3?0u:random();
                at<unsigned>(e,0x128)=mode==0?4u:textureIds[random()%9];
            }
            for(unsigned i=0;i<count;++i){
                input[i]=count-1-i;
                auto* e=entries[input[i]].data();
                at<unsigned>(e,0)=mode==4&&i%3==0?0:4;
                at<void*>(e,4)=models[i%23].data();
                at<unsigned>(e,8)=random()&5;
                at<float>(e,0x10)=float(i);
                at<void*>(e,0x18)=particles[random()%particles.size()].data();
                at<void*>(e,0x28)=batches[i%7].data();
                at<void*>(e,0x2c)=materials.data();
                at<unsigned>(e,0x40)=mode==0?0u:mode==2?i:mode==5?count-i:
                    mode==8?0xffffffffu:mode==9?i/2:i/31;
            }
            auto expected=input,actual=input;
            heap(additive,expected.data(),count,scene.data());
            const bool handled=Sort::additiveOrder(actual.data(),count,scene.data());
            assert(actual==input);
            assert(handled==(count<=Sort::Order::Limit&&mode!=5&&mode!=6&&mode!=7));
            if(handled)for(unsigned i=0;i<count;++i)assert(Sort::nodes[i].index==expected[i]);
            test(additive,actual.data(),count,scene.data());
            assert(actual==expected);
            ++lists;
        }
        input.back()=count;
        assert(!Sort::additiveOrder(input.data(),count,scene.data()));
    }
    std::array<unsigned,1024> overlap{};
    assert(!Sort::pair({overlap.data(),513},{overlap.data()+512,512},scene.data()));
    NorthlightM2Workers::lanes=0;
    assert(!Sort::pair({overlap.data(),512},{overlap.data()+512,512},scene.data()));
    std::printf("M2_SORT_PASS lists=%u nativeOrder=exact ties=1 rollback=1\n",lists);
}
static void verifyRenderMath(){
    namespace R=NorthlightRenderMath;
    using NorthlightEngine::Mode;
    assert(NorthlightEngine::parse(L"Accelerated")==Mode::Accelerated);
    assert(NorthlightEngine::parse(L"standard")==Mode::Standard);
    assert(NorthlightEngine::parse(L"off")==Mode::Off&&NorthlightEngine::parse(L"unknown")==Mode::Off);
    const auto image=reinterpret_cast<HMODULE>(0x400000);
    auto* entry=reinterpret_cast<unsigned char*>(R::Constants);
    entry[73]^=1;assert(!std::strcmp(R::constants(image),"math-layout-mismatch"));entry[73]^=1;
    const auto head=*entry;
    NorthlightBlpMipGuard::MemoryOps ops;
    lightStayFlushes=0;ops.flush=lightStayFailFlushOnce;
    assert(!std::strcmp(R::constants(image,ops),"math-publication-failed")&&*entry==head);
    // Compare against a pristine entry point before publication too. This
    // catches a stale fallback prologue even if both arms use the fallback.
    const auto native=reinterpret_cast<R::Set>(R::Constants);
    unsigned seed=12340;
    const auto next=[&](){seed=seed*1664525u+1013904223u;return seed;};
    using Banks=std::array<unsigned,2*R::BankBytes/4>;
    Banks initial{},expected{};
    auto* banks=reinterpret_cast<unsigned*>(R::Pixel);
    const unsigned edge[]={0,0x80000000u,1,0x80000001u,0x7f800000,0xff800000,0x7f800001,0x7fc01234,0xff811123};
    for(unsigned i=0;i<2048;++i){
        if(i==1024){
            assert(!std::strcmp(R::constants(image),"active"));
            assert(!std::strcmp(R::constants(image),"already-active"));
        }
        for(auto& value:initial)value=next();
        unsigned target=i%3,base=target?0:R::BankBytes/4;
        initial[base+1024]=i%16;initial[base+1025]=i%2?~0u:181;
        unsigned index=i%256,count=i%17==0?0:1+next()%(256-index);
        auto input=initial;
        for(unsigned j=0;j<count*4;++j){
            const auto offset=base+4*index+j;
            if(j%4==1)input[offset]=next();
            if(j%4==2)initial[offset]=edge[next()%9],input[offset]=edge[next()%9];
        }
        const bool alias=i%11==0&&index>0;
        auto* src=reinterpret_cast<const float*>(alias?banks+base+4*index-4:input.data()+base+4*index);
        std::memcpy(banks,initial.data(),sizeof initial);
        (i<1024?native:R::originalSet)(target,index,src,count);
        std::memcpy(expected.data(),banks,sizeof expected);
        std::memcpy(banks,initial.data(),sizeof initial);
        (i<1024?R::set:native)(target,index,src,count);
        assert(!std::memcmp(banks,expected.data(),sizeof expected));
    }
    puts("RENDER_MATH_PASS constants=2048 rollback=1");
}

int main(int argc,char** argv){
    assert(argc==2);
    std::ifstream file(argv[1],std::ios::binary);
    std::vector<unsigned char> image((std::istreambuf_iterator<char>(file)),{});assert(!image.empty());
    auto* nt=reinterpret_cast<IMAGE_NT_HEADERS32*>(image.data()+reinterpret_cast<IMAGE_DOS_HEADER*>(image.data())->e_lfanew);
    assert(nt->Signature==IMAGE_NT_SIGNATURE&&nt->FileHeader.Machine==IMAGE_FILE_MACHINE_I386);
    auto copy=[&](uintptr_t address,unsigned size){
        auto* section=IMAGE_FIRST_SECTION(nt);unsigned rva=unsigned(address-0x400000);
        for(unsigned i=0;i<nt->FileHeader.NumberOfSections;++i)if(rva>=section[i].VirtualAddress&&rva+size<=section[i].VirtualAddress+section[i].SizeOfRawData){
            const auto offset=section[i].PointerToRawData+rva-section[i].VirtualAddress;assert(offset+size<=image.size());
            std::memcpy(reinterpret_cast<void*>(address),image.data()+offset,size);return;
        }
        assert(false);
    };
    const auto imageBase=reinterpret_cast<HMODULE>(0x400000);
    const auto begin=reinterpret_cast<uintptr_t>(clientReserve);
    assert(begin<=0x810000&&begin+sizeof clientReserve>=0xcd7550);
    DWORD old;assert(VirtualProtect(reinterpret_cast<void*>(0x810000),0x30000,PAGE_EXECUTE_READWRITE,&old));
    assert(begin<=0x47b000);
    assert(VirtualProtect(reinterpret_cast<void*>(0x47b000),0x1000,PAGE_EXECUTE_READWRITE,&old));
    copy(0x47bf20,0xe);copy(0x81ca80,0x23);
    assert(FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(0x47bf20),0xe));
    copy(0x81ead0,0x6f3);copy(0x83dcf0,0x153);copy(0x822fcf,0x39);copy(0x81f9e0,0x12c);
    copy(0x79abdf,6);copy(0x834550,14);
    copy(0x821a4d,115);copy(0x8236c1,130);
    assert(begin<=0x780cd0);
    copy(0x821bf5,0x35);copy(0x830dc0,0x1d0);copy(0x780cd0,0x80);
    assert(VirtualProtect(reinterpret_cast<void*>(0x4c2000),0x1000,PAGE_EXECUTE_READWRITE,&old));
    copy(0x4c21b0,0x5d);
    assert(FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(0x4c21b0),0x5d));
    copy(0xaf58a0,4);copy(0x9e2ec4,4);
    copy(0x831af0,NorthlightGlueLighting::SetupSize);copy(0x81e400,400);copy(0x8333d0,166);copy(0x834dc0,0x2e0);copy(0xa45634,12);
    assert(FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(0x810000),0x30000));
    assert(begin<=0x47cbf0);
    assert(VirtualProtect(reinterpret_cast<void*>(0x47c000),0x1000,PAGE_EXECUTE_READWRITE,&old));
    copy(0x47cbf0,0x2f);copy(0x821ac0,0x135);copy(0x81bfa0,0xbb);copy(0x81ce70,0xa4);
    copy(0x82e140,0x5e0);copy(0x82f0f0,0x187b);
    copy(0x8203b0,0x266);
    verifyM2Palette();
    verifyM2Workers();
    verifyM2Sort();
    const char* status=NorthlightGlueLighting::install(reinterpret_cast<HMODULE>(0x400000));
    assert(std::strcmp(status,"active")==0);
    assert(std::strcmp(NorthlightGlueLighting::install(reinterpret_cast<HMODULE>(0x400000)),"already-active")==0);
    auto* call=reinterpret_cast<unsigned char*>(0x831b58);
    int32_t relative;std::memcpy(&relative,call+1,4);auto* thunk=call+5+relative;
    std::array<unsigned char,sizeof NorthlightGlueLighting::Selection> expected;std::memcpy(expected.data(),NorthlightGlueLighting::Selection,expected.size());
    const auto observer=std::uint32_t(reinterpret_cast<std::uintptr_t>(&NorthlightMenu::observation));
    std::memcpy(expected.data()+NorthlightGlueLighting::ObserverEntryOffset,&observer,4);std::memcpy(expected.data()+NorthlightGlueLighting::ObserverClearOffset,&observer,4);
    assert(!std::memcmp(thunk,expected.data(),expected.size()));
    Block scene{},model{},shared{},data{},lighting{};
    alignas(4) std::array<unsigned char,3*212> own{};
    alignas(4) std::array<std::array<unsigned char,108>,10> equipment{};
    char name[]="UI_Scourge";
    at<void*>(model.data(),0x2c)=shared.data();at<void*>(shared.data(),0x150)=data.data();
    at<unsigned>(model.data(),0x10)=1; // Native M2 data is available only after this bit is set.
    at<unsigned>(data.data(),8)=sizeof name;at<void*>(data.data(),12)=name;at<unsigned>(data.data(),264)=3;
    at<void*>(model.data(),0x1d0)=own.data();
    at<void*>(scene.data(),8)=model.data();at<void*>(model.data(),0x28)=scene.data();
    std::vector<void*> lights;
    for(unsigned i=0;i<3;++i){auto* light=own.data()+i*212+104;
        at<unsigned>(light,8)=i==1?0:1;at<unsigned>(light,96)=1;
        at<float>(light,12)=i==2?-6.f:2.f;
        at<float>(light,60)=.7f;at<float>(light,64)=.25f;at<float>(light,68)=1.f;
        lights.push_back(light);
    }
    for(unsigned i=0;i<equipment.size();++i){auto* light=equipment[i].data();
        at<unsigned>(light,8)=1;at<unsigned>(light,96)=1;at<float>(light,12)=.1f+float(i)*.1f;at<float>(light,60)=1.f;lights.push_back(light);
    }
    auto link=[&]{at<void*>(scene.data(),32)=lights[0];for(unsigned i=0;i<lights.size();++i)at<void*>(lights[i],104)=i+1<lights.size()?lights[i+1]:nullptr;};
    link();
    auto select=[&](void* function){lighting={};invoke(model.data(),scene.data(),lighting.data(),function);};
    auto contains=[&](void* light){for(unsigned i=0;i<at<unsigned>(lighting.data(),164);++i)if(at<void*>(lighting.data(),132+i*4)==light)return true;return false;};
    const auto ownBefore=own;const auto equipmentBefore=equipment;
    select(reinterpret_cast<void*>(0x81e400));assert(at<unsigned>(lighting.data(),164)==4);
    assert(!contains(lights[0])&&!contains(lights[2]));const auto native=lighting;
    select(thunk);assert(at<unsigned>(lighting.data(),164)==4&&contains(lights[0])&&contains(lights[2]));
    assert(NorthlightMenu::observation.scene==reinterpret_cast<std::uintptr_t>(scene.data()));
    assert(NorthlightMenu::observation.model==reinterpret_cast<std::uintptr_t>(model.data())&&!(NorthlightMenu::observation.sequence&1));
    at<unsigned>(data.data(),264)=0;select(thunk);
    assert(NorthlightMenu::observation.model==reinterpret_cast<std::uintptr_t>(model.data()));
    at<unsigned>(data.data(),264)=3;select(thunk);
    assert(own==ownBefore&&equipment==equipmentBefore);
    // Ambient/directional output remains the real native selector's output.
    assert(!std::memcmp(lighting.data()+20,native.data()+20,112));
    // The receiver may be the character, an attachment or a pet, not UI_.
    Block character{};
    lighting={};invoke(character.data(),scene.data(),lighting.data(),thunk);
    assert(contains(lights[0])&&contains(lights[2]));
    // A world scene must never walk its model list or change native selection.
    *reinterpret_cast<void**>(0xcd754c)=scene.data();
    at<void*>(scene.data(),8)=reinterpret_cast<void*>(0x02000a01);
    select(thunk);assert(lighting==native);
    assert(!NorthlightMenu::observation.scene&&!NorthlightMenu::observation.model&&!(NorthlightMenu::observation.sequence&1));
    *reinterpret_cast<void**>(0xcd754c)=nullptr;at<void*>(scene.data(),8)=model.data();
    std::memcpy(name,"Creature",9);select(thunk);assert(lighting==native);
    // Both real Dalaran dumps had m_fFlags=0x8340 (not loaded), so
    // shared->data was not a usable M2. Even a plausible in-range name
    // pointer must never be inspected before the native loaded-bit gate.
    std::memcpy(name,"UI_Test",8);
    const auto* sharedBefore=at<void*>(model.data(),0x2c);
    for(unsigned flags:{0u,0x8340u}){
        at<unsigned>(model.data(),0x10)=flags;
        at<void*>(model.data(),0x2c)=reinterpret_cast<void*>(0x02000a01);
        select(thunk);assert(lighting==native);
    }
    at<void*>(model.data(),0x2c)=const_cast<void*>(sharedBefore);
    at<unsigned>(model.data(),0x10)=1;
    std::memcpy(name,"Creature",9);
    for(unsigned length:{0u,3u}){at<unsigned>(data.data(),8)=length;select(thunk);assert(lighting==native);}
    at<unsigned>(data.data(),8)=sizeof name;
    // The real in-world crash had name length >=4 and name pointer -1.
    // All absent/reserved names must retain the native selector's output.
    for(uintptr_t invalid:{uintptr_t(0),uintptr_t(1),uintptr_t(0xffff),uintptr_t(0xffffffff),uintptr_t(0xffff0000)}){
        at<void*>(data.data(),12)=reinterpret_cast<void*>(invalid);
        select(thunk);assert(lighting==native);
    }
    at<void*>(data.data(),12)=name;
    // A malformed/cyclic non-glue list is bounded and keeps native lighting.
    at<void*>(model.data(),12)=model.data();select(thunk);assert(lighting==native);
    at<void*>(model.data(),12)=nullptr;
    std::memcpy(name,"ui_Test",8);select(thunk);assert(contains(lights[2]));
    at<unsigned>(lights[2],96)=0;select(thunk);assert(!contains(lights[2])&&contains(lights[0]));
    at<unsigned>(lights[2],96)=1;for(unsigned k=0;k<3;++k)at<float>(lights[2],60+k*4)=0;
    select(thunk);assert(!contains(lights[2]));
    at<unsigned>(data.data(),264)=5;select(reinterpret_cast<void*>(0x81e400));const auto overBudget=lighting;
    select(thunk);assert(lighting==overBudget);
    // Already-active detection still validates the surrounding native code.
    auto* setup=reinterpret_cast<unsigned char*>(0x831af0);setup[0]^=1;
    assert(std::strcmp(NorthlightGlueLighting::install(reinterpret_cast<HMODULE>(0x400000)),"setup-signature-mismatch")==0);
    setup[0]^=1;
    // LightStay changes exactly one opcode in the local mapped client copy.
    // A disabled option and an existing external patch never acquire or undo it.
    namespace Stay=NorthlightNativeLightStay;
    auto* query=reinterpret_cast<unsigned char*>(0x81e400);
    std::array<unsigned char,Stay::QuerySize> queryBefore;std::memcpy(queryBefore.data(),query,queryBefore.size());
    const auto same=[&]{return !std::memcmp(query,queryBefore.data(),queryBefore.size());};
    const auto statusIs=[](const char* actual,const char* wanted){
        if(std::strcmp(actual,wanted))std::fprintf(stderr,"Expected %s, got %s\n",wanted,actual);
        assert(!std::strcmp(actual,wanted));
    };
    statusIs(Stay::install(false,nullptr),"disabled");assert(same());
    query[0]^=1;const auto changed=query[0];
    statusIs(Stay::install(true,imageBase),"query-signature-mismatch");assert(query[0]==changed&&query[Stay::BranchOffset]==0x74);query[0]^=1;
    query[Stay::BranchOffset]=0xeb;
    statusIs(Stay::install(true,imageBase),"already-active");statusIs(Stay::install(false),"disabled");assert(query[Stay::BranchOffset]==0xeb);
    statusIs(NorthlightGlueLighting::install(imageBase),"already-active");query[Stay::BranchOffset]=0x74;
    assert(VirtualProtect(query,Stay::QuerySize,PAGE_EXECUTE_READ,&old));
    const auto protection=[&]{MEMORY_BASIC_INFORMATION m={};assert(VirtualQuery(query,&m,sizeof m));return m.Protect;};
    statusIs(Stay::install(true,imageBase,{lightStayFailProtect,&FlushInstructionCache}),"code-protection-failed");assert(same()&&protection()==PAGE_EXECUTE_READ);
    statusIs(Stay::install(true,imageBase,{&VirtualProtect,lightStayFailFlushOnce}),"code-cache-flush-failed");assert(same()&&protection()==PAGE_EXECUTE_READ&&lightStayFlushes==2);
    statusIs(Stay::install(true,imageBase,{lightStayFailRestoreOnce,&FlushInstructionCache}),"code-protection-restore-failed");assert(same()&&protection()==PAGE_EXECUTE_READ&&lightStayProtects==3);
    statusIs(Stay::install(true,imageBase),"active");assert(protection()==PAGE_EXECUTE_READ);
    queryBefore[Stay::BranchOffset]=0xeb;assert(same());statusIs(Stay::install(true,imageBase),"already-active");
    statusIs(NorthlightGlueLighting::install(imageBase),"already-active");
    puts("NATIVE_LIGHT_STAY_PASS disabled=unchanged existing=unchanged unknown=unchanged branch-only=1 rollback=1 protection-restored=1 glue-compatible=1");
    namespace More=NorthlightNativeMoreLights;
    for(const auto& p:NorthlightNativeMoreLightsCode::Proofs)copy(p.address,p.size);
    statusIs(More::install(false),"disabled");assert(!More::available);
    auto* nativeInit=reinterpret_cast<unsigned char*>(NorthlightNativeMoreLightsCode::Proofs[0].address);nativeInit[0]^=1;
    statusIs(More::install(true,imageBase),"client-layout-mismatch");assert(!More::available);nativeInit[0]^=1;
    statusIs(More::install(true,imageBase,{lightStayFailProtect,&FlushInstructionCache}),"thunk-publication-failed");assert(More::verified(false)&&!More::available);
    statusIs(More::install(true,imageBase,{&VirtualProtect,moreFailPublishFlushOnce}),"code-cache-flush-failed");assert(More::verified(false)&&!More::available);
    statusIs(More::install(true,imageBase),"active");assert(More::available);
    statusIs(More::install(true,imageBase),"already-active");
    uintptr_t code=0;assert(More::existing(code));
    using GetEntry=void*(__thiscall*)(void*);using AddLight=void(__thiscall*)(void*,void*);
    auto getEntry=reinterpret_cast<GetEntry>(code);auto addLight=reinterpret_cast<AddLight>(0x834f60);
    // Reinstall with the now-present, validated native eight-light getter.
    // Production installs MoreLights before the glue selector from the start.
    call[0]=0xe8;const auto nativeDelta=std::int32_t(0x81e400-(reinterpret_cast<std::uintptr_t>(call)+5));
    std::memcpy(call+1,&nativeDelta,4);
    statusIs(NorthlightGlueLighting::install(imageBase),"active");
    statusIs(NorthlightGlueLighting::install(imageBase),"already-active");
    std::memcpy(&relative,call+1,4);thunk=call+5+relative;
    own=ownBefore;at<unsigned>(data.data(),264)=3;std::memcpy(name,"UI_Test",8);
    select(reinterpret_cast<void*>(0x81e400));
    auto nativeEight=lighting;auto* ring=getEntry(lighting.data());assert(ring);
    std::array<unsigned char,40> ringBefore{};std::memcpy(ringBefore.data(),ring,40);
    lighting={};invoke(character.data(),scene.data(),lighting.data(),thunk);
    assert(contains(lights[0])&&contains(lights[2]));
    // Bytes 22..23 are MoreLights' ring handle, not an ambient/directional field.
    assert(!std::memcmp(lighting.data()+20,nativeEight.data()+20,2));
    assert(!std::memcmp(lighting.data()+24,nativeEight.data()+24,108));
    ring=getEntry(lighting.data());assert(ring&&at<unsigned>(ring,4)==4);
    std::vector<void*> selected;
    for(unsigned i=0;i<4;++i)selected.push_back(at<void*>(lighting.data(),132+4*i));
    for(unsigned i=0;i<4;++i)selected.push_back(at<void*>(ring,8+4*i));
    for(unsigned i=0;i<selected.size();++i)for(unsigned j=0;j<i;++j)assert(selected[i]!=selected[j]);
    for(unsigned i=0;i<6;++i)assert(std::find(selected.begin(),selected.end(),equipment[i].data())!=selected.end());
    assert(own==ownBefore&&equipment==equipmentBefore);
    *reinterpret_cast<void**>(0xcd754c)=scene.data();select(thunk);
    at<unsigned short>(nativeEight.data(),22)=at<unsigned short>(lighting.data(),22);
    ring=getEntry(lighting.data());assert(ring);
    assert(lighting==nativeEight);assert(!std::memcmp(ring,ringBefore.data(),40));
    *reinterpret_cast<void**>(0xcd754c)=nullptr;
    std::array<std::array<unsigned char,108>,12> sources{};Block receiver{};
    for(unsigned i=0;i<sources.size();++i){at<unsigned>(sources[i].data(),8)=1;at<unsigned>(sources[i].data(),96)=1;at<float>(sources[i].data(),12)=float(i+1);}
    for(bool reverse:{false,true}){
        receiver={};for(unsigned i=0;i<sources.size();++i)addLight(receiver.data(),sources[reverse?sources.size()-1-i:i].data());
        assert(at<unsigned>(receiver.data(),164)==4);for(unsigned i=0;i<4;++i)assert(at<void*>(receiver.data(),132+4*i)==sources[i].data());
        auto* extra=getEntry(receiver.data());assert(extra&&at<void*>(extra,0)==receiver.data()&&at<unsigned>(extra,4)==4);
        for(unsigned i=0;i<4;++i)assert(at<void*>(extra,8+4*i)==sources[i+4].data());
    }
    namespace Crowd=NorthlightCrowdLights;
    assert(Crowd::extra==getEntry);
    assert(Crowd::field<unsigned>(thunk,NorthlightGlueLighting::WorldEntryOffset)!=0);
    unsigned first=0;
    for(float edge:{10.f,-10.f,30.f,-30.f,10.00001f,-29.99999f})assert(!Crowd::firstCell(edge,first));
    assert(!Crowd::firstCell(std::numeric_limits<float>::infinity(),first));
    assert(!Crowd::firstCell(std::numeric_limits<float>::quiet_NaN(),first));
    assert(Crowd::firstCell(0.f,first)&&first==63);

    // Compare each packed query with the client's actual AddLight and the
    // installed 4+4 extension. The ring index itself differs per receiver.
    std::array<Crowd::Ptr,4096> grid{};
    alignas(4) std::array<std::array<unsigned char,108>,773> points{};
    Block world{},actor{},reference{};
    unsigned seed=1;
    auto random=[&](){seed=seed*1664525u+1013904223u;return (int(seed>>16)-32768)/1024.f;};
    at<void*>(world.data(),0x24)=grid.data();
    at<void*>(world.data(),0x28)=actor.data();
    at<void*>(actor.data(),0x28)=world.data();
    auto* out=actor.data()+0x1d4;
    for(unsigned frame=1;frame<=64;++frame){
        at<unsigned>(world.data(),0x14)=at<unsigned>(actor.data(),0x3c)=frame;
        grid.fill(nullptr);
        const int ax=int(frame%7)-3,ay=int(frame%11)-5;
        const float cx=ax*20.f,cy=ay*20.f;
        const unsigned x=(ax-1)&63,y=(ay-1)&63;
        unsigned ids[]={x+64*y,x+64*((y+1)&63),((x+1)&63)+64*y,((x+1)&63)+64*((y+1)&63)};
        for(unsigned j=0;j<points.size();++j){
            auto* p=points[j].data();auto& head=grid[ids[j%4]];
            at<unsigned>(p,8)=at<unsigned>(p,96)=1;
            at<float>(p,12)=cx+(j%5?random():1.f);
            at<float>(p,16)=cy+(j%5?random():1.f);
            at<float>(p,20)=j%5?random():float(j%3)*1.e-6f;
            at<void*>(p,104)=head;head=p;
        }
        for(unsigned k=0;k<64;++k){
            reference={};auto* ref=reference.data();
            at<void*>(ref,0)=world.data();
            at<float>(ref,4)=cx+(k?random()*0.25f:0.f);
            at<float>(ref,8)=cy+(k?random()*0.25f:0.f);
            at<float>(ref,12)=k?random()*0.25f:0.f;
            std::memcpy(out,ref,212);
            for(unsigned id:ids)for(auto* p=grid[id];p;p=at<Crowd::Ptr>(p,104))addLight(ref,p);
            if(k&1)Crowd::select<true>(world.data(),0x821c25,out);
            else Crowd::select<false>(world.data(),0x821c25,out);
            assert(!std::memcmp(ref+132,out+132,36));
            auto* a=static_cast<unsigned char*>(getEntry(ref));auto* b=static_cast<unsigned char*>(getEntry(out));
            assert(a&&b&&!std::memcmp(a+4,b+4,36));
        }
    }
    assert(Crowd::stats.hits&&Crowd::stats.invalid==0&&Crowd::stats.forwarded<Crowd::stats.considered/3);
    // A real popped root list, matching transform and native bank allocator.
    // Use the last populated grid above, including near ties and partial quads.
    std::vector<Block> roots(256);
    for(unsigned k=0;k<4;++k)at<float>(world.data(),0xc4+20*k)=1.f;
    Workers::lanes=4;
    namespace Mode=NorthlightM2LightMode;
    Mode::mode=Mode::Mode::Audit;
    const unsigned xcell=(64%7-3-1)&63,ycell=(64%11-5-1)&63;
    const unsigned order[]={xcell+64*ycell,xcell+64*((ycell+1)&63),((xcell+1)&63)+64*ycell,((xcell+1)&63)+64*((ycell+1)&63)};
    for(unsigned frame=65;frame<=96;++frame){
        // Keep the full stack of tied points in the first audit and
        // spread it out in later frames so many lists fit the shortlist.
        if(frame==66)for(unsigned j=0;j<points.size();j+=5){
            auto* p=points[j].data();
            at<float>(p,12)=-40.f+random();
            at<float>(p,16)=80.f+random();
            at<float>(p,20)=random();
        }
        at<unsigned>(world.data(),0x14)=frame;
        Mode::mode=frame<=80?Mode::Mode::Audit:Mode::Mode::Parallel;
        for(unsigned i=0;i<roots.size();++i){
            auto& m=roots[i];m={};
            at<void*>(m.data(),0x28)=world.data();
            at<unsigned>(m.data(),0x3c)=frame;
            at<void*>(m.data(),0x44)=i+1<roots.size()?roots[i+1].data():nullptr;
            at<float>(m.data(),0x124)=-40.f+(i?random()*0.25f:0.f);
            at<float>(m.data(),0x128)=80.f+(i?random()*0.25f:0.f);
            at<float>(m.data(),0x12c)=i?random()*0.25f:0.f;
        }
        // In the last run a callback changes a position after preparation.
        // Old candidates must be discarded even if the grid cells match.
        for(unsigned i=0;i<roots.size();++i){
            auto* m=roots[i].data();
            at<void*>(world.data(),0x28)=at<void*>(m,0x44);
            at<void*>(m,0x44)=nullptr;
            auto* dst=m+0x1d4;
            at<void*>(dst,0)=world.data();
            std::memcpy(dst+4,m+0x124,12);
            if(frame==96&&i==7)at<float>(dst,4)+=1.f;
            reference={};auto* ref=reference.data();
            std::memcpy(ref,dst,16);
            for(unsigned id:order)for(auto* p=grid[id];p;p=at<Crowd::Ptr>(p,104))addLight(ref,p);
            Crowd::select<false>(world.data(),0x821c25,dst);
            if(i==0)assert(Crowd::batch.size==roots.size());
            if(frame==96&&i==7)assert(Crowd::batch.index==Crowd::batch.size);
            assert(!std::memcmp(ref+132,dst+132,36));
            auto* a=static_cast<unsigned char*>(getEntry(ref));auto* b=static_cast<unsigned char*>(getEntry(dst));
            assert(a&&b&&!std::memcmp(a+4,b+4,36));
        }
    }
    std::fprintf(stderr,"Light comparisons %u differences %u candidates %llu forwarded %llu\n",Crowd::validation.checks,Crowd::validation.errors,Crowd::validation.candidates,Crowd::validation.forwarded);
    assert(Crowd::validation.checks>3800&&Crowd::validation.errors==0);
    assert(Crowd::validation.forwarded*5<Crowd::validation.candidates);
    // More ties than fit in the shortlist must return to the serial path.
    auto& j=Crowd::batch.jobs[0];
    for(auto c:j.cells)if(c)for(unsigned i=0;i<c->count;++i){
        auto& b=Crowd::cache.packed[c->begin+i/4];
        b.x[i%4]=b.y[i%4]=b.z[i%4]=0.f;
    }
    j.filter(Crowd::cache);assert(!j.count);
    Mode::mode=Mode::Mode::Serial;Workers::lanes=0;
    Crowd::cache.reset();
    puts("M2_LIGHT_WORK_PASS receivers=8192 banks=exact changedPosition=discard denseTies=fallback");
    // With the client's 53-bit x87 operations, 1 + 2^-26 compares greater
    // than its binary32 rounding. The native eviction path rounds before
    // shifting primary entries, unlike the initial four insertions.
    {
        Workers::Precision live;live.cw=0x027f;
        Workers::ScopedPrecision scoped(live);
        Crowd::Grid tiny{};
        auto& cell=tiny.cells[0];cell.count=12;
        Crowd::Job probe{};probe.cells[0]=&cell;
        Block full{},trimmed{},fixed{};
        for(unsigned i=0;i<12;++i){
            auto& t=tiny.packed[i/4];auto* light=sources[i].data();
            t.light[i%4]=light;
            t.x[i%4]=at<float>(light,12)=i<4?20.f:1.f;
            t.y[i%4]=at<float>(light,16)=1.f/8192.f;
            addLight(full.data(),light);
            if(i>=4)addLight(trimmed.data(),light);
        }
        assert(std::memcmp(full.data()+132,trimmed.data()+132,36));
        probe.filter(tiny);
        Crowd::submit(fixed.data(),probe);
        assert(!std::memcmp(full.data()+132,fixed.data()+132,36));
        auto* a=static_cast<unsigned char*>(getEntry(full.data()));
        auto* b=static_cast<unsigned char*>(getEntry(fixed.data()));
        assert(a&&b&&!std::memcmp(a+4,b+4,36));
    }
    Crowd::Grid local{};
    auto* p=points[0].data();
    auto* q=points[1].data();
    grid[0]=p;at<void*>(p,104)=q;at<void*>(q,104)=nullptr;
    local.enter(world.data(),reinterpret_cast<Crowd::Ptr>(grid.data()),64,actor.data());
    const auto* bucket=local.find(0);
    assert(bucket&&local.matches(*bucket)&&bucket->count==2);
    at<float>(q,12)+=1.f;
    assert(!local.matches(*bucket));
    local.enter(world.data(),local.grid,65,actor.data());
    assert(!local.used); // Moved light, same list head, new frame.
    assert(local.find(0)&&local.used==1);
    local.enter(world.data(),local.grid,65,actor.data());
    assert(!local.used); // Next model's animation stamp is still 64.
    at<unsigned>(actor.data(),0x3c)=65;
    local.enter(world.data(),local.grid,65,actor.data());
    assert(local.find(0));
    local.enter(world.data(),local.grid,65,model.data());
    assert(!local.used); // Unexpected root invalidates even within a frame.
    assert(local.find(0));
    grid[0]=q;assert(!local.find(0)); // Changed list head.
    local.reset();local.used=Crowd::Grid::Quads;assert(!local.find(0));
    local.reset();at<unsigned>(q,8)=0;assert(!local.find(0));
    at<unsigned>(q,8)=1;at<unsigned>(q,96)=0;assert(!local.find(0));
    at<unsigned>(q,96)=1;at<float>(q,12)=std::numeric_limits<float>::quiet_NaN();
    assert(!local.find(0));

    // The verified stale-light branch and extra bank are both prerequisites.
    auto policy=queryBefore;
    assert(!Crowd::entry(policy.data(),0));
    policy[Stay::BranchOffset]=0x74;assert(!Crowd::entry(policy.data(),code));
    policy[Stay::BranchOffset]=0xeb;
    auto* loop=reinterpret_cast<unsigned char*>(0x821bf5);loop[0]^=1;
    assert(!Crowd::entry(policy.data(),code));loop[0]^=1;
    Workers::lanes=Workers::MaxLanes;
    auto* transform=reinterpret_cast<unsigned char*>(0x4c21b0);
    transform[0]^=1;
    assert(Crowd::entry(policy.data(),code)&&Mode::mode==Mode::Mode::Serial&&!Crowd::automatic);
    transform[0]^=1;
    assert(Crowd::entry(policy.data(),code)&&Mode::mode==Mode::Mode::Parallel&&Crowd::automatic);
    local.reset();local.expected=actor.data();local.used=255;
    assert(!Crowd::batch.take(local,actor.data(),nullptr,nullptr)&&!local.attempted);
    Workers::lanes=Workers::MaxLanes-1;
    assert(Crowd::entry(policy.data(),code)&&Mode::mode==Mode::Mode::Serial&&!Crowd::automatic);
    Workers::lanes=0;
    assert(VirtualProtect(reinterpret_cast<void*>(0x683000),0x1000,PAGE_EXECUTE_READWRITE,&old));
    copy(0x6833e0,0x174);
    assert(FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(0x6833e0),0x174));
    verifyRenderMath();
    puts("CROWD_LIGHTS_PASS receivers=4096 points=773 primary=exact extra=exact");
    puts("NATIVE_MORE_LIGHTS_PASS nativeAddLight=1 closest8=1 originalSlots=unchanged rejectAndEvict=1 idempotent=1 unknownCode=skip publicationFailure=rollback fileWrites=0");
    puts("GLUE_LIGHTING_PASS native-12340-selector=1 eviction-control=1 scene-sources=2 receivers=character+backdrop slots=4+4 duplicates=0 positions-unchanged=1 world-unchanged=1");
}
