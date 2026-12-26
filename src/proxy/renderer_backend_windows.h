#pragma once

#ifdef NORTHLIGHT_BUILD_INFO_EXTERN  // defined by the build_info.cpp that scripts/build_renderer.py generates
extern const char northlight_source_id[];
extern const char northlight_build_utc[];
#define NORTHLIGHT_SOURCE_ID northlight_source_id
#define NORTHLIGHT_BUILD_UTC northlight_build_utc
#endif

static void configureDxvkCompatibility(const NorthlightBackendLoader::Inspection& info,bool disableFse,bool latencyX86,bool latencySleep){
    // Do not edit dxvk.conf or global launcher/Wine settings. Only this client
    // process receives the required D3D9 compatibility options. Explicit
    // DXVK_CONFIG assignments remain last and can override them for diagnosis.
    static bool applied=false;if(applied)return;applied=true;
    try {
        const DWORD needed=GetEnvironmentVariableA("DXVK_CONFIG",nullptr,0);
        std::string existing;
        if(needed){
            std::vector<char> buffer(size_t(needed)+1);
            const DWORD copied=GetEnvironmentVariableA("DXVK_CONFIG",buffer.data(),DWORD(buffer.size()));
            if(copied>=buffer.size()){logf("DXVK compatibility configuration changed concurrently; defaults not applied");return;}
            existing.assign(buffer.data(),copied);
        }
        const auto combined=NorthlightDxvkCompatibility::config(existing,disableFse,latencyX86,latencySleep);
        const BOOL set=SetEnvironmentVariableA("DXVK_CONFIG",combined.c_str());
        // DXVK 1.10.x reads only dxvk.conf/DXVK_CONFIG_FILE: the variable is then inert.
        // 0.3.189: DXVK 2.x reads cachedDynamicBuffers, >=3.0 cachedWriteOnlyBuffers; each ignores the other's key.
        logf("DXVK compatibility process defaults applied=%u vendor=1002 cachedDynamicBuffers(2.x)=True cachedWriteOnlyBuffers(>=3.0)=True descriptorHeap=False explicitInlineOverrides=%u dxvk=%s DXVK_CONFIG supported=%u",
             unsigned(set!=FALSE),unsigned(!existing.empty()),info.dxvkVersion.empty()?"unknown":info.dxvkVersion.c_str(),unsigned(info.dxvkConfigEnv));
        if(disableFse)logf("DXVK%d engine-name FSE forced=False process-config-applied=%u",NorthlightBackend::dxvkMajor(info.dxvkVersion),unsigned(set!=FALSE));
        if(latencyX86)logf("DXVK x86 pacing defaults applied=%u",
            unsigned(set!=FALSE&&combined.find("d3d9.maxFrameLatency=1;")!=std::string::npos));
    }catch(...){logf("DXVK compatibility defaults unavailable: allocation failure");}
}
// Win32 adapter for NorthlightBackendLoader; optional DXVK-only import redirect.
struct Win32BackendSys {
    using Module=HMODULE;
    NorthlightBackend::Kind kind;std::wstring selfPath;BY_HANDLE_FILE_INFORMATION selfId={};bool haveSelfId=false;
    bool engineNameWorkaround=false,presentWaitWorkaround=false;
    static bool fileId(const std::wstring& path,BY_HANDLE_FILE_INFORMATION& info,unsigned long& error){
        HANDLE h=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE){error=GetLastError();return false;}
        const bool ok=GetFileInformationByHandle(h,&info)!=FALSE;if(!ok)error=GetLastError();CloseHandle(h);
        return ok&&!(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY);
    }
    explicit Win32BackendSys(NorthlightBackend::Kind k):kind(k){
        wchar_t path[MAX_PATH*2]={};const DWORD n=GetModuleFileNameW(selfModule,path,MAX_PATH*2);
        if(n&&n<MAX_PATH*2)selfPath=path;
        unsigned long error=0;haveSelfId=!selfPath.empty()&&fileId(selfPath,selfId,error);
    }
    const std::wstring& self(){return selfPath;}
    std::wstring full(const std::wstring& path){
        wchar_t out[MAX_PATH*2]={};const DWORD n=GetFullPathNameW(path.c_str(),MAX_PATH*2,out,nullptr);
        return n&&n<MAX_PATH*2?std::wstring(out):std::wstring();
    }
    int identity(const std::wstring& path,unsigned long& error){
        BY_HANDLE_FILE_INFORMATION info={};if(!fileId(path,info,error))return -1;
        return haveSelfId&&info.dwVolumeSerialNumber==selfId.dwVolumeSerialNumber&&info.nFileIndexHigh==selfId.nFileIndexHigh&&info.nFileIndexLow==selfId.nFileIndexLow;
    }
    bool read(const std::wstring& path,std::vector<unsigned char>& bytes){
        HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE)return false;
        LARGE_INTEGER size={};DWORD got=0;
        bool ok=GetFileSizeEx(h,&size)&&size.QuadPart>0&&size.QuadPart<=(64ll<<20);
        if(ok){try{bytes.resize(size_t(size.QuadPart));}catch(...){ok=false;}}
        ok=ok&&ReadFile(h,bytes.data(),DWORD(bytes.size()),&got,nullptr)&&got==bytes.size();
        CloseHandle(h);return ok;
    }
    void beforeLoad(const std::wstring&,const NorthlightBackendLoader::Inspection& info){
        // 0.3.175: DXVK_ASYNC is left to the runtime (WoWSilicon enables it). Async forks may skip a
        // draw while a pipeline compiles; the user test showed far fewer hitches, so it is not forced off.
        // Only Backend=dxvk/dxvk2 (the Windows package's DXVK: 3.2 default, 2.7.1 as dxvk2) gets the
        // vendor/buffer defaults; legacy (the macOS WoWSilicon DXVK) keeps today's runtime unchanged.
        const bool requested=GetPrivateProfileIntW(L"Renderer",L"DxvkEngineNameWorkaround",0,(std::wstring(rootPath)+L"northlight-renderer.ini").c_str())==1;
        const HMODULE ntdll=GetModuleHandleW(L"ntdll.dll");
        const bool wine=ntdll&&GetProcAddress(ntdll,"wine_get_version");
        // Both bundled runtimes identify as "DXVK" to the Windows Vulkan driver.
        const int major=NorthlightBackend::dxvkMajor(info.dxvkVersion);
        engineNameWorkaround=requested&&NorthlightBackend::isPackagedDxvk(kind)&&info.dxvk&&!wine&&
            (major==3||info.dxvkVersion=="v2.7.1");
        const bool presentWaitRequested=GetPrivateProfileIntW(L"Renderer",L"DxvkPresentWaitWorkaround",1,(std::wstring(rootPath)+L"northlight-renderer.ini").c_str())!=0;
        presentWaitWorkaround=presentWaitRequested&&NorthlightBackend::isPackagedDxvk(kind)&&info.dxvk&&NorthlightBackend::auditedDxvk3(info.dxvkVersion)&&!wine;
        if(requested&&info.dxvk)logf("DXVK%d engine-name requested=1 eligible=%u wine=%u backend=%s version=%s",major,unsigned(engineNameWorkaround),unsigned(wine),NorthlightBackend::name(kind),info.dxvkVersion.c_str());
        const bool latencyX86=sizeof(void*)==4&&NorthlightBackend::auditedDxvk3(info.dxvkVersion)&&!wine;
        // DXVK 3.2 removed dxvk.latencySleep (and its frame limiter);
        const bool latencySleep=false;
        if(NorthlightBackend::isPackagedDxvk(kind))configureDxvkCompatibility(info,engineNameWorkaround,latencyX86,latencySleep);
    }
    HMODULE load(const std::wstring& path,unsigned long& error){
        HMODULE m=LoadLibraryW(path.c_str());error=m?0:GetLastError();
        if(m&&(engineNameWorkaround||presentWaitWorkaround))logf("DXVK compatibility import status=%s engine-name=%u present-wait=%u",NorthlightDxvkEngineName::install(m,&logf,engineNameWorkaround,presentWaitWorkaround),unsigned(engineNameWorkaround),unsigned(presentWaitWorkaround));
        return m;
    }
    bool isSelf(HMODULE m){return m==selfModule;}
    void* proc(HMODULE m,const char* name){FARPROC f=GetProcAddress(m,name);void* p=nullptr;static_assert(sizeof(p)==sizeof(f));std::memcpy(&p,&f,sizeof p);return p;}
    bool ownedBySelf(void* address){
        HMODULE owner=nullptr;
        return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,static_cast<LPCWSTR>(address),&owner)&&owner==selfModule;
    }
    void release(HMODULE m){FreeLibrary(m);}
};
static std::wstring systemDirectory(){
    wchar_t dir[MAX_PATH]={};const UINT n=GetSystemDirectoryW(dir,MAX_PATH);
    return n&&n<MAX_PATH-10?std::wstring(dir):std::wstring();
}
static std::wstring systemD3d9(){return NorthlightBackend::defaultPath(NorthlightBackend::Kind::Native,L"",systemDirectory());}
// The narrow CRT can reject a whole %ls log line in the default C locale.
// Keep path conversion local to diagnostics. Never change the game locale.
static std::string backendLogPath(std::wstring_view path) noexcept {
    try{return NorthlightFiles::pathUtf8(path);}
    catch(...){return {};}
}
static void logAttempts(const std::vector<NorthlightBackendLoader::Attempt>& attempts){
    for(const auto& a:attempts)
        logf("BACKEND candidate=%s result=%s error=%lu ours=%u dxvk=%s DXVK_CONFIG=%u scanned=%u",backendLogPath(a.path).c_str(),NorthlightBackendLoader::name(a.outcome),
             a.error,unsigned(a.info.ours),a.info.dxvk?(a.info.dxvkVersion.empty()?"yes":a.info.dxvkVersion.c_str()):"no",unsigned(a.info.dxvkConfigEnv),unsigned(a.info.read));
}
// Host exe path only: nothing depends on which wow.exe runs (not read, not hashed).
static void logHostExecutable(const std::wstring& selfPath){
    wchar_t exe[MAX_PATH*2]={};const DWORD n=GetModuleFileNameW(nullptr,exe,MAX_PATH*2);
    logf("HOST exe=%s module=%s; executable is never modified",backendLogPath(n&&n<MAX_PATH*2?exe:L"(unknown)").c_str(),
         backendLogPath(selfPath).c_str());
}
static std::string fileSha(const std::wstring& path){
    std::vector<unsigned char> bytes;Win32BackendSys sys(NorthlightBackend::Kind::Invalid);
    if(!sys.read(path,bytes))return "unreadable";
    NorthlightBackendLoader::Sha256 h;h.update(bytes.data(),bytes.size());return h.hex();
}
// Where this proxy sits and how the game reached it; the game-folder d3d9.dll
// (WoWSilicon's DXVK on macOS) against the backend copy that is actually used.
static void logProxyPlacement(Win32BackendSys& sys,const std::wstring& root,const NorthlightBackendLoader::Attempt& backendAttempt,bool loaded){
#ifdef NORTHLIGHT_REPLAY_STAND
    (void)backendAttempt;(void)loaded;
    logf("PROXY module=%s root=%s (stand module directory)",backendLogPath(sys.selfPath).c_str(),backendLogPath(root).c_str());
    return;
#endif
    const auto where=NorthlightBackend::location(sys.selfPath,root);
    std::vector<unsigned char> dlls;const bool listed=sys.read(root+L"dlls.txt",dlls)&&NorthlightBackend::dllsListed(std::string(dlls.begin(),dlls.end()));
    logf("PROXY module=%s root=%s (host exe directory) location=%s dlls.txt entry mods/d3d9.dll=%u",
         backendLogPath(sys.selfPath).c_str(),backendLogPath(root).c_str(),NorthlightBackend::name(where),unsigned(listed));
    if(where==NorthlightBackend::Location::Other)logf("PROXY WARNING: this module is neither <game>\\d3d9.dll nor <game>\\mods\\d3d9.dll; config, logs and world-cache are read from the host exe directory");
    const std::wstring game=root+L"d3d9.dll";unsigned long error=0;const int id=sys.identity(game,error);
    if(id<0){logf("GAME d3d9.dll absent (error=%lu)",error);return;}
    if(id>0){logf("GAME d3d9.dll = this proxy");return;}
    const std::string gameSha=fileSha(game);
    logf("GAME d3d9.dll sha256=%s backend sha256=%s match=%u",gameSha.c_str(),loaded?backendAttempt.info.sha256.c_str():"(none)",unsigned(loaded&&gameSha==backendAttempt.info.sha256));
    if(loaded&&gameSha!=backendAttempt.info.sha256)
        logf("GAME WARNING: the game-folder d3d9.dll differs from the backend copy (launcher update or backend switch?). The renderer keeps using %s.",backendLogPath(backendAttempt.path).c_str());
}
#if !defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
static void configureClientEngine(const wchar_t* config){
    const auto* mode=NorthlightEngine::configure(config);
    logf("ENGINE mode=%s restart-required=1",mode);
    if(!NorthlightEngine::enabled())return;
    // The Win32 producer can read M2 batch arguments only for this Gx ABI.
#if defined(__i386__)
    if(GetModuleHandleW(nullptr)==reinterpret_cast<HMODULE>(0x400000)){
        unsigned char code[0x860];
        const auto matches=[&](uintptr_t at,size_t n,const char* hash){
            return NorthlightBlpMipGuard::read(at,code,n)&&NorthlightBlpMipGuard::digest(code,n,hash);
        };
        NorthlightM2Draw::verifiedClient=
            matches(0x6a3620,0xb8,"c293ff9e4d0288696e1f8fe025cc4277d48b9d1ad72dd6a216567a8210d4c953")&&
            matches(NorthlightM2Palette::Entry,NorthlightM2Palette::Size,NorthlightM2Palette::Signature)&&
            matches(0x823a5a,0x30,"24ff37d906e2f5cdef5f90fa35c123ce1ac42f7c2e6a8120e160fb0712eba277");
        NorthlightM2Draw::verifiedGroupedClient=NorthlightM2Draw::verifiedClient&&
            matches(0x820ae0,0x453,"6cd94ee64da063a67271a38a55dca3b40003886cbff9bbad0cbc20ff1ebf4ccb")&&
            matches(0x823a93,0x18,"63ad4bd96a78114038587b5d367cf3de8cce3560c9352225008fda45987ffc68")&&
            matches(0x823c90,0x18,"142c614851d9543e81679783a692b24ece86fe0087e1ebf2799e707bf8b5f000");
        NorthlightGx12340::verifiedParticleUpload=
            matches(0x68fa60,0xa7,"4d06ccc7032a4c3a06099268bee04a9facde901d9f54d695d58d4b9021ea700c")&&
            matches(0x6c48d0,0x3fa,"4e8c11f413a3f8ae9686be95cb9dd485af1092c6f8fc7bd9689e74a9233173e2")&&
            matches(0x683180,0x20,"17bbde89166811035bec07784e6183587d1d33e7ae98523d269ac1fb1ecee3bb");
        NorthlightWorldBatch12340::verifiedWmo=NorthlightM2Draw::verifiedClient&&
            matches(0x7a9380,0x860,"ce2f2f0a4cade956d5ec203d16d5505ad7bd8f1963b7f052da6d4b4ab5a58f68")&&
            matches(0x7ab760,0x356,"5df5639265efc1c65d359dec4beeaa3c6223d652fa5f87a56549b9e652cd8567")&&
            matches(0x7f9430,0x42,"6be6cd9b74dc0e1e30fec43b365ec72c1bba601fb62354a17492a62c4b9bb6d9");
        NorthlightWorldBatch12340::verifiedAdt=NorthlightM2Draw::verifiedClient&&
            matches(0x7d2d70,0x214,"63b90045d33544e023b73333e868d9a386544a9e4d904cf1fad5d984cc678612")&&
            matches(0x798a94,0x12,"80e48e395535cbbfefee97db1be64b000c07bd3e91df87b47c9d7eb7aee595d0");
        NorthlightWorldBatch12340::verifiedAdtBounds=NorthlightWorldBatch12340::verifiedAdt&&
            matches(0x7c3a10,0x128,"b4600216770897b5d141c928c10dc38dfb3fb5f481b6475654d12a34c581600b")&&
            matches(0x7c5220,0x21b,"c45dca08d19bf27998fef1a7e0055b06b29a8bf713ca44ea8b987903dd795455")&&
            matches(0x7c64b0,0x81,"c81b7c8fc4e341ab5a3ff78fc0bc4fe3eb9a39ec31493686aab7793fbb12a843")&&
            matches(0x7d02c0,0x1db,"ed31466e82168befb76c3e2a49b1bb4a42ce764fd3fdb95be57b6aba52a4a3ee")&&
            matches(0x7d3f70,0x50,"c30d85780e954ce4e33fec7974630000321523b6f7252fe1f5ea8bdc74b71c78");
    }
    NorthlightCrowd::defaults=NorthlightCrowd::select(NorthlightEngine::accelerated(),NorthlightM2Draw::verifiedClient,
        NorthlightBackend::isPackagedDxvk(selectedBackend)&&!useWineVirtualMemoryBias(),
        [](const char* name){return std::getenv(name);});
    logf("NATIVE_M2 client12340=%u",unsigned(NorthlightM2Draw::verifiedClient));
    logf("NATIVE_M2 groupedClient12340=%u",unsigned(NorthlightM2Draw::verifiedGroupedClient));
    logf("NATIVE_PARTICLE_UPLOAD client12340=%u",unsigned(NorthlightGx12340::verifiedParticleUpload));
    logf("NATIVE_WORLD_BATCH wmo12340=%u adt12340=%u",unsigned(NorthlightWorldBatch12340::verifiedWmo),unsigned(NorthlightWorldBatch12340::verifiedAdt));
    logf("NATIVE_ADT_BOUNDS client12340=%u",unsigned(NorthlightWorldBatch12340::verifiedAdtBounds));
#endif
    // Install before loading the backend (and its worker threads), outside
    // DllMain. This one-shot guard has no callbacks into the proxy after unload.
    const bool blpGuard=GetPrivateProfileIntW(L"Renderer",L"BlpMipGuard",1,config)!=0;
    const char* blpStatus=blpGuard?NorthlightBlpMipGuard::install():"disabled";
    logf("BLP mip guard status=%s runtime-only=1 limit=allocated-dimensions/16 files-written=0",blpStatus);
    const bool lightStay=GetPrivateProfileIntW(L"Renderer",L"NativeLightStay",1,config)!=0;
    logf("NATIVE light stay status=%s requested=%u runtime-only=1 files-written=0 restart-required=1",NorthlightNativeLightStay::install(lightStay),unsigned(lightStay));
#ifdef NORTHLIGHT_M2_PRODUCER
    // Take all signatures before the separate light and palette adapters.
    const auto producer=NorthlightModelGroup::requested();
    const bool verifiedProducer=producer!=NorthlightModelGroup::Mode::Off&&NorthlightEngine::accelerated()&&
        NorthlightM2Draw::verifiedClient&&NorthlightModelGroup::compatible();
#endif
    const bool moreLights=GetPrivateProfileIntW(L"Renderer",L"NativeMoreLights",1,config)!=0;
    logf("NATIVE more lights status=%s requested=%u max=8 runtime-only=1 files-written=0 shader-path=1",NorthlightNativeMoreLights::install(moreLights),unsigned(moreLights));
#if defined(__i386__) || defined(_M_IX86)
    NorthlightParticleQuads::report=[](const char* text){logf("%s",text);};
    NorthlightParticleQuads::fullTracks=NorthlightEngine::accelerated()&&NorthlightParticleQuads::verifiedTracks();
    logf("M2 particle quads status=%s runtime-only=1 files-written=0 fullTracks=%u",NorthlightParticleQuads::install(),
         unsigned(NorthlightParticleQuads::fullTracks));
    const auto* particleStep=NorthlightParticleStep::install();
    logf("M2 particle step status=%s runtime-only=1 files-written=0",particleStep);
    if(!std::strcmp(particleStep,"active")&&NorthlightEmitterMotion::supported(NorthlightEngine::accelerated()))
        NorthlightM2Workers::finish=&NorthlightEmitterMotion::finish;
    logf("M2 palette status=%s runtime-only=1 files-written=0",NorthlightM2Palette::install());
    NorthlightM2Workers::report=[](const char* text){logf("%s",text);};
    const auto* workers=NorthlightM2Workers::install();
    logf("M2 workers status=%s lanes=%u runtime-only=1 files-written=0",workers,NorthlightM2Workers::lanes);
    logf("M2 emitter groups status=%s motion=%u runtime-only=1 files-written=0 crowdDefaults=%u",NorthlightParticleGroups::install(GetModuleHandleW(nullptr),{},NorthlightEngine::accelerated()),
        unsigned(NorthlightM2Workers::finish&&NorthlightM2Workers::lanes),unsigned(NorthlightCrowd::defaults));
    // Emitter validation covers the whole unmodified scene pass,
    // including the model producer's call site. The producer validates
    // only its own inner call. Keep both independent checks intact.
#ifdef NORTHLIGHT_M2_PRODUCER
    if(producer!=NorthlightModelGroup::Mode::Off)
        logf("M2 producer status=%s runtime-only=1 restart-required=1",
             verifiedProducer?NorthlightModelGroup::install(producer):"unsupported");
#endif
    NorthlightM2Sort::report=[](const char* text){logf("%s",text);};
    const auto* sortStatus=NorthlightM2Sort::install(GetModuleHandleW(nullptr),{},NorthlightEngine::accelerated());
    logf("M2 sort status=%s runtime-only=1 files-written=0 materialKeys=%u",sortStatus,unsigned(NorthlightM2Sort::materialKeys));
    NorthlightCrowdLights::report=[](const char* text){logf("%s",text);};
#endif
    const auto* glueStatus=NorthlightGlueLighting::install();
    logf("GLUE lighting selection status=%s scene-source-priority=1 receivers=background+character+pet slots=4+4 deduplicated=1 runtime-only=1",glueStatus);
#if defined(__i386__) || defined(_M_IX86)
    logf("CROWD lighting packedGrid=%u nativeRanking=1",unsigned(NorthlightCrowdLights::extra&&
        (!std::strcmp(glueStatus,"active")||!std::strcmp(glueStatus,"already-active"))));
#endif
#if defined(__i386__)
    if(NorthlightEngine::accelerated()){
        logf("ENGINE math constants=%s",NorthlightRenderMath::constants());
    }
#endif
}
#endif

