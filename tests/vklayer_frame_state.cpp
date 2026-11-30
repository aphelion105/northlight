// The layer's frame state (src/vklayer/frame_state.h) over the backend-neutral x64 readers
// (src/world/world_context_x64_image.h), against synthetic client code and a fake client memory.
// Built and run by tests/test_vklayer_frame_state.py.
#include "frame_state.h"
#include <cstdio>
#include <map>
#include <string>
#include <vector>

static int failures=0;
#define CHECK(cond) do{if(!(cond)){std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);++failures;}}while(0)
static bool close(float a,float b,float e=1e-4f){return std::fabs(a-b)<=e;}

using namespace NorthlightX64World;

// The Vulkan Gx device's destructor as the client has it: mov rbx,rcx; lea rax,[rip+vtable]; mov [rcx],rax;
// call ...; mov rdi,[rbx+0x5cf8].
static std::string vulkanDestructor(int32_t displacement){
    std::string code("\x48\x8b\xd9\x48\x8d\x05",6);
    code.append(reinterpret_cast<const char*>(&displacement),4);
    code+=std::string("\x48\x89\x01\xe8\x11\x22\x33\x44",8);
    code+=std::string("\x48\x8b\xbb\xf8\x5c\x00\x00",7);
    return code;
}

static void testVulkanDevice(){
    const uintptr_t text=0x1000;
    const ImageRange readOnly{0xb00000,0x100000};
    std::string code(64,'\xcc');
    const size_t at=code.size();
    const uintptr_t vtable=0xbaf388;
    code+=vulkanDestructor(int32_t(vtable-(text+at+3+7)));
    code+=std::string(32,'\xcc');
    CHECK(resolveVulkanDevice(code,text,readOnly)==vtable);
    // Outside .rdata, missing, or found twice: no device.
    CHECK(resolveVulkanDevice(code,text,ImageRange{0x400000,0x1000})==0);
    CHECK(resolveVulkanDevice(std::string(256,'\xcc'),text,readOnly)==0);
    std::string twice=code+code;
    CHECK(resolveVulkanDevice(twice,text,readOnly)==0);
    // Another class's destructor (another member offset after the call) is not taken for it.
    std::string other=code;other[at+20]='\x28';
    CHECK(resolveVulkanDevice(other,text,readOnly)==0);
}

// A fake client: a few objects at fixed addresses.
struct Memory {
    std::map<uintptr_t,std::vector<unsigned char>> regions;
    template<class T> void put(uintptr_t address,const T& value){
        auto& r=regions[address];r.resize(sizeof value);std::memcpy(r.data(),&value,sizeof value);
    }
    void bytes(uintptr_t address,const void* data,size_t size){
        auto& r=regions[address];r.assign(static_cast<const unsigned char*>(data),static_cast<const unsigned char*>(data)+size);
    }
    bool read(uintptr_t address,void* out,size_t size)const{
        for(const auto& [start,data]:regions)
            if(address>=start&&address-start<=data.size()&&size<=data.size()-(address-start)){
                std::memcpy(out,data.data()+(address-start),size);return true;
            }
        return false;
    }
};

constexpr uintptr_t Base=0x140000000,Frame=0x20000000,Cam=0x21000000,Device=0x22000000;
constexpr uintptr_t VulkanVtable=Base+0xbaf388;

static WorldImage image(){
    WorldImage w;w.base=Base;
    w.layout.worldFrame=0x1000;w.layout.mapName=0x2000;w.layout.mapLoaded=0x3000;w.layout.gxDevice=0x4000;w.layout.sky=0x5000;
    w.layout.worldFrameVtable=0xa00000;w.layout.cameraVtable=0xa10000;w.layout.d3dVtable=0xb243e8;
    return w;
}

// Camera at (100, 200, 30) looking along +x, side +y, up +z; the view stack holds the rotation the client
// submits (side column negated).
static Memory client(uintptr_t deviceVtable,uint64_t transform=0){
    const auto w=image();
    Memory m;
    m.put(Base+w.layout.mapLoaded,uint32_t(1));
    m.put(Base+w.layout.worldFrame,uint64_t(Frame));
    m.put(Frame,uint64_t(Base+w.layout.worldFrameVtable));
    m.put(Frame+CameraField,uint64_t(Cam));
    m.put(Cam,uint64_t(Base+w.layout.cameraVtable));
    const float pose[12]={100,200,30, 1,0,0, 0,1,0, 0,0,1};
    m.put(Cam+CameraPose,pose);
    m.put(Cam+CameraTransform,transform);
    char map[64]="Azeroth";
    m.put(Base+w.layout.mapName,map);
    m.put(Base+w.layout.gxDevice,uint64_t(Device));
    m.put(Device,deviceVtable);
    m.put(Device+ViewSlot,uint32_t(1));
    float stack[4][16]={};
    const float view[16]={0,0,1,0, -1,0,0,0, 0,1,0,0, 0,0,0,1};   // rows: x -> z forward, y -> -x, z -> y up
    std::memcpy(stack[1],view,sizeof view);
    m.put(Device+ViewStack,stack);
    unsigned char sky[SkySize]={};
    const float day=.5f,skyCamera[3]={100,200,30},direction[3]={0,0,-1};
    const uint32_t direct=0x00ff8040,ambient=0x00204060;
    std::memcpy(sky+4,&day,4);std::memcpy(sky+0x18,skyCamera,12);std::memcpy(sky+SkyDirection,direction,12);
    std::memcpy(sky+SkyDirect,&direct,4);std::memcpy(sky+SkyAmbient,&ambient,4);
    m.bytes(Base+w.layout.sky,sky,sizeof sky);
    return m;
}

