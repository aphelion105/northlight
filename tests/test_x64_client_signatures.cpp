#include "world_context.h"
#include "tideglass_x64_image.h"
#include "weather_x64.h"
#include "mapped_x64_client.h"
#include <cassert>
#include <cstdio>
#include <string>

using namespace NorthlightX64World;

// Deliberately small, relocatable image. No build IDs or client binaries
// are needed to exercise the resolver and its failure cases in the suite.
struct Fixture {
    std::string bytes=std::string(0xc000,'\xcc');
    ImageRange text{0x1000,0x5000},ro{0x6000,0x2000},data{0x8000,0x3000};
    unsigned entries=0;
    CodeView view(ImageRange section) const {return {std::string_view(bytes).substr(section.rva,section.size),section.rva};}
    template<size_t N> void put(size_t at,const char (&s)[N]){std::memcpy(bytes.data()+at,s,N-1);}
    void word(size_t at,uint32_t value){std::memcpy(bytes.data()+at,&value,4);}
    void rel(size_t at,unsigned disp,unsigned len,uintptr_t to){word(at+disp,uint32_t(to-at-len));}
    void function(unsigned start,unsigned length,unsigned unwind=0x7000){
        const auto at=0xb000+entries++*12;
        word(at,start);word(at+4,start+length);word(at+8,unwind);
    }
    auto functions() const {
        auto get=[this](uintptr_t address,void* out,size_t count){
            if(!ImageRange{0,bytes.size()}.contains(address,count))return false;
            std::memcpy(out,bytes.data()+address,count);return true;
        };
        return ImageFunctions<decltype(get)>{0,text,ro,{0xb000,entries*12},get};
    }
    ShadowLayout shadow() const {
        const auto code=view(text);
        return Controls::shadows(code,view(ro),data,0x8010,Controls::cvarParsers(code),functions());
    }
    FarClipLayout farClip() const {
        const auto code=view(text);
        return Controls::farClip(code,view(ro),data,Controls::cvarParsers(code),functions());
    }
    void parsers(unsigned at){
        put(at,"\x48\x8b\xce\xe8????\x48\x8b\xce\x89\x43\x54\xe8????\xf3\x0f\x11\x43\x50");
        rel(at+3,1,5,0x1300);rel(at+14,1,5,0x1350);
    }
};

static void testBounds(){
    const ImageRange range{0x1000,0x20};
    assert(range.overlaps({0xfff,2})&&!range.overlaps({0xfff,1})&&!range.overlaps({0x1010,0}));
    assert(!range.fitsAt(UINTPTR_MAX-0x1010));
    unsigned reads=0;
    const auto reject=[&](uintptr_t,void*,size_t){++reads;return false;};
    uint64_t serial=0;
    assert(!readStockRendererFrame(reject,{UINTPTR_MAX-64,128,16},serial)&&!reads);
    assert(!readStockRendererFrame(reject,{UINTPTR_MAX-64,16,63},serial)&&!reads);
    assert(!inspectImage(UINTPTR_MAX-1,reject).world.base&&!reads);
    Fixture c;
    c.function(0x2000,0x40);c.function(0x2040,0x30,0x7010);c.function(0x2070,0x20);
    c.put(0x7010,"\x21\x00\x01\x00"); // one unwind code, padded before the chain
    c.word(0x7018,0x2000);c.word(0x701c,0x2040);c.word(0x7020,0x7000);
    const auto f=c.functions();
    assert(f.body(0x2000).size==0x70&&!f.body(0x2001).size&&!f(0x2090).size);
    c.word(0x7018,0x2001);
    assert(f.body(0x2000).size==0x40);
    c.word(0xb000+12+8,0x8000); // writable section, not unwind info
    assert(f.body(0x2000).size==0x40);
    // Two encodings of the same unscaled index. A doubled stride must fail.
    c.put(0x1900,"\x0f\x10\x84\x01\x10\x00\x00\x00\x0f\x10\x84\x08\x20\x00\x00\x00"
                 "\x0f\x10\x84\x41\x30\x00\x00\x00");
    CodeCursor indexed{c.view(c.text).bytes,0x900};
    ClientOperand row{};
    int index=0;
    assert(indexed.op(0x0f10,false,row,0,&index)&&index==0&&row.base==1);
    assert(indexed.op(0x0f10,false,row,0,&index)&&index==1&&row.base==0);
    assert(!indexed.op(0x0f10,false,row,0,&index)&&indexed.at==0x910);
    const auto code=c.view(c.text);
    assert(code.slice({0x5fff,2}).bytes.empty());
    assert(!code.rip(0x5ffc,1,5)&&!code.rip(0xfff,1,5)&&!code.target(0,UINT_MAX,5));
    c.put(0x5ffd,"\x48\x8b\x05");
    CodeCursor tail{code.bytes,0x4ffd};
    assert(!tail.op(0x8b,true,row)&&tail.at==0x4ffd);
    c.put(0x5ff9,"\x4a\x8d\x34\x6d\x00\x00\x00");
    tail.at=0x4ff9;
    assert(!tail.op(0x8d,true,row,0,&index,1)&&tail.at==0x4ff9);
}

