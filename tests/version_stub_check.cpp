// Checks the version.dll loader stub (src/vklayer/version_stub.cpp) from inside a process that imports
// VERSION.dll statically, as WowClient64.exe does. Built and run by tests/test_version_stub.py with the
// stub beside the exe.
//
// It checks that the stub (not the system DLL) was loaded, that its trampolines return what the system
// version.dll returns for the same calls, and prints the loader settings the stub set, one per line:
//   VK_ADD_LAYER_PATH=..., VK_LOADER_LAYERS_ENABLE=..., VK_INSTANCE_LAYERS=...
// Exit codes: 0 all checks passed, 1 a check failed.
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <vector>

#define CHECK(cond,...) do{if(!(cond)){std::fprintf(stderr,__VA_ARGS__);std::fprintf(stderr,"\n");return 1;}}while(0)

int main(){
    HMODULE loaded=GetModuleHandleW(L"version.dll");
    CHECK(loaded,"version.dll not loaded");
    CHECK(GetProcAddress(loaded,"NorthlightLoaderVersion"),"the loaded version.dll is not the stub");

    wchar_t system[MAX_PATH+16];
    GetSystemDirectoryW(system,MAX_PATH);
    wcscat(system,L"\\version.dll");
    HMODULE real=LoadLibraryW(system);
    CHECK(real&&real!=loaded,"system version.dll not loaded separately");
    using SizeW=DWORD(WINAPI*)(LPCWSTR,LPDWORD);
    using InfoW=BOOL(WINAPI*)(LPCWSTR,DWORD,DWORD,LPVOID);
    using QueryW=BOOL(WINAPI*)(LPCVOID,LPCWSTR,LPVOID*,PUINT);
    using LanguageW=DWORD(WINAPI*)(DWORD,LPWSTR,DWORD);
    auto realSize=reinterpret_cast<SizeW>(GetProcAddress(real,"GetFileVersionInfoSizeW"));
    auto realInfo=reinterpret_cast<InfoW>(GetProcAddress(real,"GetFileVersionInfoW"));
    auto realLanguage=reinterpret_cast<LanguageW>(GetProcAddress(real,"VerLanguageNameW"));

    // Through the import table, so through the stub's trampolines.
    wchar_t kernel[MAX_PATH+16];
    GetSystemDirectoryW(kernel,MAX_PATH);
    wcscat(kernel,L"\\kernel32.dll");
    DWORD handle=0;
    const DWORD size=GetFileVersionInfoSizeW(kernel,&handle);
    CHECK(size&&size==realSize(kernel,&handle),"GetFileVersionInfoSizeW: %lu",size);
    std::vector<char> mine(size),theirs(size);
    CHECK(GetFileVersionInfoW(kernel,0,size,mine.data())&&realInfo(kernel,0,size,theirs.data()),"GetFileVersionInfoW failed");
    VS_FIXEDFILEINFO* a=nullptr;VS_FIXEDFILEINFO* b=nullptr;UINT la=0,lb=0;
    auto realQuery=reinterpret_cast<QueryW>(GetProcAddress(real,"VerQueryValueW"));
    CHECK(VerQueryValueW(mine.data(),L"\\",reinterpret_cast<void**>(&a),&la)&&realQuery(theirs.data(),L"\\",reinterpret_cast<void**>(&b),&lb),
          "VerQueryValueW failed");
    CHECK(la==lb&&!std::memcmp(a,b,la)&&a->dwSignature==0xFEEF04BD,"fixed file info differs");
    wchar_t l1[64]={},l2[64]={};
    CHECK(VerLanguageNameW(0x409,l1,64)==realLanguage(0x409,l2,64)&&!wcscmp(l1,l2),"VerLanguageNameW differs");
    // Errors pass through too.
    SetLastError(0);
    CHECK(GetFileVersionInfoSizeW(L"C:\\no\\such\\file.dll",&handle)==0&&GetLastError()!=0,"error not passed through");

    for(const wchar_t* name:{L"VK_ADD_LAYER_PATH",L"VK_LOADER_LAYERS_ENABLE",L"VK_INSTANCE_LAYERS"}){
        wchar_t value[4096]={};
        GetEnvironmentVariableW(name,value,4096);
        std::printf("%ls=%ls\n",name,value);
    }
    return 0;
}
