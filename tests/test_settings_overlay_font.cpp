// The settings overlay's embedded font (src/generated/overlay_font_roboto.h) loads through ImGui's own decompressor and
// rasterizer (built natively with the overlay's ImGui config; tests/test_settings_overlay.py).
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <cstdio>
#include "imgui.h"
#include "overlay_font_roboto.h"
#include "imgui_internal.h"
#include "d3d11_settings.h"

static int asserts=0;
void northlightImGuiAssert(const char* expression,const char* file,int line){++asserts;std::fprintf(stderr,"ImGui assertion %s (%s:%d)\n",expression,file,line);}

// Exercise the ReShade adapter with the real ImGui layout, in a temporary
// settings directory. The SDK build separately checks the host API surface.
static bool checkReShadeIndex(const char* root){
    namespace I=NorthlightIndex;
    using Step=I::IntroductionUI::Step;
    NorthlightSettings::writeImage(std::filesystem::path(root)/"northlight-quality.ini","[Quality]\nGIStrength=87\nCelestialStyle=1\nAOMethod=GTAO\nAOQuality=Low\nContactShadows=1\n");
    const auto installProfiles=[](const std::filesystem::path& folder){
        const auto presets=folder/"appearance-presets";
        std::filesystem::create_directories(presets);
        NorthlightSettings::writeImage(folder/"celestial-profiles.ini","[default]\nfog_strength=2\n[Appearance]\nPalette=Custom\n");
        NorthlightSettings::writeImage(presets/"Custom.ini","[default]\ntone_curve_strength=0.25\n");
        NorthlightSettings::writeImage(presets/"Vibrant.ini","[default]\ntone_curve_strength=0.5\n");
        NorthlightSettings::writeImage(presets/"Atmospheric.ini","[default]\ntone_curve_strength=0.75\n");
    };
    installProfiles(root);
    NorthlightSettings::writeImage(std::filesystem::path(root)/"water.ini","[Water]\nShoreWaves=0\nShortReflectionDistance=1\nWaveStrength=1.5\n");
    nl11::SettingsOverlay panel(root);
    auto& io=ImGui::GetIO();
    io.DisplaySize={1280,800};
    io.FontGlobalScale=.5f;
    io.IniFilename=nullptr;
    float frameHeight=680;
    auto frame=[&](float width,nl11::SettingsOverlay* fresh=nullptr){
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({width,frameHeight});
        ImGui::Begin("Northlight");
        (fresh?*fresh:panel).draw();
        ImGui::End();
        ImGui::Render();
    };
    const auto original=ImGui::GetStyle();
    {
        const auto clean=std::filesystem::path(root)/"fresh";
        std::filesystem::create_directories(clean);
        nl11::SettingsOverlay fresh(clean);
        frame(350,&fresh);frame(350,&fresh);
        auto* window=ImGui::FindWindowByName("Northlight");
        if(!window||!fresh.showIntroduction||fresh.canSkipIntroduction)return false;
        ImGui::ActivateItemByID(window->GetID("Skip"));frame(350,&fresh);frame(350,&fresh);
        if(!fresh.showIntroduction||NorthlightSettings::Introduction::seen(clean))return false;
        ImGui::ActivateItemByID(window->GetID("Continue"));frame(350,&fresh);frame(350,&fresh);
        if(fresh.introduction.step!=Step::Sky||fresh.store.read()[0].exists||NorthlightSettings::Introduction::seen(clean))return false;
        ImGui::ActivateItemByID(window->GetID("Forever"));frame(350,&fresh);frame(350,&fresh);
        if(!fresh.previewQuality||!fresh.previewQuality->celestialStyle||fresh.store.read()[0].exists)return false;
        ImGui::ActivateItemByID(window->GetID("Save and continue"));frame(350,&fresh);frame(350,&fresh);
        if(fresh.showIntroduction||!NorthlightSettings::Introduction::seen(clean)||
           fresh.saved[0].raw.find("Preset=Quality")==std::string::npos||
           fresh.saved[0].raw.find("CelestialStyle=Forever")==std::string::npos)return false;
    }
    {
        const auto disabled=std::filesystem::path(root)/"sky-off";
        std::filesystem::create_directories(disabled);
        const std::string settings="[Quality]\nCelestialEffects=0\nGIStrength=87\n";
        NorthlightSettings::writeImage(disabled/"northlight-quality.ini",settings);
        nl11::SettingsOverlay host(disabled);
        frame(780,&host);
        auto* window=ImGui::FindWindowByName("Northlight");
        const auto click=[&](const char* label){
            ImGui::ActivateItemByID(window->GetID(label));frame(780,&host);frame(780,&host);
        };
        click("Continue");click("Forever");
        if(!host.previewQuality||host.previewQuality->celestialEffects||host.store.read()[0].raw!=settings)return false;
        click("Save and continue");
        if(!host.introduction.showingShortcut()||host.quality.celestialEffects||host.quality.celestialStyle!=1||
           host.saved[0].raw!=settings+"CelestialStyle=Forever\n")return false;
    }
    {
        const auto limited=std::filesystem::path(root)/"limited";
        std::filesystem::create_directories(limited);
        nl11::SettingsOverlay host(limited);
        host.read();
        auto& controls=host.controls;
        controls.erase(std::remove_if(controls.begin(),controls.end(),[](const auto& c){return c.isSkyStyle();}),controls.end());
        frame(780,&host);
        auto* window=ImGui::FindWindowByName("Northlight");
        ImGui::ActivateItemByID(window->GetID("Forever"));frame(780,&host);frame(780,&host);
        if(host.previewQuality||!host.introduction.selection.empty())return false;
        ImGui::ActivateItemByID(window->GetID("Continue"));frame(780,&host);frame(780,&host);
        if(host.showIntroduction||host.saved[0].raw.find("CelestialStyle")!=std::string::npos)return false;
    }
    for(bool forever:{false,true})for(const std::string palette:{"Default","Vibrant","Atmospheric"}){
        const auto folder=std::filesystem::path(root)/((forever?"forever-":"original-")+palette);
        installProfiles(folder);
        const std::string quality="[Quality]\nGIStrength=87\nCelestialStyle=1\n";
        NorthlightSettings::writeImage(folder/"northlight-quality.ini",quality);
        nl11::SettingsOverlay host(folder);
        frame(780,&host);
        auto* window=ImGui::FindWindowByName("Northlight");
        const auto click=[&](const std::string& id){
            ImGui::ActivateItemByID(window->GetID(id.c_str()));frame(780,&host);frame(780,&host);
        };
        const auto initial=host.saved;
        click("Continue");click(palette+"##palette");
        if(!host.previewQuality||!host.previewQuality->celestialStyle)return false;
        click("Saved##palette");
        if(host.previewAppearance||host.previewQuality||host.store.read()!=initial)return false;
        click(palette+"##palette");
        if(!forever)click("Default");
        const float strength=palette=="Vibrant"?.5f:palette=="Atmospheric"?.75f:0;
        if(!host.previewAppearance||host.previewAppearance->palette!=palette||
           host.previewAppearance->fallback.toneStrength!=strength||host.previewAppearance->fallback.fogStrength!=2||
           !host.previewQuality||host.previewQuality->celestialStyle!=unsigned(forever)||host.store.read()!=initial)return false;
        click("Save and continue");
        if(!host.introduction.showingShortcut()||host.previewAppearance||host.previewQuality||
           host.savedPalette!=palette||host.quality.celestialStyle!=unsigned(forever)||
           (forever&&host.saved[0].raw!=quality)||
           host.saved[2].raw!="[default]\nfog_strength=2\n[Appearance]\nPalette="+palette+"\n")return false;
    }
    frame(780);frame(780);
    auto* welcome=ImGui::FindWindowByName("Northlight");
    if(!welcome||!panel.showIntroduction||!panel.canSkipIntroduction)return false;
    const char custom[]="119\0" "1\0" "0\0" "1\0";
    if(nl11::SettingsOverlay::overlayShortcut(custom,sizeof(custom))!="Ctrl+Alt+F8")return false;
    frame(350);
    const auto before=panel.saved;
    using Preset=NorthlightQuality::Preset;
    const auto choose=[&](const char* key,Preset expected,bool forever=true){
        ImGui::ActivateItemByID(welcome->GetID(key));frame(350);frame(350);
        panel.endFrame();
        if(!panel.showIntroduction||panel.introduction.showingShortcut()||panel.store.read()!=before||
            panel.quality.preset!=Preset::Quality||!panel.reload)return false;
        panel.reload=false;
        if(panel.quality.celestialStyle!=1)return false;
        if(expected==Preset::Quality&&forever)return !panel.previewQuality;
        if(expected!=Preset::Quality&&panel.previewQuality){
            const auto tier=NorthlightQuality::preset(expected);
            if(panel.previewQuality->aoMethod!=tier.aoMethod||panel.previewQuality->aoQuality!=tier.aoQuality||
               panel.previewQuality->contactShadows!=tier.contactShadows||panel.previewQuality->giStrength!=87)return false;
        }
        return panel.previewQuality&&panel.previewQuality->preset==expected&&
               panel.previewQuality->celestialStyle==unsigned(forever);
    };
    const auto navigate=[&](const char* key,Step expected){
        ImGui::ActivateItemByID(welcome->GetID(key));frame(350);frame(350);
        panel.endFrame();
        return panel.showIntroduction&&panel.introduction.step==expected&&panel.store.read()==before&&!panel.reload;
    };
    if(!choose("Performance",Preset::Performance)||!choose("Balanced",Preset::Balanced)||
       !choose("Quality",Preset::Quality)||!navigate("Continue",Step::Sky)||
       !choose("Default",Preset::Quality,false)||!navigate("Back",Step::Quality)||
       !choose("Performance",Preset::Performance,false)||!navigate("Continue",Step::Sky))return false;
    if(!choose("Atmospheric##palette",Preset::Performance,false)||!panel.previewAppearance)return false;
    panel.endFrame(); // ReShade closed the tab without a click.
    if(panel.previewQuality||panel.previewAppearance||!panel.reload||!panel.introduction.selection.empty()||!panel.showIntroduction)return false;
    panel.reload=false;
    if(panel.introduction.step!=Step::Quality||!choose("Balanced",Preset::Balanced)||
       !navigate("Continue",Step::Sky)||!choose("Default",Preset::Balanced,false)||
       !choose("Vibrant##palette",Preset::Balanced,false)||!panel.previewAppearance||
       !navigate("Back",Step::Quality))return false;
    ImGui::ActivateItemByID(welcome->GetID("Skip"));frame(780);frame(780);
    if(panel.previewQuality||panel.previewAppearance||!panel.reload||panel.store.read()!=before)return false;
    panel.reload=false;
    if(panel.showIntroduction||panel.saved!=before||!NorthlightSettings::Introduction::seen(root))return false;
    if(nl11::SettingsOverlay(root).showIntroduction||!panel.introduction.showingShortcut())return false;
    ImGui::ActivateItemByID(welcome->GetID("OK"));frame(780);frame(780);frame(780);
    if(panel.introduction.showingShortcut())return false;
    // Open the same setup screen at narrow width and apply a different preset.
    ImGuiWindow* setupLinkPage=nullptr;
    for(auto* child:welcome->DC.ChildWindows)if(child->Active&&child->ChildId!=welcome->GetID("nav"))setupLinkPage=child;
    if(!setupLinkPage)return false;
    ImGui::ActivateItemByID(setupLinkPage->GetID("Quality preset: Quality..."));frame(780);frame(350);frame(350);
    if(!panel.showIntroduction)return false;
    if(!navigate("Continue",Step::Sky)||!choose("Default",Preset::Quality,false)||
       !navigate("Back",Step::Quality)||!choose("Balanced",Preset::Balanced,false)||
       !navigate("Continue",Step::Sky))return false;
    ImGui::ActivateItemByID(welcome->GetID("Save and continue"));frame(350);frame(350);
    if(panel.showIntroduction||!panel.introduction.showingShortcut()||panel.previewQuality||panel.saved[2].raw!=before[2].raw||
        panel.quality.preset!=NorthlightQuality::Preset::Balanced||panel.quality.celestialStyle!=0)return false;
    if(panel.values[0].count("aomethod")||panel.values[0].count("aoquality")||panel.values[0].count("contactshadows")||
       panel.values[2]["shorewaves"]!="1"||panel.values[2]["slimeshorewaves"]!="1"||panel.values[2]["puddles"]!="1"||
       panel.values[2]["wavestrength"]!="1.5"||panel.values[2]["reflectionresolution"]!="75"||
       panel.values[2].count("shortreflectiondistance")||panel.values[2]["antialiasing"]!="1"||
       panel.values[2]["reflectionscenerydetails"]!="0")return false;
    ImGui::ActivateItemByID(welcome->GetID("OK"));frame(350);frame(780);
    panel.reload=false;
    if(!panel.loaded||!panel.status.empty()||panel.controls.empty()){
        std::fprintf(stderr,"ReShade controls=%zu status=%s\n",panel.controls.size(),panel.status.c_str());return false;
    }
    for(const auto& item:I::Pages){
        const bool available=item.page!=I::Page::Performance&&item.page!=I::Page::Diagnostics;
        if(panel.navigation.has(item.page)!=available)return false;
        if(available){panel.navigation.visit(item.page);frame(780);frame(350);}
    }
    {
        namespace Perf=NorthlightPerformance;
        auto& monitor=panel.monitor;
        Perf::Adapter adapter;
        adapter.owner=0x1234;
        monitor.attach(adapter);
        panel.navigation.setAdvanced(true);
        if(!panel.navigation.has(I::Page::Performance))return false;
        panel.navigation.visit(I::Page::Performance);
        frame(780);
        if(!Perf::store().wanted(adapter.owner)||monitor.familyPanel.hasMax)return false;
        Perf::Frame sample;
        Perf::EffectCpuCosts cpu;
        cpu.totalMs=cpu.byFamilyMs[unsigned(Perf::Family::Hdr)]=.5;
        Perf::EffectGpuCosts gpu;
        gpu.add(Perf::Family::Hdr,1.25);
        Perf::setFamilyCosts(sample,&cpu,&gpu);
        sample.at=Perf::nowMs();
        sample.sceneWidth=1280;sample.sceneHeight=720;
        sample.details.add(Perf::Family::Hdr,"Tone mapping and UI transfer",.5,1.25);
        for(int i=0;i<=1000;++i)Perf::store().publish(adapter.owner,10*i,1000,true,sample);
        monitor.readAt=0;
        // Keep the entire expanded table visible in both layouts.
        io.DisplaySize.y=2000;
        frameHeight=1900;
        const auto openPass=[&](float width,const char* id,const char* label,int columns){
            frame(width);frame(width);
            ImGuiWindow* page=nullptr;
            for(auto* child:welcome->DC.ChildWindows)if(child->Active&&child->ChildId!=welcome->GetID("nav"))page=child;
            if(!page)return false;
            const auto key=page->GetID(id);
            const auto* table=ImGui::TableFindByID(key);
            if(!table||table->ColumnsCount!=columns||table->CurrentRow!=int(Perf::FamilyCostCount)){
                std::fprintf(stderr,"%s missing or unexpected table at %.0f px (%d columns, %d rows)\n",
                             id,width,table?table->ColumnsCount:-1,table?table->CurrentRow:-1);
                return false;
            }
            ImGui::ActivateItemByID(ImHashStr(label,0,key));frame(width);frame(width);
            table=ImGui::TableFindByID(key);
            if(table&&table->CurrentRow==int(Perf::FamilyCostCount)+1)return true;
            std::fprintf(stderr,"%s did not reveal the HDR pass (%d rows)\n",id,table?table->CurrentRow:-1);
            return false;
        };
        if(!openPass(1200,"monitor-families",Perf::familyName(Perf::Family::Hdr),5)||
           !openPass(350,"monitor-families-compact","HDR",3))return false;
        const auto* peak=monitor.familyPanel.peaks.find(Perf::Family::Hdr,"Tone mapping and UI transfer");
        if(monitor.timing.fps!=100||monitor.timing.low1!=100||monitor.timing.low01!=100||
           monitor.timing.graphCount!=240||monitor.timing.frame.sceneWidth!=1280||
           !peak||peak->gpuMs!=1.25||peak->cpuMs!=.5)return false;
        const auto drawHud=[&](bool open){
            panel.overlayOpen=open;
            ImGui::NewFrame();panel.drawHud(1);ImGui::Render();
            auto* hud=ImGui::FindWindowByName("##NorthlightPerformanceHUD");
            return hud&&hud->Active;
        };
        monitor.hud=true;
        if(drawHud(true)||!drawHud(false)||drawHud(true))return false;
        monitor.hud=false;
        frame(1200);
        ImGuiWindow* page=nullptr;
        for(auto* child:welcome->DC.ChildWindows)if(child->Active&&child->ChildId!=welcome->GetID("nav"))page=child;
        if(!page)return false;
        ImGui::ActivateItemByID(page->GetID("Reset samples"));frame(1200);frame(1200);
        if(monitor.timing.samples||monitor.timing.graphCount||monitor.familyPanel.hasMax||
           monitor.familyPanel.peaks.count)return false;
        Perf::store().detach(adapter.owner);
        frameHeight=680;io.DisplaySize.y=800;
        panel.navigation.setAdvanced(false);
    }
    if(std::any_of(panel.controls.begin(),panel.controls.end(),[](const auto& c){
        return std::strcmp(c.key,"SkyClouds")==0;
    }))return false;
    if(std::count_if(panel.controls.begin(),panel.controls.end(),[](const auto& c){
        return std::strncmp(c.key,"HeatShimmer",11)==0&&c.page==I::Page::Water&&!c.advanced&&c.initial==1;
    })!=7)return false;
    for(const char* key:{"AOMethod","AOQuality","AORadius","GIRoomLightRetention","GIPreserveRigidRoomLight","ShoreWaves",
                         "SlimeShoreWaves","RegionalSlimeStrength","Caustics","Puddles","ReflectionResolution","ReflectionDistance",
                         "AutoBumpModels","AutoBumpGrass","AutoHeightPolarity","AutoNormalFilter","ShadowProvider","ShadowDirectionSteps",
                         "AutoModelDisplacementStrength","AutoParallaxShadows","RainLensStrength","SandLens","HorizonHaze",
                         "AuroraStrength","SpellLayer","NameMask","AttachedShadowInner","HDRColorSpace","ReflectionSceneryDetails"}){
        const auto control=std::find_if(panel.controls.begin(),panel.controls.end(),[&](const auto& c){return !std::strcmp(c.key,key);});
        if(control==panel.controls.end()||!control->group)return false;
        if(!std::strcmp(key,"AOMethod")&&(control->format(control->initial)!="HBAOPlus"||control->format(5)!="VBAO"))return false;
        if(!std::strcmp(key,"AOQuality")&&control->format(control->initial)!="Medium")return false;
        if(!std::strcmp(key,"AutoBumpModels")&&(control->choiceLabel(2)!="Normal maps + POM"||control->format(2)!="2"))return false;
        if(!std::strcmp(key,"AutoHeightPolarity")&&control->choiceLabel(2)!="Raise dark areas")return false;
        if(!std::strcmp(key,"ShadowProvider")&&control->choiceLabel(0)!="Game")return false;
        if(!std::strcmp(key,"HDRColorSpace")&&control->choiceLabel(1)!="HDR10 (Rec. 2020, PQ)")return false;
    }
    const auto contacts=std::find_if(panel.controls.begin(),panel.controls.end(),[](const auto& c){
        return std::strcmp(c.key,"ContactShadows")==0;
    });
    if(contacts==panel.controls.end()||contacts->page!=I::Page::Lighting||contacts->advanced||contacts->initial!=0)return false;
    const auto scatter=std::find_if(panel.controls.begin(),panel.controls.end(),[](const auto& c){
        return std::strcmp(c.key,"PointLightFogScatter")==0;
    });
    if(scatter==panel.controls.end()||scatter->page!=I::Page::Atmosphere||scatter->advanced||
       !scatter->integer||scatter->low!=0||scatter->initial!=75||scatter->high!=200)return false;
    std::snprintf(panel.searchText.data(),panel.searchText.size(),"WorldFog");
    frame(780);
    if(panel.hits.empty()||panel.controls[panel.hits.front().second].page!=I::Page::Atmosphere)return false;
    std::snprintf(panel.searchText.data(),panel.searchText.size(),"Forever");
    frame(780);
    if(panel.hits.size()!=1||!panel.controls[panel.hits.front().second].isSkyStyle())return false;
    panel.searchText[0]=0;
    auto* window=ImGui::FindWindowByName("Northlight");
    if(!window)return false;
    auto visit=[&](I::Page target,float width)->ImGuiWindow*{
        panel.navigation.visit(target);
        frame(width);frame(width);
        for(auto* child:window->DC.ChildWindows)if(child->Active&&child->ChildId!=window->GetID("nav"))return child;
        return nullptr;
    };
    auto selectSky=[&](I::Page target,float width,const char* choice){
        auto* page=visit(target,width);
        if(!page)return false;
        ImGui::ActivateItemByID(ImHashStr(choice,0,ImHashStr("CelestialStyle",0,ImHashStr("controls",0,page->GetID("sky")))));
        frame(width);
        return true;
    };
    if(!selectSky(I::Page::Atmosphere,780,"Forever")||panel.edits[{0,"CelestialStyle"}]!="Forever")return false;
    if(!selectSky(I::Page::Atmosphere,350,"Default")||!panel.edits.empty())return false;
    if(!selectSky(I::Page::Atmosphere,350,"Forever"))return false;
    auto* overview=visit(I::Page::Overview,780);
    if(!overview)return false;
    ImGui::ActivateItemByID(ImHashStr("##value",0,ImHashStr("Enable",0,overview->GetID("quick"))));frame(780);
    if(!panel.edits.count({2,"Enable"}))return false;
    auto* water=visit(I::Page::Water,780);
    if(!water)return false;
    for(auto key:{"ReflectionScenery","Underwater"}){
        auto* group=I::groupFor(I::Page::Water,key);
        const auto controls=ImHashStr("controls",0,water->GetID(group->id));
        ImGui::ActivateItemByID(ImHashStr("##value",0,ImHashStr(key,0,controls)));frame(780);
        if(!panel.edits.count({2,key}))return false;
    }
    const auto surface=ImHashStr("controls",0,water->GetID("surface"));
    ImGui::ActivateItemByID(ImHashStr("##value",0,ImHashStr("Ripples",0,surface)));frame(780);
    if(!panel.edits.count({2,"Ripples"}))return false;
    auto* page=visit(I::Page::Lighting,780);
    if(!page)return false;
    if(!panel.groups().canFold)return false;
    ImGui::ActivateItemByID(ImHashStr("##value",0,ImHashStr("GI",0,ImHashStr("controls",0,page->GetID("gi")))));frame(780);
    if(!panel.edits.count({0,"GI"}))return false;
    const auto savedDraft=panel.store.read();
    const auto pending=panel.edits;
    panel.reload=false;
    ImGui::ActivateItemByID(window->GetID("Preview"));frame(780);
    panel.endFrame();
    if(!panel.reload||!panel.visiblePreview()||panel.visiblePreview()->quality.gi==panel.quality.gi||
       !panel.visiblePreview()->quality.celestialStyle||panel.store.read()!=savedDraft)return false;
    panel.reload=false;
    panel.compareSaved(true);
    if(!panel.reload||panel.visiblePreview()||panel.edits!=pending)return false;
    panel.reload=false;
    panel.compareSaved(true);
    if(panel.reload)return false;
    panel.compareSaved(false);
    if(!panel.reload||!panel.visiblePreview())return false;
    panel.reload=false;
    panel.endFrame(); // Closing a ReShade tab must restore the file without losing edits.
    if(!panel.reload||panel.visiblePreview()||panel.edits!=pending||panel.store.read()!=savedDraft)return false;
    frame(780);
    ImGui::ActivateItemByID(window->GetID("Save and apply"));frame(780);
    if(!panel.reload||!panel.edits.empty()||panel.values[0].count("gi")!=1||panel.quality.celestialStyle!=1)return false;
    if(panel.values[2]["enable"]!="0"||panel.values[2]["reflectionscenery"]!="0"||
       panel.values[2]["underwater"]!="0"||panel.values[2]["ripples"]!="0")return false;
    panel.edits[{0,"AOMethod"}]="VBAO";
    panel.edits[{0,"AOQuality"}]="High";
    panel.edits[{0,"ContactAO"}]="0";
    panel.edits[{2,"ShoreWaves"}]="0";
    panel.edits[{2,"SlimeShoreWaves"}]="0.75";
    panel.save();
    if(panel.quality.aoMethod!=5||panel.quality.aoQuality!=0||panel.quality.contactAO||
       panel.values[2]["shorewaves"]!="0"||panel.values[2]["slimeshorewaves"]!="0.75")return false;
    panel.edits[{1,"HDRColorSpace"}]="1";
    panel.edits[{2,"Ripples"}]="1";
    if(panel.canPreview())return false;
    panel.edits[{1,"HDRUIWhite"}]="275";
    panel.previewEdits();
    namespace HDR=NorthlightHdrSettingsContract;
    if(!panel.visiblePreview()||panel.visiblePreview()->hdr[HDR::UIWhite]!=275||
       panel.visiblePreview()->hdr[HDR::ColorSpace]!=0)return false;
    panel.read();
    if(panel.staged||!panel.edits.empty())return false;
    const auto& style=ImGui::GetStyle();
    return !asserts&&style.FrameRounding==original.FrameRounding&&style.Colors[ImGuiCol_Button].x==original.Colors[ImGuiCol_Button].x;
}

