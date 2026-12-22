#pragma once
// The verified WowClient64 image and its world-state reads, independent of the rendering backend.
// The D3D9 proxy binds these to its frame snapshot in world_context_x64.h; the Vulkan layer
// (src/vklayer) calls them with plain reads. Nothing here includes proxy, stream or Vulkan code.
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include "world_context_x64_layout.h"
#include "x64_image_functions.h"
#include "x64_client_controls.h"
#include "x64_scene_matrices.h"
#include "x64_sky_selection.h"

namespace NorthlightX64World {
inline bool read(uintptr_t address,void* output,size_t size){
    SIZE_T copied=0;
    return address>=0x10000&&size<=UINTPTR_MAX-address&&
        ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address),output,size,&copied)&&copied==size;
}
template<class T> bool read(uintptr_t address,T& value){return read(address,&value,sizeof value);}

struct CodeProof {uintptr_t rva;unsigned size;uint64_t hash;};
template<class Proofs> bool verifyCode(uintptr_t base,const Proofs& proofs){
    if(!base)return false;
    for(const auto& proof:proofs){
        unsigned char bytes[80];
        if(proof.size>sizeof bytes||!read(base+proof.rva,bytes,proof.size))return false;
        uint64_t hash=UINT64_C(14695981039346656037);
        for(unsigned i=0;i<proof.size;++i)hash=(hash^bytes[i])*UINT64_C(1099511628211);
        if(hash!=proof.hash)return false;
    }
    return true;
}

struct WorldImage {uintptr_t base=0;Layout layout{};};
// Other readers reuse the verified sections. A missing Vulkan type leaves its absolute vtable zero.
struct VerifiedImage {
    WorldImage world{};
    ImageRange text{},data{},readOnly{};
    uintptr_t vulkanDeviceVtable=0;
    ShadowLayout shadow{};
    FarClipLayout farClip{};
    ImageRange exceptions{};
    uintptr_t tlsIndex=0;
    SkySelectionLayout skySelection{};
};

template<class Reader> VerifiedImage inspectImage(uintptr_t base,Reader get){
    const auto object=[&](uintptr_t address,auto& value){return get(address,&value,sizeof value);};
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    if(!object(base,dos)||dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<0||
       dos.e_lfanew>0x1000||!object(base+dos.e_lfanew,nt)||nt.Signature!=IMAGE_NT_SIGNATURE||
       nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||nt.OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC||
       nt.FileHeader.SizeOfOptionalHeader!=sizeof(IMAGE_OPTIONAL_HEADER64))return {};
    const uintptr_t sectionTable=dos.e_lfanew+sizeof nt;
    const auto imageSize=nt.OptionalHeader.SizeOfImage;
    const auto tableSize=uintptr_t(nt.FileHeader.NumberOfSections)*sizeof(IMAGE_SECTION_HEADER);
    if(imageSize>UINTPTR_MAX-base||nt.OptionalHeader.SizeOfHeaders>imageSize||
       !ImageRange{0,nt.OptionalHeader.SizeOfHeaders}.contains(sectionTable,tableSize))return {};
    ImageRange text{},data{},readOnly{};
    size_t initializedSize=0;
    for(unsigned i=0;i<nt.FileHeader.NumberOfSections;++i){
        IMAGE_SECTION_HEADER section{};
        if(!object(base+sectionTable+i*sizeof section,section))return {};
        const auto flags=section.Characteristics;
        const ImageRange range{section.VirtualAddress,section.Misc.VirtualSize};
        if(!range.size||range.rva<nt.OptionalHeader.SizeOfHeaders||
           !ImageRange{0,imageSize}.contains(range.rva,range.size))continue;
        if(!std::memcmp(section.Name,".text\0\0",8)&&(flags&IMAGE_SCN_MEM_EXECUTE))text=range;
        if(!std::memcmp(section.Name,".data\0\0",8)&&(flags&IMAGE_SCN_MEM_WRITE)){
            data=range;
            initializedSize=std::min<size_t>(range.size,section.SizeOfRawData);
        }
        if(!std::memcmp(section.Name,".rdata\0",8)&&(flags&IMAGE_SCN_MEM_READ)&&!(flags&IMAGE_SCN_MEM_WRITE))readOnly=range;
    }
    if(!text.size||!data.size||!readOnly.size)return {};
    const auto directory=[&](unsigned index)->ImageRange{
        if(nt.OptionalHeader.NumberOfRvaAndSizes<=index)return {};
        const auto dir=nt.OptionalHeader.DataDirectory[index];
        if(!dir.VirtualAddress||!ImageRange{0,imageSize}.contains(dir.VirtualAddress,dir.Size))return {};
        return {dir.VirtualAddress,dir.Size};
    };
    // Inlining can move the flag stores far from the WDT formatter. Use the
    // containing x64 unwind entry to keep the search inside CMap::Load.
    const ImageFunctions<Reader> function{base,text,readOnly,directory(IMAGE_DIRECTORY_ENTRY_EXCEPTION),get};
    const auto functionBytes=[&](uintptr_t rva)->size_t{
        if(nt.OptionalHeader.NumberOfRvaAndSizes<=IMAGE_DIRECTORY_ENTRY_EXCEPTION||
           !nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION].Size)return nearbyMapLoadBytes(rva);
        const auto range=function(rva);
        return range.size?range.rva+range.size-rva:0;
    };
    std::unique_ptr<char[]> code(new(std::nothrow) char[text.size]);
    std::unique_ptr<char[]> ro(new(std::nothrow) char[readOnly.size]);
    Layout layout{};
    if(!code||!ro||!get(base+text.rva,code.get(),text.size)||!get(base+readOnly.rva,ro.get(),readOnly.size)||
       !resolveLayout({code.get(),text.size},text.rva,data,layout,{ro.get(),readOnly.size},readOnly.rva,functionBytes))return {};
    std::unique_ptr<char[]> names(new(std::nothrow) char[initializedSize]);
    if(!names||!get(base+data.rva,names.get(),initializedSize))return {};
    resolveTypes({ro.get(),readOnly.size},readOnly.rva,{names.get(),initializedSize},data.rva,base,text,layout);
    if(!layout.worldFrameVtable||!layout.cameraVtable)return {};
    VerifiedImage result{{base,layout},text,data,readOnly,layout.vulkanVtable?base+layout.vulkanVtable:0};
    result.exceptions=function.table;
    const auto tlsDir=directory(IMAGE_DIRECTORY_ENTRY_TLS);
    IMAGE_TLS_DIRECTORY64 tls{};
    if(tlsDir.size>=sizeof tls&&object(base+tlsDir.rva,tls)&&data.contains(tls.AddressOfIndex-base,4))
        result.tlsIndex=tls.AddressOfIndex-base;
    const CodeView instructions{{code.get(),text.size},text.rva},constants{{ro.get(),readOnly.size},readOnly.rva};
    if(layout.d3dVtable||layout.d3dExVtable){
        resolveRenderMatrices(instructions,data,function,result.world.layout);
        result.skySelection=resolveSkySelection(instructions,constants,layout.sky,function);
        const auto parsers=Controls::cvarParsers(instructions);
        result.shadow=Controls::shadows(instructions,constants,data,layout.gxDevice,parsers,function);
        result.farClip=Controls::farClip(instructions,constants,data,parsers,function);
    }
    return result;
}
inline const VerifiedImage& verifiedImage(){
    static const auto verified=inspectImage(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)),
        static_cast<bool(*)(uintptr_t,void*,size_t)>(read));
    return verified;
}
inline const WorldImage& worldImage(){return verifiedImage().world;}

