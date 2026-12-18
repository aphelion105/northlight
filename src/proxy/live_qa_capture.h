#pragma once
#include <fstream>

// Only the x86 game proxy loads the optional outer recorder. Keep the existing
// launcher-controlled capture independent of the user's saved preference.
namespace NorthlightLiveQa {
namespace fs=std::filesystem;
using namespace NorthlightQaScene;
using FactoryFn=IDirect3D9*(WINAPI*)(UINT);
using BoundaryFn=int(__cdecl*)(int,unsigned,unsigned,unsigned);
using PacketFn=int(__cdecl*)(unsigned,unsigned,unsigned,wchar_t*);
using StartFn=int(__cdecl*)(HMODULE,const char*,BoundaryFn,PacketFn);
static thread_local bool inside=false;
static HMODULE helper=nullptr;
static fs::path run;
static std::weak_ptr<NorthlightNativeCapture::Session> session;
static std::shared_ptr<NorthlightNativeCapture::Session> exporting;
static unsigned sourceFirst=0,lastFrame=0;
static std::uint64_t durationMs=0;

static D3DSURFACE_DESC output{};

static void mark(const D3DSURFACE_DESC& desc){
    output=desc;
    state.store(State::Sealing,std::memory_order_release);
}
static int __cdecl exportPacket(unsigned frame,unsigned draw,unsigned color,wchar_t* text) noexcept try {
    return exporting&&color==0x4e4c0001?exporting->exportPacket(frame,draw,text):0;
}catch(...){return 0;}

// Stage zero runs at the actual outer Present. The worker calls back after
// closing the rebased trace. Only that worker may write a completion seal.
static int __cdecl boundary(int stage,unsigned first,unsigned last,unsigned elapsed) noexcept try {
    if(stage<0){
        state.store(State::Failed);
        logf("QA_SCENE failed reason=rolling-export");
        return -1;
    }
    const auto current=state.load(std::memory_order_acquire);
    if(!stage){
        auto capture=session.lock();
        const bool save=current==State::Sealing;
        if(!capture||current==State::Disabled||current==State::Failed||!capture->advance(first,save)){
            state.store(State::Failed);return -1;
        }
        if(!save)return 0;
        sourceFirst=first;lastFrame=last-first;durationMs=elapsed;
        exporting=std::move(capture);
        logf("QA_SCENE exporting sourceFirst=%u sourceLast=%u durationMs=%u",first,last,elapsed);
        return 1;
    }
    auto capture=std::move(exporting);
    if(!capture||!capture->seal()||current!=State::Sealing||!lastFrame||!output.Width||!output.Height){
        state.store(State::Failed);logf("QA_SCENE failed reason=snapshot-export");return -1;
    }
    std::ofstream selection(run/L"northlight-renderer.log",std::ios::binary);
    selection<<"QA_SCENE saved first=0 last="<<lastFrame<<" durationMs="<<durationMs<<"\n";
    selection.close();
    const auto bytes=fs::file_size(run/L"wow.trace");
    std::ofstream seal(run/L"qa-seal.json",std::ios::binary);
    seal<<"{\"window_ms\":15000,\"source_first\":"<<sourceFirst<<",\"source_last\":"<<sourceFirst+lastFrame
        <<",\"duration_ms\":"<<durationMs<<",\"trace_bytes\":"<<bytes<<",\"resolution\":\""<<output.Width<<"x"<<output.Height
        <<"\",\"msaa\":"<<(output.MultiSampleType?unsigned(output.MultiSampleType):1)<<"}\n";
    seal.close();
    if(!selection||!seal||!bytes)state.store(State::Failed);
    else{
        logf("QA_SCENE ready first=0 last=%u durationMs=%llu",lastFrame,static_cast<unsigned long long>(durationMs));
        state.store(State::Ready);
    }
    return 0;
}catch(...){
    state.store(State::Failed);logf("QA_SCENE failed reason=output");return -1;
}

static FactoryFn initialize() noexcept try {
    if(NorthlightNativeCapture::Session::requested())return nullptr;
    ensureRootPath();
    std::string text;
    if(!NorthlightStream::readQualityText(rootPath,text))return nullptr;
    std::istringstream input(NorthlightQuality::narrow(text));
    std::vector<std::string> problems;
    const auto quality=NorthlightQuality::load(&input,nullptr,problems);
    if(!quality.qaSceneCapture)return nullptr;
    const fs::path root(rootPath),library=root/L"northlight-qa-d3d9.dll";
    state.store(State::Unavailable);
    if(!quality.commandStream||!library.is_absolute()){
        logf("QA_SCENE unavailable reason=command-stream-or-path");
        return nullptr;
    }
    auto module=LoadLibraryExW(library.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!module){
        logf("QA_SCENE unavailable reason=helper error=%lu",GetLastError());
        return nullptr;
    }
    const auto createProc=GetProcAddress(module,"Direct3DCreate9"),startProc=GetProcAddress(module,"NorthlightQaStart2");
    FactoryFn create=nullptr;StartFn start=nullptr;
    static_assert(sizeof create==sizeof createProc&&sizeof start==sizeof startProc);
    std::memcpy(&create,&createProc,sizeof create);
    std::memcpy(&start,&startProc,sizeof start);
    if(!create||!start){logf("QA_SCENE unavailable reason=helper-version");return nullptr;}
    const auto parent=root/L"northlight-diagnostics";
    fs::create_directories(parent);
    run=parent/(L"qa-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    if(!fs::create_directory(run)||!fs::create_directory(run/L"snapshots"))return nullptr;
    if(fs::space(run).available<=(2ull<<30)){state.store(State::Limit);return nullptr;}
    for(auto name:{L"northlight-quality.ini",L"northlight-renderer.ini"})
        if(fs::is_regular_file(root/name))fs::copy_file(root/name,run/name);
    fs::copy_file(library,run/L"capture-wrapper.dll");
    if(!start(selfModule,(run/L"wow.trace").string().c_str(),boundary,exportPacket)){
        logf("QA_SCENE unavailable reason=trace-open");
        return nullptr;
    }
    helper=module;
    inGame.store(true);
    logf("QA_SCENE rolling windowMs=15000 directory=%ls",run.filename().c_str());
    return create;
}catch(...){
    state.store(State::Failed);
    logf("QA_SCENE failed reason=initialization");
    return nullptr;
}
struct Reentry {
    Reentry(){inside=true;}
    ~Reentry(){inside=false;}
};
}