static HMODULE backend() {
    static HMODULE cached=[]() -> HMODULE {
    ensureRootPath();
#ifdef NORTHLIGHT_REPLAY_STAND
    if(!rootPath[0])return nullptr; // Never consult the original game folder or current directory.
#endif
    wchar_t config[MAX_PATH]={},value[64]={},custom[MAX_PATH]={};
    swprintf(config,MAX_PATH,L"%lsnorthlight-renderer.ini",rootPath);
    DWORD attrs=GetFileAttributesW(config),configError=GetLastError();
    bool exists=attrs!=INVALID_FILE_ATTRIBUTES;
    GetPrivateProfileStringW(L"Renderer",L"Backend",L"",value,64,config);
    GetPrivateProfileStringW(L"Renderer",L"BackendPath",L"",custom,MAX_PATH,config);
#ifdef _WIN64
    selectedBackend=value[0]?NorthlightBackend::parse(value,exists):NorthlightBackend::Kind::Native;
#else
    selectedBackend=NorthlightBackend::parse(value,exists);
#endif
    if(!exists&&configError!=ERROR_FILE_NOT_FOUND&&configError!=ERROR_PATH_NOT_FOUND)
        selectedBackend=NorthlightBackend::Kind::Invalid;
    const auto configured=selectedBackend;
    const auto simd=NorthlightSimd::support();
    logf("CPU SIMD available=%s selected=%s",NorthlightSimd::name(simd.available),NorthlightSimd::name(simd.selected));
#if defined(_WIN64)
    logf("NORTHLIGHT X64 D3D9: live 12340 memory and hooks disabled");
    // The client can release its adapter-probe reference before reopening
    // this DLL for rendering. Keep the proxy resident with its backend.
    HMODULE pinned=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
                          reinterpret_cast<LPCWSTR>(selfModule),&pinned)){
        logf("X64 D3D9 proxy lifetime initialization failed error=%lu",GetLastError());
        return nullptr;
    }