static void testSkySelection(){
    // The light block moves with the image. Move its sky fields separately and
    // require agreement from the initializer and all four planet visibility tests.
    for(unsigned reg:{0x35u,0x1du}){
        Fixture c;
        constexpr unsigned sky=0x8400,init=0x1900,first=init+10,show=0x2500;
        const unsigned p=sky+(reg==0x35?0x60:0xb8);
        const unsigned weight=p+8,layer=p+16,weights=layer+24,flags=weights+12;
        c.function(0x1800,0x200);
        c.function(0x2400,0x300);
        c.put(init,"\xc7\x05????\xff\xff\xff\xff");
        c.rel(init,2,10,p-8);
        auto store=[&](unsigned at,unsigned address){
            c.put(at,"\x89?");
            c.bytes[at+1]=char(reg);
            c.rel(at,2,6,address);
        };
        store(first-(reg==0x35?36:35),weight);
        unsigned at=first;
        for(auto address:{p,layer,weights,flags,layer+8,layer+16}){
            c.put(at,"\x48");
            store(at+1,address);
            at+=7;
        }
        store(at,weights+8);store(at+6,flags+8);
        c.put(show,"\x48\x8b\x0d????\xb3\x01\xf3\x0f\x10\x35????\x48\x85\xc9\x74\x2a"
            "\x48\x8b\x49\x30\x48\x85\xc9\x74\x21\x45\x33\xc0\x33\xd2\xe8????\x85\xc0\x74\x13"
            "\xf3\x0f\x10\x05????\x33\xc0\x0f\x2f\xc6\x0f\xb6\xdb\x0f\x47\xd8");
        c.rel(show,3,7,p);c.rel(show+9,4,8,0x6800);c.word(0x6800,0x3f7d70a4);
        c.rel(show+36,1,5,0x3200);c.rel(show+45,4,8,weight);
        for(unsigned i=0;i<3;++i){
            const auto part=show+64+62*i;
            c.put(part,"\x48\x8b\x05????\x48\x85\xc0\x74\x32\x48\x8b\x48\x30\x48\x85\xc9\x74\x29"
                "\x45\x33\xc0\x33\xd2\xe8????\x85\xc0\x74\x1b\xf3\x0f\x10\x05????\x0f\x2f\xc6\x76\x0e");
            c.rel(part,3,7,layer+i*8);c.rel(part+26,1,5,0x3200);c.rel(part+35,4,8,weights+i*4);
            if(i<2){
                c.put(part+48,"\x33\xc0\x0f\xb6\xdb\x39\x05????\x0f\x44\xd8");
                c.rel(part+53,2,6,flags+i*4);
            }else{
                for(auto branch:{11,20,34,47})c.bytes[part+branch]-=5;
                c.put(part+48,"\x83\x3d????\x00\x74\x4c");c.rel(part+48,2,7,flags+8);
            }
        }
        const auto find=[&]{return resolveSkySelection(c.view(c.text),c.view(c.ro),sky,c.functions());};
        const auto f=find();
        assert(f.valid()&&f.primary==p-sky&&f.weight==weight-sky&&f.layers==layer-sky&&
               f.weights==weights-sky&&f.flags==flags-sky);
        for(auto loc:{init+2,first+3,first+10,first+17,first+24,first+31,first+38,first+44,first+50,
                      show+3,show+13,show+37,show+49,show+67,show+103,show+119,show+129,show+165,
                      show+181,show+191,show+227,show+238,0x6800u}){
            c.bytes[loc]^=1;assert(!find().valid());c.bytes[loc]^=1;
        }
        // Reorder the initialized pointers and move the earlier weight store.
        store(first+1,layer+16);store(first+36,p);
        const auto prior=first-(reg==0x35?36:35);
        c.bytes[prior]=0;store(prior-17,weight);
        assert(find().valid());
        c.bytes.replace(0x3600,245,c.bytes,show,245);
        assert(!find().valid());
        unsigned char bytes[SkySize]{};
        const auto put=[&](size_t pos,auto value){std::memcpy(bytes+pos,&value,sizeof value);};
        float camera[3]={10,0,0};
        put(4,.75f);put(0x18,10.f);put(SkyDirection+8,1.f);
        SkySelection snapshot{};
        const auto decode=[&]{return decodeSkySelection(bytes,f,camera,snapshot);};
        assert(!decode());
        put(f.layers,UINT64_C(0x100100000));put(f.weights,.5f);
        assert(decode()&&snapshot.identity&&snapshot.dayFraction==.75f);
        const auto initial=snapshot.identity;
        put(f.weights,.75f);assert(decode()&&initial==snapshot.identity);
        put(f.layers,UINT64_C(0x200100000));assert(decode()&&initial!=snapshot.identity);
        put(f.layers,UINT64_C(0x100100000));put(f.flags,1u);assert(decode()&&initial!=snapshot.identity);
        put(f.flags,0u);put(f.primary,UINT64_C(0x10000));put(f.weight,1.f);
        assert(decode()&&initial!=snapshot.identity);
        const auto stable=snapshot.identity;
        put(f.weights,0x7fc00000u);assert(!decode());
        put(f.weights,-.1f);assert(!decode());
        put(f.weights,2.f);assert(!decode());
        put(f.weights,.5f);put(f.layers,UINT64_C(0x10001));assert(!decode());
        put(f.layers,UINT64_C(0x10000));put(4,1.f);assert(!decode());
        put(4,.75f);put(0x18,100.f);assert(!decode()&&snapshot.identity==stable);
    }
}

static void testRuntimeState(){
    Fixture c;
    const auto code=c.view(c.text);
    const auto frame=[&](){return resolveRendererFrame(code,c.data,0x140000000);};
    c.put(0x1100,"\x80\x3d????\x00\x74\x0c\x48\x3b\x0d????\x75\x03\xb0\x01\xc3\x32\xc0\xc3");
    c.put(0x1200,"\x48\xff\x05????");
    c.put(0x1300,"\xff\x57\x28\x85\xc0\x0f\x85????");
    c.put(0x1320,"\xff\x57\x28\x85\xc0\x0f\x85????");
    c.rel(0x1305,2,6,0x1500);c.rel(0x1325,2,6,0x1500);
    c.put(0x1400,"\x66\xc7\x05????\x01\x00");
    for(unsigned serial:{0x8080u,0xa0e0u}){
        const auto open=serial-44;
        c.rel(0x1100,2,7,open);c.rel(0x1109,3,7,serial);
        c.rel(0x1200,3,7,serial);c.rel(0x1400,3,9,open);
        c.put(0x1050,"\x80\x3d????\x00\x48\x8b\x05????\x75\x03\x48\xff\xc0\xc3");
        c.rel(0x1050,2,7,open);c.rel(0x1057,3,7,serial);
        assert(frame().open==open&&frame().serial==serial);
        c.put(0x1050,"\x48\x8b\x05????\x80\x3d????\x00\x48\x8d\x48\x01\x48\x0f\x44\xc1\xc3");
        c.rel(0x1050,3,7,serial);c.rel(0x1057,2,7,open);
        assert(frame().open==open&&frame().serial==serial);
        for(unsigned corrupt:{0x1053u,0x1059u,0x1102u,0x110cu,0x1203u,0x1327u,0x1403u}){
            c.bytes[corrupt]^=1;assert(!frame().base);c.bytes[corrupt]^=1;
        }
    }
    // Different temporary, branch widths, method table register and displacement.
    c.put(0x105e,"\x4c\x8d\x58\x01\x49\x0f\x44\xc3\xc3");
    c.put(0x1107,"\x0f\x84????\x48\x39\x0d????\x0f\x85????\xb0\x01\xc3\x30\xc0\xc3");
    c.rel(0x1107,2,6,0x111d);c.rel(0x110d,3,7,0xa0e0);c.rel(0x1114,2,6,0x111d);
    for(auto at:{0x1300u,0x1320u}){
        c.put(at,"\xff\x96\x08\x01\x00\x00\x85\xc0\x0f\x85????");
        c.rel(at+8,2,6,0x1500);
    }
    assert(frame().serial==0xa0e0);
    for(auto at:{0x1065u,0x110fu,0x1116u,0x1321u,0x1323u,0x1407u}){
        c.bytes[at]^=1;assert(!frame().base);c.bytes[at]^=1;
    }
    c.put(0x1800,"\xf3\x0f\x10\x15????\x0f\x28\xc8\xf3\x0f\x59\x0d????\xf3\x0f\x58\xd0"
                 "\x89\x15????\xf3\x0f\x11\x05????\xf3\x0f\x2c\xc1\xf3\x0f\x11\x15????");
    c.word(0x6000,0x447a0000);
    c.rel(0x1800,4,8,0x8200);c.rel(0x180b,4,8,0x6000);c.rel(0x1817,2,6,0x8420);
    c.rel(0x181d,4,8,0x8600);c.rel(0x1829,4,8,0x8200);
    const auto tick=[&](){return resolveUpdateTick(code,c.view(c.ro),c.data);};
    assert(tick()==0x8420);
    c.rel(0x1829,4,8,0x8204);assert(!tick());
    c.rel(0x1829,4,8,0x8200);c.word(0x6000,0);assert(!tick());
    c.word(0x6000,0x447a0000);
    c.put(0x1900,"\xf3\x0f\x10\x2d????\x0f\x28\xd8\xf3\x0f\x58\xe8\xf3\x0f\x59\x1d????"
                 "\xf3\x0f\x11\x05????\x89\x15????\xf3\x0f\x2c\xc3\x0f\x57\xdb\xf3\x0f\x11\x2d????");
    c.rel(0x1900,4,8,0x8900);c.rel(0x190f,4,8,0x6000);c.rel(0x1917,4,8,0x8920);
    c.rel(0x191f,2,6,0x8940);c.rel(0x192c,4,8,0x8900);
    assert(!tick()); // two complete routines, neither wins
    c.bytes[0x1800]=0;
    assert(tick()==0x8940);
    c.rel(0x191f,2,6,0x8920);assert(!tick()); // aliased tick/delta
    c.rel(0x191f,2,6,0x8940);c.bytes[0x1928]^=1;assert(!tick());

    constexpr uintptr_t sky=0x9000;
    c.function(0x2000,0x100);
    c.put(0x2050,"\xf3\x0f\x10\x0d????\xf3\x0f\x10\x15????\xf3\x0f\x10\x1d????"
                 "\x0f\x28\xc2\xf3\x0f\x5c\xc1\xf3\x0f\x59\xc3\xf3\x0f\x2c\xc0");
    c.put(0x2090,"\xf3\x0f\x10\x15????");
    c.word(0x6004,0x3f800000);c.word(0x6008,0x437f0000);
    c.rel(0x2058,4,8,0x6004);c.rel(0x2060,4,8,0x6008);c.rel(0x2090,4,8,sky+SkyWeatherIntensity);
    const auto bands=[&](){return resolveCloudBands(code,c.view(c.ro),c.data,sky,c.functions());};
    for(auto sun:{0xd0u,0x130u}){
        for(unsigned i=0;i<9;++i){
            c.put(0x2000+8*i,"\x0f\xb6\x05????");c.rel(0x2000+8*i,3,7,sky+sun+4*(i/3)+i%3);
        }
        c.rel(0x2050,4,8,sky+sun+0x40);
        const auto fields=bands();
        assert(fields.valid()&&fields.sun==sun&&fields.density==sun+0x40);
        for(auto changed:{0x2013u,0x2054u,0x206eu,0x2094u,0x6008u}){
            c.bytes[changed]^=1;assert(!bands().valid());c.bytes[changed]^=1;
        }
    }
}

