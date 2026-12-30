// Render the actual settings window into private SDR and scRGB targets.
#define main unused_composite_distance_main
#include "composite_distance_gpu.cpp"
#undef main
#include "forwarders.h"
#include "saved_state.h"
#include "settings_service.h"
#include "settings_overlay.h"
#include "settings_index.h"
#include "diagnostic_capture_request.h"
#include "shader_warmup_overlay.h"
#include "memory_profile_snapshot.h"
#include "performance_monitor.h"
#include "imgui.h"
#include "imgui_internal.h"

struct OverlayDevice:ForwardIDirect3DDevice9{
    IDirect3DSurface9* target=nullptr;unsigned stateBlockCreates=0;bool allowNested=false;
    HRESULT STDMETHODCALLTYPE CreateStateBlock(D3DSTATEBLOCKTYPE type,IDirect3DStateBlock9** out)override{
        if(++stateBlockCreates>1&&!allowNested){*out=nullptr;return E_OUTOFMEMORY;}
        return real->CreateStateBlock(type,out);
    }
    explicit OverlayDevice(IDirect3DDevice9* d):ForwardIDirect3DDevice9(d){}
};
int main(int argc,char** argv){
    std::setvbuf(stdout,nullptr,_IONBF,0);
    assert(argc==3||argc==4);const bool sdrOnly=argc==4&&!std::strcmp(argv[3],"--sdr-only");assert(argc==3||sdrOnly);constexpr unsigned W=1280,H=800;
    WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.lpszClassName=L"NorthlightSettingsOverlayOracle";wc.hInstance=GetModuleHandleW(nullptr);assert(RegisterClassW(&wc));
    HWND window=CreateWindowExW(0,wc.lpszClassName,L"",WS_OVERLAPPED,0,0,W,H,nullptr,nullptr,wc.hInstance,nullptr);assert(window);
    HMODULE module=LoadLibraryA(argv[1]);assert(module);auto create=reinterpret_cast<IDirect3D9*(WINAPI*)(UINT)>(reinterpret_cast<void*>(GetProcAddress(module,"Direct3DCreate9")));assert(create);auto* api=create(D3D_SDK_VERSION);assert(api);
    D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.hDeviceWindow=window;pp.BackBufferWidth=64;pp.BackBufferHeight=64;pp.BackBufferFormat=D3DFMT_X8R8G8B8;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;
    IDirect3DDevice9* real=nullptr;ok(api->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_FPU_PRESERVE,&pp,&real));
    OverlayDevice device(real);ok(real->CreateRenderTarget(W,H,D3DFMT_A16B16G16R16F,D3DMULTISAMPLE_NONE,0,FALSE,&device.target,nullptr));
    IDirect3DSurface9* readback=nullptr;ok(real->CreateOffscreenPlainSurface(W,H,D3DFMT_A16B16G16R16F,D3DPOOL_SYSTEMMEM,&readback,nullptr));
    {   // The startup card renders with settings input disabled.
        const auto procedure=GetWindowLongPtrW(window,GWLP_WNDPROC);
        auto startup=NorthlightOverlay::create(&device,false,nullptr,nullptr,nullptr,false,true);
        assert(startup&&!startup->visible());
        const NorthlightOverlay::ShaderWarmupProgress progress{9,24};
        auto snapshot=[&]{
            ok(real->ColorFill(device.target,nullptr,0xff000000));device.stateBlockCreates=0;
            {SavedState saved(&device);assert(saved.ok);startup->draw(0,device.target,&progress);}
            ok(real->GetRenderTargetData(device.target,readback));
            D3DLOCKED_RECT lock{};ok(readback->LockRect(&lock,nullptr,D3DLOCK_READONLY));
            std::vector<char> pixels(W*H*8);
            for(unsigned y=0;y<H;++y)std::memcpy(pixels.data()+y*W*8,static_cast<const char*>(lock.pBits)+y*lock.Pitch,W*8);
            ok(readback->UnlockRect());
            return pixels;
        };
        const auto first=snapshot();
        Sleep(100);
        const auto second=snapshot();
        assert(first!=second); // Only the spinner moves with progress unchanged.
        {
            std::ofstream image(std::filesystem::path(argv[2])/"shader-warmup.fgr",std::ios::binary);
            const uint32_t header[]={0x31524746,W,H,D3DFMT_A16B16G16R16F,8};
            image.write(reinterpret_cast<const char*>(header),sizeof header);
            image.write(second.data(),std::streamsize(second.size()));
        }
        startup.reset();
        assert(GetWindowLongPtrW(window,GWLP_WNDPROC)==procedure);
        std::puts("SHADER_WARMUP_OVERLAY_GPU_PASS spinner=animated progress=9/24 settingsInput=0");
    }
    {std::ofstream config(std::string(argv[2])+"/northlight-renderer.ini");config<<"[Renderer]\nExperimentalHDR=1\n";}
    {std::ofstream ranges(std::string(argv[2])+"/shadow-range-profiles.ini");ranges<<kSettingsFactoryShadowRange;}
    {std::ofstream profiles(std::string(argv[2])+"/celestial-profiles.ini");profiles<<kSettingsFactoryCelestial;}
    {std::ofstream water(std::string(argv[2])+"/water.ini");water<<"[Water]\nRippleStrength=1.25\n[RegionalSlime]\n990001=0.7\n";}
    // Presence is sufficient for the settings schema; this private host never loads the Tideglass core.
    std::ofstream(std::string(argv[2])+"/water-core.dll").close();
    const auto root=std::filesystem::path(argv[2]);
    const auto qualityPath=root/"northlight-quality.ini";
    constexpr bool skipSetup=sizeof(void*)==8;
    {std::ofstream quality(qualityPath);quality<<"[Quality]\nPreset="<<(skipSetup?"Quality":"Balanced")<<"\nFrameDrawGates=1\nGIStrength=120\n";}
    const auto path=root/"appearance-presets"/"GPU look.ini";
    std::filesystem::copy_file(path.parent_path()/"Vibrant.ini",path);
    auto configured=std::make_shared<NorthlightSettings::Service>(argv[2],true,[](NorthlightSettings::Field& field){
        return field.section!="RegionalSlime"||field.key!="default";
    },
        NorthlightSettings::WaterSettings::Embedded,sizeof(void*)==8);
    configured->setHdrStatus(true,0,"Private scRGB test target");
    const auto fresh=root/"first-run";
    std::filesystem::create_directories(fresh);
    std::filesystem::create_directories(fresh/"appearance-presets");
    for(const char* name:{"Vibrant.ini","Atmospheric.ini"})
        std::filesystem::copy_file(path.parent_path()/name,fresh/"appearance-presets"/name);
    if(skipSetup){
        NorthlightSettings::writeImage(fresh/"northlight-quality.ini",NorthlightSettings::factoryQualityDocument().bytes());
        NorthlightSettings::writeImage(fresh/"northlight-renderer.ini","[Renderer]\nBackend=dxvk\nDxvkEngineNameWorkaround=1\n");
        assert(NorthlightSettings::migrateHdr(fresh).empty());
    }
    auto service=std::make_shared<NorthlightSettings::Service>(fresh);
    assert(service->requestSnapshot());
    for(unsigned attempt=0;attempt<500&&!service->snapshot();++attempt)Sleep(10);
    assert(service->snapshot());
    auto overlay=NorthlightOverlay::create(&device,true,nullptr,service,[](const char* text){std::puts(text);});assert(overlay&&!overlay->visible());
    // The private window supplies modifier state without touching desktop input.
    auto toggle=[&]{
        SendMessageW(window,WM_KEYDOWN,VK_F11,0);
        SendMessageW(window,WM_KEYUP,VK_F11,0);
    };
    toggle();assert(overlay->visible());
    bool calibrationExpected=false;
    auto draw=[&](float white){
        const auto owner=reinterpret_cast<uintptr_t>(&device);
        if(NorthlightPerformance::store().wanted(owner)){LARGE_INTEGER qpc{},frequency{};QueryPerformanceCounter(&qpc);QueryPerformanceFrequency(&frequency);NorthlightPerformance::Frame f;f.at=NorthlightPerformance::nowMs();f.sceneWidth=W;f.sceneHeight=H;NorthlightPerformance::store().publish(owner,qpc.QuadPart,frequency.QuadPart,true,f);}
        ok(real->ColorFill(device.target,nullptr,0xff000000));device.stateBlockCreates=0;device.allowNested=calibrationExpected;
        ok(real->SetRenderState(D3DRS_CULLMODE,D3DCULL_CW));ok(real->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE));
        D3DMATRIX transform{};for(unsigned i=0;i<4;++i)transform.m[i][i]=float(i+1);transform.m[3][0]=3.25f;
        for(auto mode:{D3DTS_WORLD,D3DTS_VIEW,D3DTS_PROJECTION})ok(real->SetTransform(mode,&transform));
        {SavedState saved(&device);assert(saved.ok);overlay->draw(white,device.target);}
        assert(calibrationExpected?device.stateBlockCreates>=1:device.stateBlockCreates==1);DWORD value=0;ok(real->GetRenderState(D3DRS_CULLMODE,&value));assert(value==D3DCULL_CW);ok(real->GetRenderState(D3DRS_ALPHABLENDENABLE,&value));assert(value==FALSE);
        for(auto mode:{D3DTS_WORLD,D3DTS_VIEW,D3DTS_PROJECTION}){D3DMATRIX restored{};ok(real->GetTransform(mode,&restored));assert(!std::memcmp(&transform,&restored,sizeof transform));}
    };
    draw(0);draw(0);
    const auto checkShortcutCenter=[](const ImGuiWindow* picker,const ImGuiWindow* notice){
        assert(picker&&notice&&notice->Active);
        assert(std::abs(picker->Pos.x+picker->Size.x*.5f-notice->Pos.x-notice->Size.x*.5f)<=1.f);
        assert(std::abs(picker->Pos.y+picker->Size.y*.5f-notice->Pos.y-notice->Size.y*.5f)<=1.f);
    };
    const auto capturePanel=[&](const char* name){
        ok(real->GetRenderTargetData(device.target,readback));D3DLOCKED_RECT lock{};ok(readback->LockRect(&lock,nullptr,D3DLOCK_READONLY));
        std::ofstream image(std::filesystem::path(argv[2])/name,std::ios::binary);
        const uint32_t header[]={0x31524746,W,H,D3DFMT_A16B16G16R16F,8};image.write(reinterpret_cast<const char*>(header),sizeof header);
        for(unsigned y=0;y<H;++y)image.write(static_cast<const char*>(lock.pBits)+y*lock.Pitch,W*8);
        ok(readback->UnlockRect());
    };
    auto settleService=[&]{
        unsigned idleFrames=0;
        for(unsigned attempt=0;attempt<500&&idleFrames<3;++attempt){
            draw(0);
            idleFrames=service->status().state==NorthlightSettings::Status::State::Busy?0:idleFrames+1;
            Sleep(10);
        }
        assert(idleFrames==3);
    };
    {
        settleService();
        auto* welcome=ImGui::FindWindowByName("##NorthlightWelcome");
        assert(welcome&&welcome->Active&&!service->snapshot()->canSkipIntroduction);
        const auto select=[&](const char* name){
            ImGui::ActivateItemByID(welcome->GetID(name));draw(0);draw(0);settleService();
        };
        capturePanel("welcome-fresh.fgr");
        const auto initial=NorthlightSettings::readImage(fresh/"northlight-quality.ini");
        const auto profiles=fresh/"celestial-profiles.ini";
        select("Forever"); // Hidden on the first step.
        select("Vibrant##palette");
        assert(!service->after(""));
        select("Continue");
        assert(welcome->Active&&service->needsIntroduction()&&!NorthlightSettings::Introduction::seen(fresh));
        assert(NorthlightSettings::readImage(fresh/"northlight-quality.ini")==initial);
        capturePanel("welcome-sky.fgr");
        select("Forever");
        const auto styleOnly=service->after("");
        assert(styleOnly&&styleOnly->preview&&styleOnly->runtime->quality.celestialStyle==1);
        assert(styleOnly->runtime->quality.preset==NorthlightQuality::Preset::Quality);
        const auto checkLook=[&](bool forever,const char* palette){
            const auto update=service->after("");
            assert(update&&update->runtime->quality.celestialStyle==unsigned(forever));
            const auto& table=update->runtime->celestial;
            assert((table.palette.empty()?"Default":table.palette)==palette);
            assert((table.fallbackFor("Azeroth").toneStrength>0)==(table.palette=="Vibrant"||table.palette=="Atmospheric"));
            assert(!NorthlightSettings::readImage(profiles).exists);
        };
        checkLook(true,"Default");
        select("Vibrant##palette");checkLook(true,"Vibrant");
        select("Default");checkLook(false,"Vibrant");
        select("Atmospheric##palette");checkLook(false,"Atmospheric");
        select("Default##palette");checkLook(false,"Default");
        select("Atmospheric##palette");
        select("Forever");checkLook(true,"Atmospheric");
        select("Back");
        select("Balanced");
        select("Skip"); // A hidden action must not accept keyboard activation either.
        assert(welcome->Active&&service->needsIntroduction()&&!NorthlightSettings::Introduction::seen(fresh));
        const auto preview=service->after("");
        assert(preview&&preview->preview&&!service->snapshot()->canSkipIntroduction);
        assert(preview->runtime->quality.preset==NorthlightQuality::Preset::Balanced&&
               preview->runtime->quality.celestialStyle==1);
        checkLook(true,"Atmospheric");
        assert(NorthlightSettings::readImage(fresh/"northlight-quality.ini")==initial);
        capturePanel("welcome-fresh-balanced.fgr");
        select("Continue");
        assert(service->needsIntroduction()&&!NorthlightSettings::Introduction::seen(fresh));
        capturePanel("welcome-sky-forever.fgr");
        select("Default");
        assert(service->after("")->runtime->quality.celestialStyle==0&&
               service->after("")->runtime->quality.preset==NorthlightQuality::Preset::Balanced);
        if(skipSetup){select("Forever");select("Vibrant##palette");}
        else {select("Back");select("Quality");select("Continue");}
        assert(NorthlightSettings::readImage(fresh/"northlight-quality.ini")==initial);
        select("Save and continue");
        for(unsigned n=0;n<200&&!NorthlightSettings::Introduction::seen(fresh);++n)Sleep(10);
        assert(!service->needsIntroduction()&&NorthlightSettings::Introduction::seen(fresh));
        settleService();
        checkShortcutCenter(welcome,ImGui::FindWindowByName("##NorthlightShortcut"));
        capturePanel("welcome-fresh-shortcut.fgr");
        const auto ini=NorthlightSettings::readImage(fresh/"northlight-quality.ini");
        assert(NorthlightSettings::explicitValue(NorthlightSettings::Document(ini.raw),"Quality","Preset")==
               (skipSetup?"Balanced":"Quality"));
        assert(NorthlightSettings::explicitValue(NorthlightSettings::Document(ini.raw),"Quality","CelestialStyle")==
               (skipSetup?"Forever":"Default"));
        assert(service->after("")->runtime->quality.celestialStyle==unsigned(skipSetup));
        const auto savedLook=skipSetup?"Vibrant":"Atmospheric";
        assert(NorthlightSettings::explicitValue(NorthlightSettings::Document(NorthlightSettings::readImage(profiles).raw),
                                                 "Appearance","Palette")==savedLook);
        assert(service->after("")->runtime->celestial.palette==savedLook);
        std::puts("WELCOME_FRESH_GPU_PASS skip=absent preview=1 continue=1 sky=1 back=1 steps=3");
    }
    overlay.reset();
    service=std::move(configured);
    assert(service->requestSnapshot());
    for(unsigned attempt=0;attempt<500&&!service->snapshot();++attempt)Sleep(10);
    assert(service->snapshot()&&service->snapshot()->canSkipIntroduction);
    overlay=NorthlightOverlay::create(&device,true,nullptr,service,[](const char* text){std::puts(text);});
    assert(overlay&&!overlay->visible());
    toggle();draw(0);draw(0);
    assert(service->needsIntroduction());
    auto* introduction=ImGui::FindWindowByName("##NorthlightWelcome");
    assert(introduction&&introduction->Active);
    const auto original=NorthlightSettings::readImage(qualityPath);
    const auto originalProfiles=NorthlightSettings::readImage(root/"celestial-profiles.ini");
    toggle();assert(!overlay->visible());toggle();draw(0);draw(0);
    assert(introduction->Active&&!NorthlightSettings::Introduction::seen(root));
    assert(NorthlightSettings::readImage(qualityPath).raw==original.raw);
    settleService();
    assert(introduction->Pos.y>H*.5f&&introduction->Pos.y+introduction->Size.y<=H);
    assert(introduction->Pos.x>=0&&introduction->Pos.x+introduction->Size.x<=W);
    const auto initialPosition=introduction->Pos;
    capturePanel("welcome.fgr");
    using Preset=NorthlightQuality::Preset;
    const auto initialPreset=skipSetup?Preset::Quality:Preset::Balanced;
    const auto checkPreview=[&](Preset expected,bool forever=false){
        settleService();
        const auto update=service->after("");
        assert(update&&update->runtime->quality.preset==expected);
        assert(std::abs(introduction->Pos.x-initialPosition.x)<1.f&&std::abs(introduction->Pos.y-initialPosition.y)<1.f);
        assert(update->preview==(expected!=initialPreset||forever));
        assert(update->runtime->quality.celestialStyle==unsigned(forever));
        assert(update->runtime->quality.giStrength==120);
        const auto tier=NorthlightQuality::preset(expected);
        assert(update->runtime->quality.aoMethod==tier.aoMethod&&update->runtime->quality.aoQuality==tier.aoQuality);
        assert(update->runtime->quality.autoBumpTerrain==tier.autoBumpTerrain);
        assert(update->runtime->quality.giRays==NorthlightQuality::preset(initialPreset).giRays);
        assert(update->runtime->quality.giBounces==NorthlightQuality::preset(expected).giBounces);
        assert(service->needsIntroduction()&&!NorthlightSettings::Introduction::seen(root));
        assert(NorthlightSettings::readImage(qualityPath).raw==original.raw);
    };
    const auto clickWelcome=[&](const char* label){
        assert(introduction->Active);
        ImGui::ActivateItemByID(introduction->GetID(label));draw(0);draw(0);
    };
    clickWelcome("Performance");checkPreview(Preset::Performance);
    capturePanel("welcome-performance.fgr");
    clickWelcome("Continue");checkPreview(Preset::Performance);
    clickWelcome("Forever");checkPreview(Preset::Performance,true);
    clickWelcome("Atmospheric##palette");settleService();
    assert(service->after("")->runtime->celestial.palette=="Atmospheric");
    toggle();assert(overlay->visible());draw(0);toggle();draw(0);draw(0);
    checkPreview(initialPreset);
    assert(service->after("")->runtime->celestial.palette.empty());
    clickWelcome("Continue");
    clickWelcome("Forever");checkPreview(initialPreset,true);
    clickWelcome("Back");
    clickWelcome("Performance");checkPreview(Preset::Performance,true);
    clickWelcome("Balanced");checkPreview(Preset::Balanced,true);
    clickWelcome("Continue");
    clickWelcome("Default");checkPreview(Preset::Balanced);
    clickWelcome("Back");
    clickWelcome("Quality");checkPreview(Preset::Quality);
    capturePanel("welcome-quality.fgr");
    if(skipSetup){
        clickWelcome("Performance");checkPreview(Preset::Performance);
        clickWelcome("Continue");
        clickWelcome("Forever");checkPreview(Preset::Performance,true);
        clickWelcome("Vibrant##palette");
        clickWelcome("Back");
        clickWelcome("Skip");
    }else{
        // Intentionally do not wait for the worker between these selections.
        clickWelcome("Performance");clickWelcome("Continue");clickWelcome("Forever");
        clickWelcome("Back");clickWelcome("Quality");clickWelcome("Continue");
        clickWelcome("Default");clickWelcome("Save and continue");
    }
    for(unsigned n=0;n<500&&(!NorthlightSettings::Introduction::seen(root)||service->status().state==NorthlightSettings::Status::State::Busy);++n){Sleep(10);draw(0);}
    draw(0);draw(0);
    if(service->needsIntroduction()||!NorthlightSettings::Introduction::seen(root)){
        capturePanel("welcome-failure.fgr");
        std::fprintf(stderr,"Welcome failed: state=%d status=%s\n",int(service->status().state),service->status().message.c_str());
    }
    assert(!service->needsIntroduction()&&NorthlightSettings::Introduction::seen(root));
    settleService();
    const auto finalUpdate=service->after("");
    assert(finalUpdate&&!finalUpdate->preview&&finalUpdate->runtime->quality.preset==Preset::Quality);
    assert(finalUpdate->runtime->quality.celestialStyle==0);
    assert(finalUpdate->runtime->celestial.palette.empty());
    assert(NorthlightSettings::readImage(root/"celestial-profiles.ini")==originalProfiles);
    if(skipSetup)assert(NorthlightSettings::readImage(qualityPath).raw==original.raw);
    const NorthlightSettings::Document initialized(NorthlightSettings::readImage(qualityPath).raw);
    assert(NorthlightSettings::explicitValue(initialized,"Quality","Preset")=="Quality");
    assert(NorthlightSettings::explicitValue(initialized,"Quality","CelestialStyle")=="~");
    assert(NorthlightSettings::explicitValue(initialized,"Quality","GIStrength")=="120");
    assert(NorthlightSettings::explicitValue(initialized,"Quality","FrameDrawGates")=="1");
    draw(0);draw(0);
    auto* shortcut=ImGui::FindWindowByName("##NorthlightShortcut");
    assert(!introduction->Active&&shortcut&&shortcut->Active);
    checkShortcutCenter(introduction,shortcut);
    capturePanel("shortcut.fgr");
    ImGui::ActivateItemByID(shortcut->GetID("OK"));draw(0);draw(0);draw(0);
    assert(!shortcut->Active);
    toggle();toggle();draw(0);draw(0);
    settleService();
    draw(0);draw(0);
    assert(!introduction->Active&&!shortcut->Active);
    auto* parent=ImGui::FindWindowByName("Northlight settings###NorthlightSettings");assert(parent&&parent->Active);
    std::printf("WELCOME_GPU_PASS reopen=1 preview=3 rollback=1 action=%s overridesKept=1 shortcut=1\n",skipSetup?"skip":"continue");
    ImGuiWindow* nav=nullptr;
    for(auto* child:parent->DC.ChildWindows)if(child->ChildId==parent->GetID("nav"))nav=child;
    assert(nav);
    auto activePage=[&]{
        for(auto* child:parent->DC.ChildWindows)if(child!=nav&&child->Active)return child;
        return static_cast<ImGuiWindow*>(nullptr);
    };
    auto selectPage=[&](const char* title){
        ImGui::ActivateItemByID(nav->GetID(title));draw(0);draw(0);
        auto* content=activePage();assert(content);
        for(const auto& item:NorthlightIndex::Pages)if(!std::strcmp(item.title,title)){
            assert(content->ChildId==ImHashStr("page",0,parent->GetID(int(item.page))));
            return content;
        }
        assert(false&&"Missing Index destination");return content;
    };
    auto* lighting=selectPage("Light & shadows");
    auto* pinned=selectPage("Overview");
    assert(pinned!=lighting);
    ImGui::ActivateItemByID(parent->GetID("##back"));draw(0);draw(0);assert(activePage()==lighting);
    ImGui::ActivateItemByID(parent->GetID("##forward"));draw(0);draw(0);assert(activePage()==pinned);
    // Check the actual geometry: neither Ctrl nor a live drag may replace
    // Index sliders, hide their page or remove the rest of the menu.
    auto& io=ImGui::GetIO();
    auto key=[&](ImGuiKey value){io.AddKeyEvent(value,true);draw(0);io.AddKeyEvent(value,false);draw(0);};
    io.AddKeyEvent(ImGuiMod_Alt,true);key(ImGuiKey_LeftArrow);assert(activePage()==lighting);
    key(ImGuiKey_RightArrow);assert(activePage()==pinned);
    io.AddKeyEvent(ImGuiMod_Alt,false);draw(0);
    const auto slider=ImHashStr("##value",0,ImHashStr("Q\tQuality\tGIStrength",0,pinned->GetID("pinned-settings")));
    // Pins share Overview. Locate the real slider after layout and DPI scaling.
    ImGui::SetScrollY(pinned,pinned->ScrollMax.y);draw(0);draw(0);
    const float x=pinned->Pos.x+pinned->Size.x*.68f;
    float y=pinned->Pos.y+pinned->Size.y-8;
    for(;y>pinned->Pos.y;y-=8){
        io.AddMousePosEvent(x,y);draw(0);
        if(GImGui->HoveredId==slider)break;
    }
    assert(GImGui->HoveredId==slider);
    io.AddMousePosEvent(x,y);draw(0);
    draw(0);
    const int normalVertices=pinned->DrawList->VtxBuffer.Size;
    io.AddKeyEvent(ImGuiMod_Ctrl,true);draw(0);draw(0);
    assert(pinned->DrawList->VtxBuffer.Size==normalVertices);
    io.AddKeyEvent(ImGuiMod_Ctrl,false);draw(0);
    io.AddMouseButtonEvent(0,true);draw(0);
    if(ImGui::GetActiveID()!=slider){
        capturePanel("slider-failure.fgr");
        std::fprintf(stderr,"Slider id %u, active %u, hovered %u, mouse %.1f %.1f expected %.1f %.1f, held %u, status %s\n",slider,ImGui::GetActiveID(),GImGui->HoveredId,io.MousePos.x,io.MousePos.y,x,y,unsigned(io.MouseDown[0]),service->status().message.c_str());
    }
    assert(ImGui::GetActiveID()==slider);
    io.AddMousePosEvent(x+35,y);draw(0);draw(0);
    assert(!parent->Hidden&&!pinned->Hidden&&nav->Active&&ImGui::GetActiveID()==slider);
    assert(pinned->DrawList->VtxBuffer.Size>=normalVertices);
    assert(ImGui::GetDrawData()->TotalVtxCount>pinned->DrawList->VtxBuffer.Size);
    io.AddMouseButtonEvent(0,false);draw(0);draw(0);assert(!parent->Hidden);
    ImGui::ActivateItemByID(parent->GetID("Revert"));draw(0);draw(0);
    io.AddKeyEvent(ImGuiMod_Ctrl,true);draw(0);io.AddMouseButtonEvent(0,true);draw(0);
    io.AddMouseButtonEvent(0,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);draw(0);draw(0);
    assert(ImGui::TempInputIsActive(slider)&&!parent->Hidden);
    io.AddKeyEvent(ImGuiKey_Escape,true);draw(0);io.AddKeyEvent(ImGuiKey_Escape,false);draw(0);
    io.AddMousePosEvent(-FLT_MAX,-FLT_MAX);draw(0);
    const auto pin=ImHashStr("##pin",0,ImHashStr("Q\tQuality\tGIStrength",0,pinned->GetID("pinned-settings")));
    const float beforeUnpin=pinned->ContentSize.y;
    ImGui::ActivateItemByID(pin);draw(0);draw(0);draw(0);
    assert(pinned->ContentSize.y<beforeUnpin);
    ImGui::SetScrollY(pinned,0);draw(0);draw(0);
    std::puts("SETTINGS_INDEX_GPU_PASS direct=1 history=1 alt_arrows=1 unpin=1 live_drag=1");
    auto selectRegion=[&](const char* name,const char* section,const char* label){
        const auto picker=ImHashStr("##region",0,parent->GetID("region-scope"));
        ImGui::ActivateItemByID(picker);draw(0);draw(0);assert(GImGui->OpenPopupStack.Size>0);
        auto* popup=GImGui->OpenPopupStack.back().Window;assert(popup);
        const auto filter=popup->GetID("##region-search");
        ImGui::ActivateItemByID(filter);draw(0);draw(0);
        ImGui::GetIO().AddInputCharactersUTF8(name);draw(0);draw(0);
        assert(ImGui::GetInputTextState(filter)&&std::string(ImGui::GetInputTextState(filter)->TextA.Data)==name);
        ImGui::ClearActiveID();
        ImGui::ActivateItemByID(ImHashStr(label,0,popup->GetID(section)));draw(0);draw(0);
        if(GImGui->OpenPopupStack.Size!=0)std::fprintf(stderr,"Could not select region %s with query %s\n",section,name);
        assert(GImGui->OpenPopupStack.Size==0);
    };
    auto typeSearch=[&](const char* query){
        ImGui::ActivateItemByID(parent->GetID("##settings-search"));draw(0);draw(0);
        ImGui::GetIO().AddInputCharactersUTF8(query);draw(0);draw(0);
        const auto* input=ImGui::GetInputTextState(parent->GetID("##settings-search"));
        assert(input&&std::string(input->TextA.Data)==query);
        assert(!nav->Active);
        auto* results=activePage();assert(results&&results->ChildId==parent->GetID("search-results"));
        assert(results->Size.x>=parent->InnerRect.GetWidth()-2*parent->WindowPadding.x-4);
    };
    io.AddKeyEvent(ImGuiMod_Ctrl,true);key(ImGuiKey_K);io.AddKeyEvent(ImGuiMod_Ctrl,false);draw(0);
    assert(ImGui::GetActiveID()==parent->GetID("##settings-search"));
    key(ImGuiKey_Escape);
    selectPage("Light & shadows");
    const auto lightingHeader=parent->GetID(int(NorthlightIndex::Page::Lighting));
    const auto headerButton=[&](const char* title){
        ImGui::ActivateItemByID(!std::strcmp(title,"Advanced")?parent->GetID(title):ImHashStr(title,0,lightingHeader));draw(0);draw(0);draw(0);
    };
    const float standardHeight=lighting->ContentSize.y;
    headerButton("Collapse all");
    assert(lighting->ContentSize.y<standardHeight);
    headerButton("Expand all");
    assert(lighting->ContentSize.y==standardHeight);
    headerButton("Advanced");
    assert(lighting->ContentSize.y>standardHeight);
    headerButton("Advanced");
    assert(lighting->ContentSize.y==standardHeight);
    headerButton("Collapse all");
    typeSearch("GIDistance");key(ImGuiKey_Enter);draw(0);draw(0);
    assert(!nav->Active);
    headerButton("Advanced");
    ImGui::ActivateItemByID(parent->GetID("##settings-search"));draw(0);draw(0);
    key(ImGuiKey_Enter);draw(0);draw(0);
    assert(activePage()==lighting&&lighting->ContentSize.y>standardHeight*.5f);
    const auto distance=ImHashStr("##value",0,ImHashStr("Q\tQuality\tGIDistance",0,ImHashStr("rows",0,lighting->GetID("gi"))));
    ImGui::ActivateItemByID(distance);GImGui->NavNextActivateFlags=ImGuiActivateFlags_PreferInput;draw(0);draw(0);
    assert(ImGui::TempInputIsActive(distance));key(ImGuiKey_Escape);
    headerButton("Expand all");
    ImGui::SetScrollY(lighting,0);draw(0);draw(0);
    std::puts("SETTINGS_GROUPS_GPU_PASS collapse=1 expand=1 advanced=1 revealAdvanced=1");
    const auto chooseSky=[&](ImGuiWindow* page,bool forever){
        const auto id=ImHashStr("Q\tQuality\tCelestialStyle",0,ImHashStr("rows",0,page->GetID("sky")));
        ImGui::ActivateItemByID(ImHashStr(forever?"Forever":"Default",0,id));
        draw(0);settleService();
        const auto update=service->after("");
        assert(update&&update->preview&&update->runtime->quality.celestialStyle==unsigned(forever));
        assert(GImGui->OpenPopupStack.empty());
    };
    const auto savedQuality=NorthlightSettings::readImage(qualityPath);
    chooseSky(selectPage("Sky & weather"),true);
    selectPage("Overview");
    typeSearch("SKY STYLE");
    capturePanel("search-results.fgr");
    key(ImGuiKey_Enter);draw(0);
    assert(nav->Active&&activePage());
    assert(activePage()->ChildId==ImHashStr("page",0,parent->GetID(int(NorthlightIndex::Page::Atmosphere))));
    chooseSky(activePage(),false);
    const auto afterSky=NorthlightSettings::readImage(qualityPath);
    assert(afterSky.exists==savedQuality.exists&&afterSky.raw==savedQuality.raw);
    std::puts("SETTINGS_SKY_GPU_PASS sky=Forever search=Default live=1 diskUnchanged=1");
    typeSearch("night_red_curve");key(ImGuiKey_Escape);draw(0);assert(nav->Active);
    std::puts("SETTINGS_SEARCH_GPU_PASS wide=1 keyboard=1 ini_key=1 english_label=1 result_opened=1");
    auto* overview=selectPage("Overview");
    auto* diagnostics=selectPage("Diagnostics");
    using namespace NorthlightDiagnosticCapture;
    const char* labels[]={"World lighting","Ambient occlusion","Materials","Fog","Weather"};
    constexpr unsigned targets[]={World,AO,Materials,Fog,Weather};
    for(int i=0;i<5;++i){
        ImGui::ActivateItemByID(diagnostics->GetID("##target"));draw(0);draw(0);
        assert(!GImGui->OpenPopupStack.empty());
        auto* options=GImGui->OpenPopupStack.back().Window;assert(options);
        ImGui::ActivateItemByID(ImHashStr(labels[i],0,options->GetID(i)));draw(0);draw(0);
        assert(GImGui->OpenPopupStack.empty());
        assert(take()==0);
        ImGui::ActivateItemByID(diagnostics->GetID("Capture"));draw(0);draw(0);
        assert(take()==targets[i]);
    }
    typeSearch("ShadowFateDiagnostics");key(ImGuiKey_Enter);draw(0);draw(0);
    assert(!nav->Active); // INI only, even in Advanced.
    ImGui::ActivateItemByID(parent->GetID("Clear"));draw(0);draw(0);
    std::puts("SETTINGS_CAPTURE_GPU_PASS targets=5 selectionIdle=1 configOnlyHidden=1");
    headerButton("Advanced");
    assert(activePage()==overview);
    ImGui::ActivateItemByID(nav->GetID("Performance"));draw(0);draw(0);
    assert(activePage()==overview);
    typeSearch("ShadowFateDiagnostics");key(ImGuiKey_Enter);draw(0);draw(0);
    assert(!nav->Active);
    ImGui::ActivateItemByID(parent->GetID("Clear"));draw(0);draw(0);
    auto chooseEngine=[&](ImGuiWindow* page,const char* choice){
        const auto id=ImHashStr("##value",0,ImHashStr("R\tRenderer\tEngineMode",0,ImHashStr("rows",0,page->GetID("Game engine"))));
        assert(activePage()==page);
        ImGui::ActivateItemByID(id);draw(0);draw(0);
#if defined(__i386__)
        assert(!GImGui->OpenPopupStack.empty());
        auto* options=GImGui->OpenPopupStack.back().Window;assert(options);
        ImGui::ActivateItemByID(options->GetID(choice));draw(0);draw(0);
#else
        assert(GImGui->OpenPopupStack.empty());
#endif
    };
    chooseEngine(overview,"Accelerated");
    capturePanel("overview-basic.fgr");
    headerButton("Advanced");
    auto* monitor=selectPage("Performance");
