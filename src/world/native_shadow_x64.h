#pragma once
#include "../core/native_shadow_control.h"
#include "world_context_x64_image.h"
#include <cstdint>
#include "native_shadow_builds.h"

#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
#include <bcrypt.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#endif

namespace NorthlightNativeShadowControl {
#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
struct X64ShadowFields {std::uintptr_t quality=0,dirty=0,cvar=0;};
// SHA-256 of the running client's file, as lower-case hex. bcrypt.dll is loaded on demand so no module needs to link it.
inline bool clientSha256(std::string& hex){
    wchar_t exe[MAX_PATH*2]={};
    const DWORD n=GetModuleFileNameW(nullptr,exe,MAX_PATH*2);
    if(!n||n>=MAX_PATH*2)return false;
    std::ifstream in(std::filesystem::path(exe),std::ios::binary);if(!in)return false;
    const std::vector<char> bytes((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
    const HMODULE bcrypt=LoadLibraryW(L"bcrypt.dll");if(!bcrypt)return false;
    using Hash=NTSTATUS(WINAPI*)(BCRYPT_ALG_HANDLE,PUCHAR,ULONG,PUCHAR,ULONG,PUCHAR,ULONG);
    const auto hash=reinterpret_cast<Hash>(GetProcAddress(bcrypt,"BCryptHash"));
    unsigned char digest[32];
    const bool ok=hash&&!bytes.empty()&&bytes.size()<=0xffffffffu&&
        hash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),ULONG(bytes.size()),digest,sizeof digest)>=0;
    FreeLibrary(bcrypt);
    if(!ok)return false;
    static const char digits[]="0123456789abcdef";hex.clear();
    for(const auto b:digest){hex+=digits[b>>4];hex+=digits[b&15];}
    return true;
}
// The entry for this client in northlight-client-builds.json beside the module holding this code, read once at start.
inline bool listedBuild(BuildFields& out){
    HMODULE self=nullptr;wchar_t path[MAX_PATH*2]={};
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&listedBuild),&self))return false;
    const DWORD n=GetModuleFileNameW(self,path,MAX_PATH*2);
    if(!n||n>=MAX_PATH*2)return false;
    std::ifstream in(std::filesystem::path(path).parent_path()/"northlight-client-builds.json",std::ios::binary);if(!in)return false;
    const std::string text((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
    std::string sha;
    return clientSha256(sha)&&findBuild(text,sha,out);
}
inline const X64ShadowFields& x64Fields(){
    static const X64ShadowFields fields=[]()->X64ShadowFields{
        const auto& image=NorthlightX64World::verifiedImage();
        const auto base=image.world.base;
        IMAGE_DOS_HEADER dos{};
        IMAGE_NT_HEADERS64 nt{};
        if(!base||!NorthlightX64World::read(base,dos)||!NorthlightX64World::read(base+dos.e_lfanew,nt))return {};
        using NorthlightX64World::CodeProof;
        // extShadowQuality registration, mode setter, dirty processing and
        // the producer's level-zero exit. The newer build inlines map cleanup.
        constexpr CodeProof original[]={
            {0x6bc148,72,UINT64_C(0x7ba88348f7a86cf1)}, {0x2675c7,21,UINT64_C(0x8b87c2c14c525390)},
            {0x267638,39,UINT64_C(0x75413e981bf90592)}, {0x26769b,24,UINT64_C(0x91a001b43a5c8ebf)}};
        constexpr CodeProof updated[]={
            {0x87e4d8,72,UINT64_C(0x89bd7b744714a9e6)}, {0x87d8b0,65,UINT64_C(0x16fc725dbcc61496)},
            {0x307bae,21,UINT64_C(0x997a5ad74cf21b1d)}, {0x307c48,23,UINT64_C(0x92cd1ffaafc94b0b)},
            {0x307d4e,15,UINT64_C(0x7df0f2349ffbc5b5)}, {0x307d99,23,UINT64_C(0x55ba0af536e67504)}};
        const auto match=[&](const auto& proof,X64ShadowFields rva)->X64ShadowFields{
            if(!image.data.contains(rva.quality,4)||!image.data.contains(rva.dirty,4)||
               !image.data.contains(rva.cvar,sizeof(uintptr_t)))return {};
            for(const auto& part:proof)if(!image.text.contains(part.rva,part.size))return {};
            if(!NorthlightX64World::verifyCode(base,proof))return {};
            return {base+rva.quality,base+rva.dirty,base+rva.cvar};
        };
        // A build listed in the JSON beside this module is identified by the SHA-256 of its executable.
        if(BuildFields listed;listedBuild(listed)){
            const auto fields=match(listed.proofs,{listed.quality,listed.dirty,listed.cvar});
            if(fields.quality)return fields;
        }
        if(nt.FileHeader.TimeDateStamp==0x6b05ba65&&nt.OptionalHeader.SizeOfImage==0x1edf000)
            return match(original,{0x1926bcc,0xe22474,0x1b73450});
        if(nt.FileHeader.TimeDateStamp==0x6b0dd6ba&&nt.OptionalHeader.SizeOfImage==0x21a7000)
            return match(updated,{0x1c0d764,0x10ff8cc,0x1e58110});
        return {};
    }();
    return fields;
}
#endif
#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
template<class Read> State sampleX64(Read read){
    const auto& fields=x64Fields();
    State result;
    uintptr_t cvar=0;
    constexpr uintptr_t NumericValue=0x54;
    if(!fields.quality||!read(fields.cvar,&cvar,sizeof cvar)||cvar<0x10000||cvar>UINTPTR_MAX-NumericValue-4||(cvar&7)||
       !read(cvar+NumericValue,&result.configured,sizeof result.configured)||result.configured>5||
       !read(fields.quality,&result.runtime,sizeof result.runtime)||result.runtime>5||
       !read(fields.dirty,&result.pending,sizeof result.pending)||result.pending>1)return {};
    result.readable=true;return result;
}
#endif
} // namespace NorthlightNativeShadowControl