#elif !defined(NORTHLIGHT_REPLAY_STAND)
    const auto artInputs=NorthlightArtInputs::check(rootPath);
    logf("ART INPUTS status=%s path=%s",artInputs.status,backendLogPath(artInputs.path).c_str());
    if(artInputs.blocked){
        const auto text=NorthlightArtInputs::message(artInputs);
        MessageBoxW(nullptr,text.c_str(),L"Northlight - rebuild required",MB_OK|MB_ICONWARNING|MB_SETFOREGROUND);
        ExitProcess(ERROR_BAD_ENVIRONMENT);
    }
    configureClientEngine(config);
#if defined(__i386__) && !defined(_WIN64)
    if(memmapEnabled()&&GetModuleHandleW(nullptr)==reinterpret_cast<HMODULE>(0x400000)){
        // Build 12340's static CRT saves HeapCreate's result in this global.
        // Verify both its initialization and a HeapAlloc consumer before
        // sampling the handle once. The sampler only compares enumerated roots.
        unsigned char bytes[64];HANDLE heap=nullptr;
        const auto verified=[&](uintptr_t address,const char* hash){
            return NorthlightBlpMipGuard::read(address,bytes,sizeof bytes)&&NorthlightBlpMipGuard::digest(bytes,sizeof bytes,hash);
        };
        if(verified(0x40e310,"a45d3b3135c973bdda905de2fbc202d1f522e8cdf976361c8fb638e238a19340")&&
           verified(0x413350,"8286c28e98f910fa9b41a3813d5a2b72756fa32ec5df5a4baafd0b8ff83bfd38")&&
           NorthlightBlpMipGuard::read(0xb31684,&heap,sizeof heap)&&heap&&heap!=GetProcessHeap())
            NorthlightMemMap::Detail::clientRuntimeHeap=heap;
        logf("MEMMAP client-runtime module=Wow.exe allocator=CRT source=verified-global heap=%p verified=%u",NorthlightMemMap::Detail::clientRuntimeHeap,unsigned(NorthlightMemMap::Detail::clientRuntimeHeap!=nullptr));
    }