#if defined(__i386__)
    ImGui::ActivateItemByID(monitor->GetID("Engine mode: Accelerated  /  Edit on Overview"));draw(0);draw(0);
    assert(activePage()==overview);
    chooseEngine(overview,"Standard");
#else
    assert(activePage()==monitor);
#endif
    auto* checkLighting=selectPage("Light & shadows");assert(checkLighting->ContentSize.y>standardHeight);
    std::puts("SETTINGS_GLOBAL_GPU_PASS navigation=1 search=1 acrossPages=1 engineAvailability=1");
    const char* pages[]={"Surfaces & water","Light & shadows","Display & engine","Diagnostics","Performance","Performance",
        "Colour & effects","Light & shadows","Sky & weather","Overview"};
    for(unsigned page=0;page<std::size(pages);++page){
      if(page==4){
        // Synthetic presentation data in the private test process only. The
        // production menu still consumes actual renderer-owned snapshots.
        using namespace NorthlightMemoryProfile;constexpr uint64_t MiB=1024*1024;
        NorthlightMemoryFootprint::Counter builder,solver;builder.add(NorthlightMemoryFootprint::Vertices,8*MiB);builder.add(NorthlightMemoryFootprint::Acceleration,2*MiB);solver.add(NorthlightMemoryFootprint::Probes,4*MiB);
        store().cpu(true,"offline fixture",123,builder);store().cpu(false,"offline fixture",123,solver);
        Admission admission;admission.valid=true;admission.available=740*MiB;admission.largest=615*MiB;admission.entryRequired=768*MiB;admission.reserve=512*MiB;admission.entryHeadroom=256*MiB;admission.minimumAvailable=738*MiB;admission.maximumKnownCapacity=10*MiB;std::strcpy(admission.stage,"build-deferred (offline fixture)");store().admission(admission);
        Gpu gpu;gpu.managed=64*MiB;gpu.defaults=128*MiB;gpu.system=2*MiB;gpu.complete=true;gpu.staticDefaultLedger=32*MiB;gpu.replayDefaultLedger=16*MiB;store().gpu(gpu);
        Sleep(1100); // the menu reads cached snapshots at most once per second
      }
      auto* selectedPage=selectPage(pages[page]);
      if(page==7){
          auto* content=selectedPage;
          ImGui::SetScrollY(content,content->ScrollMax.y);draw(0);draw(0);
          const ImGuiID defaultSlider=ImHashStr("##value",0,ImHashStr("S\tdefault\tterrain_radius",0,content->GetID("default-range")));
          ImGui::ActivateItemByID(defaultSlider);GImGui->NavNextActivateFlags=ImGuiActivateFlags_PreferInput;draw(0);draw(0);
          assert(ImGui::TempInputIsActive(defaultSlider));
          ImGui::GetIO().AddInputCharactersUTF8("3000");draw(0);
          key(ImGuiKey_Enter);draw(0);
          assert(NorthlightSettings::explicitValue(NorthlightSettings::Document(NorthlightSettings::readImage(std::filesystem::path(argv[2])/"shadow-range-profiles.ini").raw),"default","terrain_radius")=="~");
          selectRegion("Westfall","Azeroth:40","Westfall  (Azeroth:40)");
          ImGui::SetScrollY(content,content->ScrollMax.y);draw(0);draw(0);
          const auto zone=ImHashStr("##value",0,ImHashStr("S\tAzeroth:40\tterrain_radius",0,content->GetID("zone-range")));
          ImGui::ActivateItemByID(zone);GImGui->NavNextActivateFlags=ImGuiActivateFlags_PreferInput;draw(0);draw(0);
          assert(ImGui::TempInputIsActive(zone));key(ImGuiKey_Escape);
          std::puts("SETTINGS_REGION_GPU_PASS shared_picker=1 zone_field=1");
      }
      if(page==5){
        ImGuiWindow* content=nullptr;for(auto* child:parent->DC.ChildWindows)if(child!=nav)content=child;assert(content);
        assert(content->ScrollMax.y>0);
        ImGui::SetScrollY(content,content->ScrollMax.y);draw(0);draw(0);
      }
      if(!std::strcmp(pages[page],"Overview")){
        settleService();
        const auto presets=selectedPage->GetID("presets");
        ImGui::ActivateItemByID(ImHashStr("##quality-preset",0,presets));draw(0);draw(0);
        assert(!GImGui->OpenPopupStack.empty());
        auto* options=GImGui->OpenPopupStack.back().Window;assert(options);
        ImGui::ActivateItemByID(options->GetID("Balanced"));draw(0);draw(0);
        auto* confirm=ImGui::FindWindowByName("Choose preset?");assert(confirm&&confirm->Active);
        ImGui::ActivateItemByID(confirm->GetID("Cancel"));draw(0);draw(0);
        assert(GImGui->OpenPopupStack.empty());
        auto* surfaces=selectPage("Surfaces & water");
        ImGui::SetScrollY(surfaces,0);draw(0);draw(0);
        ImGui::ActivateItemByID(ImHashStr("##water-preset",0,surfaces->GetID("tideglass")));draw(0);draw(0);
        assert(!GImGui->OpenPopupStack.empty());key(ImGuiKey_Escape);
        selectPage("Overview");
        std::puts("SETTINGS_PRESETS_GPU_PASS qualityConfirm=1 cancel=1 water=1");
        auto library=[&]{
            ImGui::ActivateItemByID(selectedPage->GetID("Manage preset..."));draw(0);draw(0);
            assert(!GImGui->OpenPopupStack.empty());
            auto* popup=GImGui->OpenPopupStack.back().Window;assert(popup&&popup->Active);
            return popup;
        };
        assert(std::filesystem::exists(path));
        settleService();
        ImGui::ActivateItemByID(ImHashStr("##value",0,ImHashStr("C\tAppearance\tPalette",0,presets)));draw(0);draw(0);
        assert(!GImGui->OpenPopupStack.empty());
        auto* looks=GImGui->OpenPopupStack.back().Window;assert(looks);
        ImGui::ActivateItemByID(looks->GetID("GPU look"));draw(0);draw(0);
        assert(GImGui->OpenPopupStack.empty());
        settleService();
        auto deleteLook=[&]{
            ImGui::ActivateItemByID(library()->GetID("Delete preset..."));draw(0);draw(0);
            auto* dlg=ImGui::FindWindowByName("Delete preset?");assert(dlg&&dlg->Active);
            return dlg;
        };
        ImGui::ActivateItemByID(deleteLook()->GetID("Cancel"));draw(0);draw(0);
        assert(GImGui->OpenPopupStack.empty()&&std::filesystem::exists(path));
        ImGui::ActivateItemByID(deleteLook()->GetID("Delete preset"));draw(0);draw(0);
        settleService();
        assert(GImGui->OpenPopupStack.empty()&&!std::filesystem::exists(path));
        std::puts("APPEARANCE_MENU_PASS existingPreset=1 deleteCancelled=1 deleteConfirmed=1");
      }
      float peaks[3]{};unsigned changed[3]{};
      for(unsigned mode=0;mode<(sdrOnly?1u:3u);++mode){
        const float white=mode==0?0:mode==1?160:320;
        draw(white);
        ok(real->GetRenderTargetData(device.target,readback));D3DLOCKED_RECT lock{};ok(readback->LockRect(&lock,nullptr,D3DLOCK_READONLY));
        std::ofstream image(std::string(argv[2])+"/overlay-"+std::to_string(page)+"-"+std::to_string(unsigned(white))+".fgr",std::ios::binary);const uint32_t header[]={0x31524746,W,H,D3DFMT_A16B16G16R16F,8};image.write(reinterpret_cast<const char*>(header),sizeof header);
        for(unsigned y=0;y<H;++y){auto* row=static_cast<const unsigned char*>(lock.pBits)+y*lock.Pitch;image.write(reinterpret_cast<const char*>(row),W*8);
            for(unsigned x=0;x<W;++x){float peak=0;for(unsigned k=0;k<3;++k){std::uint16_t h;std::memcpy(&h,row+x*8+k*2,2);const float value=half(h);assert(std::isfinite(value)&&value>=0);peak=std::max(peak,value);}peaks[mode]=std::max(peaks[mode],peak);changed[mode]+=peak>0;}
        }ok(readback->UnlockRect());assert(changed[mode]>10000&&changed[mode]<W*H);
    }
    assert(peaks[0]>.5f&&peaks[0]<=1);if(!sdrOnly)assert(peaks[1]>1.2f&&peaks[1]<=2.01f&&peaks[2]>2.4f&&peaks[2]<=4.01f);
      if(page==2&&!sdrOnly){
        ImGuiWindow* content=nullptr;for(auto* child:parent->DC.ChildWindows)if(child!=nav&&child->Active)content=child;assert(content);
        ImGui::SetScrollY(content,content->ScrollMax.y);draw(160);draw(160);calibrationExpected=true;
        ImGui::ActivateItemByID(content->GetID("Show HDR calibration"));draw(160);draw(160);
        ImGui::SetScrollY(content,content->ScrollMax.y);draw(160);draw(160);
        float calibrationPeaks[2]{};
        for(unsigned mode=0;mode<2;++mode){draw(mode?320:160);ok(real->GetRenderTargetData(device.target,readback));D3DLOCKED_RECT lock{};ok(readback->LockRect(&lock,nullptr,D3DLOCK_READONLY));
          std::ofstream output(std::string(argv[2])+"/calibration-"+std::to_string(mode)+".fgr",std::ios::binary);const uint32_t header[]={0x31524746,W,H,D3DFMT_A16B16G16R16F,8};output.write(reinterpret_cast<const char*>(header),sizeof header);
          for(unsigned y=0;y<H;++y){const auto* row=static_cast<const unsigned char*>(lock.pBits)+y*lock.Pitch;output.write(reinterpret_cast<const char*>(row),W*8);for(unsigned x=0;x<W;++x){std::uint16_t value;std::memcpy(&value,row+x*8,2);calibrationPeaks[mode]=std::max(calibrationPeaks[mode],half(value));}}
          ok(readback->UnlockRect());assert(calibrationPeaks[mode]>12.4f);}
        assert(calibrationPeaks[0]==calibrationPeaks[1]);std::printf("CALIBRATION_GPU_PASS peak=%g uiIndependent=1 stateRestored=1\n",calibrationPeaks[0]);
        // Return to the checkbox before closing it; invisible ImGui items cannot receive activation.
        ImGui::SetScrollY(content,0);draw(160);draw(160);ImGui::SetScrollY(content,450);draw(160);draw(160);
      }
      std::printf("OVERLAY_GPU_PASS page=%s sdrPeak=%g white160Peak=%g white320Peak=%g pixels=%u/%u/%u actualPanel=1 snapshotLoaded=1 privateTarget=1 windowsHDROutput=0\n",pages[page],peaks[0],peaks[1],peaks[2],changed[0],changed[1],changed[2]);
      if(page==7){
        ImGui::ActivateItemByID(parent->GetID("Save"));draw(0);
        for(unsigned wait=0;wait<500&&service->status().state!=NorthlightSettings::Status::State::Saved;++wait){Sleep(10);draw(0);}
        assert(service->status().state==NorthlightSettings::Status::State::Saved&&service->status().restartRequired);
        NorthlightRegionalShadow::Table ranges;std::string error;assert(NorthlightRegionalShadow::load(std::string(argv[2])+"/shadow-range-profiles.ini",ranges,error));
        assert(ranges.fallback==3000&&ranges.at("Azeroth",40)==3000&&ranges.at("Azeroth",12)==2048);
      }
      if(page==8){
        settleService();
        ImGuiWindow* content=nullptr;for(auto* child:parent->DC.ChildWindows)if(child!=nav&&child->Active)content=child;assert(content);
        auto toggleTree=[&](const char* field,bool canopy,bool crown){
            const auto id=ImHashStr("##value",0,ImHashStr(field,0,ImHashStr("rows",0,content->GetID("sky"))));
            ImGui::ActivateItemByID(id);draw(0);
            for(unsigned wait=0;wait<500;++wait){
                draw(0);
                const auto update=service->after("");
                if(update&&update->preview&&update->config.quality.treeCanopy==canopy&&update->config.quality.treeCrown==crown)return;
                Sleep(10);
            }
            assert(false&&"Tree lighting checkbox did not apply independently");
        };
        toggleTree("Q\tQuality\tTreeCanopy",false,true);
        toggleTree("Q\tQuality\tTreeCrown",false,false);
        toggleTree("Q\tQuality\tTreeCanopy",true,false);
        settleService();
        for(unsigned wait=0;wait<500;++wait){
            ImGui::ActivateItemByID(parent->GetID("Compare"));draw(0);
            assert(parent->Hidden);
            const auto update=service->after("");
            if(update&&!update->preview&&update->config.quality.treeCrown)break;
            Sleep(10);
        }
        assert(!service->after("")->preview&&service->after("")->config.quality.treeCrown);
        draw(0);assert(!parent->Hidden);
        settleService();
        assert(service->after("")->preview&&!service->after("")->config.quality.treeCrown);
        ImGui::ActivateItemByID(parent->GetID("Changes"));draw(0);draw(0);
        assert(!GImGui->OpenPopupStack.empty());
        auto* review=GImGui->OpenPopupStack.back().Window;assert(review);
        ImGui::ActivateItemByID(ImHashStr("Undo",0,review->GetID("Q\tQuality\tTreeCrown")));draw(0);draw(0);
        settleService();
        assert(GImGui->OpenPopupStack.empty()&&service->after("")->config.quality.treeCrown);
        toggleTree("Q\tQuality\tTreeCrown",true,false);
        settleService();
        std::puts("SETTINGS_REVIEW_GPU_PASS compare=1 restored=1 undo=1");
        const auto previousSerial=service->status().serial;
        ImGui::ActivateItemByID(parent->GetID("Save"));draw(0);
        for(unsigned wait=0;wait<500&&service->status().state!=NorthlightSettings::Status::State::Saved;++wait){Sleep(10);draw(0);}
        assert(service->status().state==NorthlightSettings::Status::State::Saved);
        const NorthlightSettings::Document saved(NorthlightSettings::readImage(std::filesystem::path(argv[2])/"northlight-quality.ini").raw);
        assert(NorthlightSettings::explicitValue(saved,"Quality","TreeCrown")=="0");
        for(unsigned wait=0;wait<500&&service->status().serial<previousSerial+2;++wait){Sleep(10);draw(0);}
        assert(service->status().serial>=previousSerial+2);
        draw(0);
        std::puts("TREE_MENU_PASS independent=1 livePreview=1 saved=1");
      }
    }
    auto* shadow=selectPage("Light & shadows");
    ImGui::ActivateItemByID(ImHashStr("##jump",0,lightingHeader));draw(0);draw(0);
    assert(!GImGui->OpenPopupStack.empty());
    auto* jumpMenu=GImGui->OpenPopupStack.back().Window;assert(jumpMenu);
    ImGui::SetScrollY(jumpMenu,jumpMenu->ScrollMax.y);draw(0);draw(0);
    ImGui::ActivateItemByID(jumpMenu->GetID("Terrain shadow range"));draw(0);draw(0);
    assert(GImGui->OpenPopupStack.empty()&&shadow->Scroll.y>0);
    selectRegion("1497@inside","Azeroth:1497","Undercity  (Azeroth:1497)");
    ImGui::SetScrollY(shadow,shadow->ScrollMax.y);draw(0);draw(0);
    const auto undercity=ImHashStr("##value",0,ImHashStr("S\tAzeroth:1497\tterrain_radius",0,shadow->GetID("zone-range")));
    ImGui::ActivateItemByID(undercity);GImGui->NavNextActivateFlags=ImGuiActivateFlags_PreferInput;draw(0);draw(0);
    assert(ImGui::TempInputIsActive(undercity));key(ImGuiKey_Escape);
    overview=selectPage("Overview");
    ImGui::SetScrollY(overview,0);draw(0);draw(0);
    const auto quick=ImHashStr("rows",0,overview->GetID("Quick toggles"));
    auto flip=[&](ImGuiID table,const char* field){
        ImGui::ActivateItemByID(ImHashStr("##value",0,ImHashStr(field,0,table)));draw(0);draw(0);
        assert(GImGui->OpenPopupStack.empty());
    };
    chooseEngine(overview,"Accelerated");
    const auto engineValue=[&]{
        const NorthlightSettings::Document cfg(NorthlightSettings::readImage(std::filesystem::path(argv[2])/"northlight-renderer.ini").raw);
        return NorthlightSettings::explicitValue(cfg,"Renderer","EngineMode");
    };
    assert(engineValue()=="~"||engineValue()=="standard");
    flip(quick,"H\tWaterIntegration\tEnable");
    auto* water=selectPage("Surfaces & water");
    ImGui::SetScrollY(water,0);draw(0);draw(0);
    typeSearch("ReflectionScenery");key(ImGuiKey_Enter);draw(0);draw(0);
    flip(ImHashStr("rows",0,water->GetID("reflections")),"W\tWater\tReflectionScenery");
    typeSearch("Underwater");key(ImGuiKey_Enter);draw(0);draw(0);
    flip(ImHashStr("rows",0,water->GetID("liquids")),"W\tWater\tUnderwater");
    ImGui::SetScrollY(water,0);draw(0);draw(0);
    flip(ImHashStr("rows",0,water->GetID("surface")),"W\tWater\tRipples");
    const auto waterPath=std::filesystem::path(argv[2])/"water.ini";
    const auto hostPath=std::filesystem::path(argv[2])/"water-host.ini";
    auto waterValue=[&](const char* key){
        return NorthlightSettings::explicitValue(NorthlightSettings::Document(NorthlightSettings::readImage(waterPath).raw),"Water",key);
    };
    // Only the confirmed introduction writes a water tier. The draft must
    // leave its values intact until Save, including the pending Ripples edit.
    assert(waterValue("Underwater")=="~");
    for(auto key:{"Ripples","ShoreWaves","SlimeShoreWaves","Puddles","Caustics","FineHighlights",
                  "RainRingStrength","UnderwaterDaylight","AntiAliasing"})
        assert(waterValue(key)==(skipSetup?"~":"1"));
    assert(waterValue("ReflectionScenery")==(skipSetup?"~":"1"));
    assert(waterValue("ReflectionResolution")==(skipSetup?"~":"100"));
    settleService();
    ImGui::ActivateItemByID(parent->GetID("Save"));draw(0);settleService();