int main(int argc,char** argv){
    ImGui::CreateContext();
    ImFontAtlas* atlas=ImGui::GetIO().Fonts;
    static const ImWchar ranges[]={0x0020,0x00FF,0x0400,0x045F,0};
    ImFontConfig config;config.OversampleH=2;config.OversampleV=1;
    ImFont* font=atlas->AddFontFromMemoryCompressedTTF(NorthlightOverlayFont::RobotoMediumCompressed,int(NorthlightOverlayFont::RobotoMediumCompressedSize),32.f,&config,ranges);
    unsigned char* pixels=nullptr;int width=0,height=0;
    atlas->GetTexDataAsRGBA32(&pixels,&width,&height);
    const ImFontGlyph* a=font?font->FindGlyphNoFallback('A'):nullptr;
    const ImFontGlyph* e=font?font->FindGlyphNoFallback(0xE4):nullptr;   // a-umlaut: the Latin-1 range is in the font
    const ImFontGlyph* cyrillic=font?font->FindGlyphNoFallback(0x042F):nullptr;
    const bool ok=font&&atlas->IsBuilt()&&pixels&&width>0&&height>0&&a&&a->X1>a->X0&&e&&cyrillic&&asserts==0;
    const bool index=ok&&argc==2&&checkReShadeIndex(argv[1]);
    ImGui::DestroyContext();
    if(!index){std::fprintf(stderr,"ReShade Index test failed\n");return 1;}
    std::puts("ReShade Index: wide and compact layouts, lookup, save and style restoration OK");
    if(!ok){std::fprintf(stderr,"embedded font failed: font=%p glyphA=%p glyphAe=%p glyphCyrillic=%p asserts=%d\n",static_cast<void*>(font),static_cast<const void*>(a),static_cast<const void*>(e),static_cast<const void*>(cyrillic),asserts);return 1;}
    std::printf("embedded Roboto: atlas %dx%d OK\n",width,height);
    return 0;
}