#endif
#else
    logf("BLP mip guard status=disabled-imported-replay runtime-only=1 files-written=0");
#endif
    Win32BackendSys sys(configured);
    const std::wstring root(rootPath),system=systemD3d9(),overridden=NorthlightBackend::overridePath(custom,root);
    const auto candidates=NorthlightBackend::candidates(configured,overridden,root,systemDirectory());
    NorthlightBackendLoader::Result<HMODULE> result=NorthlightBackendLoader::load(sys,candidates,system);
    HMODULE module=result.module;
    memmapProcess("backend-loaded",0); /* task 42 (MEMMAP): right after the backend DLL load, before Direct3DCreate9 and any backend CreateDevice; diffs against pre-create/create */
    const auto& last=result.attempts.empty()?NorthlightBackendLoader::Attempt{}:result.attempts.back();
    // Only DXVK keeps the legacy (unchecked, no RESZ dummy draw) rules; every
    // other runtime, including the system fallback, gets the native rules.
    if(module&&(result.fallback||(configured==NorthlightBackend::Kind::Legacy&&!last.info.dxvk)))selectedBackend=NorthlightBackend::Kind::Native;
    const auto selectedPath=backendLogPath(last.path);
    logf("Northlight renderer 0.4.1; reference sun look (sun glow hue from native/sunHalo band, soft-shoulder glare, veil, sun-tinted haze), native sun/moon suppressed (F1b), lamps dimmed to 30 pct in direct sun, native moon02 skipped by texture identity, no game bytes in the DLL, MEMREAD self-read profile (RenderProfile), soft sun removal in shadow, jump-stable shadow anchor, geometry coverage hold with travel lead, steadier animated shadow edges (near 5x5 tent, still-camera shadow history), native blob shadows kept at BlobShadowStrength (faint texture under modulate blend), bilinear lighting history, near capture reserve for the player and companions, remembered rigid prop shadows (drawn-by-game states, windowed held), AO and bloom folded into the world composite, ground normals reject object tops, both wide samples, batched celestial terrain mask, DXVK async left to the runtime, render-thread terrain upload and rigid bookkeeping trims, moon without the horizon stall, art layer bands retimed to the sun and moon, actor prepare on a worker, trimmed prepare handoff, in-place capture constants, gate thread census, predicted snapshot lookups, word-wise memcmp, owner-thread gate elision; abandoned-frame prepare quarantine; removal smoothing on matching normals in its own pass (35/50 degree gate); per-frame draw gates; translucent depth census; early depth for translucent actors; DXVK 3.2 default, dxvk2 (2.7.1) by choice only, no automatic fallback; AO depth texel snap; shadow cascades follow camera zoom and collision; reduced terrain shadow reach under address-space pressure; command-stream replay thread; draw-hook lookup caches; lighter replay retire; fresh texture shadows evict only stale keeps; soft local-light cap with fades; blended GI re-publication; Forever-style rain (storm light bands, weather draw detection); moving fog clouds; GPU budget control; frames ahead and frame skipping in the command stream; replay jobs; AO denoise pass; rain mask (MRT, depth scrub), effect boundary at the UI in rain; UI boundary fallback for font mods; TestCooperativeLevel answered on the game thread; large buffer shadows; lamp fog glow capped once over all lamps; texture readback diagnostics, texture readbacks without a queue drain; sky light held across the weather rescale; colour-guided lighting upsample and colour-picked contact normals at wall and actor feet; actor shadow map with soft contact-hardening filter; uncached maps skip geometry builds; nearest-first actor capture (radius gate, distance cut), stride-aligned replay bulk; floating names keep the game's colour (stencil mask); instance map names with an apostrophe or a space reach the world context; lamps in view first, screen-coherent lamp batches (16-lamp passes); backend=%s path=%s loaded=%d error=%lu",
         NorthlightBackend::name(configured),selectedPath.c_str(),module!=nullptr,module?0ul:(last.error?last.error:(unsigned long)ERROR_INVALID_PARAMETER));
    logAttempts(result.attempts);
    logHostExecutable(sys.selfPath);
    logf("BACKEND selected=%s runtime=%s rules=%s BackendPath=%s fallback=%u",module?selectedPath.c_str():"(none)",
         last.info.dxvk?(last.info.dxvkVersion.empty()?"DXVK (unknown version)":last.info.dxvkVersion.c_str()):"non-DXVK",NorthlightBackend::name(selectedBackend),
         overridden.empty()?"(default)":backendLogPath(overridden).c_str(),unsigned(result.fallback));
    // 0.3.192 (DXVK3): the NOOVERWRITE read-back flag only for the backend that actually loaded and is DXVK >= 3 (see upload_lock.h).
    NorthlightReplayCopies::configureNativeReads(module&&!result.fallback&&!last.info.dxvk&&selectedBackend==NorthlightBackend::Kind::Native);
    materialCacheBackendIdentity=last.info.sha256;
    const bool loadedDxvk=module&&!result.fallback&&last.info.dxvk;
