#include "world_context.h"
#include "tideglass_x64_image.h"
#include "weather_x64.h"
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
    const auto code=c.view(c.text);
    assert(code.slice({0x5fff,2}).bytes.empty()&&!code.matches(0x5fff,"\xcc\xcc"));
    assert(!code.rip(0x5ffc,1,5)&&!code.rip(0xfff,1,5)&&!code.target(0,UINT_MAX,5));
    c.put(0x5ffd,"\x40\x53\x55");
    assert(code.unique("\x40?\x55")==0x5ffd);
    c.put(0x1000,"\x40\x54\x55");
    assert(!code.unique("\x40?\x55"));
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

static void testWeather(){
    Fixture c;
    c.put(0x1100,"\x48\x8b\x05????\x48\x8b\x5c\x24\x60\x0f\x28\x74\x24\x40\x0f\x28\x7c\x24\x30"
                 "\xf3\x0f\x10\x40\x28\xf3\x0f\x59\x40\x14\xf3\x0f\x11\x47\x4c");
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
    c.rel(0x1405,4,8,0x6000);c.rel(0x140d,4,8,0x6004);
    c.word(0x6000,0x3e800000);c.word(0x6004,0x3faaaaab);
    const auto resolve=[&](){
        Layout layout{};
        resolveWeather(c.view(c.text),c.view(c.ro),c.data,layout);
        return layout;
    };
    const auto slot=[&](){return resolve().weather;};
    for(unsigned address:{0x8008u,0xaef0u}){
        c.rel(0x1100,3,7,address);c.rel(0x1200,3,7,address);
        assert(slot()==address);
        c.rel(0x1200,3,7,address+8);assert(!slot());
    }
    c.rel(0x1200,3,7,0xaef0);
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
    c.rel(0x2444,2,6,0x8200);
    c.function(0x2000,65);c.function(0x2100,0x5e);c.function(0x2300,0x100);c.function(0x2400,0x100,0x7010);
    c.put(0x7010,"\x21\x00\x00\x00");c.word(0x7014,0x2300);c.word(0x7018,0x2400);c.word(0x701c,0x7000);
    auto result=c.shadow();
    assert(result.quality==0x8200&&result.dirty==0x8250&&result.cvar==0x8100&&result.integerField==0x54);
    {auto x=c;x.bytes[0x110d]=0x64;x.bytes[0x1117]=0x60;assert(x.shadow().integerField==0x64);
     x.parsers(0x1200);assert(!x.shadow().quality);} // conflicting cache stores
    {auto x=c;x.bytes[0x110d]='\x84';x.bytes[0x1117]='\x80';assert(!x.shadow().quality);} // negative disp8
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
    c.rel(0x187e,3,7,0x8530);assert(!resolve().renderView); // overlapping matrices
    c.rel(0x187e,3,7,0x8600);c.rel(0x18a0,3,7,0x8308);assert(!resolve().renderView);
    c.rel(0x18a0,3,7,0x8300);c.bytes[0x205d]=0;assert(!resolve().renderView);
}