static void testWeather(){
    Fixture c;
    c.put(0x1100,"\x48\x8b\x05????\x48\x8b\x5c\x24\x60\x0f\x28\x74\x24\x40\x0f\x28\x7c\x24\x30"
                 "\xf3\x0f\x10\x40\x28\xf3\x0f\x59\x40\x14\xf3\x0f\x11\x47\x4c");
    c.put(0x1180,"\x48\x8b\x0d????\xe8????");
    c.rel(0x1187,1,5,0x1200);
    c.function(0x1200,0x60);
    c.put(0x1200,"\x48\x8b\x05????\xf3\x0f\x10\x80\x9c\x01\x00\x00\xf3\x0f\x10\x90\xa0\x01\x00\x00\xf3\x0f\x10\x88\xa4\x01\x00\x00");
    c.put(0x1300,"\x48\x83\xb9\x40\x01\x00\x00\x00\x48\x89\x68\x08\x48\x89\x70\x10\xbe\x01\x00\x00\x00"
                 "\x4c\x89\x60\x18\x4c\x89\x68\xe0\x44\x0f\xb6\xac\x24\xa0\x00\x00\x00\x4c\x89\x70\xd8"
                 "\x41\xb6\x01\x44\x88\x69\x25\x0f\x29\x70\xc8\x74\x04\x8b\xc6\xeb\x20"
                 "\x48\x83\xb9\x48\x01\x00\x00\x00\x74\x07\xb8\x02\x00\x00\x00\xeb\x0f"
                 "\x48\x8b\x81\x50\x01\x00\x00\x48\xf7\xd8\x1b\xc0\x83\xe0\x03\x3b\xc7");
    c.put(0x13ed,"\x48\x8b\x8b\x40\x01\x00\x00\xf3\x0f\x59\xc7\x0f\x57\xff\xf3\x41\x0f\x58\xc1");
    c.put(0x1400,"\xf3\x0f\x11\x43\x08\xf3\x0f\x5c\x05????\xf3\x0f\x59\x05????\xf3\x0f\x5f\xf8"
                 "\x48\x85\xc9\x74\x10\x0f\x28\xcf\xe8????\x66\x0f\x6f\x25????\x48\x8b\x83\x48\x01\x00\x00\x48\x85\xc0");
    c.put(0x1450,"\xf3\x0f\x11\x73\x08\xf3\x0f\x11\x4b\x2c\xf3\x0f\x11\x4b\x28\xc6\x43\x24\x01");
    c.rel(0x1421,1,5,0x1700);
    c.rel(0x1405,4,8,0x6000);c.rel(0x140d,4,8,0x6004);
    c.word(0x6000,0x3e800000);c.word(0x6004,0x3faaaaab);
    const auto resolve=[&](){
        Layout layout{};
        resolveWeather(c.view(c.text),c.view(c.ro),c.data,layout,c.functions());
        return layout;
    };
    const auto slot=[&](){return resolve().weather;};
    for(unsigned address:{0x8008u,0xaef0u}){
        c.rel(0x1100,3,7,address);c.rel(0x1180,3,7,address);c.rel(0x1200,3,7,address);
        assert(WeatherProof::skyInput(c.view(c.text),c.data).slot==address);
        assert(WeatherProof::emitterTypes(c.view(c.text),0x140));
        c.bytes[0x133a]=0x21;assert(!WeatherProof::emitterTypes(c.view(c.text),0x140));c.bytes[0x133a]=0x20;
        assert(slot()==address);
        c.rel(0x1200,3,7,address+8);assert(!slot());
    }
    c.rel(0x1200,3,7,0xaef0);
    // No saved registers, different pointer and scalar registers, then
    // an unrelated vector reader outside the verified update function.
    c.put(0x1100,"\x48\x8b\x15????\xf3\x0f\x10\x5a\x28\xf3\x0f\x59\x5a\x14\xf3\x0f\x11\x5f\x4c");
    c.rel(0x1100,3,7,0xaef0);
    std::memcpy(c.bytes.data()+0x1600,c.bytes.data()+0x1200,31);
    c.rel(0x1600,3,7,0xaef0);
    assert(slot()==0xaef0);
    c.rel(0x1187,1,5,0x1600);assert(!slot());c.rel(0x1187,1,5,0x1200);
    c.bytes[0x1404]=12;assert(!slot()); // the reset still writes +8
    c.bytes[0x1454]=12;
    c.word(0x1303,0x180);c.word(0x133e,0x188);c.word(0x134f,0x190);
    assert(!slot()); // the update still consumes the original pointers
    c.word(0x13f0,0x180);c.word(0x1431,0x188);
    const WorldImage shifted{0x100000,resolve()};
    assert(shifted.layout.weatherIntensity==12&&shifted.layout.weatherEmitters==0x180);
    const uint64_t object=0x200000,emitters[]={0,0x300000,0};
    const float intensity=.85f;
    const auto readShifted=[&](uintptr_t address,void* out,size_t count){
        if(address==shifted.base+0xaef0&&count==8)std::memcpy(out,&object,count);
        else if(address==object+12&&count==4)std::memcpy(out,&intensity,count);
        else if(address==object+0x180&&count==24)std::memcpy(out,emitters,count);
        else return false;
        return true;
    };
    const auto sample=readWorldWeather(readShifted,shifted);
    assert(sample.valid&&sample.kind==NorthlightWeather::Kind::Snow&&std::abs(sample.intensity-.8f)<.001f);
    {auto x=c; // Move the weather object from rbx to rsi and swap the reset stores.
     for(auto pos:{0x13efu,0x1403u,0x1430u,0x1453u,0x1458u,0x145du,0x1460u})x.bytes[pos]+=3;
     std::swap(x.bytes[0x1459],x.bytes[0x145e]);
     Layout l{};
     resolveWeather(x.view(x.text),x.view(x.ro),x.data,l,x.functions());
     assert(l.weather==0xaef0&&l.weatherIntensity==12&&l.weatherEmitters==0x180);
     x.bytes[0x1458]-=3;resolveWeather(x.view(x.text),x.view(x.ro),x.data,l,x.functions());
     assert(!l.weather&&!l.weatherIntensity&&!l.weatherEmitters);}
    c.bytes[0x1303]=0x48;assert(!slot()); // rain pointer changed
    c.word(0x1303,0x180);c.word(0x6004,0x3f800000);assert(!slot());
    c.word(0x6004,0x3faaaaab);c.bytes[0x1418]='\xe0';assert(!slot());
    c.bytes[0x1418]='\xf8';assert(slot());
    std::memcpy(c.bytes.data()+0x1500,c.bytes.data()+0x1300,94);
    assert(!slot()); // duplicate transition
}