#ifdef NORTHLIGHT_M2_PRODUCER
    NorthlightModelGroup::available=loadedDxvk&&NorthlightBackend::isPackagedDxvk(selectedBackend)&&
        NorthlightModelGroup::mode!=NorthlightModelGroup::Mode::Off;
#endif
    NorthlightUpload::configureFreshBuffers(loadedDxvk);
    const bool verifiedDxvk1=loadedDxvk&&last.info.dxvkVersion=="v1.10.3";
    const bool verifiedDxvk2=loadedDxvk&&last.info.dxvkVersion=="v2.7.1";
    const bool dxvk3=loadedDxvk&&NorthlightBackend::dxvkMajor(last.info.dxvkVersion)>=3;
    // DXVK 1.10.3 has a one-FP16-step compositor difference; retain its ordinary shader.
    backendHdrBaseComposite=verifiedDxvk2||dxvk3;
    backendHdrExpandedMaterial=loadedDxvk&&NorthlightBackend::parityVerifiedDxvk3(last.info.dxvkVersion);
    backendTemporalZeroWeight=loadedDxvk&&NorthlightBackend::parityVerifiedDxvk3(last.info.dxvkVersion);
#ifndef _WIN64
    // Native D3D9 can round the paired reconstruction differently.
    backendPairedAssao=loadedDxvk&&selectedBackend==NorthlightBackend::Kind::Dxvk&&last.info.dxvkVersion=="v3.2";
