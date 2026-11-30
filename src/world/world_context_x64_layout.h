#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace NorthlightX64World {
inline constexpr unsigned SkyDirection=0x1c0, SkyDirect=0x1cc, SkyAmbient=0x1d0, SkySize=0x1d4;

struct Layout {
    uintptr_t worldFrame{}, mapName{}, mapLoaded{}, gxDevice{}, sky{};
    uintptr_t cameraField{}, cameraPose{}, cameraTransform{}, viewSlot{}, viewStack{};
    uintptr_t worldFrameVtable{}, cameraVtable{}, d3dVtable{}, d3dExVtable{}, vulkanVtable{};
};

struct ImageRange {
    uintptr_t rva=0, size=0;
    bool contains(uintptr_t at, uintptr_t count) const {
        return count<=size&&at>=rva&&at-rva<=size-count;
    }
};

template<size_t N>
size_t uniqueCode(std::string_view code,const char (&pattern)[N]) {
    // '?' masks variable instruction operands.
    const auto end=code.size()>=N-1?code.end()-(N-2):code.begin();
    auto at=code.begin();
    size_t found=code.size();
    while((at=std::find(at,end,pattern[0]))!=end){
        if(std::equal(pattern,pattern+N-1,at,[](char expected,char actual){
            return expected=='?'||expected==actual;
        })){
            if(found!=code.size())return code.size();
            found=at-code.begin();
        }
        ++at;
    }
    return found;
}

template<class T>
inline T operand(std::string_view bytes,size_t at){
    T value;
    std::memcpy(&value,bytes.data()+at,sizeof value);
    return value;
}

// A primary MSVC x64 vtable has a complete-object locator immediately before it.
// The locator describes its own RVA and points to a named type descriptor.
inline void resolveTypes(std::string_view ro,uintptr_t roRva,std::string_view initializedData,
                         uintptr_t dataRva,uintptr_t base,ImageRange text,Layout& out){
    struct Type {std::string_view name;uintptr_t& vtable;bool seen=false;};
    Type types[]={{".?AVCGWorldFrame@@",out.worldFrameVtable},{".?AVCGCamera@@",out.cameraVtable},
                  {".?AVCGxDeviceD3d@@",out.d3dVtable},{".?AVCGxDeviceD3d9Ex@@",out.d3dExVtable},
                  {".?AVCGxDeviceVulkan@@",out.vulkanVtable}};
    const ImageRange descriptors{dataRva,initializedData.size()};
    const ImageRange readOnly{roRva,ro.size()};
    for(size_t i=0;i+16<=ro.size();i+=8){
        const auto locator=operand<uint64_t>(ro,i)-base;
        if(!readOnly.contains(locator,24)||(locator&3))continue;
        const size_t at=locator-roRva;
        if(operand<uint32_t>(ro,at)!=1||operand<uint64_t>(ro,at+4)!=0||
           operand<uint32_t>(ro,at+20)!=locator||!readOnly.contains(operand<uint32_t>(ro,at+16),16)||
           !text.contains(operand<uint64_t>(ro,i+8)-base,1))continue;
        const auto type=operand<uint32_t>(ro,at+12);
        for(auto& expected:types){
            if(!descriptors.contains(type,16+expected.name.size()+1))continue;
            const size_t name=type-dataRva+16;
            if(initializedData.substr(name,expected.name.size())!=expected.name||initializedData[name+expected.name.size()]!=0)continue;
            expected.vtable=expected.seen?0:roRva+i+8;
            expected.seen=true;
        }
    }
}

