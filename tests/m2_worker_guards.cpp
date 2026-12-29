#define NOMINMAX
#include <windows.h>
#include <d3d9.h>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include "native_m2_workers.h"
#include "native_model_group.h"

namespace W=NorthlightM2Workers;
namespace G=NorthlightModelGroup;
namespace P=NorthlightM2Palette;
static_assert(sizeof(void*)==4);

template<class T> void put(unsigned char* base,unsigned offset,T value){
    std::memcpy(base+offset,&value,sizeof value);
}

static bool collect(unsigned roots,bool foreignChild=false,bool foreignRoot=false){
    std::array<unsigned char,0x88> scene{},foreign{};
    std::vector<std::array<unsigned char,0x4c>> models(roots+1);
    put(scene.data(),0x28,models.front().data());
    for(unsigned i=0;i<roots;++i){
        put(models[i].data(),0x28,foreignRoot&&i+1==roots?foreign.data():scene.data());
        put(models[i].data(),0x44,models[i+1].data());
    }
    // The attachment is last so a conflicting scene must reject an otherwise full list.
    put(models.back().data(),0x28,foreignChild?foreign.data():scene.data());
    put(models.back().data(),0x48,models.front().data());
    W::Queue queue;
    if(!queue.collect(scene.data()))return false;
    assert(queue.count==roots&&queue.view==scene.data()+0x84);
    for(unsigned i=0;i<roots;++i)assert(queue.models[i]==models[i].data());
    return true;
}

static bool palette(unsigned short before,unsigned short after,bool inPlace=false){
    std::array<unsigned char,0xa0> renderer{},model{},data{};
    std::array<unsigned char,16> previous{},current{};
    constexpr unsigned short combo=3;
    std::array<unsigned short,combo+75> selection{};
    std::array<float,75*16> pose{};
    for(unsigned i=0;i<75;++i)selection[combo+i]=static_cast<unsigned short>(74-i);
    for(unsigned i=0;i<pose.size();++i)pose[i]=float(i+1);
    put(model.data(),0x98,pose.data());
    put(data.data(),0x7c,selection.data());
    put(renderer.data(),0x48,data.data());
    put(renderer.data(),0x60,model.data());
    put(renderer.data(),0x64,model.data());
    put(renderer.data(),0x90,previous.data());
    put(renderer.data(),0x94,previous.data());
    put(previous.data(),12,before);put(previous.data(),14,combo);

    // The native leader packs its own count. Compare the follower with a fresh pack.
    std::array<unsigned char,256*16> bank{},reference{};
    P::pack(renderer.data(),bank.data());
    G::Packet p{};
    p.renderer=reinterpret_cast<G::Address>(renderer.data());
    p.model=reinterpret_cast<G::Address>(model.data());
    p.bones=before;p.combo=combo;
    G::state.previous=p;
    auto* section=inPlace?previous.data():current.data();
    put(section,12,after);put(section,14,combo);
    put(renderer.data(),0x90,section);
    P::pack(renderer.data(),reference.data());
    p.bones=after;
    const bool upload=G::upload(p);
    if(upload)P::gather(reinterpret_cast<P::Ptr>(pose.data()),reinterpret_cast<P::Ptr>(selection.data()+combo),
                        after,bank.data()+31*16);
    const bool equal=!std::memcmp(bank.data()+31*16,reference.data()+31*16,after*48);
    std::printf("M2 palette before=%u after=%u inPlace=%d upload=%d current=%d\n",unsigned(before),unsigned(after),inPlace,upload,equal);
    ++p.combo;assert(G::upload(p));--p.combo;
    ++G::state.previous.combo;
    const bool changedSelection=G::upload(p);
    --G::state.previous.combo;
    put(renderer.data(),0x94,W::Ptr{});assert(G::upload(p));
    G::state.previous={};
    return equal&&upload==(after>before)&&changedSelection;
}

int main(){
    assert(!collect(127)&&collect(128)&&collect(129));
    assert(collect(8192)&&!collect(8193));
    assert(!collect(128,false,true));
    const bool foreignChild=collect(128,true);
    std::printf("M2 foreign attachment accepted=%d\n",foreignChild);
    bool ok=!foreignChild;
    ok&=palette(1,2);
    ok&=palette(1,2,true);
    ok&=palette(74,75);
    ok&=palette(75,74);
    ok&=palette(2,2);
    return ok?0:1;
}
