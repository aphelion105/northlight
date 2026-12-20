// version.dll loader stub: loads Northlight's Vulkan layer into a client started directly, with no launcher.
//
// Install it as version.dll in the client folder, with the layer in a `northlight` folder beside it (see
// scripts/package_vulkan_layer.py). The client imports VERSION.dll statically, and version.dll is not a
// KnownDLL, so this copy loads before the client's code runs. On load it adds two settings to the process
// environment, which the Vulkan loader reads when the client loads vulkan-1.dll later:
//   VK_ADD_LAYER_PATH        += <this folder>\northlight
//   VK_LOADER_LAYERS_ENABLE  += VK_LAYER_NORTHLIGHT   (loader 1.3.234+)
//   VK_INSTANCE_LAYERS       += VK_LAYER_NORTHLIGHT   (older loaders)
// It does nothing when <this folder>\northlight\northlight.vulkan.manifest.json is missing, or when
// NORTHLIGHT_DISABLE=1. It hooks nothing.
//
// Every export of the system version.dll is a trampoline: the first call loads the real DLL from the
// system folder (not from DllMain, which runs under the loader lock) and every call jumps to the real
// function, so the arguments and the return value pass through untouched, whatever the signature.
#include <windows.h>
#include <cwchar>

#define VERSION_EXPORTS(X) \
    X(GetFileVersionInfoA,0) X(GetFileVersionInfoByHandle,1) X(GetFileVersionInfoExA,2) X(GetFileVersionInfoExW,3) \
    X(GetFileVersionInfoSizeA,4) X(GetFileVersionInfoSizeExA,5) X(GetFileVersionInfoSizeExW,6) \
    X(GetFileVersionInfoSizeW,7) X(GetFileVersionInfoW,8) X(VerFindFileA,9) X(VerFindFileW,10) \
    X(VerInstallFileA,11) X(VerInstallFileW,12) X(VerLanguageNameA,13) X(VerLanguageNameW,14) \
    X(VerQueryValueA,15) X(VerQueryValueW,16)
constexpr unsigned ExportCount=17;

extern "C" {
void* nl_real[ExportCount];   // resolved targets; read by the trampolines below

// Called by a missing export (an older system version.dll): fails the way the API reports errors.
uintptr_t nl_missing(){SetLastError(ERROR_PROC_NOT_FOUND);return 0;}

void* nl_resolve(unsigned i){
#define NAME(fn,n) #fn,
    static const char* const names[ExportCount]={VERSION_EXPORTS(NAME)};
#undef NAME
    if(void* p=__atomic_load_n(&nl_real[i],__ATOMIC_ACQUIRE))return p;
    wchar_t path[MAX_PATH+16]={};
    const UINT n=GetSystemDirectoryW(path,MAX_PATH);
    void* p=nullptr;
    if(n&&n<MAX_PATH){
        wcscat(path,L"\\version.dll");
        if(HMODULE real=LoadLibraryW(path))p=reinterpret_cast<void*>(GetProcAddress(real,names[i]));
    }
    if(!p)p=reinterpret_cast<void*>(&nl_missing);
    __atomic_store_n(&nl_real[i],p,__ATOMIC_RELEASE);
    return p;
}

// Identifies this stub to the installer, so it never overwrites or removes a version.dll it did not write.
__declspec(dllexport) unsigned NorthlightLoaderVersion(){return 1;}
}

// Trampolines (x64): jump through nl_real[i]; on the first call nl_slow resolves it, keeping the four
// argument registers, then jumps. Exported by name through .drectve.
#define TRAMPOLINE(fn,n) ".globl " #fn "\n" #fn ":\n" \
    "  movq nl_real+8*" #n "(%rip),%rax\n  testq %rax,%rax\n  jz 1f\n  jmpq *%rax\n" \
    "1:\n  movl $" #n ",%r10d\n  jmp nl_slow\n"
__asm__(".text\n"
        "nl_slow:\n"
        "  pushq %rcx\n  pushq %rdx\n  pushq %r8\n  pushq %r9\n"
        "  subq $40,%rsp\n"            // shadow space; keeps the call 16-byte aligned
        "  movl %r10d,%ecx\n  callq nl_resolve\n"
        "  addq $40,%rsp\n"
        "  popq %r9\n  popq %r8\n  popq %rdx\n  popq %rcx\n"
        "  jmpq *%rax\n"
        VERSION_EXPORTS(TRAMPOLINE));
#define EXPORT(fn,n) ".ascii \" -export:" #fn "\"\n"
__asm__(".section .drectve\n" VERSION_EXPORTS(EXPORT) ".text\n");

namespace {

// Appends item to the environment list name, separated by sep, unless it is already there.
void appendEnv(const wchar_t* name,const wchar_t* item,wchar_t sep,bool caseInsensitive=true){
    wchar_t value[4096]={};
    const DWORD n=GetEnvironmentVariableW(name,value,4096);
    if(n>=4096-std::wcslen(item)-2)return;   // too long to extend safely; leave it alone
    if(n){
        for(const wchar_t* at=value;*at;){
            const wchar_t* end=std::wcschr(at,sep);
            const size_t len=end?size_t(end-at):std::wcslen(at);
            const bool equal=len==std::wcslen(item)&&(caseInsensitive?!_wcsnicmp(at,item,len):!std::wcsncmp(at,item,len));
            if(equal)return;
            if(!end)break;
            at=end+1;
        }
        const wchar_t s[2]={sep,0};
        std::wcscat(value,s);
    }
    std::wcscat(value,item);
    SetEnvironmentVariableW(name,value);
}

void enableLayer(HMODULE self){
    wchar_t flag[8]={};
    if(GetEnvironmentVariableW(L"NORTHLIGHT_DISABLE",flag,8)&&flag[0]==L'1')return;
    wchar_t dir[MAX_PATH*2]={};
    const DWORD n=GetModuleFileNameW(self,dir,MAX_PATH);
    if(!n||n>=MAX_PATH)return;
    if(wchar_t* slash=std::wcsrchr(dir,L'\\'))*slash=0;else return;
    std::wcscat(dir,L"\\northlight");
    wchar_t manifest[MAX_PATH*2+32];
    std::wcscpy(manifest,dir);std::wcscat(manifest,L"\\northlight.vulkan.manifest.json");
    if(GetFileAttributesW(manifest)==INVALID_FILE_ATTRIBUTES)return;
    appendEnv(L"VK_ADD_LAYER_PATH",dir,L';',true);
    appendEnv(L"VK_LOADER_LAYERS_ENABLE",L"VK_LAYER_NORTHLIGHT",L',',true);
    appendEnv(L"VK_INSTANCE_LAYERS",L"VK_LAYER_NORTHLIGHT",L';',false);
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE self,DWORD reason,LPVOID){
    if(reason==DLL_PROCESS_ATTACH){
        DisableThreadLibraryCalls(self);
        enableLayer(self);
    }
    return TRUE;
}