inline bool resolveLayout(std::string_view code,uintptr_t textRva,ImageRange data,Layout& out){
    const auto rip=[&](size_t at,unsigned disp,unsigned length)->uintptr_t{
        if(at>=code.size()||length>code.size()-at)return 0;
        const int64_t target=int64_t(textRva)+int64_t(at)+length+operand<int32_t>(code,at+disp);
        return target>0?uintptr_t(target):0;
    };
    Layout next{};
    // CMap::Load copies the map name and passes it to the WDT filename formatter.
    auto map=uniqueCode(code,"\x4c\x8d\x3d????\x41\xb8\xff\xff\xff\x7f\x49\x8b\xcf\x48\x8b\xd3\xe8????");
    if(map==code.size())map=uniqueCode(code,"\x4c\x8d\x35????\x41\xb8\xff\xff\xff\x7f\x49\x8b\xce\x48\x8b\xd3\xe8????");
    if(map==code.size())return false;
    const auto load=code.substr(map,256);
    auto active=uniqueCode(load,"\xc7\x05????\x01\x00\x00\x00\x89\x2d????\xc7\x05????\x01\x00\x00\x00");
    if(active==load.size())active=uniqueCode(load,"\xc7\x05????\x01\x00\x00\x00\xc7\x05????\x00\x00\x00\x00\xc7\x05????\x01\x00\x00\x00");
    if(active==load.size())return false;
    next.mapName=rip(map,3,7);
    next.mapLoaded=rip(map+active,2,10);

    // GetCameraPosition copies the first two floats and then the third. The
    // direction getters independently establish the contiguous basis and attachment field.
    const auto pose=uniqueCode(code,"\x48\x8b\x05????\x48\x8b\x80????\xf2\x0f\x10\x40?\xf2\x0f\x11\x01\x8b\x40?\x89\x41\x08\xc3");
    if(pose==code.size())return false;
    next.worldFrame=rip(pose,3,7);
    next.cameraField=operand<uint32_t>(code,pose+10);
    next.cameraPose=operand<uint8_t>(code,pose+18);
    if(next.cameraField<8||next.cameraField>=0x100000||(next.cameraField&7)||
       next.cameraPose<8||next.cameraPose>80||(next.cameraPose&3)||
       operand<uint8_t>(code,pose+25)!=next.cameraPose+8)return false;

    for(unsigned vector=1;vector<=3;++vector){
        const unsigned offset=unsigned(next.cameraPose)+vector*12;
        char saved[]="\x48\x83\xb9????\x00\x48\x8b\xda\x44\x0f\x29\x84\x24\x80\x00\x00\x00\xf3\x44\x0f\x10\x41_\x44\x0f\x29\x4c\x24\x70\xf3\x44\x0f\x10\x49_\x44\x0f\x29\x5c\x24\x50\xf3\x44\x0f\x10\x59_\x75";
        char direct[]="\x48\x83\xb9????\x00\x48\x8b\xda\xf3\x0f\x10\x41_\xf3\x0f\x10\x49_\xf3\x0f\x10\x51_\xf3\x0f\x11\x44\x24\x20";
        saved[25]=direct[15]=char(offset);
        saved[37]=direct[20]=char(offset+4);
        saved[49]=direct[25]=char(offset+8);
        const auto a=uniqueCode(code,saved),b=uniqueCode(code,direct);
        if((a==code.size())==(b==code.size()))return false;
        const auto transform=operand<uint32_t>(code,(a==code.size()?b:a)+3);
        if(transform<next.cameraPose+48||transform>=0x100000||(transform&7)||
           (vector>1&&transform!=next.cameraTransform))return false;
        next.cameraTransform=transform;
    }

    // GxXformView: load the current device, index its stack in 64-byte steps,
    // then copy the matrix inline or tail-call the matrix copy.
    const auto inlineCopy=uniqueCode(code,"\x48\x8b\x15????\x8b\x82????\x4c\x8d\x82????\x48\xc1\xe0\x06\x4c\x03\xc0\x49\x3b\xc8\x74");
    const auto perThread=uniqueCode(code,"\x48\x8b\x05????\x48\x85\xd2\x48\x0f\x45\xc2\x8b\x90????\x4c\x8d\x80????\x48\xc1\xe2\x06\x4c\x03\xc2\x49\x3b\xc8\x74");
    const auto tailCopy=uniqueCode(code,"\x48\x8b\x15????\x8b\x82????\x48\x81\xc2????\x48\xc1\xe0\x06\x48\x03\xd0\xe9????");
    for(auto at:{inlineCopy,perThread,tailCopy}){
        if(at==code.size())continue;
        const size_t fields=at+(at==perThread?7:0);
        const auto device=rip(at,3,7);
        const auto slot=operand<uint32_t>(code,fields+9),stack=operand<uint32_t>(code,fields+16);
        if(!data.contains(device,8)||(device&7)||slot<8||slot>=0x100000||(slot&3)||
           stack<slot+4||stack>=0x100000||(stack&3))return false;
        if(next.gxDevice&&(device!=next.gxDevice||slot!=next.viewSlot||stack!=next.viewStack))return false;
        next.gxDevice=device;next.viewSlot=slot;next.viewStack=stack;
    }
    if(!next.gxDevice||!data.contains(next.worldFrame,8)||(next.worldFrame&7)||
       !data.contains(next.mapName,64)||!data.contains(next.mapLoaded,4)||(next.mapLoaded&3))return false;

    // Sky lighting is optional. Verify the block and the fields its decoder reads.
    const auto sky=uniqueCode(code,"\x48\x8d\x3d????\x90\x48\x63\xd3\xf3\x0f\x10\x84\x97\x38\x02\x00\x00\xf3\x0f\x11\x44\x24\x20");
    const auto block=rip(sky,3,7);
    if(data.contains(block,SkySize)){
        const auto banks=uniqueCode(code,"\x4c\x8d\x3d????\x41\x8b\xde\x4c\x8d\x25????\x0f\x1f\x84\x00\x00\x00\x00\x00\x83\xfb\x03");
        const auto light=uniqueCode(code,"\x48\x8d\x8f\xec\x01\x00\x00\xe8????\xf3\x0f\x10\x0d????\x48\x8d\x97\xc0\x01\x00\x00\xf3\x0f\x5c\xce\xf3\x0f\x59\x0d????\xf3\x0f\x2d\xc1\x0f\xb6\xc8\x0f\xb6\x87\xd2\x01\x00\x00");
        const auto direction=uniqueCode(code,"\xf3\x0f\x11\x35????\x0f\x28\x74\x24\x70\xf3\x44\x0f\x11\x0d????\x45\x0f\x28\x4b\xc0\xf3\x0f\x11\x3d????");
        const auto colors=uniqueCode(code,"\x8b\x15????\xf3\x41\x0f\x59\xf8\x8b\x08\x89\x0d????\x48\x8d\x4c\x24\x20");
        if((rip(banks,3,7)==block&&light<code.size())||
           (direction<code.size()&&colors<code.size()&&rip(direction,4,8)==block+SkyDirection&&
            rip(direction+13,5,9)==block+SkyDirection+4&&rip(direction+27,4,8)==block+SkyDirection+8&&
            rip(colors,2,6)==block+SkyDirect&&rip(colors+13,2,6)==block+SkyAmbient))next.sky=block;
    }
    out=next;
    return true;
}
} // namespace NorthlightX64World
