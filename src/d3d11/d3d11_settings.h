#pragma once
#include "settings_store.h"
#include "settings_introduction.h"
#ifdef small
#undef small // Windows RPC headers define this name before the portable fog code.
#endif
#include "settings_schema.h"
#include "settings_choice_labels.h"
#include "quality_settings.h"
#include "hdr_settings_contract.h"
#include "../overlay/settings_index_ui.h"
#include "../overlay/settings_index_catalog.h"
#include "../overlay/performance_monitor_ui.h"
#include <sstream>
#include <optional>

namespace nl11 {
namespace Index=NorthlightIndex;
struct SettingsOverlay : Index::PanelUI {
    using Page=Index::Page;
    struct Control {
        Page page;
        unsigned file;
        const char* key;
        const char* label;
        float initial,low,high;
        bool integer;
        const Index::Group* group=nullptr;
        bool advanced=false;
        bool isHdrMode()const{return file==1&&std::strcmp(key,"HDRColorSpace")==0;}
        const char* modeLabel(int value)const{return file==0?NorthlightSettings::qualityModeLabel(key,value):nullptr;}
        bool isSkyStyle()const{return file==0&&std::strcmp(key,"CelestialStyle")==0;}
        const char* aoOptions()const{
            if(file!=0)return nullptr;
            if(std::strcmp(key,"AOMethod")==0)return NorthlightSettings::AoMethodOptions;
            if(std::strcmp(key,"AOQuality")==0)return NorthlightSettings::AoQualityOptions;
            return nullptr;
        }
        std::string choiceLabel(float v)const{
            if(isHdrMode())return NorthlightSettings::hdrColorSpaceLabel(v>.5f);
            if(const auto* mode=modeLabel(int(v)))return mode;
            const auto name=format(v);
            return name=="HBAOPlus"?"HBAO+":name;
        }
        bool onOverview()const{return page==Page::Overview||Index::inList(Index::QuickKeys,key);}
        std::string format(float v)const{
            if(isSkyStyle())return NorthlightQuality::celestialStyleName(v!=0);
            if(auto options=aoOptions())return NorthlightSettings::canonicalOption(std::to_string(int(v)),options);
            return integer?std::to_string(int(v)):std::to_string(v);
        }
    };
    std::vector<Control> controls;
    std::array<std::vector<const Index::Group*>,std::size(Index::Pages)> controlGroups;
    int selected=0;
    std::string lastQuery,highlight;
    std::vector<std::pair<int,std::size_t>> hits;
    bool reveal=false;
    using Images=std::array<NorthlightSettings::FileImage,NorthlightSettings::FileCount>;
    std::filesystem::path directory;
    NorthlightSettings::Store store;
    bool showIntroduction=true,canSkipIntroduction=false;
    bool welcomeDrawn=false;
    NorthlightPerformance::MonitorPanel monitor;
    bool overlayOpen=false;
    void drawHud(float scale){
        if(!monitor.hud||overlayOpen)return;
        Index::Theme theme(scale);
        ImGui::SetNextWindowPos({12*scale,12*scale},ImGuiCond_Always);
        ImGui::SetNextWindowSize({410*scale,0},ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(.78f);
        const auto flags=ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoInputs|ImGuiWindowFlags_NoSavedSettings|
                         ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoNav|ImGuiWindowFlags_AlwaysAutoResize;
        if(ImGui::Begin("##NorthlightPerformanceHUD",nullptr,flags))
            monitor.contents(true,scale,false,NorthlightPerformance::GpuTiming::PassSum);
        ImGui::End();
    }
    std::optional<NorthlightQuality::Settings> previewQuality;
    std::optional<NorthlightCelestialProfiles::Table> previewAppearance;
    std::string savedPalette;
    bool vibrant=false,atmospheric=false;
    std::string shortcut="Home";
    bool shortcutLoaded=false;
    // ReShade exposes the binding as four NUL-separated numeric strings.
    static std::string overlayShortcut(const char* data,std::size_t length){
        unsigned keys[4]{};
        for(auto& k:keys){
            if(!length)break;
            while(length&&*data){
                if(*data<'0'||*data>'9')return {};
                k=k*10+unsigned(*data-'0');
                if(k>255)return {};
                ++data;--length;
            }
            if(length){++data;--length;}
        }
        const unsigned vk=keys[0];
        if(!vk)return {};
        std::string key;
        if(vk>=112&&vk<=135)key="F"+std::to_string(vk-111);
        else if((vk>=48&&vk<=57)||(vk>=65&&vk<=90))key=char(vk);
        else switch(vk){
            case 9:key="Tab";break;
            case 19:key="Pause";break;
            case 32:key="Space";break;
            case 33:key="Page Up";break;
            case 34:key="Page Down";break;
            case 35:key="End";break;
            case 36:key="Home";break;
            case 45:key="Insert";break;
            case 46:key="Delete";break;
            default:return "ReShade key (VK "+std::to_string(vk)+")";
        }
        return std::string(keys[1]?"Ctrl+":"")+(keys[2]?"Shift+":"")+(keys[3]?"Alt+":"")+key;
    }
    struct Preview {
        NorthlightQuality::Settings quality;
        std::array<float,NorthlightHdrSettingsContract::Count> hdr;
    };
    std::optional<Preview> staged;
    bool comparingSaved=false,draftDrawn=false;
    Images saved;
    NorthlightQuality::Settings quality;
    std::map<std::pair<unsigned,std::string>,std::string> edits;
    std::array<std::map<std::string,std::string>,3> values;
    std::string status;
    bool loaded=false,reload=false;

    explicit SettingsOverlay(const std::filesystem::path &root):
        directory(root),store(root,200,NorthlightSettings::WaterSettings::Embedded),
        showIntroduction(!NorthlightSettings::Introduction::seen(root)) {
        navigation.pins={"GIStrength","ShadowStrength","AOStrength"};
    }

    static constexpr unsigned files[]={0,1,NorthlightSettings::WaterFile};
    static constexpr const char *sections[]={"Quality","Renderer","Water"};
    void read() {
        cancelDraftPreview();
        auto next=store.read();
        std::array<NorthlightSettings::Document,std::size(files)> docs;
        for (unsigned i=0;i<docs.size();++i) {
            docs[i]=NorthlightSettings::Document(next[files[i]].raw);
            const auto& doc=docs[i];
            values[i]=doc.values()[NorthlightSettings::lower(sections[i])];
            if (i==0) {
                std::istringstream input(doc.text());
                std::vector<std::string> warnings;
                quality=NorthlightQuality::load(&input,nullptr,warnings);
            }
        }
        canSkipIntroduction=NorthlightSettings::Introduction::hasPreviousSettings(docs[0],docs[1]);
        const auto presets=NorthlightAppearancePresets::load(directory);
        vibrant=presets.find("Vibrant")!=nullptr;
        atmospheric=presets.find("Atmospheric")!=nullptr;
        const auto palette=NorthlightSettings::Document(next[2].raw).values()["appearance"]["palette"];
        savedPalette=palette.empty()?"Default":NorthlightSettings::canonicalOption(palette,"Default,Vibrant,Atmospheric");
        saved=std::move(next); edits.clear(); describe(); loaded=true;
    }
    bool hasControl(unsigned file,const char* key)const{
        return std::any_of(controls.begin(),controls.end(),[&](const Control& c){
            return c.file==file&&std::strcmp(c.key,key)==0;
        });
    }
    static void setWater(NorthlightSettings::Document& doc,const std::string& key,const std::string& value){
        doc.set("Water",key,&value);
        if(key=="ReflectionDistance")doc.set("Water","ShortReflectionDistance",nullptr);
        if(key=="ReflectionScenery"&&value=="1"&&NorthlightSettings::explicitValue(doc,"Water","ScreenReflections")=="0")
            doc.set("Water","ScreenReflections",nullptr);
    }
    static bool liveField(unsigned file,const std::string& key){
        return file==0||(file==1&&key!="ExperimentalHDR"&&key!="HDRColorSpace");
    }
    NorthlightSettings::Document edited(unsigned file,bool liveOnly=false)const{
        NorthlightSettings::Document doc(saved[files[file]].raw);
        for(const auto &[field,value]:edits){
            if(field.first!=file||(liveOnly&&!liveField(file,field.second)))continue;
            if(file==2)setWater(doc,field.second,value);
            else doc.set(sections[file],field.second,&value);
        }
        return doc;
    }
    bool canPreview()const{
        return std::any_of(edits.begin(),edits.end(),[](const auto& edit){
            return liveField(edit.first.first,edit.first.second);
        });
    }
    void previewEdits(){
        if(!canPreview())return;
        staged=Preview{NorthlightSettings::qualityOf(edited(0,true),""),
                       NorthlightSettings::hdrOf(edited(1,true).values())};
        comparingSaved=false;
        reload=true;
        status.clear();
    }
    const Preview* visiblePreview()const{return staged&&!comparingSaved?&*staged:nullptr;}
    void compareSaved(bool held){
        if(!staged||held==comparingSaved)return;
        comparingSaved=held;
        reload=true;
    }
    void cancelDraftPreview(){
        if(visiblePreview())reload=true;
        staged.reset();
        comparingSaved=false;
    }
    void save() {
        auto after=saved;
        for(unsigned i=0;i<std::size(files);++i){
            if(std::any_of(edits.begin(),edits.end(),[&](const auto& edit){return edit.first.first==i;}))
                after[files[i]]={true,edited(i).bytes()};
        }
        store.commit(saved,after);
        const bool outputChange=edits.count({1,"ExperimentalHDR"}) || edits.count({1,"HDRColorSpace"});
        reload=true; read();
        status=outputChange?"Settings saved. Restart the client to change the HDR output mode.":"Settings saved.";
    }
    // This host exposes only the controls consumed by its frame-boundary reload.
    // The catalog is rebuilt on file reload, never by scanning keys every frame.
    void describe() {
        controls.clear();
        hits.clear();lastQuery.clear();
        // Keep only the backend capability list here. Labels and destinations
        // come from the same catalog as the standalone and source-linked hosts.
        const auto supported=Index::words(
            "HeatShimmerCampfires HeatShimmerForges HeatShimmerBonfires HeatShimmerBurningScenery "
            "HeatShimmerVolcanic HeatShimmerBraziers HeatShimmerLava "
            "Effects GI GIStrength GIBrightness GIPrelitMix GIRoomLightRetention GIPreserveRigidRoomLight "
            "GIRays GIBounces GIChunkRadius GIDistance GIDynamicProbes GIThreads GIFastBVH "
            "ContactAO AOMethod AOQuality AOStrength AORadius LocalLights LocalLightLimit EquipmentLights "
            "PointShadows PointShadowDistance PointShadowLimit AttachedLightShadows AttachedShadowInner "
            "WorldShadows ShadowProvider ShadowDirectionSteps ContactShadows ShadowStrength "
            "SoftShadows ShadowSoftness ShadowContactRadius ActorShadowDetail ActorShadowRadius GrassShadows "
            "WeatherMemory WeatherWindDirection WeatherWindStrength WeatherCameraMotion RainRivulets RainFog "
            "RainLensStrength SnowLensStrength RainDropSize SnowFlakeSize RainLensSize SnowLensSize SnowFrost "
            "SnowFrostStrength SandLens SandLensStrength SandLensSize FogCloudDensity TreeCanopy TreeCrown "
            "NightBrightness AuroraStrength HorizonHaze HorizonHazeStart HorizonHazeBand HorizonHazeTerrain "
            "ActorShadows DisableOriginalTerrainShadows BlobShadows BlobShadowStrength AutoBump AutoBumpStrength "
            "AutoBumpTerrain AutoBumpWalls AutoBumpGrass AutoBumpModels AutoBumpDistance AutoNormalFilter "
            "AutoParallaxDepth AutoParallaxDistance AutoParallaxShadows AutoParallaxShadowStrength "
            "AutoParallaxSteps AutoParallaxShadowSteps AutoDisplacementStrength AutoDisplacementDistance "
            "AutoModelDisplacementStrength AutoModelDisplacementDistance AutoDisplacementDetail AutoModelDisplacementDetail "
            "AutoHeightBalance AutoHeightPolarity AutoHeightDetails AutoCavity AutoCavityStrength AutoMaterialOcclusionDistance "
            "SpellLayer SpellFog NameMask Weather RainLens SnowLens "
            "CelestialEffects CelestialStyle SkyCloudCoverage WorldFog PointLightFogScatter FogClouds Godrays");
        for(const auto& item:Index::Pages)for(const auto& key:Index::qualityKeys(item.page)){
            if(std::find(supported.begin(),supported.end(),key)==supported.end())continue;
            for(const auto& f:NorthlightQuality::Keys)if(key==f.name){
                controls.push_back({item.page,0,f.name,Index::Labels.at(key),float(f.get(quality)),float(f.low),float(f.high),true});
                break;
            }
        }
        using namespace NorthlightSettings;
        auto water=[&](const WaterControl& w){
            const std::string_view key=w.key;
            const auto fallback=key=="ReflectionScenery"&&values[2]["reflectionproducer"]=="3"?1.f:w.fallback;
            controls.push_back({Page::Water,2,w.key,Index::Labels.at(w.key),fallback,w.low,w.high,w.step>=1});
        };
        // ReShade reads Enable in water.ini. Only expose controls used by this renderer.
        water({"Enable",1,0,1,1});
        for(const auto& w:WaterControls)water(w);
        for(const auto& w:PuddleControls)water(w);
        namespace HDR=NorthlightHdrSettingsContract;
        for(unsigned i=0;i<HDR::Count;++i){
            const auto& k=HDR::Keys[i];
            const auto& v=values[1][NorthlightSettings::lower(k.name)];
            const float initial=i==HDR::Enabled&&v.empty()?0:HDR::read(k,v);
            const char* label=i==HDR::Enabled?"Enable HDR (restart required)":i==HDR::ExposureMode?"Automatic exposure":
                i==HDR::PeakMode?"Use display peak":i==HDR::ColorSpace?"HDR output (restart required)":Index::Labels.at(k.name);
            controls.push_back({Page::Renderer,1,k.name,label,initial,k.low,k.high,k.step==1});
        }
        for(auto& list:controlGroups)list.clear();
        for(auto& view:pageGroups){view.canFold=false;view.destinations.clear();}
        std::array<unsigned,std::size(Index::Pages)> counts{};
        Index::Mask visible=0,basic=0;
        for(auto& c:controls){
            visible|=Index::bit(c.page);
            ++counts[unsigned(c.page)];
            c.group=Index::groupFor(c.page,c.key);
            c.advanced=!Index::basicField(c.page,c.key);
            if(!c.advanced)basic|=Index::bit(c.page);
            if(c.group){
                auto& list=controlGroups[unsigned(c.page)];
                if(std::find(list.begin(),list.end(),c.group)==list.end())list.push_back(c.group);
            }
            if(c.file==2){
                float v;
                if(HDR::parse(values[c.file][NorthlightSettings::lower(c.key)],v))c.initial=std::clamp(v,c.low,c.high);
                if(std::strcmp(c.key,"ReflectionScenery")==0&&values[2]["screenreflections"]=="0")c.initial=0;
                if(std::strcmp(c.key,"ReflectionDistance")==0&&values[2]["reflectiondistance"].empty()&&
                   values[2]["shortreflectiondistance"]=="1")c.initial=1;
            }
        }
        for(const auto& item:Index::Pages){
            const auto i=unsigned(item.page);
            pageGroups[i].canFold=counts[i]>5&&controlGroups[i].size()>1;
        }
        navigation.filter(visible|Index::bit(Page::Performance),basic);
    }
    void controlTooltip(const Control& c)const{
        if(ImGui::IsAnyItemActive()||!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip|ImGuiHoveredFlags_AllowWhenDisabled))return;
        if(!ImGui::BeginTooltip())return;
        ImGui::PushTextWrapPos(ImGui::GetFontSize()*30);
        ImGui::TextUnformatted(c.label);
        if(const auto* help=Index::helpText(c.key,false)){
            for(const char* line:*help){ImGui::Spacing();ImGui::TextWrapped("%s",line);}
        }
        ImGui::Separator();
        ImGui::TextColored(Index::Muted,"%s",c.key);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
    void row(const Control& c){
        const auto key=std::make_pair(c.file,std::string(c.key));
        const auto edit=edits.find(key);
        float v=c.initial;
        if(edit!=edits.end()){
            if(c.isSkyStyle())v=edit->second=="Forever"?1.f:0.f;
            else if(c.aoOptions()){
                unsigned index=0;
                if(std::strcmp(c.key,"AOMethod")==0)NorthlightQuality::aoNumber(edit->second,index);
                else NorthlightQuality::aoQualityNumber(edit->second,index);
                v=float(index);
            }else NorthlightHdrSettingsContract::parse(edit->second,v);
        }
        ImGui::PushID(c.key);
        ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(highlight==c.key?Index::Ice:edit!=edits.end()?Index::Amber:Index::Text,"%s",c.label);
        ImGui::PopTextWrapPos();
        if(reveal&&highlight==c.key){ImGui::SetScrollHereY(.5f);reveal=false;}
        controlTooltip(c);
        ImGui::TableSetColumnIndex(1);
        bool changed;
        if(c.isSkyStyle()){
            bool forever=v!=0;
            changed=Index::skyStyle(forever);
            v=forever?1.f:0.f;
        }else if(c.isHdrMode()||c.modeLabel(0)||c.aoOptions()||(c.file==2&&std::strcmp(c.key,"ReflectionResolution")==0)){
            changed=false;
            ImGui::SetNextItemWidth(-FLT_MIN);
            if(ImGui::BeginCombo("##value",c.choiceLabel(v).c_str())){
                const int step=c.file==2?25:1;
                for(int n=int(c.low);n<=int(c.high);n+=step){
                    if(ImGui::Selectable(c.choiceLabel(float(n)).c_str(),n==int(v))){v=float(n);changed=true;}
                }
                ImGui::EndCombo();
            }
        }else if(c.integer&&c.low==0&&c.high==1){
            ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,ImGui::GetContentRegionAvail().x-1.48f*ImGui::GetFrameHeight()));
            bool on=v!=0;changed=Index::toggle("##value",on);v=on?1.f:0.f;
        }else{
            ImGui::SetNextItemWidth(-FLT_MIN);
            if(c.integer){
                int n=int(v);changed=sliders.draw(n,int(c.low),int(c.high),"%d");v=float(n);
            }else changed=sliders.draw(v,c.low,c.high,"%.2f");
        }
        controlTooltip(c);
        if(changed){
            if(liveField(c.file,c.key))cancelDraftPreview();
            if(v==c.initial)edits.erase(key);
            else edits[key]=c.format(v);
            status.clear();
        }
        ImGui::TableSetColumnIndex(2);if(c.page!=Page::Overview)Index::pinButton(navigation,c.key);
        ImGui::PopID();
    }
    bool visibleControl(const Control& c)const{
        return navigation.has(c.page)&&(!c.advanced||navigation.advanced);
    }
    void page(){
        const auto page=navigation.page;
        if(page==Page::Performance){
            monitor.page(ImGui::GetFontSize()/16.f,navigation.advanced,NorthlightPerformance::GpuTiming::PassSum);
            ImGui::TextWrapped("GPU samples arrive after the CPU frame. Shared world shading is listed under Other.");
            return;
        }
        const auto& list=controlGroups[unsigned(page)];
        if(groups().canFold){
            for(const auto* group:list){
                if(std::none_of(controls.begin(),controls.end(),[&](const auto& c){return c.group==group&&visibleControl(c);}))continue;
                ImGui::PushID(group->id);
                const bool target=reveal&&Index::groupFor(page,highlight)==group;
                if(groups().heading(group->title,target)&&Index::beginRows("controls")){
                    for(const auto& c:controls)if(c.group==group&&visibleControl(c))row(c);
                    ImGui::EndTable();
                }
                ImGui::PopID();
            }
        }
        if(page==Page::Overview){
            ImGui::BeginDisabled(!edits.empty());
            const std::string label=std::string("Quality preset: ")+NorthlightQuality::name(quality.preset)+"...";
            if(ImGui::Button(label.c_str())){
                introduction={};showIntroduction=true;shortcutLoaded=false;status.clear();
            }
            ImGui::EndDisabled();
            Index::hint(!edits.empty()?"Save or revert your edits before changing the quality preset.":"Open setup to preview and choose a quality preset, sky style and colour profile.");
            if(Index::beginRows("controls")){
                for(const auto& c:controls)if(c.page==Page::Overview&&visibleControl(c))row(c);
                ImGui::EndTable();
            }
            ImGui::TextColored(Index::Ice,"Quick toggles");
            if(Index::beginRows("quick")){
                for(const auto& c:controls)if(c.page!=Page::Overview&&c.onOverview()&&visibleControl(c)&&!navigation.pinned(c.key))row(c);
                ImGui::EndTable();
            }
            ImGui::TextColored(Index::Ice,"Pinned settings");
            bool any=false;
            if(Index::beginRows("pinned-settings")){
                for(const auto& c:controls)if(c.page!=Page::Overview&&visibleControl(c)&&navigation.pinned(c.key)){row(c);any=true;}
                ImGui::EndTable();
            }
            if(!any)ImGui::TextWrapped("Use the pin beside a setting to keep it here for this session.");
            return;
        }
        if(!Index::beginRows("controls"))return;
        for(const auto& c:controls)if(c.page==page&&visibleControl(c)&&(!groups().canFold||!c.group))row(c);
        ImGui::EndTable();
    }
    void results(){
        const auto query=Index::searchWords(searchText.data());
        if(query!=lastQuery){
            lastQuery=query;selected=0;hits.clear();
            const auto tokens=Index::words(query.c_str());
            for(std::size_t i=0;i<controls.size();++i){
                const auto& c=controls[i];
                if(!visibleControl(c))continue;
                const auto& item=Index::info(c.page);
                const auto terms=Index::searchWords(std::string(c.label)+" "+c.key+" "+(c.group?c.group->title:"")+" "+item.group+" "+item.title+" "+item.aliases+(c.isSkyStyle()?" Default Forever":""));
                const int score=Index::matchScore(tokens,query,terms,Index::searchWords(c.key),Index::searchWords(c.label));
                if(score>=0)hits.emplace_back(-score,i);
            }
            std::sort(hits.begin(),hits.end());
        }
        if(hits.empty()){ImGui::TextDisabled("No matches. Try a setting name or INI key.");return;}
        const int n=int(hits.size());
        selected=(selected+n+int(searchDown)-int(searchUp))%n;
        for(int i=0;i<n;++i){
            const auto& c=controls[hits[i].second];
            const std::string name=std::string(Index::info(c.page).title)+" / "+c.label+"##"+c.key;
            if(ImGui::Selectable(name.c_str(),i==selected)||(searchEnter&&i==selected)){
                navigation.visit(c.page);highlight=c.key;reveal=true;searchText[0]=0;return;
            }
            controlTooltip(c);
            if(i==selected&&(searchDown||searchUp))ImGui::SetScrollHereY(.5f);
        }
    }
    void cancelWelcomePreview(bool leaveSetup=true){
        if(previewQuality){previewQuality.reset();previewAppearance.reset();reload=true;}
        if(leaveSetup)introduction.cancel();
    }
    void endFrame(){
        // ReShade stops calling draw when the tab is hidden. Restore the
        // saved configuration at the same boundary used for normal changes.
        if(!draftDrawn)cancelDraftPreview();
        draftDrawn=false;
        if(!welcomeDrawn&&showIntroduction)cancelWelcomePreview();
        welcomeDrawn=false;
    }
    void welcome(){
        welcomeDrawn=true;
        using Action=Index::IntroductionUI::Action;
        const bool hasSky=std::any_of(controls.begin(),controls.end(),[](const auto& c){return c.isSkyStyle();});
        const Index::IntroductionUI::Options initial{NorthlightQuality::name(quality.preset),
            hasSky?NorthlightQuality::celestialStyleName(quality.celestialStyle):nullptr,
            canSkipIntroduction,quality.effects&&quality.celestialEffects,
            hasSky?savedPalette.c_str():nullptr,vibrant,atmospheric,quality.effects!=0};
        const auto action=introduction.choose(initial,false,status.c_str());
        if(action==Action::None)return;
        status.clear();
        const auto selected=introduction.changes(initial,action);
        if(selected.empty()){
            cancelWelcomePreview(action!=Action::Preview);
            if(action==Action::Preview)return;
        }else{
            NorthlightSettings::Document qualityFile(saved[0].raw);
            const auto set=[&](const char* key,const char* choice){
                if(!choice)return;
                const std::string value=choice;
                qualityFile.set("Quality",key,&value);
            };
            if(selected.preset){
                // Match the shared introduction, including upgrades with explicit AO overrides.
                for(const auto& k:NorthlightQuality::Keys)
                    if(NorthlightSettings::variesByPreset(k)&&hasControl(0,k.name))qualityFile.set("Quality",k.name,nullptr);
                set("Preset",selected.preset);
            }
            set("CelestialStyle",selected.sky);
            NorthlightSettings::Document appearance;
            std::optional<NorthlightCelestialProfiles::Table> profiles;
            if(selected.palette){
                appearance=NorthlightSettings::Document(saved[2].raw);
                const std::string palette=selected.palette;
                appearance.set("Appearance","Palette",&palette);
                std::istringstream input(appearance.text());
                std::string error;
                if(!NorthlightCelestialProfiles::parse(input,profiles.emplace(),error))
                    throw std::runtime_error("Celestial: "+error);
                if(!NorthlightSettings::applyAppearancePreset(*profiles,directory))
                    throw std::runtime_error("Selected appearance preset is unavailable");
            }
            if(action==Action::Preview){
                std::istringstream input(qualityFile.text());
                std::vector<std::string> warnings;
                previewQuality=NorthlightQuality::load(&input,nullptr,warnings);
                previewAppearance=std::move(profiles);
                reload=true;
                return;
            }
            auto after=saved;
            if(selected.preset||selected.sky)after[0]={true,qualityFile.bytes()};
            if(selected.palette)after[2]={true,appearance.bytes()};
            if(selected.preset){
                NorthlightSettings::Document waterFile(saved[files[2]].raw);
                for(const auto& tier:NorthlightSettings::WaterTiers)if(std::strcmp(tier.name,selected.preset)==0){
                    tier.visit([&](const char* key,const char* value){
                        if(hasControl(2,key))setWater(waterFile,key,value);
                    });
                }
                after[files[2]]={true,waterFile.bytes()};
            }
            store.commit(saved,after);
            // Water, like the shared panel's OnSave fields, changes only on commit.
            if(selected.preset)reload=true;
            previewQuality.reset();
            previewAppearance.reset();
            read();
        }
        showIntroduction=false;introduction.finish();
        status=NorthlightSettings::Introduction::remember(directory)?"":"Could not remember setup. It may appear next time.";
    }
    void draw(){
        try{
            if(!loaded)read();
            Index::Theme theme(ImGui::GetFontSize()/16.f);
            if(introduction.showingShortcut()){introduction.shortcutNotice(shortcut.c_str(),true);return;}
            if(showIntroduction){welcome();return;}
            draftDrawn=true;
            const auto previous=navigation.page;
            if(toolbar(navigation)){lastQuery.clear();hits.clear();highlight.clear();reveal=false;}
            const bool narrow=ImGui::GetContentRegionAvail().x<ImGui::GetFontSize()*23.f;
            const float footer=ImGui::GetFrameHeightWithSpacing()*(narrow?2:1)+ImGui::GetTextLineHeightWithSpacing()*2;
            if(searchText[0]){
                if(ImGui::BeginChild("search-results",{0,-footer}))results();
                ImGui::EndChild();
            }else{
                Index::Mask changed=0;
                std::size_t visiblePins=0;
                for(const auto& c:controls){
                    const bool pinned=navigation.pinned(c.key)&&visibleControl(c);
                    if(pinned)++visiblePins;
                    if(!edits.count({c.file,c.key}))continue;
                    changed|=Index::bit(c.page);
                    if(c.onOverview())changed|=Index::bit(Page::Overview);
                    if(pinned)changed|=Index::bit(Page::Overview);
                }
                const auto restart=(edits.count({1,"ExperimentalHDR"}) || edits.count({1,"HDRColorSpace"}))?Index::bit(Page::Renderer):0;
                Index::body(*this,footer,changed,restart,visiblePins,[](Index::Page){},[&]{
                    if(previous!=navigation.page)highlight.clear();
                    page();
                });
            }
            ImGui::Separator();
            const auto hidden=std::count_if(controls.begin(),controls.end(),[&](const auto& c){
                return !visibleControl(c)&&edits.count({c.file,c.key});
            });
            Index::review(edits.size(),hidden,[&]{
                for(const auto& c:controls){
                    const auto edit=edits.find({c.file,c.key});
                    if(edit==edits.end()||!visibleControl(c))continue;
                    const auto before=c.format(c.initial);
                    if(Index::undoRow(c.key,c.label,Index::info(c.page).title,before,edit->second)){
                        if(liveField(c.file,c.key))cancelDraftPreview();
                        edits.erase(edit);
                    }
                }
            });
            ImGui::SameLine();
            if(staged){
                compareSaved(Index::compareButton(true));
            }else{
                ImGui::BeginDisabled(!canPreview());
                if(ImGui::Button("Preview"))previewEdits();
                ImGui::EndDisabled();
                Index::hint("Preview quality and HDR tuning. Water changes apply on save. HDR output changes require a restart.");
            }
            if(!narrow)ImGui::SameLine();
            if(ImGui::Button("Revert")){read();status.clear();}
            Index::hint("Reload saved settings and discard unsaved changes.");
            ImGui::SameLine();
            const bool apply=Index::saveButton("Save and apply",!edits.empty(),hidden);
            Index::hint("Write changes to the INI files and apply them.");
            if(apply)save();
            if(!edits.empty())ImGui::TextColored(Index::Amber,"%zu unsaved change%s%s",edits.size(),edits.size()==1?"":"s",
                comparingSaved?" (showing saved settings)":staged?" (preview active)":"");
        }catch(const std::exception& error){
            cancelDraftPreview();
            if(showIntroduction)cancelWelcomePreview();
            status=error.what();
        }
        if(!status.empty())ImGui::TextWrapped("%s",status.c_str());
    }
};
}