#endif
#if defined(NORTHLIGHT_WATER) && !defined(_WIN64)
    // R32F sampler expansion was verified on the packaged DXVK 3.2 route.
    backendTideglassScalar=loadedDxvk&&selectedBackend==NorthlightBackend::Kind::Dxvk&&last.info.dxvkVersion=="v3.2";
#endif
    backendPointPipelinePrewarm=verifiedDxvk1||verifiedDxvk2||dxvk3;
    backendPointCopyClear=NorthlightBackend::clearPointCopyDestination(loadedDxvk,last.info.dxvkVersion);
    materialCacheAsyncReadback=verifiedDxvk1||verifiedDxvk2||(loadedDxvk&&NorthlightBackend::auditedDxvk3(last.info.dxvkVersion));
    logf("BACKEND_WORK hdrBaseComposite=%u pointPipelinePrewarm=%u asyncMaterialReadback=%u expandedHdrMaterial=%u temporalZeroWeight=%u pointCopyClear=%u",unsigned(backendHdrBaseComposite),unsigned(backendPointPipelinePrewarm),unsigned(materialCacheAsyncReadback),unsigned(backendHdrExpandedMaterial),unsigned(backendTemporalZeroWeight),unsigned(backendPointCopyClear));
    NorthlightStream::dxvk311EventPayload.store(module&&!result.fallback&&last.info.dxvk&&NorthlightBackend::auditedDxvk3(last.info.dxvkVersion),std::memory_order_relaxed);
    logf("CSTREAM EVENT wait=bounded-timer shortSpinUs=2000 queueFence=0 completion=real-GetData csPendingSpinUs=200 backendObservation=trip-final");
    NorthlightUpload::ReadBackNoOverwrite.store(module&&!result.fallback&&last.info.dxvk&&NorthlightBackend::dxvkMajor(last.info.dxvkVersion)>=3,std::memory_order_relaxed);
    logf("LOCK METER read-back lock flags readBackLock=0x%x (NOOVERWRITE only on a loaded DXVK >= 3 backend)",unsigned(NorthlightUpload::readBackLock()));
    logf("BUILD identity source=%s built=%s",NORTHLIGHT_SOURCE_ID,NORTHLIGHT_BUILD_UTC);