static void testShadow(){
    Fixture c;
    c.parsers(0x1100);
    c.put(0x6000,"extShadowQuality\0");
    c.put(0x1800,"\x48\x8d\x0d????\x88\x5c\x24\x30\x48\x8d\x05????\xc7\x44\x24\x28\x01\x00\x00\x00"
                 "\x41\xb8\x01\x00\x00\x00\x48\x89\x44\x24\x20\xe8????\x88\x5c\x24\x40\x4c\x8d\x0d????"
                 "\x48\x89\x5c\x24\x38\x48\x8d\x15????\x48\x89\x05????");
    c.rel(0x1800,3,7,0x6000);c.rel(0x180b,3,7,0x2000);c.rel(0x1825,1,5,0x1480);c.rel(0x1841,3,7,0x8100);
    c.put(0x2000,"\x40\x53\x48\x83\xec\x20\x49\x8b\xc8\xe8????\x8b\xc8\x8b\xd8\xe8????\x48\x8b\xc8\x33\xd2\xe8????"
                 "\x8b\xcb\xe8????\x85\xc0\x75\x06\x48\x83\xc4\x20\x5b\xc3\x8b\xcb\xe8????\xb0\x01\x48\x83\xc4\x20\x5b\xc3");
    c.rel(0x2009,1,5,0x1300);c.rel(0x2012,1,5,0x1400);c.rel(0x201c,1,5,0x1450);
    c.rel(0x2023,1,5,0x1580);c.rel(0x2034,1,5,0x2100);
    c.put(0x2100,"\x40\x53\x55\x56\x57\x48\x83\xec\x28\x48\x63\xf1\x48\x8b\x0d????\xe8????");
    c.rel(0x210c,3,7,0x8010);c.rel(0x2113,1,5,0x1500);
    c.put(0x2140,"\xb8\x01\x00\x00\x00\x89\x35????\xc7\x05????\x01\x00\x00\x00\x48\x83\xc4\x28\x5f\x5e\x5d\x5b\xc3");
    c.rel(0x2145,2,6,0x8200);c.rel(0x214b,2,10,0x8250);
    c.put(0x2300,"\x8b\x05????\x45\x33\xe4\x8b\xf2\x4c\x8b\xe9\x85\xc0\x0f\x84????");
    c.rel(0x2300,2,6,0x8250);c.rel(0x2310,2,6,0x2400);
    c.put(0x23f6,"\x41\x8b\xc4\x44\x89\x25????");c.rel(0x23f9,3,7,0x8250);
    for(unsigned i=0;i<4;++i){
        c.put(0x2400+13*i,"\x4c\x39\x25????\x0f\x84????");c.rel(0x2400+13*i,3,7,0x8400+8*i);
        c.rel(0x2407+13*i,2,6,0x2490);
    }
    c.put(0x2434,"\x48\x89\xbc\x24\xa0\x0c\x00\x00\x85\xc0\x0f\x85????\x8b\x3d????\x83\xff\x01\x0f\x8c????");
    c.rel(0x243e,2,6,0x2490);c.rel(0x2444,2,6,0x8200);c.rel(0x244d,2,6,0x2490);
    c.function(0x2000,65);c.function(0x2100,0x5e);c.function(0x2300,0x100);c.function(0x2400,0x100,0x7010);
    c.put(0x7010,"\x21\x00\x00\x00");c.word(0x7014,0x2300);c.word(0x7018,0x2400);c.word(0x701c,0x7000);
    auto result=c.shadow();
    assert(result.quality==0x8200&&result.dirty==0x8250&&result.cvar==0x8100&&result.integerField==0x54);
    {auto x=c;x.bytes[0x110d]=0x64;x.bytes[0x1117]=0x60;assert(x.shadow().integerField==0x64);
     x.parsers(0x1200);assert(!x.shadow().quality);} // conflicting cache stores
    {auto x=c;x.bytes[0x110d]='\x84';x.bytes[0x1117]='\x80';assert(!x.shadow().quality);} // negative disp8
    {auto x=c; // Different cache base, callback register, save order and level register.
     x.bytes[0x110c]=x.bytes[0x1116]='\x47';
     x.bytes[0x180d]='\x15';x.bytes[0x1822]='\x54';
     x.put(0x200e,"\x8b\xd8\x8b\xc8");
     x.bytes[0x2445]='\x35';x.bytes[0x244b]='\xfe';
     assert(x.shadow().quality==0x8200);}
    {auto x=c; // Reorder setup and widen the positive CVar member displacements.
     x.put(0x1100,"\x48\x89\xf1\xe8????\x89\x87\x84\x00\x00\x00\x48\x89\xf1\xe8????\xf3\x0f\x11\x87\x80\x00\x00\x00");
     x.rel(0x1103,1,5,0x1300);x.rel(0x1111,1,5,0x1350);
     assert(x.shadow().integerField==0x84);
     x.bytes[0x1110]='\xf9';assert(!x.shadow().quality);}
    {auto x=c; // Shared out-of-line validator and reordered stores.
     x.put(0x2100,"\x40\x56\x48\x83\xec\x20\x8b\xf1\xe8????\x85\xc0\x75\x06\x48\x83\xc4\x20\x5e\xc3"
                  "\x89\x35????\xb8\x01\x00\x00\x00\xc7\x05????\x01\x00\x00\x00\x48\x83\xc4\x20\x5e\xc3");
     x.rel(0x2108,1,5,0x1580);x.rel(0x2117,2,6,0x8200);x.rel(0x2122,2,10,0x8250);
     x.word(0xb010,0x2132);assert(x.shadow().quality==0x8200);
     x.rel(0x2108,1,5,0x1581);assert(!x.shadow().quality);}
    {auto x=c;x.word(0xb010,0x2190);assert(x.shadow().quality);} // trailing switch table
    {auto x=c;x.rel(0x240d,3,7,0x8400);assert(!x.shadow().quality);} // duplicate map
    {auto x=c;x.rel(0x244d,2,6,0x2500);assert(!x.shadow().quality);} // branch outside function
    {auto x=c;x.bytes[0x1816]=2;assert(!x.shadow().quality);}
    {auto x=c;x.bytes[0x1811]^=1;assert(!x.shadow().quality);}
    {auto x=c;x.rel(0x2145,2,6,0x8204);assert(!x.shadow().quality);}
    {auto x=c;x.rel(0x23f9,3,7,0x8254);assert(!x.shadow().quality);}
    {auto x=c;x.rel(0x2310,2,6,0x2401);assert(!x.shadow().quality);}
    {auto x=c;x.rel(0x2009,1,5,0x1350);assert(!x.shadow().quality);}
    {auto x=c;x.rel(0x210c,3,7,0x8020);assert(!x.shadow().quality);}
    {auto x=c;x.rel(0x1841,3,7,0x8200);assert(!x.shadow().quality);}
    {auto x=c;x.rel(0x1841,3,7,0x6500);assert(!x.shadow().quality);}
    {auto x=c;x.put(0x6400,"extShadowQuality\0");assert(!x.shadow().quality);}
    {auto x=c;x.bytes[0x7010]=1;assert(!x.shadow().quality);}
    {auto x=c;x.parsers(0x1200);assert(x.shadow().quality);x.rel(0x1203,1,5,0x1500);assert(!x.shadow().quality);}
}