static void testInlineTransports(){
    namespace T=NorthlightTideglassX64;
    Fixture c;
    c.put(0x1450,"\x48\x8b\x1d????\xf6\xc3\x01\x75\x3c\x48\x85\xdb\x74\x37\x0f\x1f\x40\x00\x0f\x1f\x84\x00\x00\x00\x00\x00"
                 "\x48\x8b\x8b\xe0\x02\x00\x00\x44\x8b\xc5\x8b\xd7\x48\x8b\x01\xff\x90\x18\x01\x00\x00"
                 "\x48\x8b\x05????\x48\x8b\x5c\x18\x08\xf6\xc3\x01\x75\x05\x48\x85\xdb\x75\xd5");
    c.rel(0x1450,3,7,0x8210);c.rel(0x1482,3,7,0x8200);
    c.put(0x1500,"\x0f\x29\xb4\x24\xa0\x00\x00\x00\x89\x77\x48\xff\x90\x48\x01\x00\x00");
    c.put(0x15a0,"\x48\x8b\x4f\x08\x8b\x45\xff\xf2\x0f\x10\x45\xf7\xf2\x0f\x11\x47\x38\x89\x47\x40"
                 "\x48\x8d\xb1\xf0\x02\x00\x00\xf3\x0f\x11\x77\x44");
    c.put(0x15fa,"\xc7\x06\x00\x00\x80\x3f");
    c.put(0x1600,T::Signature::translation);
    const auto code=c.view(c.text);
    assert(T::inlineTransports(code,c.data)==0x8200);
    auto move=code.slice({0x1500,0x120});
    assert(T::inlineShipPose(move));
    c.bytes[0x15ff]=0;assert(!T::inlineShipPose(move));c.bytes[0x15ff]=0x3f;
    c.bytes[0x1509]=0x5f;assert(T::inlineShipPose(move));
    c.bytes[0x15a3]=0x10;assert(!T::inlineShipPose(move));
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
}

// Corrupt individual reads of the mapped fixture, leaving the image and the
// file untouched. Losing one optional proof must not take down the camera.
template<class Reader>
static bool checkIsolation(const VerifiedImage& found,const NorthlightTideglassX64::WaterLayout& water,Reader get){
    const auto base=found.world.base;
    std::string text(found.text.size,'\0'),ro(found.readOnly.size,'\0');
    if(!get(base+found.text.rva,text.data(),text.size())||!get(base+found.readOnly.rva,ro.data(),ro.size()))return false;
    const CodeView code{text,found.text.rva};
    const auto wind=code.unique("\x48\x8b\x05????\xf3\x0f\x10\x80\x9c\x01\x00\x00\xf3\x0f\x10\x90\xa0\x01\x00\x00\xf3\x0f\x10\x88\xa4\x01\x00\x00");
    const auto name=ro.find(std::string_view{"extShadowQuality\0",17});
    const auto origin=code.unique("\xf2\x0f\x10\x03\xf2\x0f\x11\x05????\x8b\x43\x08\x89\x05????"
                                  "\xf3\x0f\x10\x07\xf3\x0f\x11\x05????");
    const auto status=code.unique(NorthlightTideglassX64::Signature::status);
    const auto primary=code.unique("\x48\x8b\x0d????\xb3\x01\xf3\x0f\x10\x35????\x48\x85\xc9\x74\x2a\x48\x8b\x49\x30");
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

// Map as a resource, never resolve the client's imports or run its entry point.
// Absolute pointers in an unrelocated image still refer to the preferred base.
static bool inspectClient(const wchar_t* path){
    const auto module=LoadLibraryExW(path,nullptr,LOAD_LIBRARY_AS_IMAGE_RESOURCE|LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE);
    if(!module){
        std::printf("Cannot map %ls (%lu)\n",path,GetLastError());
        return false;
    }
    const auto mapped=reinterpret_cast<uintptr_t>(module)&~uintptr_t(3);
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    if(!read(mapped,dos)||dos.e_lfanew<0||dos.e_lfanew>0x1000||!read(mapped+dos.e_lfanew,nt)){
        FreeLibrary(module);
        return false;
    }
    const uintptr_t base=nt.OptionalHeader.ImageBase;
    const ImageRange image{base,nt.OptionalHeader.SizeOfImage};
    const auto get=[&](uintptr_t address,void* out,size_t n){
        return image.contains(address,n)&&read(mapped+(address-base),out,n);
    };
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
    FreeLibrary(module);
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
    testWeather();
    testShadow();
    testFarClip();
    testMatrices();
    testInlineTransports();
    bool ok=true;
    for(int i=1;i<argc;++i)if(!inspectClient(argv[i]))ok=false;
    return ok?0:1;
}