#ifdef NORTHLIGHT_PROFILE_BUILD
    logf("NORTHLIGHT PROFILING BUILD optimized=O2 symbols=1");
#elif defined(NORTHLIGHT_OFFSCREEN_HOST)
    logf("NORTHLIGHT PROFILING BUILD optimized=O2 symbols=0 privateHost=1 probes=0");
#endif
    logf("MEMORY policy terrain=demand-full/address-space-half normalMiB=32 lowMiB=16");
    if(result.fallback&&module)logf("BACKEND SELF-LOAD REFUSED: the configured backend resolves to this proxy (or another Northlight build); fell back to the system d3d9 runtime. Fix northlight-renderer.ini Backend/BackendPath.");
    else if(result.fallback)logf("BACKEND SELF-LOAD REFUSED: the configured backend resolves to this proxy (or another Northlight build) and the system d3d9 fallback FAILED too (expected under Wine with d3d9=n: the system d3d9 is builtin; the fallback is Windows-only). Fix northlight-renderer.ini Backend/BackendPath.");
    if(module&&last.info.dxvk&&!NorthlightBackend::isPackagedDxvk(configured))
        logf("DXVK compatibility defaults not applied: Backend=%s keeps the current runtime rules (no vendor 1002, no cachedDynamicBuffers/cachedWriteOnlyBuffers override)",NorthlightBackend::name(configured));
    logProxyPlacement(sys,root,last,module!=nullptr);
    logf("LOG previous session log northlight-renderer.prev.log rotation=%s error=%lu",NorthlightLogRotation::name(logRotation),(unsigned long)logRotationError);
