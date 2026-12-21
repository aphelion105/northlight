#pragma once
#include "native_m2_workers.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>

#if defined(__i386__) || defined(_M_IX86)
// Build 12340, CM2Scene::Draw. Only the four pass-list calls are redirected.
// Keep the original heap, comparators and all other callers intact.
namespace NorthlightM2Sort {
using Ptr=const unsigned char*;
using Compare=int(__cdecl*)(unsigned,unsigned,Ptr);
using Heap=void(__cdecl*)(Compare,unsigned*,unsigned,Ptr);
inline constexpr uintptr_t Opaque=0x81eea0,Transparent=0x81ef30,Additive=0x81f0e0,Native=0x83dcf0;
inline constexpr unsigned Capacity=65536;
inline void (*report)(const char*)=nullptr;

template<class T> inline T field(Ptr p,unsigned offset){
    T v;std::memcpy(&v,p+offset,sizeof v);return v;
}
inline unsigned word(Ptr p,unsigned offset){return field<unsigned>(p,offset);}
inline Ptr ptr(Ptr p,unsigned offset){return field<Ptr>(p,offset);}
inline Ptr element(Ptr base,unsigned index){return base+68*index;}

// CM2Scene often submits the same opaque batches in the same relative
// positions, even as the element indices, poses and particle counts change.
// Keep a proof of the previous heap decisions, never a scene pointer. An
// unchanged prefix proves every comparison that stopped in that prefix.
// Replay every remaining comparison against today's elements, including
// material, texture and particle ties. By induction the heap then follows
// the same path and returns the same permutation of *input positions*.
struct Prefix {
    unsigned type,model,shared,vertex,pixel;
    unsigned short layer;
    unsigned char flags,used;
    void geometry(Ptr e){
        model=word(e,4);
        shared=word(ptr(e,4),0x2c);
        layer=field<unsigned short>(ptr(e,0x28),12);
        flags=static_cast<unsigned char>((word(e,8)&4)|(ptr(e,0x30)?1:0));
        used=1;
    }
    void shaders(Ptr e){
        const auto effect=ptr(e,0x30);
        vertex=word(effect,0x2c+4*word(e,0x34));
        pixel=word(effect,0x194+4*word(e,0x38));
        used=2;
    }
    bool matches(Ptr e)const{
        if(type!=word(e,0))return false;
        if(!used)return true;
        Prefix now;
        now.geometry(e);
        if(now.model!=model||now.shared!=shared||now.layer!=layer||now.flags!=flags)return false;
        if(used<2)return true;
        now.shaders(e);
        return now.vertex==vertex&&now.pixel==pixel;
    }
};
struct Order {
    static constexpr unsigned Limit=16384;
    struct Decision {unsigned short left,rightAndResult;};
    Prefix keys[Limit];
    Decision tail[Limit*2];
    unsigned short permutation[Limit];
    unsigned length=0,used=0,hits=0;
    bool matches(Ptr base,const unsigned* indices,unsigned count,Ptr scene)const{
        if(length!=count)return false;
        for(unsigned n=0;n<count;++n)
            if(!keys[n].matches(element(base,indices[n])))return false;
        const auto compare=reinterpret_cast<Compare>(Opaque);
        for(unsigned i=0;i<used;++i){
            const auto d=tail[i];
            const bool result=compare(indices[d.left],indices[d.rightAndResult&0x7fff],scene)>0;
            if(result!=bool(d.rightAndResult&0x8000))return false;
        }
        return true;
    }
    bool greater(unsigned i,unsigned j,Ptr base,const unsigned* indices,Ptr scene){
        auto& a=keys[i];auto& b=keys[j];
        const unsigned l=indices[i],r=indices[j];
        if(a.type==0){
            if(!a.used)a.geometry(element(base,l));
            if(!b.used)b.geometry(element(base,r));
            if(a.layer!=b.layer)return a.layer>b.layer;
            if((a.flags&b.flags)&1){
                if(a.used<2)a.shaders(element(base,l));
                if(b.used<2)b.shaders(element(base,r));
                if(a.vertex!=b.vertex)return a.vertex>b.vertex;
                if(a.pixel!=b.pixel)return a.pixel>b.pixel;
            }
            if(a.shared!=b.shared)return a.shared>b.shared;
            if((a.flags^b.flags)&4)return (a.flags&4)!=0;
            if(a.model!=b.model)return a.model>b.model;
        }
        const bool result=reinterpret_cast<Compare>(Opaque)(l,r,scene)>0;
        if(used<Limit*2)tail[used++]={static_cast<unsigned short>(i),static_cast<unsigned short>(j|(result?0x8000:0))};
        else length=0;
        return result;
    }
};
inline Order order;

struct Node {unsigned index,key;};
inline Node nodes[Capacity];
inline std::atomic_flag busy=ATOMIC_FLAG_INIT;

template<class Greater>
inline void heapSort(Node* nodes,unsigned count,Greater greater){
    if(count<2)return;
    // Same sift decisions as M2HeapSort. Right wins strictly, ties keep the
    // left child, and an equal child never displaces the parent. This matters
    // even for particles with the same blend mode and identical textures.
    const auto sift=[&](unsigned pos,unsigned end,Node value){
        for(unsigned child=2*pos+1;child<end;child=2*pos+1){
            if(child+1<end)child+=unsigned(greater(nodes[child+1],nodes[child]));
            if(!greater(nodes[child],value))break;
            nodes[pos]=nodes[child];
            pos=child;
        }
        nodes[pos]=value;
    };
    for(unsigned p=count/2;p;--p)sift(p-1,count,nodes[p-1]);
    for(unsigned end=count-1;end;--end){
        const Node next=nodes[end];
        nodes[end]=nodes[0];
        sift(0,end,next);
    }
}

// SortAdditiveParticleElements writes increasing group numbers. Equal groups
// are contiguous. Only their particle entries use the material comparator.
// Cache the exact prefix once per entry, never a texture or emitter across
// calls. The busy flag excludes the other list dispatches.
inline bool materialKeys=false;
static_assert(Order::Limit<=0xffffu);
inline unsigned textures[Order::Limit];
inline bool additiveOrder(const unsigned* indices,unsigned count,Ptr scene){
    if(count>Order::Limit||count<2)return false;
    const auto base=ptr(scene,0x3c);
    const auto size=word(scene,0x38);
    if(!base||size<count||size>0x7fffffffu/68)return false;
    // Keep ordinals in the upper half so the original group number can
    // use all 32 bits. No sorting at all for a list of singleton groups.
    constexpr unsigned NonParticle=0x8000u;
    unsigned groups=0,last=0;
    for(unsigned n=0;n<count;++n){
        if(indices[n]>=size)return false;
        const auto key=word(element(base,indices[n]),0x40);
        if(n&&key<last)return false;
        if(!n||key!=last)++groups;
        nodes[n]={n,groups<<16};
        last=key;
    }
    if(groups==count){
        for(unsigned n=0;n<count;++n)nodes[n].index=indices[n];
        return true;
    }
    for(unsigned begin=0,end;begin<count;begin=end){
        end=begin+1;
        while(end<count&&nodes[end].key==nodes[begin].key)++end;
        if(end==begin+1)continue;
        for(unsigned n=begin;n<end;++n){
            const auto e=element(base,indices[n]);
            const unsigned type=word(e,0);
            if(type>4)return false;
            if(type!=4){nodes[n].key|=NonParticle;continue;}
            const auto emitter=ptr(e,0x18);
            if(!emitter)return false;
            const auto blend=word(emitter,0xd0);
            if(blend>=4096)return false;
            // The client compares signed blend, then ParticleFlagsToM2Flags.
            // That helper inverts bits 0..2 and places them at 0,1,4 with
            // the same constant bit set on both sides. Compress in that order.
            nodes[n].key|=(blend<<3)|(~word(emitter,0xd4)&7u);
            textures[n]=word(emitter,0x128);
        }
    }
    heapSort(nodes,count,[&](Node a,Node b){
        if(a.key!=b.key)return a.key>b.key;
        if(a.key&NonParticle)
            return reinterpret_cast<Compare>(Additive)(indices[a.index],indices[b.index],scene)>0;
        // The native helper subtracts modulo 2^32 then arithmetic-shifts
        // by two. Unsigned address ordering would lose wrap and low-bit ties.
        const unsigned delta=textures[a.index]-textures[b.index];
        return delta>=4&&delta<0x80000000u;
    });
    for(unsigned n=0;n<count;++n)nodes[n].index=indices[nodes[n].index];
    return true;
}

template<uintptr_t Pass>
inline bool sort(unsigned* indices,unsigned count,Ptr scene,Node* nodes=NorthlightM2Sort::nodes){
    const auto base=ptr(scene,0x3c);
    const auto size=word(scene,0x38);
    if(!base||size<count||size>0x7fffffffu/68)return false;
    if constexpr(Pass==Opaque){
        if(count>Order::Limit)return false;
        for(unsigned n=0;n<count;++n)if(indices[n]>=size)return false;
        if(order.matches(base,indices,count,scene)){
            for(unsigned n=0;n<count;++n)nodes[n].index=indices[order.permutation[n]];
            ++order.hits;
            return true;
        }
        order.length=count;
        order.used=0;
    }
    for(unsigned n=0;n<count;++n){
        const unsigned i=indices[n];
        if(i>=size)return false;
        const auto e=element(base,i);
        unsigned key;
        if constexpr(Pass==Transparent){
            // Descending binary32, including subnormals even with SSE DAZ.
            // Both zeros compare equal. Unordered inputs stay on native x87.
            unsigned bits=word(e,0x10);
            if((bits&0x7fffffffu)>0x7f800000u)return false;
            if(!(bits<<1))bits=0;
            key=bits^((bits>>31)?0u:0x7fffffffu);
        }else if constexpr(Pass==Additive)key=word(e,0x40);
        else key=word(e,0)^0x80000000u;
        if constexpr(Pass==Opaque){
            order.keys[n].type=key^0x80000000u;
            order.keys[n].used=0;
        }
        nodes[n]={Pass==Opaque?n:i,key};
    }
    const auto compare=reinterpret_cast<Compare>(Pass);
    const auto greater=[&](Node a,Node b){
        if(a.key!=b.key)return a.key>b.key;
        if constexpr(Pass==Opaque)return order.greater(a.index,b.index,base,indices,scene);
        else return compare(a.index,b.index,scene)>0;
    };
    heapSort(nodes,count,greater);
    if constexpr(Pass==Opaque){
        for(unsigned n=0;n<count;++n){
            const auto pos=nodes[n].index;
            order.permutation[n]=static_cast<unsigned short>(pos);
            nodes[n].index=indices[pos];
        }
    }
    return true;
}

struct Audit {
    unsigned calls=0,mismatches=0;
    unsigned long long elements=0;
    LONGLONG fast=0,native=0;
};
inline Audit audits[3];
inline bool audit=false,failed=false;
inline LONGLONG ticks(){LARGE_INTEGER t;QueryPerformanceCounter(&t);return t.QuadPart;}

__attribute__((force_align_arg_pointer)) inline void __cdecl dispatch(Compare compare,unsigned* indices,unsigned count,Ptr scene){
    const auto native=reinterpret_cast<Heap>(Native);
    const auto pass=reinterpret_cast<uintptr_t>(compare);
    if(count<64||count>Capacity||!scene||!indices||busy.test_and_set(std::memory_order_acquire))
        return native(compare,indices,count,scene);
    const auto start=audit?ticks():0;
    const bool sorted=!failed&&(pass==Opaque?sort<Opaque>(indices,count,scene):
        pass==Transparent?sort<Transparent>(indices,count,scene):
        pass==Additive&&((materialKeys&&additiveOrder(indices,count,scene))||
                          sort<Additive>(indices,count,scene)));
    if(!sorted){
        busy.clear(std::memory_order_release);
        return native(compare,indices,count,scene);
    }
    if(!audit){
        for(unsigned i=0;i<count;++i)indices[i]=nodes[i].index;
    }else{
        const auto split=ticks();
        native(compare,indices,count,scene);
        const auto end=ticks();
        auto& a=audits[pass==Opaque?0:pass==Transparent?1:2];
        a.fast+=split-start;a.native+=end-split;a.elements+=count;++a.calls;
        for(unsigned i=0;i<count;++i)if(indices[i]!=nodes[i].index){failed=true;++a.mismatches;break;}
        if(report&&(failed||a.calls==1||!(a.calls%100))){
            char line[256];LARGE_INTEGER hz;QueryPerformanceFrequency(&hz);
            const double us=1.e6/hz.QuadPart/a.calls;
            std::snprintf(line,sizeof line,"M2 sort pass=%s calls=%u elements=%llu fastUs=%.2f nativeUs=%.2f mismatches=%u reused=%u tail=%u",
                pass==Opaque?"opaque":pass==Transparent?"transparent":"additive",a.calls,a.elements,a.fast*us,a.native*us,a.mismatches,order.hits,order.used);
            report(line);
        }
    }
    busy.clear(std::memory_order_release);
}

// The hashed caller supplies three consecutive lists and does not read
// the sorted indices until all three return. Compute into separate buffers,
// then commit in the same order as the client. Only the opaque sort touches
// the persistent heap proof. Transparent comparisons only read scene data.
struct List {
    unsigned* indices;
    unsigned count;
    bool eligible()const{return indices&&count>=512&&count<=Capacity;}
    bool overlaps(List other)const{
        auto a=uintptr_t(indices),b=uintptr_t(other.indices);
        return (a<=b?b-a<count*4:a-b<other.count*4);
    }
};
inline Node opaqueNodes[Order::Limit];
struct OpaqueJob {
    List list;
    Ptr scene;
    NorthlightM2Workers::Precision precision;
    bool sorted=false;
    static void CALLBACK worker(PTP_CALLBACK_INSTANCE,void* arg,PTP_WORK){
        auto& job=*static_cast<OpaqueJob*>(arg);
        NorthlightM2Workers::ScopedPrecision fp(job.precision);
        job.sorted=sort<Opaque>(job.list.indices,job.list.count,job.scene,opaqueNodes);
    }
};
inline unsigned pairs=0;
inline bool pair(List opaque,List trans,Ptr scene){
    if(!NorthlightM2Workers::lanes||!opaque.eligible()||opaque.count>Order::Limit||
       !trans.eligible()||opaque.overlaps(trans)||busy.test_and_set(std::memory_order_acquire))return false;
    bool sorted=false;
    if(!failed){
        OpaqueJob job{opaque,scene,{}};
        if(auto work=CreateThreadpoolWork(OpaqueJob::worker,&job,nullptr)){
            SubmitThreadpoolWork(work);
            sorted=sort<Transparent>(trans.indices,trans.count,scene);
            WaitForThreadpoolWorkCallbacks(work,FALSE);
            CloseThreadpoolWork(work);
            sorted=sorted&&job.sorted;
            if(sorted){
                ++pairs;
                auto finish=[&](List list,Node* out,uintptr_t pass){
                    if(!audit){
                        for(unsigned i=0;i<list.count;++i)list.indices[i]=out[i].index;
                    }else{
                        reinterpret_cast<Heap>(Native)(reinterpret_cast<Compare>(pass),list.indices,list.count,scene);
                        auto& a=audits[pass==Opaque?0:1];
                        ++a.calls;a.elements+=list.count;
                        for(unsigned i=0;i<list.count;++i)if(list.indices[i]!=out[i].index){failed=true;++a.mismatches;break;}
                    }
                };
                finish(opaque,opaqueNodes,Opaque);
                finish(trans,nodes,Transparent);
                if(audit&&report&&(failed||pairs==1||pairs%100==0)){
                    char line[256];
                    std::snprintf(line,sizeof line,"M2 sort pairs=%u opaque=%llu transparent=%llu mismatches=%u",
                        pairs,audits[0].elements,audits[1].elements,audits[0].mismatches+audits[1].mismatches);
                    report(line);
                }
            }
        }
    }
    busy.clear(std::memory_order_release);
    return sorted;
}

__attribute__((force_align_arg_pointer)) inline void __cdecl drawLists(Compare cmp,unsigned* indices,unsigned count,Ptr scene){
    const List a{field<unsigned*>(scene,0x6c),word(scene,0x68)};
    const List b{field<unsigned*>(scene,0x7c),word(scene,0x78)};
    const List opaque{indices,count};
    const auto transparent=reinterpret_cast<Compare>(Transparent);
    if(pair(opaque,a,scene)){
        dispatch(transparent,b.indices,b.count,scene);
    }else if(!a.count&&pair(opaque,b,scene)){
        // The middle list is empty.
    }else{
        dispatch(cmp,indices,count,scene);
        dispatch(transparent,a.indices,a.count,scene);
        dispatch(transparent,b.indices,b.count,scene);
    }
}
// The two following call sites still push their arguments. The caller
// releases all 48 bytes at once, so leave the stack untouched here.
inline void __cdecl completed(Compare,unsigned*,unsigned,Ptr){}

inline bool verifiedMaterials(){
    using namespace NorthlightBlpMipGuard;
    unsigned char flags[0x23],texture[0xe];
    return read(0x81ca80,flags,sizeof flags)&&digest(flags,sizeof flags,"3cca0941739f086ac249cf83b2a02a5996ecca6ee90b637a6b0a9f98fdee97ab")&&
           read(0x47bf20,texture,sizeof texture)&&digest(texture,sizeof texture,"c30cca79a76662cca9d1d6897c4d9f6897e8a1cfc9bb8cdf7064679d58188ae6");
}

inline const char* install(HMODULE image=GetModuleHandleW(nullptr),NorthlightBlpMipGuard::MemoryOps ops={},
                           bool requestMaterialKeys=false){
    using namespace NorthlightBlpMipGuard;
    if(reinterpret_cast<uintptr_t>(image)!=0x400000)return "unsupported-image-base";
    const auto* mode=std::getenv("NORTHLIGHT_M2_SORT");
    if(mode&&!std::strcmp(mode,"0"))return "disabled";
    unsigned char heap[0x153],comparators[0x6f3],draw[0x39],additive[0x12c];
    if(!read(Native,heap,sizeof heap)||!digest(heap,sizeof heap,"e7e2830090f5131632785f1ab975ab947eb8d4206be513ce59cc61dc34f269ff")||
       !read(0x81ead0,comparators,sizeof comparators)||!digest(comparators,sizeof comparators,"525851015871bb6b24c71c500b90ee124520cf02d9480da81dd494c9c066c1f9")||
       !read(0x822fcf,draw,sizeof draw)||!read(0x81f9e0,additive,sizeof additive))return "sort-layout-mismatch";
    struct Call {uintptr_t site;unsigned char* saved;unsigned before=0,after=0;};
    Call calls[]={{0x822fdd,draw+0xe},{0x822ff0,draw+0x21},{0x823003,draw+0x34},{0x81fae7,additive+0x107}};
    unsigned active=0;
    for(auto& c:calls){
        c.before=unsigned(Native-c.site-5);
        const Heap target=c.site==0x822fdd?&drawLists:c.site==0x81fae7?&dispatch:&completed;
        c.after=unsigned(reinterpret_cast<uintptr_t>(target)-c.site-5);
        if(word(c.saved,1)==c.after){++active;std::memcpy(c.saved+1,&c.before,4);}
    }
    if(!digest(draw,sizeof draw,"2d060311883f5d13ef41d430c9165877a12351de9464dcc56931b84f37da78b1")||
       !digest(additive,sizeof additive,"61263d93b42ffd09e4d21edaf57cbda89c3a69e2eeea481e2eaf53fa8382945c"))return "sort-caller-mismatch";
    if(active)return active==4?"already-active":"sort-caller-mismatch";
    HMODULE owner=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&nodes),&owner))return "module-pin-failed";
    audit=mode&&!std::strcmp(mode,"audit");
    materialKeys=(audit||requestMaterialKeys)&&verifiedMaterials();
    PausedThreads threads;
    if(const auto* error=threads.pause(0x81f9e0,0x823008-0x81f9e0))return error;
    if(std::memcmp(draw,reinterpret_cast<Ptr>(0x822fcf),sizeof draw)||
       std::memcmp(additive,reinterpret_cast<Ptr>(0x81f9e0),sizeof additive))return "sort-changed-concurrently";
    // The three draw calls span two pages. Preserve protections on
    // all three pages independently, including on publication failure.
    struct Page {uintptr_t address;DWORD old;};
    Page pages[]={{0x81f000,0},{0x822000,0},{0x823000,0}};
    auto restore=[&]{
        bool ok=true;
        for(auto& p:pages)if(p.old){
            DWORD ignored;
            if(ops.protect(reinterpret_cast<void*>(p.address),4096,p.old,&ignored))p.old=0;
            else ok=false;
        }
        return ok;
    };
    auto writable=[&]{
        for(auto& p:pages)if(!p.old&&!ops.protect(reinterpret_cast<void*>(p.address),4096,PAGE_EXECUTE_READWRITE,&p.old))return false;
        return true;
    };
    if(!writable())return restore()?"code-protection-failed":"rollback-protection-failed";
    auto publish=[&](bool enable){
        for(const auto& c:calls)std::memcpy(reinterpret_cast<void*>(c.site+1),enable?&c.after:&c.before,4);
        return ops.flush(GetCurrentProcess(),reinterpret_cast<Ptr>(0x81fae7),0x823008-0x81fae7)!=FALSE;
    };
    if(publish(true)&&restore())return "active";
    if(!writable()){restore();return "rollback-protection-failed";}
    const bool flushed=publish(false);
    return !restore()?"rollback-protection-failed":!flushed?"rollback-cache-failed":"sort-publication-failed";
}
} // namespace NorthlightM2Sort
#endif