static void testFarClip(){
    Fixture c;
    c.parsers(0x1100);
    c.put(0x6000,"farclip\0");c.word(0x6100,0x43375555);c.word(0x6104,0x461c4000);
    c.put(0x1800,"\x48\x8d\x05????\xc7\x44\x24\x28\x01\x00\x00\x00\x48\x89\x44\x24\x20\x48\x8d\x15????"
                 "\x48\x8d\x0d????\xe8????\x88\x5c\x24\x40\x4c\x8d\x0d????\x48\x89\x5c\x24\x38\x48\x8d\x15????\x48\x89\x05????");
    c.rel(0x1800,3,7,0x2000);c.rel(0x181b,3,7,0x6000);c.rel(0x1822,1,5,0x1480);c.rel(0x183e,3,7,0x8100);
    c.put(0x2000,"\x48\x83\xec\x28\x49\x8b\xc8\xe8????\xe8????\xb0\x01\x48\x83\xc4\x28\xc3");
    c.rel(0x2007,1,5,0x1350);c.rel(0x200c,1,5,0x2100);
    c.put(0x2100,"\x48\x83\xec\x28\xf3\x0f\x10\x0d????\x0f\x2f\xc8\x77\x0b\x0f\x28\xc8\xf3\x0f\x5d\x0d????"
                 "\xf3\x0f\x10\x05????\x0f\x2e\xc1\x7a\x02\x74\x33\xf3\x0f\x11\x05????\xf3\x0f\x11\x0d????"
                 "\xe8????\xc7\x05????\xcd\xcc\x4c\x3e\xc7\x05????\x01\x00\x00\x00\xc7\x05????\x01\x00\x00\x00\x48\x83\xc4\x28\xc3");
    c.rel(0x2104,4,8,0x6100);c.rel(0x2114,4,8,0x6104);
    c.rel(0x211c,4,8,0x8200);c.rel(0x212b,4,8,0x8250);c.rel(0x2133,4,8,0x8200);
    c.rel(0x213b,1,5,0x2300);
    for(unsigned i=0;i<3;++i)c.rel(0x2140+10*i,2,10,0x8400+4*i);
    c.put(0x2500,"\x48\x8b\x05????\xf3\x0f\x10\x0d????\xf3\x0f\x10\x40\x50\x0f\x2f\xc8\x77\x0b\x0f\x28\xc8"
                 "\xf3\x0f\x5d\x0d????\xf3\x0f\x11\x0d????\xf3\x0f\x11\x0d????");
    c.rel(0x2500,3,7,0x8100);c.rel(0x2507,4,8,0x6100);c.rel(0x251c,4,8,0x6104);
    c.rel(0x2524,4,8,0x8200);c.rel(0x252c,4,8,0x8250);
    c.function(0x2000,24);c.function(0x2100,99);
    const auto result=c.farClip();
    assert(result.setter==0x2100&&result.current==0x8200&&result.cvar==0x8100&&result.floatField==0x50);
    {auto x=c;x.bytes[0x110d]=0x64;x.bytes[0x1117]=0x60;assert(!x.farClip().setter);
     x.bytes[0x2513]=0x60;assert(x.farClip().floatField==0x60);}
    {auto x=c; // Same initializer with the CVar in a different register.
     x.bytes[0x2502]='\x15';x.bytes[0x2512]='\x42';assert(x.farClip().setter==0x2100);
     x.bytes[0x2512]='\x40';assert(!x.farClip().setter);}
    {auto x=c;x.bytes[0x212a]^=1;assert(!x.farClip().setter);} // jump into epilogue
    {auto x=c;x.rel(0x200c,1,5,0x2101);assert(!x.farClip().setter);}
    {auto x=c;x.rel(0x213b,1,5,0x8000);assert(!x.farClip().setter);}
    {auto x=c;x.rel(0x213b,1,5,0x2100);assert(!x.farClip().setter);}
    {auto x=c;x.rel(0x214a,2,10,0x8400);assert(!x.farClip().setter);}
    {auto x=c;x.rel(0x252c,4,8,0x8200);assert(!x.farClip().setter);}
    {auto x=c;x.rel(0x2140,2,10,0x6100);assert(!x.farClip().setter);}
    {auto x=c;x.word(0x6104,0x7f800000);assert(!x.farClip().setter);}
    {auto x=c;x.bytes[0x2513]=0x54;assert(!x.farClip().setter);}
    {auto x=c;x.bytes[0x1117]=0x58;assert(!x.farClip().setter);}
    {auto x=c;x.word(0xb010,0x2162);assert(!x.farClip().setter);}
}

static void testTranslatedView(){
    // The returned coordinates can be evaluated in any order. Keep the
    // register holding each partial sum distinct from the coordinate index.
    for(unsigned first=0;first<3;++first){
        Fixture f;
        unsigned p=0x1900;
        const auto matrix=[&](unsigned opcode,unsigned reg,uintptr_t row){
            f.bytes[p]=char(0x0f);f.bytes[p+1]=char(opcode);f.bytes[p+2]=char(5+8*reg);
            f.rel(p,3,7,row);p+=7;
        };
        const auto scalar=[&](unsigned reg,unsigned axis){
            f.put(p,"\xf3\x0f\x10??");f.bytes[p+3]=char(0x40+8*reg);
            f.bytes[p+4]=char(axis*4);p+=5;
            f.put(p,"\x0f\xc6?\0");f.bytes[p+2]=char(0xc0+9*reg);p+=4;
        };
        const auto valid=[&](unsigned end){
            const auto code=f.view({0x1900,end-0x1900});
            return MatrixProof::vectorTranslation({code.bytes,0},code.rva,0x8500);
        };
        const auto second=(first+1)%3,third=(first+2)%3;
        scalar(4,first);
        const auto product=p;
        matrix(0x59,4,0x8500+16*first);
        scalar(0,second);matrix(0x59,0,0x8500+16*second);
        f.put(p,"\x0f\x58\xe0");p+=3; // addps xmm4,xmm0
        matrix(0x28,0,0x6300); // independent constant and stack store
        // Newer x64 clients interleave SSE2 constant loads with the reduction.
        const auto constant=p;
        f.put(p,"\x66\x0f\x6f\x05????");f.rel(p,4,8,0x6310);p+=8;
        f.put(p,"\x66\x44\x0f\x6f\x3d????");f.rel(p,5,9,0x6320);p+=9;
        f.put(p,"\x44\x0f\x11\x7c\x24\x50");p+=6; // spill xmm15
        f.put(p,"\x0f\x11\x44\x24\x40");p+=5;
        scalar(3,third);matrix(0x59,3,0x8500+16*third);
        const auto add=p;
        matrix(0x58,3,0x8530);
        f.put(p,"\x0f\x58\xdc");p+=3;
        matrix(0x11,3,0x8530);
        assert(valid(p)&&!valid(p-1));
        f.bytes[constant+3]=0x25;assert(!valid(p)); // overwrote the sum in xmm4
        f.bytes[constant+3]=0x05;
        f.bytes[constant]=0x00;assert(!valid(p)); // unsupported instruction
        f.bytes[constant]=0x66;
        f.rel(product,3,7,0x8500+16*second);assert(!valid(p)); // wrong row for the axis
        f.rel(product,3,7,0x8500+16*first);
        f.rel(add,3,7,0x8630);assert(!valid(p)); // different matrix
        f.rel(add,3,7,0x8530);
        f.bytes[p-8]=char(0xdb);assert(!valid(p)); // a term used twice
        f.bytes[p-8]=char(0xdc);
        f.rel(p-7,3,7,0x8520);assert(!valid(p)); // store to the wrong row
        p=0x1900;
        for(unsigned i=0;i<4;++i)matrix(0x10,i,0x8500+i*16);
        scalar(4,first);scalar(5,second);scalar(6,third);
        f.put(p,"\xe8????");f.rel(p,1,5,0x3100);p+=5;
        assert(valid(p));
        f.rel(0x1900,3,7,0x8530);assert(!valid(p)); // missing first row
    }
}