#if defined(__i386__)
    assert(engineValue()=="accelerated");
#else
    assert(engineValue()=="~");
#endif
    assert(waterValue("Ripples")=="0"&&waterValue("RippleStrength")=="1.25");
    assert(waterValue("ShoreWaves")==(skipSetup?"~":"1"));
    assert(waterValue("SlimeShoreWaves")==(skipSetup?"~":"1"));
    // A confirmed Quality introduction starts with scenery on. Skip leaves it at the water default.
    assert(waterValue("Underwater")=="0"&&waterValue("ReflectionScenery")==(skipSetup?"1":"0"));
    assert(NorthlightSettings::explicitValue(NorthlightSettings::Document(NorthlightSettings::readImage(hostPath).raw),"WaterIntegration","Enable")=="1");
    std::puts("WATER_TOGGLES_GPU_PASS quick=1 water=2 ripples=1 strengthPreserved=1 onSave=1");
    const auto waterHeader=parent->GetID(int(NorthlightIndex::Page::Water));
    ImGui::ActivateItemByID(ImHashStr("Collapse all",0,waterHeader));draw(0);draw(0);
    typeSearch("WaveSpeed");key(ImGuiKey_Enter);draw(0);draw(0);
    assert(activePage()==water);
    const auto speed=ImHashStr("##value",0,ImHashStr("W	Water	WaveSpeed",0,ImHashStr("rows",0,water->GetID("surface"))));
    ImGui::ActivateItemByID(speed);GImGui->NavNextActivateFlags=ImGuiActivateFlags_PreferInput;draw(0);draw(0);
    assert(ImGui::TempInputIsActive(speed));key(ImGuiKey_Escape);
    ImGui::ActivateItemByID(ImHashStr("Expand all",0,waterHeader));draw(0);draw(0);
    std::puts("SETTINGS_WATER_GPU_PASS revealAdvanced=1");
    typeSearch("Regional slime");key(ImGuiKey_Enter);draw(0);draw(0);
    const auto slime=ImHashStr("##mode",0,ImHashStr("W\tRegionalSlime\t1497",0,water->GetID("regional-slime")));
    ImGui::ActivateItemByID(slime);draw(0);draw(0);assert(GImGui->OpenPopupStack.Size>0);key(ImGuiKey_Escape);
    selectRegion("990001","990001","Area 990001");
    const auto customSlime=ImHashStr("##mode",0,ImHashStr("W\tRegionalSlime\t990001",0,water->GetID("regional-slime")));
    ImGui::ActivateItemByID(customSlime);draw(0);draw(0);assert(GImGui->OpenPopupStack.Size>0);key(ImGuiKey_Escape);
    selectRegion("All regions","default","All regions (default)");
    const auto unsupportedSlime=ImHashStr("##mode",0,ImHashStr("W\tRegionalSlime\tdefault",0,water->GetID("regional-slime")));
    ImGui::ActivateItemByID(unsupportedSlime);draw(0);draw(0);assert(GImGui->OpenPopupStack.Size==0);
    selectRegion("1497@inside","Azeroth:1497","Undercity  (Azeroth:1497)");
    typeSearch("night_red_curve");key(ImGuiKey_Enter);draw(0);assert(nav->Active&&activePage());
    typeSearch("SpellLayerClasses");key(ImGuiKey_Enter);draw(0);draw(0);
    auto* colour=activePage();assert(colour);
    auto mask=ImHashStr("##value",0,ImHashStr("Q\tQuality\tSpellLayerClasses",0,ImHashStr("rows",0,colour->GetID("spells"))));
    ImGui::ActivateItemByID(mask);draw(0);draw(0);
    assert(!GImGui->OpenPopupStack.empty());
    auto* blend=GImGui->OpenPopupStack.back().Window;assert(blend);
    ImGui::ActivateItemByID(blend->GetID("Multiply"));draw(0);draw(0);
    key(ImGuiKey_Escape);settleService();
    assert(service->after("")->config.quality.spellLayerClasses==11);
    headerButton("Advanced");
    ImGui::ActivateItemByID(parent->GetID("Save"));draw(0);draw(0);
    auto* hidden=ImGui::FindWindowByName("Save hidden changes?");assert(hidden&&hidden->Active);
    ImGui::ActivateItemByID(hidden->GetID("Cancel"));draw(0);draw(0);
    assert(service->after("")->preview);
    headerButton("Advanced");
    ImGui::ActivateItemByID(parent->GetID("Revert"));draw(0);settleService();
    assert(service->after("")->config.quality.spellLayerClasses==15);
    std::puts("SETTINGS_HIDDEN_GPU_PASS mask=11 cancel=1 preserved=1 reverted=1");
    auto* content=selectPage("Performance");
    ImGui::SetScrollY(content,0);draw(0);draw(0);
    ImGui::ActivateItemByID(content->GetID("Show compact HUD while settings are closed (this session)"));draw(0);draw(0);
    toggle();assert(overlay->visible());
    NorthlightPerformance::store().reset(reinterpret_cast<uintptr_t>(&device));
    for(unsigned i=0;i<240;++i){draw(0);Sleep(5);}
    auto* hud=ImGui::FindWindowByName("##NorthlightPerformanceHUD");assert(hud&&hud->Active&&!ImGui::GetIO().WantTextInput);
    ok(real->GetRenderTargetData(device.target,readback));D3DLOCKED_RECT l{};ok(readback->LockRect(&l,nullptr,D3DLOCK_READONLY));
    {std::ofstream image(std::string(argv[2])+"/monitor-hud.fgr",std::ios::binary);const uint32_t header[]={0x31524746,W,H,D3DFMT_A16B16G16R16F,8};image.write(reinterpret_cast<const char*>(header),sizeof header);for(unsigned y=0;y<H;++y)image.write(static_cast<const char*>(l.pBits)+y*l.Pitch,W*8);}ok(readback->UnlockRect());
    std::puts("MONITOR_HUD_GPU_PASS closed_menu=visible input=passthrough state=restored real_private_frame_intervals=1");
    toggle();draw(0);draw(0);
    ok(real->GetRenderTargetData(device.target,readback));ok(readback->LockRect(&l,nullptr,D3DLOCK_READONLY));
    {std::ofstream image(std::string(argv[2])+"/monitor-performance.fgr",std::ios::binary);const uint32_t header[]={0x31524746,W,H,D3DFMT_A16B16G16R16F,8};image.write(reinterpret_cast<const char*>(header),sizeof header);for(unsigned y=0;y<H;++y)image.write(static_cast<const char*>(l.pBits)+y*l.Pitch,W*8);}ok(readback->UnlockRect());
    overlay.reset();service.reset();readback->Release();device.target->Release();real->Release();api->Release();FreeLibrary(module);DestroyWindow(window);UnregisterClassW(wc.lpszClassName,wc.hInstance);
}