struct Scene {
    char map[64]={};
    float pose[12]={}; // world position, forward, side, up
    bool transformed=false;
};

// Reader: bool(uintptr_t address, void* output, size_t size). The proxy passes its frame-snapshot read,
// the Vulkan layer passes read() above. Every pointer is read again afterwards so a change mid-read fails.
template<class Reader> bool readSceneWith(Reader&& get,const WorldImage& image,Scene& out){
    const auto& [base,layout]=image;
    if(!base)return false;
    const auto at=[&](uintptr_t address,auto& value){return get(address,static_cast<void*>(&value),sizeof value);};
    Scene next;
    uint32_t loaded=0;
    uintptr_t frame=0,frameType=0,cam=0,camType=0,transform=0,after=0;
    if(!at(base+layout.mapLoaded,loaded)||loaded!=1||!at(base+layout.worldFrame,frame)||
       frame<0x10000||frame>UINTPTR_MAX-layout.cameraField-sizeof(cam)||
       !at(frame,frameType)||frameType!=base+layout.worldFrameVtable||
       !at(frame+layout.cameraField,cam)||cam<0x10000||cam>UINTPTR_MAX-layout.cameraTransform-sizeof(transform)||
       !at(cam,camType)||camType!=base+layout.cameraVtable||
       !at(cam+layout.cameraPose,next.pose)||!at(cam+layout.cameraTransform,transform)||
       !at(base+layout.mapName,next.map)||!at(base+layout.worldFrame,after)||after!=frame||
       !at(frame+layout.cameraField,after)||after!=cam||!at(base+layout.mapLoaded,loaded)||loaded!=1)return false;
    next.transformed=transform!=0;
    out=next;return true;
}

// The matrix on top of the Gx device's view stack. deviceVtable is the absolute vtable the device must have
// (layout.d3dVtable for the D3D9 device, VerifiedImage::vulkanDeviceVtable for the Vulkan one).
template<class Reader> bool readViewWith(Reader&& get,const WorldImage& image,uintptr_t deviceVtable,float (&rotation)[16],uintptr_t alternateVtable=0){
    const auto& [base,layout]=image;
    if(!base||(!deviceVtable&&!alternateVtable))return false;
    const auto at=[&](uintptr_t address,auto& value){return get(address,static_cast<void*>(&value),sizeof value);};
    uintptr_t device=0,type=0,after=0;
    uint32_t slot=0,slotAfter=0;
    return at(base+layout.gxDevice,device)&&device>=0x10000&&device<=UINTPTR_MAX-layout.viewStack-4*sizeof(rotation)&&
        at(device,type)&&type&&(type==deviceVtable||type==alternateVtable)&&at(device+layout.viewSlot,slot)&&slot<4&&
        get(device+layout.viewStack+sizeof(rotation)*slot,static_cast<void*>(rotation),sizeof rotation)&&
        at(base+layout.gxDevice,after)&&after==device&&at(device+layout.viewSlot,slotAfter)&&slotAfter==slot;
}

template<class Reader,size_t N> bool readSkyWith(Reader&& get,const WorldImage& image,unsigned char (&sky)[N]){
    const auto& [base,layout]=image;
    unsigned char after[N];
    return base&&layout.sky&&get(base+layout.sky,static_cast<void*>(sky),sizeof sky)&&
        get(base+layout.sky,static_cast<void*>(after),sizeof after)&&!std::memcmp(sky,after,sizeof sky);
}
} // namespace NorthlightX64World