static void testMatrices(){
    Fixture c;
    c.put(0x1800,"\xf2\x0f\x10\x03\xf2\x0f\x11\x05????\x8b\x43\x08\x89\x05????\xf3\x0f\x10\x07\xf3\x0f\x11\x05????");
    c.rel(0x1804,4,8,0x8300);c.rel(0x180f,2,6,0x8308);
    c.put(0x1850,"\x48\x8b\x0d????\x8b\x81????\x48\x8d\x91????\x48\xc1\xe0\x06\x48\x8d\x0d????\x48\x03\xd0\xe8????"
                 "\x48\x8b\x15????\x48\x8d\x0d????\x48\x81\xc2\x28\x10\x00\x00\xe8????");
    c.rel(0x1850,3,7,0x8010);c.word(0x1859,0x1270);c.word(0x1860,0x12a0);
    c.rel(0x1868,3,7,0x8500);c.rel(0x1872,1,5,0x2000);
    c.rel(0x1877,3,7,0x8010);c.rel(0x187e,3,7,0x8600);c.rel(0x188c,1,5,0x2000);
    c.put(0x18a0,"\x48\x8d\x0d????\xe8????\x48\x8b\xd0\x48\x8d\x0d????\xe8????");
    c.rel(0x18a0,3,7,0x8300);c.rel(0x18af,3,7,0x8500);
    c.put(0x2000,"\x8b\x02\x89\x01");
    for(unsigned i=1;i<16;++i){
        auto at=0x2004+6*(i-1);c.put(at,"\x8b\x42?\x89\x41?");
        c.bytes[at+2]=c.bytes[at+5]=char(i*4);
    }
    c.put(0x205e,"\x48\x8b\xc1\xc3");
    c.function(0x1800,0x100);
    const auto resolve=[&]{
        Layout l{};
        l.gxDevice=0x8010;l.viewSlot=0x1270;l.viewStack=0x12a0;
        resolveRenderMatrices(c.view(c.text),c.data,c.functions(),l);
        return l;
    };
    const auto l=resolve();
    assert(l.renderOrigin==0x8300&&l.renderView==0x8500&&l.renderProjection==0x8600);
    // Change the position registers, copy scratch register and projection field.
    c.bytes[0x1803]='\x16';c.bytes[0x1807]='\x15';c.bytes[0x180d]='\x56';c.bytes[0x1810]='\x15';
    c.bytes[0x2001]='\x1a';c.bytes[0x2003]='\x19';c.word(0x1888,0x1580);
    assert(resolve().renderProjection==0x8600);
    c.bytes[0x2003]='\x01';assert(!resolve().renderView);c.bytes[0x2003]='\x19';
    c.rel(0x187e,3,7,0x8530);assert(!resolve().renderView); // overlapping matrices
    c.rel(0x187e,3,7,0x8600);c.rel(0x18a0,3,7,0x8308);assert(!resolve().renderView);
    c.rel(0x18a0,3,7,0x8300);c.bytes[0x205d]=0;assert(!resolve().renderView);
}

static void testWaterDatabase(){
    namespace T=NorthlightTideglassX64;
    Fixture c;
    const auto code=c.view(c.text);
    c.put(0x1100,"\x8b\x41\xe8\x2b\x41\xec\x2b\x51\xec\x3b\xd0\x76\x03\x33\xc0\xc3\x48\x8b\x41\x10\x48\x8b\x04\xd0\xc3");
    c.put(0x1200,"\x8b\x41\xdc\x3b\xd0\x7c\x13\x3b\x51\xd8\x7f\x0e\x2b\xd0\x48\x8b\x41\x18\x48\x63\xd2"
                 "\x48\x8b\x04\xd0\xc3\x33\xc0\xc3");
    auto fields=T::LiquidProof::recordReader(code,0x1100);
    assert(fields.maximum==-24&&fields.minimum==-20&&fields.rows==16);
    c.bytes[0x1108]=char(0xe8);assert(!T::LiquidProof::recordReader(code,0x1100).rows);
    fields=T::LiquidProof::recordReader(code,0x1200);
    assert(fields.maximum==-40&&fields.minimum==-36&&fields.rows==24);
    c.bytes[0x1206]=18;assert(!T::LiquidProof::recordReader(code,0x1200).rows);
    c.put(0x1300,"\x48\x8d\x05????\x48\x89\x05????\x48\x8d\x15????\x48\x89\x15????");
    c.rel(0x1300,3,7,0x6550);c.rel(0x1307,3,7,0x8800);
    c.rel(0x130e,3,7,0x6770);c.rel(0x1315,3,7,0x8850);
    assert(T::LiquidProof::objectFor(code,c.data,0x6550,0x6770,0x50)==0x8800);
    assert(!T::LiquidProof::objectFor(code,c.data,0x6550,0x6770,0x48));

    c.put(0x1600,"\x3b\x35????\x73\x16\x48\x8b\x05????\x8b\xd6\x48\x8b\x04\xd0\x48\x85\xc0\x0f\x85????"
                 "\x41\xb9\xfe\xff\xff\xff\x4c\x8d\x05????\x33\xd2\x48\x8d\x0d????");
    c.rel(0x1600,2,6,0x8404);c.rel(0x1608,3,7,0x8408);
    c.rel(0x1618,2,6,0x1680);c.rel(0x1624,3,7,0x6400);
    c.put(0x1700,"\x48\x81\xc1\x10\x04\x00\x00\x4c\x8d\x0d????\xba\x18\x00\x00\x00\x41\xb8\x06\x00\x00\x00\xe8????"
                 "\x48\x8d\x8e\x80\x03\x00\x00\x4c\x8d\x0d????\x41\xb8\x06\x00\x00\x00\xba\x18\x00\x00\x00\xe8????");
    c.rel(0x1707,3,7,0x2000);c.rel(0x1719,1,5,0x2100);
    c.rel(0x1725,3,7,0x2000);c.rel(0x1737,1,5,0x2100);
    c.put(0x1800,"\xf6\x41\x48\x04\x74\x17\x48\x8b\x81\xa0\x00\x00\x00\x48\x85\xc0\x74\x13\xf6\x40\x02\x01"
                 "\x75\x0d\x48\x8b\x40\x18\xc3\x48\x8b\x81\x80\x00\x00\x00\xc3\x33\xc0\xc3");
    c.put(0x1900,"\x8b\xd5\x4c\x8b\x47\x40\x48\x8b\x01\xff\x90\x08\x02\x00\x00\x8b\x47\x2c");
    const auto resolve=[&]{
        T::WaterLayout w;
        T::liquidMaterials(code,c.data,[](uintptr_t at,const char* name){
            return at==0x6400&&!std::strcmp(name,".?AVCMaterialSettings@Liquid@@");
        },w);
        return w.liquidSettings;
    };
    assert(resolve()==0x8400);
    c.rel(0x1600,2,6,0x8414);assert(!resolve());c.rel(0x1600,2,6,0x8404);
    c.rel(0x1624,3,7,0x6500);assert(!resolve());c.rel(0x1624,3,7,0x6400);
    c.rel(0x1725,3,7,0x2200);assert(!resolve());c.rel(0x1725,3,7,0x2000);
    c.bytes[0x181b]=0;assert(!resolve());c.bytes[0x181b]=0x18;
    c.bytes[0x1910]=0x46;assert(!resolve());
}

