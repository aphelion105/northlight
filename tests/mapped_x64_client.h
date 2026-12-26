#pragma once
#include "../src/world/world_context_x64_image.h"

// Load only image resources. No import resolution, entry point or on-disk
// changes. Absolute references in the PE still use the preferred base.
class MappedX64Client {
    HMODULE module=nullptr;
    uintptr_t mapped=0;
public:
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    uintptr_t base=0;

    explicit MappedX64Client(const wchar_t* path){
        using namespace NorthlightX64World;
        module=LoadLibraryExW(path,nullptr,LOAD_LIBRARY_AS_IMAGE_RESOURCE|LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE);
        if(!module)return;
        mapped=reinterpret_cast<uintptr_t>(module)&~uintptr_t(3);
        if(!read(mapped,dos)||dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<0||dos.e_lfanew>0x1000||
           !read(mapped+dos.e_lfanew,nt)||nt.Signature!=IMAGE_NT_SIGNATURE||
           nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||
           nt.OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC||
           nt.OptionalHeader.SizeOfImage>UINTPTR_MAX-nt.OptionalHeader.ImageBase)return;
        base=nt.OptionalHeader.ImageBase;
    }
    MappedX64Client(const MappedX64Client&)=delete;
    MappedX64Client& operator=(const MappedX64Client&)=delete;
    ~MappedX64Client(){if(module)FreeLibrary(module);}

    bool readBytes(uintptr_t address,void* out,size_t count) const {
        using namespace NorthlightX64World;
        return base&&ImageRange{base,nt.OptionalHeader.SizeOfImage}.contains(address,count)&&
               read(mapped+(address-base),out,count);
    }
    std::string_view section(NorthlightX64World::ImageRange range) const {
        if(!base||!NorthlightX64World::ImageRange{0,nt.OptionalHeader.SizeOfImage}.contains(range.rva,range.size))return {};
        return {reinterpret_cast<const char*>(mapped+range.rva),range.size};
    }
};
