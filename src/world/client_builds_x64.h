#pragma once
// The northlight-client-builds.json entry for the running WowClient64.exe, shared by every x64 consumer.
#include <windows.h>
#include <bcrypt.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include "client_builds.h"

namespace NorthlightClientBuilds {
// SHA-256 of the running client's file, as lower-case hex. bcrypt.dll is loaded on demand so no module needs to link it.
inline bool clientSha256(std::string& hex){
    wchar_t exe[MAX_PATH*2]={};
    const DWORD n=GetModuleFileNameW(nullptr,exe,MAX_PATH*2);
    if(!n||n>=MAX_PATH*2)return false;
    std::ifstream in(std::filesystem::path(exe),std::ios::binary);if(!in)return false;
    const std::vector<char> bytes((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
    const HMODULE bcrypt=LoadLibraryW(L"bcrypt.dll");if(!bcrypt)return false;
    using Hash=NTSTATUS(WINAPI*)(BCRYPT_ALG_HANDLE,PUCHAR,ULONG,PUCHAR,ULONG,PUCHAR,ULONG);
    const auto hash=reinterpret_cast<Hash>(reinterpret_cast<void*>(GetProcAddress(bcrypt,"BCryptHash")));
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
// Null when the file is missing or does not list this build.
inline const Build* currentBuild(){
    static const Build* const build=[]()->const Build*{
        HMODULE self=nullptr;wchar_t path[MAX_PATH*2]={};
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(&clientSha256),&self))return nullptr;
        const DWORD n=GetModuleFileNameW(self,path,MAX_PATH*2);
        if(!n||n>=MAX_PATH*2)return nullptr;
        std::ifstream in(std::filesystem::path(path).parent_path()/"northlight-client-builds.json",std::ios::binary);if(!in)return nullptr;
        const std::string text((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
        static Build listed;
        std::string sha;
        return clientSha256(sha)&&findBuild(text,sha,listed)?&listed:nullptr;
    }();
    return build;
}
} // namespace NorthlightClientBuilds