static void testInlineTransports(){
    namespace T=NorthlightTideglassX64;
    Fixture c;
    c.put(0x1100,"\xf2\x0f\x10\x49\x38\x8b\x59\x40\x89\x5a\x08\xf2\x0f\x11\x0a\x48\x8b\xc2\xc3");
    c.put(0x1140,"\xf3\x0f\x10\x41\x44\xc3");
    assert(T::positionAccessors(c.view(c.text),0x1100,0x1140));
    c.bytes[0x1107]=0x44;assert(!T::positionAccessors(c.view(c.text),0x1100,0x1140));
    assert(T::scaleAccessor("\x48\x8b\x51\x10\xf3\x0f\x10\x42\x10\xc3"));
    assert(!T::scaleAccessor("\x48\x8b\x51\x10\xf3\x0f\x10\x40\x10\xc3"));
    c.put(0x1450,"\x48\x8b\x1d????\xf6\xc3\x01\x75\x3c\x48\x85\xdb\x74\x37\x0f\x1f\x40\x00\x0f\x1f\x84\x00\x00\x00\x00\x00"
                 "\x48\x8b\x8b\xe0\x02\x00\x00\x44\x8b\xc5\x8b\xd7\x48\x8b\x01\xff\x90\x18\x01\x00\x00"
                 "\x48\x8b\x05????\x48\x8b\x5c\x18\x08\xf6\xc3\x01\x75\x05\x48\x85\xdb\x75\xd5");
    c.rel(0x1450,3,7,0x8210);c.rel(0x1482,3,7,0x8200);
    c.put(0x1500,"\x0f\x29\xb4\x24\xa0\x00\x00\x00\x89\x77\x48\xff\x90\x48\x01\x00\x00");
    c.put(0x15a0,"\x48\x8b\x4f\x08\x8b\x45\xff\xf2\x0f\x10\x45\xf7\xf2\x0f\x11\x47\x38\x89\x47\x40"
                 "\x48\x8d\xb1\xf0\x02\x00\x00\xf3\x0f\x11\x77\x44");
    c.put(0x15d0,"\xc7\x46\x3c\x00\x00\x80\x3f\xc7\x46\x28\x00\x00\x80\x3f\xc7\x46\x14\x00\x00\x80\x3f");
    c.put(0x15fa,"\xc7\x06\x00\x00\x80\x3f");
    c.put(0x1600,"\x8b\x47\x38\x89\x81\x20\x03\x00\x00\x8b\x47\x3c\x89\x81\x24\x03\x00\x00\x8b\x47\x40\x89\x81\x28\x03\x00\x00");
    const auto code=c.view(c.text);
    assert(T::inlineTransports(code,c.data)==0x8200);
    auto move=code.slice({0x1500,0x120});
    assert(T::PoseProof::pose(move,true));
    c.bytes[0x15ff]=0;assert(!T::PoseProof::pose(move,true));c.bytes[0x15ff]=0x3f;
    c.bytes[0x1509]=0x5f;assert(T::PoseProof::pose(move,true));
    c.bytes[0x15a3]=0x10;assert(!T::PoseProof::pose(move,true));
    // Alignment and argument scheduling may change without changing the loop.
    c.put(0x1461,"\x90\x90\x90\x90");
    c.put(0x1474,"\x8b\xd7\x44\x8b\xc5");
    assert(T::inlineTransports(code,c.data)==0x8200);
    c.bytes[0x1497]=char(0xd4);assert(!T::inlineTransports(code,c.data));c.bytes[0x1497]=char(0xd5);
    c.rel(0x1450,3,7,0x8218);assert(!T::inlineTransports(code,c.data));
    c.put(0x1800,"\x8b\x0d????\x33\xff\x65\x48\x8b\x04\x25\x58\x00\x00\x00\x33\xf6\xba????\x33\xdb\x48\x8b\x04\xc8\x48\x8b\x14\x02"
                 "\x48\x8b\x8a\x48\x01\x00\x00\xf6\xc1\x01\x75\x1d\x48\x85\xc9\x74\x18\x48\x8b\x82\x38\x01\x00\x00");
    c.put(0x1900,"\x8b\x15????\x65\x48\x8b\x04\x25\x58\x00\x00\x00\x41\xb8????\x48\x8b\x04\xd0\x49\x8b\x14\x00\x8b\x42\x40\x83\xf8\xff"
                 "\x74\x55\x48\x8b\x52\x30\x23\xc1\x4c\x8d\x0c\x40\x4e\x8b\x44\xca\x10\x41\xf6\xc0\x01\x75\x40\x4a\x8b\x14\xca");
    c.rel(0x1800,2,6,0x8ac0);c.rel(0x1900,2,6,0x8ac0);
    c.word(0x1814,0x1250);c.word(0x1911,0x1250);
    auto objects=[&]{T::WaterLayout w;T::inlineObjects(code,w);return w;};
    assert(objects().objects&&objects().tlsIndex==0x8ac0&&objects().managerSlot==0x1250);
    c.word(0x1911,0x1258);assert(!objects().objects);
    c.word(0x1911,0x1250);c.rel(0x1800,2,6,0x8ac4);assert(!objects().objects);
    // The bucket index can also be formed from a widened GUID before loading the rows.
    c.rel(0x1800,2,6,0x8ac0);
    c.put(0x1900,"\x8b\x0d????\x65\x48\x8b\x04\x25\x58\x00\x00\x00\xba????\x48\x8b\x04\xc8\x48\x8b\x14\x02"
                 "\x8b\x42\x40\x83\xf8\xff\x74\x4f\x8b\xcb\x48\x23\xc8\x48\x8d\x0c\x49\x48\x8b\x42\x30"
                 "\x48\x8b\x74\xc8\x10\x40\xf6\xc6\x01\x75\x37\x48\x8b\x14\xc8");
    c.rel(0x1900,2,6,0x8ac0);c.word(0x1910,0x1250);
    assert(objects().objects&&objects().managerSlot==0x1250);
    c.bytes[0x192c]=char(0x09);assert(!objects().objects);c.bytes[0x192c]=char(0x49);
    c.bytes[0x191e]=char(0x48);assert(!objects().objects);
}