#ifndef NORTHLIGHT_REPLAY_STAND
    if(!module)MessageBoxW(nullptr,
        L"Renderer backend could not be loaded. Check northlight-renderer.ini and northlight-renderer.log. Use a backend DLL that matches the client architecture.",
        L"Northlight renderer",MB_OK|MB_ICONERROR);
#endif
    return module;
    }();
    return cached;
}
// A backend proxy that resolved "d3d9.dll" by name calls back into this
// module. Never re-enter backend(): forward the inner call to the system runtime.
static HMODULE recursionBackend() {
    static HMODULE cached=[]() -> HMODULE {
        Win32BackendSys sys(NorthlightBackend::Kind::Native);NorthlightBackendLoader::Attempt a;
        HMODULE module=NorthlightBackendLoader::attempt(sys,systemD3d9(),a);
        logf("BACKEND RECURSION: the backend called back into this d3d9.dll; inner calls are forwarded unwrapped to %s result=%s error=%lu",backendLogPath(a.path).c_str(),NorthlightBackendLoader::name(a.outcome),a.error);
        return module;
    }();
    return cached;
}
template<class T> static T procedure(const char* name) {
    HMODULE module=NorthlightBackendLoader::ExportScope::reentered()?recursionBackend():backend();
    FARPROC raw=module?GetProcAddress(module,name):nullptr;
    T fn=nullptr;static_assert(sizeof(fn)==sizeof(raw));std::memcpy(&fn,&raw,sizeof(fn));return fn;
}