static void testFrameState(){
    NorthlightWorldCamera::sideColumnSign()=0;
    {   // The Vulkan device's view stack: the view, the camera and the sky.
        const Memory m=client(VulkanVtable);
        auto get=[&](uintptr_t a,void* o,size_t n){return m.read(a,o,n);};
        nlvk::FrameState s;
        CHECK(nlvk::readWorldWith(get,image(),VulkanVtable,s)==nlvk::WorldRead::Ok);
        CHECK(s.camera&&s.source==nlvk::FrameState::Source::Stack);
        CHECK(!std::strcmp(s.map,"Azeroth"));
        CHECK(close(s.position[0],100)&&close(s.position[1],200)&&close(s.position[2],30));
        // A world point 10 ahead and 2 above the camera is at view (0, 2, 10).
        const float p[3]={110,200,32};
        float v[3];
        for(int i=0;i<3;++i)v[i]=p[0]*s.view[i]+p[1]*s.view[4+i]+p[2]*s.view[8+i]+s.view[12+i];
        CHECK(close(v[0],0)&&close(v[1],2)&&close(v[2],10));
        // And back: p_world = v * inverseView.
        for(int i=0;i<3;++i)CHECK(close(v[0]*s.inverseView[i]+v[1]*s.inverseView[4+i]+v[2]*s.inverseView[8+i]+s.inverseView[12+i],p[i]));
        CHECK(s.sky&&close(s.lightDirection[2],1)&&close(s.dayFraction,.5f));
        CHECK(close(s.direct[0],1)&&close(s.direct[1],128/255.f)&&close(s.direct[2],64/255.f));
        CHECK(close(s.ambient[0],32/255.f)&&close(s.ambient[1],64/255.f)&&close(s.ambient[2],96/255.f));
        // The grid's rows: the camera rows of src/core/effect_registers.h (the inverse view in c3..c6) and c7.
        float c[nlvk::GridRows][4];
        nlvk::gridRows(s,nlvk::Projection{1.f,1.5f,.2f,2500.f},.94f,1920,1080,4.f,c);
        CHECK(c[33][0]==1920&&c[33][1]==1080&&close(c[6][0],100)&&close(c[6][1],200)&&close(c[6][2],30));
        CHECK(close(c[5][0],1)&&close(c[5][1],0)&&close(c[5][2],0));   // view z (forward) is world +x
        CHECK(c[0][2]==.2f&&c[0][3]==2500.f&&c[1][0]==1.f&&c[1][1]==1.5f&&c[1][3]==0.f);
        CHECK(close(c[2][0],1/.94f)&&c[7][0]==4.f&&c[7][1]==1.f);
    }
    {   // A D3D device (or any other) on top: the view comes from the camera basis, the same matrix.
        const Memory m=client(Base+image().layout.d3dVtable);
        auto get=[&](uintptr_t a,void* o,size_t n){return m.read(a,o,n);};
        nlvk::FrameState s;
        CHECK(nlvk::readWorldWith(get,image(),VulkanVtable,s)==nlvk::WorldRead::Ok);
        CHECK(s.source==nlvk::FrameState::Source::Basis);
        CHECK(close(s.view[4],-1)&&close(s.view[2],1)&&close(s.view[9],1));
        // Without a side sign learned from the stack the basis cannot be used.
        NorthlightWorldCamera::sideColumnSign()=0;
        NorthlightWorldCamera::Reject why=NorthlightWorldCamera::Reject::None;
        CHECK(nlvk::readWorldWith(get,image(),VulkanVtable,s,&why)==nlvk::WorldRead::View);
        CHECK(!s.camera&&why==NorthlightWorldCamera::Reject::Basis);
    }
    {   // Refusals.
        const Memory m=client(VulkanVtable,0x1234);
        auto get=[&](uintptr_t a,void* o,size_t n){return m.read(a,o,n);};
        nlvk::FrameState s;
        CHECK(nlvk::readWorldWith(get,image(),VulkanVtable,s)==nlvk::WorldRead::AttachedCamera);
        CHECK(nlvk::readWorldWith(get,image(),0,s)==nlvk::WorldRead::NoVulkanDevice);
        CHECK(nlvk::readWorldWith(get,WorldImage{},VulkanVtable,s)==nlvk::WorldRead::NoClient);
        Memory loading=client(VulkanVtable);
        loading.put(Base+image().layout.mapLoaded,uint32_t(0));
        auto getLoading=[&](uintptr_t a,void* o,size_t n){return loading.read(a,o,n);};
        CHECK(nlvk::readWorldWith(getLoading,image(),VulkanVtable,s)==nlvk::WorldRead::Scene&&!s.camera);
    }
    // This test exe is not the client: the live read refuses it.
    nlvk::FrameState live;
    CHECK(nlvk::readWorld(live)==nlvk::WorldRead::NoClient);
}

int main(){
    testVulkanDevice();
    testFrameState();
    if(failures){std::printf("%d check(s) failed\n",failures);return 1;}
    std::printf("vklayer frame state: all checks passed\n");
    return 0;
}