// Corrupt individual reads of the mapped fixture, leaving the image and the
// file untouched. Losing one optional proof must not take down the camera.
template<class Reader>
static bool checkIsolation(const VerifiedImage& found,const NorthlightTideglassX64::WaterLayout& water,Reader get){
    const auto base=found.world.base;
    std::string text(found.text.size,'\0'),ro(found.readOnly.size,'\0');
    if(!get(base+found.text.rva,text.data(),text.size())||!get(base+found.readOnly.rva,ro.data(),ro.size()))return false;
    const CodeView code{text,found.text.rva};
    const ImageFunctions<Reader> functions{base,found.text,found.readOnly,found.exceptions,get};
    const auto wind=WeatherProof::windReader(code,found.world.layout.weather,functions);
    const auto name=ro.find(std::string_view{"extShadowQuality\0",17});
    uintptr_t origin=0;
    forOpcode(code,"\xf2",[&](uintptr_t at){
        if(MatrixProof::originAt({code.bytes,at-code.rva},code.rva,found.data)==found.world.layout.renderOrigin)origin=at;
    });
    const auto status=NorthlightTideglassX64::LiquidProof::cameraStatus(code,found.data).function;
    SkyProof::Visibility visibility{};
    size_t length=0;
    const auto primary=SkyProof::visibilityReader(code,visibility,length);
    if(!wind||name==ro.npos||!status||!origin||!primary)return false;
    uintptr_t corrupt=0;
    const auto changed=[&](uintptr_t address,void* out,size_t count){
        if(!get(address,out,count))return false;
        if(ImageRange{address,count}.contains(base+corrupt,1))static_cast<unsigned char*>(out)[base+corrupt-address]^=1;
        return true;
    };
    corrupt=primary+3;
    const auto noLayers=inspectImage(base,changed);
    if(noLayers.skySelection.valid()||noLayers.world.layout.sky!=found.world.layout.sky||
       !noLayers.world.layout.weather||!noLayers.shadow.quality||!noLayers.farClip.setter)return false;
    corrupt=wind+3;
    const auto dry=inspectImage(base,changed);
    if(!dry.world.base||!dry.skySelection.valid()||dry.world.layout.weather||dry.world.layout.weatherEmitters||dry.world.layout.weatherIntensity||
       !dry.shadow.quality||!dry.farClip.setter)return false;
    corrupt=origin+8;
    const auto fallback=inspectImage(base,changed).world.layout;
    if(fallback.renderOrigin||fallback.renderView||fallback.renderProjection||!fallback.weather||
       fallback.worldFrame!=found.world.layout.worldFrame||fallback.cameraField!=found.world.layout.cameraField)return false;
    corrupt=found.readOnly.rva+name;
    const auto native=inspectImage(base,changed);
    if(!native.world.layout.weather||native.shadow.quality||native.shadow.dirty||native.shadow.cvar||!native.farClip.setter)return false;
    corrupt=found.farClip.setter;
    const auto stock=inspectImage(base,changed);
    if(!stock.world.layout.weather||!stock.shadow.quality||stock.farClip.setter||stock.farClip.current||stock.farClip.cvar)return false;
    corrupt=status;
    const auto unknown=NorthlightTideglassX64::inspectWaterLayout(found,changed);
    if(unknown.liquid||unknown.materials||!unknown.ships)return false;
    corrupt=water.shipVtable+22*8;
    const auto unverified=NorthlightTideglassX64::inspectWaterLayout(found,changed);
    return unverified.materials&&!unverified.ships&&!unverified.poses&&!unverified.objects&&!unverified.transports;
}

static bool inspectClient(const wchar_t* path){
    const MappedX64Client client(path);
    const auto base=client.base;
    if(!base){std::printf("Cannot map %ls\n",path);return false;}
    const auto& dos=client.dos;
    const auto& nt=client.nt;
    const auto get=[&](uintptr_t address,void* out,size_t n){return client.readBytes(address,out,n);};
    // Corrupt section metadata only in the reader's copy. In particular,
    // a duplicate section must never shadow the original trusted range.
    const auto headers=base+dos.e_lfanew+sizeof nt;
    for(unsigned change=0;change<3;++change){
        const auto altered=[&](uintptr_t address,void* out,size_t count){
            if(!get(address,out,count))return false;
            if(address>=headers&&count==sizeof(IMAGE_SECTION_HEADER)){
                auto& s=*static_cast<IMAGE_SECTION_HEADER*>(out);
                if(change==0&&!std::memcmp(s.Name,".text\0\0",8))s.Characteristics|=IMAGE_SCN_MEM_WRITE;
                if(change==1&&!std::memcmp(s.Name,".data\0\0",8))s.VirtualAddress=nt.OptionalHeader.SizeOfHeaders;
                if(change==2&&address==headers+(nt.FileHeader.NumberOfSections-1)*count){
                    std::memcpy(s.Name,".data\0\0",8);s.Characteristics=IMAGE_SCN_MEM_READ|IMAGE_SCN_MEM_WRITE;
                }
            }
            return true;
        };
        if(inspectImage(base,altered).world.base)return false;
    }
    const auto found=inspectImage(base,get);
    const auto& l=found.world.layout;
    const auto water=NorthlightTideglassX64::inspectWaterLayout(found,get);
    std::printf("%ls map=%zx loaded=%zx frame=%zx camera=%zx pose=%zx gx=%zx d3d=%zx sky=%zx "
                "origin=%zx view=%zx projection=%zx weather=%zx quality=%zx dirty=%zx cvar=%zx "
                "farSetter=%zx farCurrent=%zx farCvar=%zx liquid=%d materials=%d ships=%d poses=%d transports=%d objects=%d zone=%zx subzone=%zx\n",
                path,l.mapName,l.mapLoaded,l.worldFrame,l.cameraField,l.cameraPose,l.gxDevice,l.d3dVtable,l.sky,
                l.renderOrigin,l.renderView,l.renderProjection,l.weather,found.shadow.quality,found.shadow.dirty,
                found.shadow.cvar,found.farClip.setter,found.farClip.current,found.farClip.cvar,
                water.liquid,water.materials,water.ships,water.poses,water.transports,water.objects,water.zone,water.subzone);
    const bool complete=found.world.base&&(l.d3dVtable||l.d3dExVtable)&&l.mapLoaded&&l.worldFrame&&l.gxDevice&&
        l.sky&&found.skySelection.valid()&&l.weather&&l.weatherIntensity&&l.weatherEmitters&&l.renderOrigin&&l.renderView&&l.renderProjection&&
        found.shadow.integerField&&found.farClip.floatField&&found.shadow.integerField==found.farClip.floatField+4&&
        found.shadow.quality&&found.shadow.dirty&&found.shadow.cvar&&found.farClip.setter&&found.farClip.current&&found.farClip.cvar&&
        water.liquid&&water.liquidRows&&water.materials&&water.ships&&water.poses&&water.transports&&water.objects&&water.zone&&water.subzone;
    const bool isolated=complete&&checkIsolation(found,water,get);
    if(!isolated)std::printf("%ls: %s\n",path,complete?"Corrupt input did not fail in isolation":"Incomplete D3D9 layout");
    return isolated;
}

static void testMapPublication(){
    char name[64]={};
    float candidate[3]={100000.f,-100000.f,.5f};
    const auto check=[&](bool accepted){
        char map[64]="stable",original[64];
        std::memcpy(original,map,sizeof map);
        const float initial[3]={12.f,34.f,56.f};
        float camera[3];
        std::memcpy(camera,initial,sizeof camera);
        assert(NorthlightWorldContext::publishMapAndCamera(name,candidate,map,camera)==accepted);
        if(accepted)assert(!std::strcmp(map,name));
        else assert(!std::memcmp(map,original,sizeof map));
        assert(!std::memcmp(camera,accepted?candidate:initial,sizeof camera));
    };
    check(false);
    for(const char* instance:{"Zul'gurub","Stratholme Raid","_X4"}){
        std::strcpy(name,instance);
        check(true);
    }
    std::strcpy(name,"X?");
    for(int i=1;i<=255;++i){
        name[1]=char(i);
        check((i>='a'&&i<='z')||(i>='A'&&i<='Z')||(i>='0'&&i<='9')||i==' '||i=='_'||i=='\'');
    }
    std::memset(name,'A',sizeof name);
    check(false);
    name[63]=0;
    check(true);
    for(auto& coordinate:candidate){
        const float saved=coordinate;
        for(float invalid:{100001.f,-100001.f,NAN,INFINITY,-INFINITY}){
            coordinate=invalid;
            check(false);
        }
        coordinate=saved;
    }
}

int wmain(int argc,wchar_t** argv){
    testMapPublication();
    testBounds();
    testSkySelection();
    testRuntimeState();
    testWeather();
    testShadow();
    testFarClip();
    testTranslatedView();
    testMatrices();
    testWaterDatabase();
    testInlineTransports();
    bool ok=true;
    for(int i=1;i<argc;++i)if(!inspectClient(argv[i]))ok=false;
    return ok?0:1;
}
