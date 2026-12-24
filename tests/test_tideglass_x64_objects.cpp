#include "tideglass_x64_objects.h"
#include <cassert>
#include <memory>

using namespace NorthlightTideglassX64;

// A client image, thread block and object manager with the fields the reader follows.
struct Client {
    static constexpr uintptr_t TlsIndex=0x100,ShipVtable=0x200,ListHead=0x300;
    static constexpr unsigned Slot=5,Link=0x18,Transports=20;
    static constexpr unsigned char ScaleGetter[10]={0x48,0x8b,0x41,0x10,0xf3,0x0f,0x10,0x40,0x10,0xc3};
    struct List {uintptr_t linkOffset,previous,next;};
    struct Object {
        alignas(16) std::byte bytes[0x1100]={};
        alignas(16) std::byte part[0x80]={};
        alignas(16) std::byte fields[0x40]={};
    };
    alignas(16) std::byte image[0x1000]={};
    alignas(16) std::byte thread[0x100]={};
    alignas(16) std::byte manager[0x1100]={};
    uintptr_t slots[8]={},block[8]={};
    uintptr_t vtable[17]={};
    List lists[4]={};
    Object objects[Transports];
    WaterLayout layout;

    template<class T> static void put(std::byte* at,const T& value){std::memcpy(at,&value,sizeof value);}
    template<class T> static uintptr_t address(const T* at){return reinterpret_cast<uintptr_t>(at);}
    uintptr_t base()const{return address(image);}

    void place(unsigned i,float x,std::uint32_t display=7087){
        auto& object=objects[i];
        const float pose[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, x,0,3,1};
        put(object.bytes+0x2f0,pose);
        put(object.fields,std::uint64_t(0x1fc0000000000000)+i);
        put(object.fields+0x10,2.f);
        put(object.fields+0x20,display);
    }
    Client(){
        layout.objects=true;layout.shipVtable=ShipVtable;layout.tlsIndex=TlsIndex;layout.managerSlot=16;
        put(image+TlsIndex,Slot);
        put(thread+0x58,address(slots));
        slots[Slot]=address(block);
        block[2]=address(manager);
        put(manager+0x30,address(lists));
        put(manager+0x40,std::int32_t(3));
        vtable[15]=address(ScaleGetter);
        for(auto& list:lists)list={Link,0,1};
        for(unsigned i=0;i<Transports;++i){
            auto& object=objects[i];
            put(object.bytes,address(vtable));
            put(object.bytes+0x10,address(object.fields));
            put(object.bytes+0x2e0,address(object.part));
            put(object.part,base()+ShipVtable);
            put(object.part+8,address(object.bytes));
            auto& list=lists[i%4];
            put(object.bytes+Link+8,list.next);
            list.next=address(object.bytes);
            place(i,100.f*float(i+1));
        }
    }
};

int main(){
    auto client=std::make_unique<Client>();
    KnownTransports known;
    unsigned cameras=0;
    const auto read=[&]{
        Inputs inputs;
        readKnown(client->base(),client->layout,Client::address(client->thread),known,[&](float (&eye)[2]){++cameras;eye[0]=eye[1]=0;return true;},inputs);
        return inputs;
    };
    auto inputs=read();
    assert(known.walked&&known.scanned==Client::Transports&&known.count==16&&inputs.shipCount==16&&inputs.knownTransports==16);
    for(unsigned i=0;i<16;++i){
        const auto& ship=inputs.ships[i];
        // Nearest first. The matrix already holds the scale, which must not count twice.
        assert(ship.known&&ship.guid==0x1fc0000000000000+i&&ship.display==7087&&ship.transform[0]==1&&ship.position[0]==100.f*float(i+1));
    }

    // Between walks each frame still reads the current pose.
    client->place(0,40);
    inputs=read();
    assert(cameras==1&&inputs.ships[0].transform[12]==40);

    // An object that is no longer a transport is dropped at once.
    Client::put(client->objects[1].part,uintptr_t(0));
    inputs=read();
    assert(inputs.shipCount==15&&inputs.ships[1].guid==0x1fc0000000000002);

    // A thread without the client's object manager has no transports.
    client->block[2]=0;known={};
    inputs=read();
    assert(!known.walked&&inputs.shipCount==0);
    std::byte empty[0x100]={};
    assert(!objectManager(client->base(),client->layout,Client::address(empty))&&!objectManager(client->base(),client->layout,0));
}
