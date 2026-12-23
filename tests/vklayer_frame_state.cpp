// The layer's frame state (src/vklayer/frame_state.h) over the backend-neutral x64 readers
// (src/world/world_context_x64_image.h), against synthetic client code and a fake client memory.
// Built and run by tests/test_vklayer_frame_state.py.
#include "frame_state.h"
#include "../src/world/stock_precipitation_x64.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

static int failures=0;
#define CHECK(cond) do{if(!(cond)){std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);++failures;}}while(0)
static bool close(float a,float b,float e=1e-4f){return std::fabs(a-b)<=e;}

using namespace NorthlightX64World;
// The stock client's entry in the shipped catalog: its frame, precipitation and sky values are checked against fake memory and the real image.
static const NorthlightClientBuilds::Build& stockBuild(){
    static const auto build=[]{
        NorthlightClientBuilds::Build listed;
        std::ifstream in(std::filesystem::path(__FILE__).parent_path()/".."/"src"/"vklayer"/"northlight-client-builds.json",std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
        if(!NorthlightClientBuilds::findBuild(text,"8fa38d3f5d3e16cce813ae234205a534b9a6c5839cad713c6b6ebe0dcbdc9311",listed)||
           listed.frame.proofs.empty()||listed.precipitation.proofs.empty()||listed.sky.proofs.empty()){
            std::printf("FAIL the stock build is not fully listed in northlight-client-builds.json\n");
            std::exit(1);
        }
        return listed;
    }();
    return build;
}

// Check the same resolver used at startup on a client mapped as a read-only
// resource. Its imports and entry point are never executed.
static bool checkClient(const char* path,bool verifyWeather=false,bool verifyFrame=false){
    HMODULE module=LoadLibraryExA(path,nullptr,LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if(!module){std::printf("Cannot map client image (%lu)\n",GetLastError());return false;}
    const auto mapped=reinterpret_cast<uintptr_t>(module)&~uintptr_t(3);
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(mapped);
    const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS64*>(mapped+dos->e_lfanew);
    const uintptr_t base=nt->OptionalHeader.ImageBase;
    const ImageRange image{base,nt->OptionalHeader.SizeOfImage};
    const auto get=[&](uintptr_t a,void* out,size_t n){
        return image.contains(a,n)&&read(mapped+(a-base),out,n);
    };
    const auto found=inspectImage(base,get);
    uintptr_t mapName=0;
    const auto section=[&](ImageRange r){return std::string_view(reinterpret_cast<const char*>(mapped+r.rva),r.size);};
    const auto anchor=mapFromFormat(section(found.text),found.text.rva,found.data,section(found.readOnly),found.readOnly.rva,mapName);
    const auto& layout=found.world.layout;
    std::printf("Screen weather slot: %zx\n",size_t(layout.weather));
    if(verifyWeather)CHECK(layout.weather==stockBuild().precipitation.weatherSlot);
    const auto names=section(found.data);
    const auto declares=[&](const char* type){return names.find(type)!=names.npos;};
    const bool devices=bool(layout.d3dVtable)==declares(".?AVCGxDeviceD3d@@")&&
        bool(layout.d3dExVtable)==declares(".?AVCGxDeviceD3d9Ex@@")&&
        bool(layout.vulkanVtable)==declares(".?AVCGxDeviceVulkan@@")&&
        bool(layout.d3d11Vtable)==declares(".?AVCGxDeviceD3d11@@");
    bool weatherVerified=!verifyWeather;
    if(verifyWeather&&found.world.base&&found.vulkanDeviceVtable){
        const auto weather=verifyStockPrecipitation(get,base,found.text,found.data,found.readOnly,layout,stockBuild());
        weatherVerified=weather.frame.base==base;
        if(weatherVerified){
            const auto corrupt=[&](uintptr_t a,void* out,size_t n){
                if(!get(a,out,n))return false;
                if(a==base+stockBuild().precipitation.proofs[0].rva)static_cast<unsigned char*>(out)[0]^=1;
                return true;
            };
            CHECK(!verifyStockPrecipitation(corrupt,base,found.text,found.data,found.readOnly,layout,stockBuild()).frame.base);
            CHECK(!verifyStockRendererFrame(get,base,found.text,{found.data.rva,1},stockBuild().frame).base);
            CHECK(verifyStockSkyClouds(get,base,found.text,found.data,layout,stockBuild().sky));
            const auto corruptCloud=[&](uintptr_t a,void* out,size_t n){
                if(!get(a,out,n))return false;
                if(a==base+stockBuild().sky.proofs[0].rva)static_cast<unsigned char*>(out)[0]^=1;
                return true;
            };
            CHECK(!verifyStockSkyClouds(corruptCloud,base,found.text,found.data,layout,stockBuild().sky));
            std::printf("Stock precipitation: verified weather, update clock, native renderer open and serial proofs\n");
            std::printf("Stock sky clouds: verified three authored bands and density in the stock executable\n");
        }
    }
    if(verifyFrame){
        // The spell fog consumer needs this proof: without it no translucent draw folds fog.
        const auto frame=verifyStockRendererFrame(get,base,found.text,found.data,stockBuild().frame);
        CHECK(frame.base==base);
        if(frame.base){
            const auto corrupt=[&](uintptr_t a,void* out,size_t n){
                if(!get(a,out,n))return false;
                if(a==base+stockBuild().frame.proofs[0].rva)static_cast<unsigned char*>(out)[0]^=1;
                return true;
            };
            CHECK(!verifyStockRendererFrame(corrupt,base,found.text,found.data,stockBuild().frame).base);
            std::printf("Stock renderer frame: verified open flag and serial proofs\n");
        }
    }
    FreeLibrary(module);
    std::printf("World image %s: map=%zx loaded=%zx frame=%zx camera field=%zx pose=%zx attachment=%zx view slot=%zx stack=%zx D3D=%zx D3D9Ex=%zx Vulkan=%zx sky=%zx\n",
        path,size_t(layout.mapName),size_t(layout.mapLoaded),size_t(layout.worldFrame),size_t(layout.cameraField),size_t(layout.cameraPose),size_t(layout.cameraTransform),
        size_t(layout.viewSlot),size_t(layout.viewStack),size_t(layout.d3dVtable),size_t(layout.d3dExVtable),
        size_t(layout.vulkanVtable),size_t(layout.sky));
    return weatherVerified&&found.world.base&&anchor<found.text.size&&mapName==layout.mapName&&layout.mapLoaded&&devices&&
        (layout.d3dVtable||layout.d3dExVtable||layout.vulkanVtable||layout.d3d11Vtable)&&layout.sky;
}

static void testOffsets(){
    constexpr uintptr_t text=0x1000;
    const ImageRange data{0x8000,0x1000};
    std::string code;
    auto append=[&](const auto& bytes){auto at=code.size();code.append(bytes,sizeof(bytes)-1);return at;};
    auto set=[&](size_t at,uint32_t word){std::memcpy(code.data()+at,&word,sizeof word);};
    auto global=[&](size_t at,unsigned disp,unsigned len,uintptr_t target){set(at+disp,uint32_t(target-(text+at+len)));};
    const auto map=append("\x4c\x8d\x3d????\x41\xb8\xff\xff\xff\x7f\x49\x8b\xcf\x48\x8b\xd3\xe8????");
    const auto loaded=append("\xc7\x05????\x01\x00\x00\x00\x89\x2d????\xc7\x05????\x01\x00\x00\x00");
    global(map,3,7,0x8020);global(loaded,2,10,0x8080);
    global(loaded+10,2,6,0x8084);global(loaded+16,2,10,0x8090);
    const auto pose=append("\x48\x8b\x05????\x48\x8b\x80????\xf2\x0f\x10\x40\x20\xf2\x0f\x11\x01\x8b\x40\x28\x89\x41\x08\xc3");
    global(pose,3,7,0x8000);set(pose+10,0x6280);
    for(unsigned n=1;n<=3;++n){
        const auto axis=append("\x48\x83\xb9????\x00\x48\x8b\xda\xf3\x0f\x10\x41?\xf3\x0f\x10\x49?\xf3\x0f\x10\x51?\xf3\x0f\x11\x44\x24\x20");
        set(axis+3,0xc8);
        for(unsigned i=0;i<3;++i)code[axis+15+5*i]=char(0x20+12*n+4*i);
    }
    const auto view=append("\x48\x8b\x15????\x8b\x82????\x48\x81\xc2????\x48\xc1\xe0\x06\x48\x03\xd0\xe9????");
    global(view,3,7,0x8010);set(view+9,0x1000);set(view+16,0x1020);
    Layout result{};
    CHECK(resolveLayout(code,text,data,result));
    CHECK(result.cameraField==0x6280&&result.cameraPose==0x20&&result.cameraTransform==0xc8);
    CHECK(result.viewSlot==0x1000&&result.viewStack==0x1020&&result.gxDevice==0x8010&&!result.sky);
    CHECK(!result.weather);
    const auto size=code.size();
    code+=code.substr(pose,30);global(size,3,7,0x8090);
    CHECK(!resolveLayout(code,text,data,result));
    code.resize(size);
    CHECK(!resolveLayout(code.substr(0,view+8),text,data,result));
    set(pose+10,0xfffffff8);
    CHECK(!resolveLayout(code,text,data,result));
    // Recompiled getters: r10/r11 hold the frame and camera, xmm3 carries XY
    // and r9d carries Z. The basis loads are reordered across register saves.
    // The map name is only identified by its use in the WDT path formatter.
    code.clear();
    const auto name=append("\x4c\x8d\x25????\x90\x90\x90\x4c\x89\x64\x24\x20");
    const auto format=append("\x4c\x8d\x05????\xe8????");
    constexpr char wdt[]="%s\\%s.wdt";
    const std::string ro(wdt,sizeof wdt);
    global(name,3,7,0x8020);global(format,3,7,0x6000);
    const auto active=append("\xc7\x05????\x01\x00\x00\x00\x44\x89\x3d????\xc7\x05????\x01\x00\x00\x00");
    global(active,2,10,0x8080);
    global(active+10,3,7,0x8084);global(active+17,2,10,0x8090);
    const auto changed=append("\x4c\x8b\x15????\x4d\x8b\x9a????\xf2\x41\x0f\x10\x9b????\xf2\x0f\x11\x19\x45\x8b\x8b????\x44\x89\x49\x08\xc3");
    global(changed,3,7,0x8000);set(changed+10,0x7200);set(changed+19,0x140);set(changed+30,0x148);
    for(unsigned n=1;n<=3;++n){
        const auto axis=append("\x48\x83\xb9????\x00\x90\xf3\x0f\x10\xa1????\x0f\x29\x64\x24\x70\xf3\x0f\x10\x99????\xf3\x0f\x10\xa9????");
        set(axis+3,0x1d0);
        set(axis+13,0x140+n*12+4);set(axis+26,0x140+n*12);set(axis+34,0x140+n*12+8);
    }
    const auto matrix=append("\x4c\x8b\x15????\x45\x8b\x8a????\x4d\x8d\x9a????\x49\xc1\xe1\x06\x4d\x03\xd9\x49\x3b\xcb\x74\x08");
    global(matrix,3,7,0x8010);set(matrix+10,0x1210);set(matrix+17,0x1280);
    CHECK(resolveLayout(code,text,data,result,ro,0x6000));
    CHECK(result.mapName==0x8020&&result.cameraField==0x7200&&result.cameraPose==0x140&&result.cameraTransform==0x1d0);
    CHECK(result.gxDevice==0x8010&&result.viewSlot==0x1210&&result.viewStack==0x1280);
    CHECK(result.mapLoaded==0x8080);
    global(active+10,3,7,0x8094);
    CHECK(!resolveLayout(code,text,data,result,ro,0x6000));
    global(active+10,3,7,0x8084);
    const auto duplicate=append("\xc7\x05????\x01\0\0\0\xc7\x05????\0\0\0\0\xc7\x05????\x01\0\0\0");
    global(duplicate,2,10,0x8090);global(duplicate+10,2,10,0x8094);global(duplicate+20,2,10,0x8098);
    CHECK(!mapLoadedFlag(std::string_view(code).substr(active),text+active,data));
    code.resize(duplicate);
    // The inline initializer may be longer than the old 256-byte search.
    // A matching write in the following function must never qualify.
    std::string inlined=code;
    inlined.insert(active,512,char(0x90));
    std::string_view load(inlined.data()+format,inlined.size()-format);
    const auto flagEnd=active+512+27-format;
    CHECK(!mapLoadedFlag(load.substr(0,flagEnd-1),text+format,data));
    // Relative operands move with their instructions in this synthetic image.
    CHECK(mapLoadedFlag(load.substr(0,flagEnd),text+format,data)==0x8280);
    // Independent sky direction, colour and getter witnesses without a sky loop.
    const auto direction=append("\xf3\x0f\x11\x35????\x0f\x28\x74\x24\x70\xf3\x44\x0f\x11\x0d????\x45\x0f\x28\x4b\xc0\xf3\x0f\x11\x3d????");
    const auto colors=append("\x8b\x15????\xf3\x41\x0f\x59\xf8\x8b\x08\x89\x0d????\x48\x8d\x4c\x24\x20");
    const auto getter=append("\x48\x8d\x05????\xc3");
    constexpr uintptr_t sky=0x8400;
    global(direction,4,8,sky+SkyDirection);global(direction+13,5,9,sky+SkyDirection+4);
    global(direction+27,4,8,sky+SkyDirection+8);
    global(colors,2,6,sky+SkyDirect);global(colors+13,2,6,sky+SkyAmbient);global(getter,3,7,sky);
    CHECK(resolveLayout(code,text,data,result,ro,0x6000)&&result.sky==sky);
    global(getter,3,7,sky+4);
    CHECK(resolveLayout(code,text,data,result,ro,0x6000)&&!result.sky);
    global(getter,3,7,sky);global(colors+13,2,6,sky+SkyAmbient+4);
    CHECK(resolveLayout(code,text,data,result,ro,0x6000)&&!result.sky);
    const char gpCopy[]="\x48\x8b\x92\x20\x01\x00\x00\x48\x89\x11\x44\x8b\x42\x28\x44\x89\x41\x08\xc3";
    const char vectorCopy[]="\x48\x8b\x92\x20\x01\x00\x00\xf3\x0f\x7e\x5a\x20\x66\x0f\xd6\x19\x44\x8b\x42\x28\x44\x89\x41\x08\xc3";
    const char integerCopy[]="\x48\x8b\x92\x20\x01\x00\x00\x48\x8b\x42\x20\x48\x89\x01\x44\x8b\x42\x28\x44\x89\x41\x08\xc3";
    int32_t field=0,position=0;
    CHECK(positionGetter({{integerCopy,sizeof integerCopy-1},0},2,field,position)&&field==0x120&&position==0x20);
    CHECK(positionGetter({{vectorCopy,sizeof vectorCopy-1},0},2,field,position)&&field==0x120&&position==0x20);
    CHECK(!positionGetter({{gpCopy,sizeof gpCopy-1},0},2,field,position)); // missing XY load
    CHECK(!resolveLayout(code,text,data,result,"unrelated",0x6000));
    code[matrix+27]=char(0xd8); // wrong index register in the final addition
    CHECK(!resolveLayout(code,text,data,result,ro,0x6000));
}

static void testTypes(){
    constexpr uintptr_t base=0x140000000,roRva=0x1000,dataRva=0x3000;
    const ImageRange text{0x8000,0x100};
    std::string ro(256,0),names(64,0);
    const uint32_t locator[]={1,0,0,dataRva,roRva+32,roRva};
    std::memcpy(ro.data(),locator,sizeof locator);
    const uint64_t table[]={base+roRva,base+text.rva};
    std::memcpy(ro.data()+96,table,sizeof table);
    std::memcpy(names.data()+16,".?AVCGxDeviceVulkan@@",sizeof(".?AVCGxDeviceVulkan@@"));
    auto identify=[&]{Layout layout{};resolveTypes(ro,roRva,names,dataRva,base,text,layout);return layout.vulkanVtable;};
    CHECK(identify()==roRva+104);
    std::memcpy(ro.data()+128,table,sizeof table);
    CHECK(identify()==0); // Multiple primary vtables.
    ro.resize(128);
    ro[4]=8;
    CHECK(identify()==0); // Secondary base subobject.
    ro[4]=0;names[16]='!';
    CHECK(identify()==0);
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
    w.layout.cameraField=0x6280;w.layout.cameraPose=0x20;w.layout.cameraTransform=0xc8;
    w.layout.viewSlot=0x1000;w.layout.viewStack=0x1020;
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
    m.put(Frame+w.layout.cameraField,uint64_t(Cam));
    m.put(Cam,uint64_t(Base+w.layout.cameraVtable));
    const float pose[12]={100,200,30, 1,0,0, 0,1,0, 0,0,1};
    m.put(Cam+w.layout.cameraPose,pose);
    m.put(Cam+w.layout.cameraTransform,transform);
    char map[64]="Azeroth";
    m.put(Base+w.layout.mapName,map);
    m.put(Base+w.layout.gxDevice,uint64_t(Device));
    m.put(Device,deviceVtable);
    m.put(Device+w.layout.viewSlot,uint32_t(1));
    float stack[4][16]={};
    const float view[16]={0,0,1,0, -1,0,0,0, 0,1,0,0, 0,0,0,1};   // rows: x -> z forward, y -> -x, z -> y up
    std::memcpy(stack[1],view,sizeof view);
    m.put(Device+w.layout.viewStack,stack);
    unsigned char sky[SkyVisible+sizeof(uint32_t)]={};
    const float day=.5f,skyCamera[3]={100,200,30},direction[3]={0,0,-1};
    const float ground[3]={101,200,20},weather=.25f;
    const uint32_t showSky=1;
    const uint32_t direct=0x00ff8040,ambient=0x00204060;
    std::memcpy(sky+4,&day,4);std::memcpy(sky+0x18,skyCamera,12);std::memcpy(sky+SkyDirection,direction,12);
    std::memcpy(sky+SkyDirect,&direct,4);std::memcpy(sky+SkyAmbient,&ambient,4);
    std::memcpy(sky+SkyLightReference,ground,sizeof ground);
    std::memcpy(sky+SkyWeatherIntensity,&weather,sizeof weather);
    std::memcpy(sky+SkyVisible,&showSky,sizeof showSky);
    m.bytes(Base+w.layout.sky,sky,sizeof sky);
    return m;
}

static void testStockPrecipitation(){
    using NorthlightWeather::Kind;
    constexpr uintptr_t base=0x140000000, weatherObject=0x7260123400, worldObject=0x4260123400;
    const StockPrecipitationSource source{{base,stockBuild().frame.open,stockBuild().frame.serial},base+0x1000,base+0x1008,base+0x2000,
        stockBuild().precipitation.weatherSlot,stockBuild().precipitation.updateTick};
    Memory memory;
    memory.put(source.mapLoaded,uint32_t(1));
    memory.put(source.worldFrame,uint64_t(worldObject));
    memory.put(worldObject,uint64_t(source.worldFrameType));
    memory.put(base+stockBuild().precipitation.weatherSlot,uint64_t(weatherObject));
    memory.put(base+stockBuild().frame.open,uint8_t(1));
    memory.put(base+stockBuild().frame.serial,uint64_t(581));
    memory.put(base+stockBuild().precipitation.updateTick,uint32_t(900));
    const auto get=[&](uintptr_t a,void* out,size_t n){return memory.read(a,out,n);};
    const auto weather=[&](float intensity,uint64_t rain=0,uint64_t snow=0,uint64_t sand=0){
        const uint64_t emitters[]={rain,snow,sand};
        memory.put(weatherObject+StockRainPointer,emitters);
        memory.put(weatherObject+StockStormIntensity,intensity);
    };
    // D3D9, D3D11 and screen weather are independent of Vulkan recording.
    WorldImage image{base,{}};
    CHECK(!readWorldWeather(get,image).valid);
    image.layout.weather=stockBuild().precipitation.weatherSlot;
    image.layout.weatherIntensity=StockStormIntensity;
    image.layout.weatherEmitters=StockRainPointer;
    memory.put(base+stockBuild().frame.open,uint8_t(0));
    for(unsigned type=0;type<=3;++type){
        weather(.85f,type==1?0x6260001000:0,type==2?0x6260002000:0,type==3?0x6260003000:0);
        const auto sample=readWorldWeather(get,image);
        CHECK(sample.valid&&sample.kind==Kind(type)&&close(sample.intensity,type?.8f:0.f));
        NorthlightWeather::Tracker tracker;
        for(int i=0;i<60;++i)tracker.frame({Kind::None,0,0,true,sample.kind,sample.intensity},.1f);
        CHECK(tracker.state().kind==Kind(type)&&tracker.state().blend==(type?1.f:0.f));
    }
    memory.put(base+stockBuild().frame.open,uint8_t(1));
    StockPrecipitationSample early,current;
    weather(0);
    CHECK(readStockPrecipitation(get,source,early)&&early.kind==Kind::None&&early.intensity==0);
    weather(.85f,0x6260001000);
    CHECK(readStockPrecipitation(get,source,early)&&early.kind==Kind::Rain&&close(early.intensity,.8f));
    CHECK(readStockPrecipitation(get,source,current)&&admitStockPrecipitation(early,current,581));
    CHECK(!admitStockPrecipitation(early,current,580)&&!admitStockPrecipitation(early,current,582));
    memory.put(base+stockBuild().precipitation.updateTick,uint32_t(901));
    CHECK(readStockPrecipitation(get,source,current)&&!admitStockPrecipitation(early,current,581));
    memory.put(base+stockBuild().precipitation.updateTick,uint32_t(900));
    weather(.55f,0,0x6260002000);
    CHECK(readStockPrecipitation(get,source,current)&&current.kind==Kind::Snow&&close(current.intensity,.4f));
    CHECK(!admitStockPrecipitation(early,current,581));
    weather(.20f,0x6260001000);
    CHECK(readStockPrecipitation(get,source,current)&&current.kind==Kind::Rain&&current.intensity==0);
    weather(.925f,0,0,0x6260003000);
    CHECK(readStockPrecipitation(get,source,current)&&current.kind==Kind::Sand&&close(current.intensity,.9f));
    weather(.55f,0x6260001000,0x6260002000);
    CHECK(!readStockPrecipitation(get,source,current));
    weather(.55f,0,1);
    CHECK(!readStockPrecipitation(get,source,current));
    weather(2.f,0x6260001000);
    CHECK(!readStockPrecipitation(get,source,current));
    weather(.85f,0x6260001000);
    memory.put(base+stockBuild().frame.open,uint8_t(0));
    CHECK(probeStockPrecipitation(get,source,current)==StockPrecipitationStatus::Frame);
    memory.put(base+stockBuild().frame.open,uint8_t(1));
    memory.put(source.mapLoaded,uint32_t(0));
    CHECK(!readStockPrecipitation(get,source,current));
    memory.put(source.mapLoaded,uint32_t(1));
    memory.put(worldObject,uint64_t(source.worldFrameType+8));
    CHECK(!readStockPrecipitation(get,source,current));
    memory.put(worldObject,uint64_t(source.worldFrameType));

    const auto rejectChanged=[&](uintptr_t at,unsigned ordinal,StockPrecipitationStatus expected){
        unsigned reads=0;
        const auto moving=[&](uintptr_t a,void* out,size_t n){
            if(!get(a,out,n))return false;
            if(a==at&&++reads==ordinal)static_cast<unsigned char*>(out)[0]^=1;
            return true;
        };
        CHECK(probeStockPrecipitation(moving,source,current)==expected);
    };
    rejectChanged(base+stockBuild().frame.serial,2,StockPrecipitationStatus::Frame);
    rejectChanged(base+stockBuild().frame.serial,3,StockPrecipitationStatus::Frame);
    rejectChanged(base+stockBuild().frame.open,4,StockPrecipitationStatus::Frame);
    rejectChanged(base+stockBuild().precipitation.updateTick,2,StockPrecipitationStatus::TickChanged);
    rejectChanged(base+stockBuild().precipitation.weatherSlot,2,StockPrecipitationStatus::Weather);
    rejectChanged(source.worldFrame,2,StockPrecipitationStatus::World);
    rejectChanged(weatherObject+StockRainPointer,2,StockPrecipitationStatus::Weather);
    rejectChanged(weatherObject+StockStormIntensity,2,StockPrecipitationStatus::Weather);
    CHECK(readStockPrecipitation(get,source,current)&&admitStockPrecipitation(early,current,581));
    std::printf("Stock precipitation: synthetic rain, snow, dry and stale-frame checks passed\n");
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
        CHECK(s.outdoorFog&&close(s.fogGround,20)&&close(s.storm,.25f));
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

// The sky block read can fail for a few passes (a torn read, or the block's own camera copy lagging) while the camera and map read
// fine; that used to clear every effect gated on the outdoor sky. The last good sky is held for a bounded number of passes.
static void testSkyHold(){
    NorthlightWorldCamera::sideColumnSign()=0;
    const Memory good=client(VulkanVtable);
    Memory bad=client(VulkanVtable);
    {   // The sky block's camera copy far from the camera: decodeSkyLighting refuses it.
        auto& block=bad.regions[Base+image().layout.sky];
        const float away[3]={5000,200,30};
        std::memcpy(block.data()+0x18,away,sizeof away);
    }
    const auto read=[&](const Memory& m,nlvk::FrameState& s){
        auto get=[&](uintptr_t a,void* o,size_t n){return m.read(a,o,n);};
        return nlvk::readWorldWith(get,image(),VulkanVtable,s)==nlvk::WorldRead::Ok;
    };
    nlvk::SkyHold hold;
    nlvk::FrameState s;
    CHECK(read(good,s)&&s.sky&&s.outdoorFog&&!hold.use(s,1));
    nlvk::FrameState held;
    CHECK(read(bad,held)&&held.camera&&!held.sky&&!held.outdoorFog);
    CHECK(hold.use(held,2));
    CHECK(held.sky&&held.outdoorFog&&close(held.lightDirection[2],1)&&close(held.dayFraction,.5f)&&close(held.fogGround,20)&&close(held.storm,.25f));
    CHECK(close(held.direct[0],1)&&close(held.ambient[2],96/255.f));
    nlvk::FrameState last;
    CHECK(read(bad,last)&&hold.use(last,1+nlvk::SkyHold::HoldFrames)&&last.sky);          // the last pass of the hold
    nlvk::FrameState late;
    CHECK(read(bad,late)&&!hold.use(late,2+nlvk::SkyHold::HoldFrames)&&!late.sky&&!late.outdoorFog);
    CHECK(read(good,s)&&!hold.use(s,5000)&&s.sky);                                          // a good read restarts the hold
    nlvk::FrameState restarted;
    CHECK(read(bad,restarted)&&hold.use(restarted,5001)&&restarted.sky);
    nlvk::FrameState moved;                                                                  // the camera left the held sky's place
    CHECK(read(bad,moved));moved.position[0]+=100;
    CHECK(!hold.use(moved,5002)&&!moved.sky);
    CHECK(read(good,s)&&!hold.use(s,5003));
    nlvk::FrameState otherMap;                                                               // another map: its sky is not this one's
    CHECK(read(bad,otherMap));std::strcpy(otherMap.map,"Kalimdor");
    CHECK(!hold.use(otherMap,5004)&&!otherMap.sky);
    CHECK(read(good,s)&&!hold.use(s,5005));
    nlvk::FrameState none;                                                                   // no camera (loading): the hold ends
    CHECK(!hold.use(none,5006));
    nlvk::FrameState after;
    CHECK(read(bad,after)&&!hold.use(after,5007)&&!after.sky);
}

static void testStockCloudInputs(){
    using NorthlightWeather::Kind;
    using namespace NorthlightCloudAppearance;
    unsigned char sky[SkyVisible+sizeof(uint32_t)]{};
    const uint32_t lit=0x00ff8040,shade=0x00204060,sun=0x00102030;
    const float density=.55f;
    std::memcpy(sky+StockCloudBandLit,&lit,sizeof lit);
    std::memcpy(sky+StockCloudBandShade,&shade,sizeof shade);
    std::memcpy(sky+StockCloudBandSun,&sun,sizeof sun);
    std::memcpy(sky+StockCloudDensity,&density,sizeof density);
    const auto decoded=decodeStockSkyCloudBands(sky,sizeof sky);
    CHECK(decoded.valid&&close(decoded.density,density));
    CHECK(close(decoded.lit[0],1.f)&&close(decoded.lit[1],128.f/255.f)&&close(decoded.lit[2],64.f/255.f));
    CHECK(close(decoded.shade[0],32.f/255.f)&&close(decoded.sun[2],48.f/255.f));
    CHECK(!decodeStockSkyCloudBands(sky,StockCloudDensity).valid);
    const uint32_t notFinite=0x7fc00000;
    std::memcpy(sky+StockCloudDensity,&notFinite,sizeof notFinite);
    CHECK(!decodeStockSkyCloudBands(sky,sizeof sky).valid);

    CHECK(close(weatherCover(Kind::None,1),0)&&close(weatherCover(Kind::Rain,.8f),1));
    CHECK(close(weatherCover(Kind::Snow,.8f),.9f)&&close(weatherCover(Kind::Sand,.8f),.3f));
    CHECK(close(coverage(.55f,0,0),.5625f)&&close(coverage(.55f,.5f,0),.8125f));
    StockCloudCover history;
    StockPrecipitationSample sample{1,1000,1,1,Kind::Rain,.85f,.8f};
    const char kalimdor[64]="Kalimdor",northrend[64]="Northrend";
    CHECK(close(history.update(sample,kalimdor),0));
    for(unsigned i=0;i<40;++i){
        ++sample.frameSerial;sample.updateTick+=1000;
        history.update(sample,kalimdor);
    }
    CHECK(close(history.gathered,1.f-std::exp(-1.f)));
    CHECK(close(history.update(sample,kalimdor),1.f-std::exp(-1.f)));
    ++sample.frameSerial;sample.updateTick+=1000;sample.kind=Kind::None;
    CHECK(close(history.update(sample,kalimdor),(1.f-std::exp(-1.f))*std::exp(-.025f)));
    CHECK(close(history.update(sample,northrend),0));
    ++sample.frameSerial;sample.updateTick+=1000;sample.kind=Kind::Rain;
    CHECK(history.update(sample,northrend)>0);
    sample.frameSerial+=2;
    CHECK(close(history.update(sample,northrend),0));
    std::printf("Stock sky clouds: authored channels, native weather coverage, frame gaps and world changes passed\n");
}

static void testWorldRenderCamera(){
    using namespace NorthlightWorldCamera;
    float pose[12]={100,200,30, 1,0,0, 0,1,0, 0,0,1};
    float origin[3]={100,200,30};
    float view[16]={0,0,1,0, -1,0,0,0, 0,1,0,0, 200,-30,-100,1};
    const float uiView[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const float logical[16]={1.1f,0,0,0, 0,1.9f,0,0, 0,0,1.0003f,1, 0,0,-.40006f,0};
    float native[16]={1.1f,0,0,0, 0,1.9f,0,0, 0,0,1.00015f,1, 0,0,-.20003f,0};
    Camera camera;
    CHECK(!decode(pose,uiView,1.f,camera));
    CHECK(decodeWorldRender(pose,origin,view,logical,native,camera));
    CHECK(!std::memcmp(camera.view,view,sizeof view)&&close(camera.inverseView[12],100));
    origin[0]+=1;
    CHECK(!decodeWorldRender(pose,origin,view,logical,native,camera));
    origin[0]-=1;
    view[12]+=1;
    CHECK(!decodeWorldRender(pose,origin,view,logical,native,camera));
    view[12]-=1;
    native[14]-=.05f;
    CHECK(!decodeWorldRender(pose,origin,view,logical,native,camera));
    CHECK(!std::memcmp(camera.view,view,sizeof view));
}

// While the camera pitches, the read during recording is a frame ahead of the depth; the draw rows pick the read they match.
static void testDrawCamera(){
    using namespace nlvk;
    const Projection p{1.104f,1.9626f,.2f,2478.f};
    const auto camera=[&](float pitch,float x){
        FrameState s;s.camera=true;s.source=FrameState::Source::Basis;s.projectionLive=true;s.projection=p;
        const float c=std::cos(pitch),sn=std::sin(pitch);
        // Columns side, up, forward: side = +x, forward = (0, c, -sn), up = (0, sn, c).
        const float view[16]={1,0,0,0, 0,sn,c,0, 0,c,-sn,0, -x,0,0,1};
        std::memcpy(s.view,view,sizeof view);
        for(unsigned i=0;i<3;++i)for(unsigned k=0;k<3;++k)s.inverseView[4*i+k]=view[4*k+i];
        s.inverseView[12]=x;s.inverseView[15]=1;s.position[0]=x;s.position[1]=10;s.position[2]=20;
        return s;
    };
    const auto rowsOf=[&](const FrameState& s,float (&rows)[2][4]){
        for(unsigned r=0;r<2;++r){const float* v=s.view+4*r;rows[r][0]=v[0]*p.px;rows[r][1]=v[1]*p.py;rows[r][2]=v[2]*1.0001f;rows[r][3]=v[2];}
    };
    DrawCameraHold hold;
    FrameState a=camera(-.30f,5),b=camera(-.32f,6),c=camera(-.34f,7);
    float rows[2][4];
    rowsOf(a,rows);
    FrameState s=a;
    CHECK(hold.use(s,&rows)==0&&!std::memcmp(s.view,a.view,sizeof a.view));
    s=b;   // the read is a frame ahead: the rows still hold a's view
    CHECK(hold.use(s,&rows)==1);
    CHECK(!std::memcmp(s.view,a.view,sizeof a.view)&&!std::memcmp(s.inverseView,a.inverseView,sizeof a.inverseView));
    CHECK(close(s.position[0],5)&&s.source==FrameState::Source::Basis);
    // A fallback projection from another draw must not be paired with this draw's camera.
    rowsOf(b,rows);
    s=b;s.projection.px*=.8f;s.projection.py*=.8f;
    CHECK(hold.use(s,&rows,&p)==1);
    CHECK(close(s.position[0],6)&&close(s.projection.px,p.px)&&close(s.projection.py,p.py));

    rowsOf(c,rows);
    s=c;   // the previous raw read is b, not the a used for it
    CHECK(hold.use(s,&rows)==0&&close(s.position[0],7));
    rowsOf(camera(-.5f,9),rows);
    s=c;   // no read matches: the previous read, also c
    CHECK(hold.use(s,&rows)==DrawCameraHold::Unmatched&&close(s.position[0],7));
    s=b;   // no draw read: the previous read, and it is no mismatch
    CHECK(hold.use(s,nullptr)==DrawCameraHold::NoDraw&&close(s.position[0],7));
    s=a;s.camera=false;   // no camera read: nothing to pick, and it is not remembered
    CHECK(hold.use(s,&rows)==DrawCameraHold::NoDraw);
    s=c;rowsOf(b,rows);
    CHECK(hold.use(s,&rows)==1&&close(s.position[0],6));
    // Two frames ahead (the reads were c, b, then c): older than the previous read, a mismatch.
    s=c;
    CHECK(hold.use(s,&rows)==DrawCameraHold::Unmatched&&close(s.position[0],7));
    // A draw outside the world camera (a UI model) holds identity rows: no camera to compare.
    const float identity[2][4]={{p.px,0,0,0},{0,p.py,0,0}};
    CHECK(!drawRowsHoldCamera(identity,p));
    CHECK(drawRowsHoldCamera(rows,p));
    // Rows that are no rotation (another register layout, terms in the thousands) are no camera either.
    const float other[2][4]={{.4865f*p.px,.4914f*p.py,1.f,-3726.38f},{-.6445f*p.px,.2019f*p.py,1.f,2673.89f}};
    CHECK(!drawRowsHoldCamera(other,p));
    s=c;
    CHECK(hold.use(s,&identity)==DrawCameraHold::NoDraw&&close(s.position[0],7));
    // Strafing turns nothing: both reads match the rows. The read is normally a frame ahead of the draws, so the
    // previous read's position is the one the depth was drawn from.
    DrawCameraHold strafe;
    FrameState before=camera(-.34f,7),after=camera(-.34f,8);
    rowsOf(before,rows);
    s=before;CHECK(strafe.use(s,&rows)==0);
    s=after;
    CHECK(strafe.use(s,&rows)==1&&close(s.position[0],7));
    // WMO and M2 shaders never read c0 and c1, so their rows can hold an older draw's camera for as long as no other
    // draw rewrites them. The read is still a frame ahead then.
    DrawCameraHold stale;
    float old[2][4];
    rowsOf(camera(.8f,1),old);
    s=a;CHECK(stale.use(s,&old)==DrawCameraHold::Unmatched&&close(s.position[0],5));   // no earlier read
    s=b;
    CHECK(stale.use(s,&old)==DrawCameraHold::Unmatched&&close(s.position[0],5));
    CHECK(!std::memcmp(s.view,a.view,sizeof a.view)&&!std::memcmp(s.inverseView,a.inverseView,sizeof a.inverseView));
    s=c;CHECK(stale.use(s,nullptr)==DrawCameraHold::NoDraw&&close(s.position[0],6));
    s=c;rowsOf(c,rows);
    CHECK(stale.use(s,&rows)==1);
    s=a;rowsOf(a,rows);   // a matching current read beats the fallback
    CHECK(stale.use(s,&rows)==0&&close(s.position[0],5));
    // A read from another map, or from before a failed read, is not the previous frame's camera.
    s=b;std::strcpy(s.map,"Kalimdor");
    CHECK(stale.use(s,&old)==DrawCameraHold::Unmatched&&close(s.position[0],6));
    s.camera=false;stale.use(s,nullptr);
    s=c;std::strcpy(s.map,"Kalimdor");
    CHECK(stale.use(s,&old)==DrawCameraHold::Unmatched&&close(s.position[0],7));
}

// A building's c31 to c33 hold its world x view matrix, and a placed building never moves. That tells which read drew the frame
// when c0 and c1 are stale.
static void testBuildingCamera(){
    using namespace nlvk;
    // An orbit around a point 15 yards ahead, far from the world origin.
    const auto camera=[](float yaw){
        FrameState s;s.camera=true;s.source=FrameState::Source::Basis;s.projectionLive=true;s.projection={1.104f,1.9626f,.2f,2478.f};
        std::strcpy(s.map,"Azeroth");
        const float c=std::cos(yaw),sn=std::sin(yaw);
        const float axes[3][3]={{sn,-c,0},{0,0,1},{c,sn,0}},at[3]={-8828.f-15.f*c,596.f-15.f*sn,96.5f};
        for(unsigned k=0;k<3;++k){
            float moved=0;
            for(unsigned i=0;i<3;++i){s.view[4*i+k]=s.inverseView[4*k+i]=axes[k][i];moved-=at[i]*axes[k][i];}
            s.view[12+k]=moved;s.inverseView[12+k]=s.position[k]=at[k];
        }
        s.view[15]=s.inverseView[15]=1;
        return s;
    };
    const auto building=[](const FrameState& s,float yaw,float x,float y,float z){
        const float c=std::cos(yaw),sn=std::sin(yaw);
        const double world[4][3]={{c,sn,0},{-sn,c,0},{0,0,1},{x,y,z}};
        BuildingRows out;
        for(unsigned axis=0;axis<3;++axis)for(unsigned column=0;column<4;++column){
            double value=0;
            for(unsigned i=0;i<3;++i)value+=(world[column][i]-(column==3?double(s.position[i]):0.))*s.view[4*i+axis];
            out.m[axis][column]=float(value);
        }
        return out;
    };
    const auto city=[&](const FrameState& s){return building(s,.7f,-8900.f,620.f,80.f);};
    const auto turn=[&](float step,bool learn){
        DrawCameraHold hold;
        FrameState s;
        FrameState still=camera(0);still.source=FrameState::Source::Stack;
        for(unsigned i=0;learn&&i<6;++i){const auto rows=city(still);s=still;hold.use(s,nullptr,nullptr,&rows,1);}
        // The read normally runs a frame ahead of the draws. Now and then it is level, or two frames ahead.
        const int ages[]={1,1,0,1,1,2,1,0,1,1};
        FrameState reads[13];
        for(unsigned i=0;i<13;++i)reads[i]=camera(step*float(i));
        for(unsigned i=0;i<3;++i){const auto rows=city(i?reads[i-1]:still);s=reads[i];hold.use(s,nullptr,nullptr,&rows,1);}
        unsigned right=0;
        for(unsigned i=0;i<10;++i){
            const auto& drawn=reads[i+3-ages[i]];
            const BuildingRows rows[2]={building(drawn,.1f*float(i),-8800.f,600.f+float(i),90.f),city(drawn)};   // a lift, then the city
            s=reads[i+3];
            const int age=hold.use(s,nullptr,nullptr,rows,2);
            if(!std::memcmp(s.view,drawn.view,sizeof s.view)&&!std::memcmp(s.position,drawn.position,sizeof s.position)&&age==(learn?ages[i]:DrawCameraHold::NoDraw))++right;
        }
        return right;
    };
    CHECK(turn(.0157f,true)==10);   // 180 degrees a second at 200 frames
    CHECK(turn(.0009f,true)==10);
    CHECK(turn(.0157f,false)==7);   // nothing learned while turning: the previous read
    // Stale c0 and c1 that happen to match one read lose to the building.
    DrawCameraHold hold;
    const auto a=camera(0),b=camera(.02f);
    FrameState s;
    for(unsigned i=0;i<6;++i){const auto rows=city(a);s=a;s.source=FrameState::Source::Stack;hold.use(s,nullptr,nullptr,&rows,1);}
    float stale[2][4];
    for(unsigned r=0;r<2;++r){const float* v=b.view+4*r;stale[r][0]=v[0]*b.projection.px;stale[r][1]=v[1]*b.projection.py;stale[r][2]=stale[r][3]=v[2];}
    const auto drawn=city(a);
    s=b;CHECK(hold.use(s,&stale,nullptr,&drawn,1)==1&&!std::memcmp(s.view,a.view,sizeof s.view));
    // Another map's buildings say nothing.
    s=b;std::strcpy(s.map,"Kalimdor");
    CHECK(hold.use(s,nullptr,nullptr,&drawn,1)==DrawCameraHold::NoDraw);
}

// The game recomputes the camera in steps, so a read can catch a pitch it never draws, for one frame or several in a row.
static void testUndrawnPitch(){
    using namespace nlvk;
    const auto camera=[](float pitch,FrameState::Source source){
        FrameState s;s.camera=true;s.source=source;s.projectionLive=true;s.projection={1.104f,1.9626f,.2f,2478.f};
        std::strcpy(s.map,"Azeroth");
        const float c=std::cos(pitch),sn=std::sin(pitch);
        const float axes[3][3]={{0,-1,0},{-sn,0,c},{c,0,sn}},at[3]={-8821.f,616.7f,95.f};
        for(unsigned k=0;k<3;++k){
            float moved=0;
            for(unsigned i=0;i<3;++i){s.view[4*i+k]=s.inverseView[4*k+i]=axes[k][i];moved-=at[i]*axes[k][i];}
            s.view[12+k]=moved;s.inverseView[12+k]=s.position[k]=at[k];
        }
        s.view[15]=s.inverseView[15]=1;
        return s;
    };
    const auto basis=FrameState::Source::Basis,stack=FrameState::Source::Stack;
    const FrameState drawn=camera(.787f,basis),undrawn=camera(.541f,basis),seen=camera(.787f,stack);
    const auto building=[](const FrameState& s,float height){
        const float world[4][3]={{1,0,0},{0,1,0},{0,0,1},{-8900.f,620.f,height}};
        BuildingRows out;
        for(unsigned axis=0;axis<3;++axis)for(unsigned column=0;column<4;++column){
            double value=0;
            for(unsigned i=0;i<3;++i)value+=(double(world[column][i])-(column==3?double(s.position[i]):0.))*s.view[4*i+axis];
            out.m[axis][column]=float(value);
        }
        return out;
    };
    const BuildingRows rows=building(drawn,80.f);
    DrawCameraHold hold;
    unsigned wrong=0;
    const auto read=[&](const FrameState& raw,unsigned count){
        for(unsigned i=0;i<count;++i){
            FrameState s=raw;hold.use(s,nullptr,nullptr,&rows,1);
            if(std::memcmp(s.view,drawn.view,sizeof s.view))++wrong;
        }
    };
    read(undrawn,6);
    read(drawn,3);read(seen,1);read(drawn,6);
    wrong=0;
    for(unsigned i=0;i<5;++i){read(undrawn,1);read(drawn,4);}
    CHECK(wrong==0);
    wrong=0;
    read(undrawn,8);read(drawn,4);
    CHECK(wrong==0);
    // While the camera turns no earlier read fits either. The building alone gives the camera back.
    wrong=0;
    for(unsigned i=1;i<=10;++i){
        const FrameState turned=camera(.787f+.01f*float(i),basis);
        const auto turnedRows=building(turned,80.f);
        FrameState s=camera(.541f+.01f*float(i),basis);
        hold.use(s,nullptr,nullptr,&turnedRows,1);
        float off=0,moved=0;
        for(unsigned k=0;k<12;++k)off=std::max({off,std::fabs(s.view[k]-turned.view[k]),std::fabs(s.inverseView[k]-turned.inverseView[k])});
        for(unsigned k=0;k<3;++k)moved=std::max({moved,std::fabs(s.position[k]-turned.position[k]),std::fabs(s.inverseView[12+k]-turned.position[k])});
        if(off>1e-4f||moved>.01f)++wrong;
    }
    CHECK(wrong==0);
    // A lift that starts to move changes its rows too. The reads already have the right view, so they stay.
    read(drawn,4);
    const auto lifted=building(drawn,80.3f);
    FrameState s=drawn;
    hold.use(s,nullptr,nullptr,&lifted,1);
    CHECK(!std::memcmp(s.view,drawn.view,sizeof s.view)&&!std::memcmp(s.position,drawn.position,sizeof s.position));
    // In a slow turn the drawn pitch falls just between two reads: too far off for a match, near enough to use the read.
    const auto between=[&](std::initializer_list<const FrameState*> reads,float height){
        unsigned bad=0;
        read(drawn,4);
        const auto slow=building(camera(.788f,basis),height);
        for(const auto* raw:reads){
            FrameState used=*raw;hold.use(used,nullptr,nullptr,&slow,1);
            if(std::fabs(used.inverseView[10]-drawn.inverseView[10])>.003f)++bad;
        }
        return bad;
    };
    CHECK(between({&drawn,&undrawn,&drawn,&drawn},80.f)==0);
    CHECK(between({&drawn,&undrawn,&undrawn,&drawn},80.f)==0);
    // An unknown building gives nothing back. The read that carries on from the last frame is the drawn one.
    CHECK(between({&drawn,&undrawn,&drawn,&drawn},120.f)==0);
}

// A build without frame, precipitation or sky values verifies nothing, whatever the memory holds.
static void testUnlistedSections(){
    const auto anything=[](uintptr_t,void* out,size_t n){std::memset(out,0,n);return true;};
    const ImageRange text{0x1000,0x1000},data{0x8000,0x1000},readOnly{0x6000,0x1000};
    CHECK(!verifyStockCode(anything,Base,text,NorthlightClientBuilds::Proofs{}));
    CHECK(!verifyStockRendererFrame(anything,Base,text,data,NorthlightClientBuilds::Frame{}).base);
    CHECK(!verifyStockSkyClouds(anything,Base,text,data,image().layout,NorthlightClientBuilds::Sky{}));
    CHECK(!verifyStockPrecipitation(anything,Base,text,data,readOnly,image().layout,NorthlightClientBuilds::Build{}).frame.base);
}
static void testProofPassCounts(){
    const auto readZero=[](uintptr_t,void* out,size_t n){std::memset(out,0,n);return true;};
    const ImageRange text{0x1000,0x1000};
    constexpr uint64_t zeroByteHash=UINT64_C(0xaf63bd4c8601b7df);
    const NorthlightClientBuilds::Proofs mixed{
        {0x1000,1,1}, {0x1001,1,zeroByteHash}, {0x2000,1,zeroByteHash}
    };
    CHECK(countStockCodeProofs(readZero,Base,text,mixed)==1);
    CHECK(!verifyStockCode(readZero,Base,text,mixed));
    CHECK(countStockCodeProofs(readZero,Base,text,NorthlightClientBuilds::Proofs{})==0);
}
int main(int argc,char** argv){
    testProofPassCounts();
    testUnlistedSections();
    if(argc==3&&!std::strcmp(argv[1],"--stock-precipitation"))CHECK(checkClient(argv[2],true));
    else if(argc==3&&!std::strcmp(argv[1],"--stock-frame"))CHECK(checkClient(argv[2],false,true));
    else for(int i=1;i<argc;++i)CHECK(checkClient(argv[i]));
    testTypes();testOffsets();testSkyHold();
    testFrameState();testWorldRenderCamera();testDrawCamera();testBuildingCamera();testUndrawnPitch();
    testStockPrecipitation();
    testStockCloudInputs();
    if(failures){std::printf("%d check(s) failed\n",failures);return 1;}
    std::printf("vklayer frame state: all checks passed\n");
    return 0;
}
