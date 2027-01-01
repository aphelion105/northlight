// Settings overlay logic without Windows, D3D9 or ImGui (tests/test_settings_overlay.py): the window procedure's
// routing decisions (overlay_input.h) and the edit draft's value rules (settings_draft.h).
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>
#include "overlay_input.h"
#include "shader_warmup_batch.h"
#include "qa_scene_capture.h"
#include "settings_index_catalog.h"
#include "settings_draft.h"

static int failures=0;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x);++failures;}}while(0)

namespace In=NorthlightOverlayInput;
namespace D=NorthlightSettingsDraft;
using NorthlightSettings::ApplyMode;
using NorthlightSettings::Field;

static In::Decision route(unsigned msg,In::State& s,std::uintptr_t w=0,std::intptr_t l=0,In::Modifiers m={}){return In::route(msg,w,l,m,s);}

// Every schema field must have a deliberate home or an explicit INI-only
// policy. Exercise both water layouts and both startup API selections.
static void catalogCoverage(){
    namespace I=NorthlightIndex;
    using namespace NorthlightSettings;
    const auto docs=factoryDocuments();
    const auto active=configOf(docs,"");
    std::set<std::string> seen;
    struct Host{bool linked,extendedWater;};
    for(const auto host:{Host{false,false},Host{true,false},Host{true,true}}){
        const auto fields=schema(docs,docs,active,"","native,dxvk,dxvk2,legacy","",true,host.linked,{},true,nullptr,host.extendedWater);
        D::Draft draft;draft.bind(&fields);
        const auto* contacts=draft.field(D::Quality,"Quality","ContactShadows");
        CHECK(contacts&&contacts->available&&!contacts->hidden&&contacts->factory=="1");
        CHECK(contacts->apply==ApplyMode::FrameBoundary);
        const auto edited=applyChanges(docs,fields,"Q\tQuality\tContactShadows\t0\n");
        CHECK(liveQualityUpdate(active.quality,configOf(edited,"").quality).contactShadows==0);
        for(auto key:{"ShoreWaves","SlimeShoreWaves"}){
            const auto* waves=draft.field(WaterFile,"Water",key);
            CHECK(waves&&waves->kind=="slider"&&waves->low=="0"&&waves->high==(std::string(key)=="ShoreWaves"?"5":"2"));
            CHECK(waves->inherited=="1"&&waves->available&&waves->apply==ApplyMode::OnSave);
            for(const auto* value:{"0","1.25"}){
                const auto changed=applyChanges(docs,fields,waves->id()+"\t"+value+"\n");
                CHECK(explicitValue(changed[WaterFile],"Water",key)==value);
            }
        }
        for(const auto& f:fields){
            const auto key=f.section=="RegionalSlime"?std::string("RegionalSlime"):f.key;
            if(!seen.insert(key).second)continue;
            unsigned owners=0;
            for(const auto& info:I::Pages)if(I::groupFor(info.page,key))++owners;
            if(I::configOnly(key)){
                CHECK(owners==0&&f.file==D::Quality);
                continue;
            }
            if(I::basicField(I::Page::Overview,key)||key=="RegionalSlime"||key=="terrain_radius"||
               key==I::LocalHighlight||NorthlightAppearancePresets::visualKey(key))++owners;
            if(owners!=1)std::fprintf(stderr,"Unexpected owner count %u for %s\n",owners,key.c_str());
            CHECK(owners==1);
            const auto* help=I::helpText(f.key,f.file==D::Celestial,f.section);
            if(!help||help->empty())std::fprintf(stderr,"Missing hover description for %s (section %s)\n",f.key.c_str(),f.section.c_str());
            CHECK(help&&!help->empty());
        }
    }
    CHECK(seen.count("Backend")&&seen.count("NativeGraphicsApi")&&seen.count("night_blue_curve"));
    CHECK(seen.count("ReflectionDistance")&&seen.count("ShortReflectionDistance"));
    const std::pair<const char*,const char*> extended[]={{"ScreenReflections","Screen reflections"},{"ReflectionProducer","Reflection source"},
        {"RainRingStrength","Rain ring strength"},{"RegionalSlimeStrength","Regional slime strength"}};
    for(const auto& [key,label]:extended){
        const auto found=I::Labels.find(key);
        CHECK(seen.count(key)&&found!=I::Labels.end()&&found->second==std::string(label));
    }
    CHECK(I::reflectionSourceLabel("0")=="Host view"&&I::reflectionSourceLabel("2")=="Sky"&&I::reflectionSourceLabel("3")=="World");
    CHECK(I::reflectionSourceLabel("1")=="Set in file (1)");
    for(const auto& k:I::words(I::QuickKeys))CHECK(seen.count(k));
}
static void indexNavigation(){
    using namespace NorthlightIndex;
    CHECK(std::size(Pages)==8);
    for(const auto& item:Pages)CHECK(item.description&&item.description[0]!='\0');
    CHECK(groupFor(Page::Atmosphere,"WorldFog")&&groupFor(Page::Atmosphere,"TreeCrown"));
    CHECK(groupFor(Page::Water,"AutoBump")&&groupFor(Page::Grading,"SpellLayerClasses"));
    CHECK(groupFor(Page::Diagnostics,"DepthFuncAware"));
    CHECK(!groupFor(Page::Renderer,"EngineMode")&&basicField(Page::Overview,"EngineMode"));
    CHECK(basicField(Page::Grading,"dusk_vibrance")&&!basicField(Page::Grading,"night_red_curve"));
    CHECK(!basicField(Page::Lighting,"terrain_radius")&&!basicField(Page::Water,"RegionalSlime"));
    CHECK(!basicField(Page::Atmosphere,"SkyCloudCoverage"));
    CHECK(!basicField(Page::Renderer,"CommandStream"));
    std::set<std::string> assigned;
    for(const auto& item:Pages){
        const auto* section=qualitySection(item.quality);
        if(!section)continue;
        std::set<std::string> ids;
        for(const auto& group:section->groups){
            CHECK(ids.insert(group.id).second);
            for(const auto* list:{group.master,group.fields,group.advanced}){
                for(const auto& key:words(list)){
                    CHECK(assigned.insert(key).second);
                    CHECK(groupFor(item.page,key)==&group);
                }
            }
        }
    }
    for(const auto& key:words("FrameDrawGates StreamOcclusionLocal ColdLampBounds ModelNormalSampleGrid "
                              "DiagReplayProbe ShadowFateDiagnostics MemMap SpellTrace QaSceneCapture")){
        CHECK(configOnly(key)&&!assigned.count(key));
        for(const auto& page:Pages)CHECK(!groupFor(page.page,key)&&!basicField(page.page,key));
    }
    for(const auto& key:assigned)CHECK(!configOnly(key));
    CHECK(qualitySection(info(Page::Water).quality)->groups.size()==6);
    for(const auto& key:words("HeatShimmerCampfires HeatShimmerForges HeatShimmerBonfires HeatShimmerBurningScenery "
                              "HeatShimmerVolcanic HeatShimmerBraziers HeatShimmerLava")){
        const auto* group=groupFor(Page::Water,key);
        CHECK(group&&std::string(group->id)=="heatShimmer"&&basicField(Page::Water,key));
    }
    CHECK(RendererGroups.size()==2&&CelestialGroups.size()==2&&WaterGroups.size()==3);
    for(const auto* key:{"Ripples","FineHighlights","Caustics","AntiAliasing","ReflectionScenery","ReflectionSceneryDetails",
                         "Underwater","UnderwaterScenery","UnderwaterDaylight","Slime","Lava"}){
        const auto* group=groupFor(Page::Water,key);
        CHECK(group&&(inList(group->fields,key)!=inList(group->advanced,key)));
    }
    CHECK(groupFor(Page::Water,"ReflectionDistance")==groupFor(Page::Water,"ShortReflectionDistance"));
    for(const auto& [page,groups]:{std::make_pair(Page::Water,&WaterGroups),{Page::Renderer,&RendererGroups},{Page::Atmosphere,&CelestialGroups}}){
        for(const auto& group:*groups)for(const auto* list:{group.fields,group.advanced})
            for(const auto& key:words(list))CHECK(groupFor(page,key)==&group);
    }
    CHECK(groupFor(Page::Lighting,"PointShadows")&&groupFor(Page::Lighting,"ActorShadows"));
    const auto* gi=groupFor(Page::Lighting,"GIDistance");
    CHECK(gi&&inList(gi->advanced,"GIDistance")&&inList(gi->fields,"GIStrength"));
    CHECK(Labels.at("GI")==std::string("Global illumination"));
    CHECK(matchScore({"gi"},"gi","global illumination gi","gi","global illumination")>
          matchScore({"gi"},"gi","gi influence","gistrength","gi influence"));
    CHECK(matchScore({"gi","missing"},"gi missing","gi influence","gistrength","gi influence")<0);
    Navigation nav;
    CHECK(nav.page==Page::Overview&&!nav.advanced);
    CHECK(!nav.has(Page::Performance)&&!nav.has(Page::Diagnostics));
    nav.visit(Page::Diagnostics);CHECK(nav.page==Page::Overview);
    nav.setAdvanced(true);
    for(const auto& item:Pages){nav.visit(item.page);CHECK(nav.page==item.page);}
    CHECK(nav.travel(true)&&nav.page==Page::Performance);
    CHECK(nav.travel(false)&&nav.page==Page::Diagnostics);
    CHECK(nav.travel(true));
    nav.visit(Page::Water);CHECK(!nav.travel(false));
    nav.visit(Page::Performance);nav.visit(Page::Diagnostics);
    CHECK(nav.travel(true));
    nav.setAdvanced(false);
    CHECK(nav.page==Page::Overview&&!nav.travel(false));
    CHECK(!nav.has(Page::Diagnostics)&&!nav.has(Page::Performance));
    for(auto p:nav.back)CHECK(nav.has(p));
    nav.filter(bit(Page::Lighting)|bit(Page::Atmosphere));
    nav.setAdvanced(true);
    CHECK(!nav.has(Page::Performance)&&!nav.has(Page::Diagnostics));
    CHECK(nav.page==Page::Overview&&!nav.has(Page::Water));
    nav.visit(Page::Water);CHECK(nav.page==Page::Overview);
    nav.filter(All,bit(Page::Lighting));
    nav.visit(Page::Atmosphere);CHECK(nav.page==Page::Atmosphere);
    nav.setAdvanced(false);CHECK(nav.page==Page::Overview&&!nav.has(Page::Atmosphere));
    nav.filter(All);
    nav.togglePin("GI");CHECK(nav.pinned("GI"));
    nav.togglePin("GI");CHECK(nav.pins.empty());
    for(unsigned i=0;i<80;i++)nav.visit(i%2?Page::Lighting:Page::Atmosphere);
    CHECK(nav.back.size()==32);
    In::State state;
    CHECK(!route(In::Msg::KeyDown,state,'K',0,{true,false,false}).swallow);
    state.open=true;
    CHECK(route(In::Msg::KeyDown,state,'K',0,{true,false,false}).swallow);
    CHECK(!route(In::Msg::KeyDown,state,'K').swallow);
    CHECK(!route(In::Msg::KeyDown,state,'K',0,{true,true,false}).swallow);
    for(unsigned arrow:{0x25u,0x27u}){
        const auto history=route(In::Msg::SysKeyDown,state,arrow,0,{false,false,true});
        CHECK(history.queue&&history.swallow&&!history.toggle);
        CHECK(!route(In::Msg::SysKeyUp,state,arrow,0,{false,false,true}).swallow);
        CHECK(!route(In::Msg::KeyDown,state,arrow).swallow);
        CHECK(!route(In::Msg::SysKeyDown,state,arrow,0,{true,false,true}).swallow);
    }
    // Index shortcuts must leave the renderer's reserved Ctrl+Shift commands alone.
    for(unsigned fn:{4u,7u,8u,9u,10u,12u}){
        const auto renderer=route(In::Msg::KeyDown,state,In::VkF1+fn-1,0,{true,true,false});
        CHECK(!renderer.swallow&&!renderer.toggle);
    }
}

static void masterHotkey(){
    In::CaptureHotkey capture;
    const In::Modifiers captureMods{true,true,true};
    capture.message(In::Msg::SysKeyDown,In::VkF1+11,0,captureMods,true);
    capture.message(In::Msg::SysKeyUp,In::VkF1+11,0,captureMods,true);
    CHECK(capture.take(true)&&!capture.take(true));
    capture.message(In::Msg::KeyDown,In::VkF1+11,1<<30,captureMods,true);
    capture.message(In::Msg::KeyDown,In::VkF1+11,0,{true,true,false},true);
    CHECK(!capture.take(true));
    capture.message(In::Msg::KeyDown,In::VkF1+11,0,captureMods,true);
    capture.message(In::Msg::KillFocus,0,0,{},false);
    CHECK(!capture.take(true));
    In::MasterHotkey key;const In::Modifiers chord{true,true,false};
    const auto press=[&]{key.message(In::Msg::KeyDown,In::VkF1+9,0,chord,true);};
    // A whole press/release before a frame must survive, exactly once.
    press();key.message(In::Msg::KeyUp,In::VkF1+9,0,{},true);
    CHECK(key.take(true));CHECK(!key.take(true));
    press();key.message(In::Msg::KeyDown,In::VkF1+9,std::intptr_t(1)<<30,chord,true);
    CHECK(key.take(true));CHECK(!key.take(true));
    // Two fast presses restore the original state; three invert it.
    press();press();CHECK(!key.take(true));press();press();press();CHECK(key.take(true));
    key.message(In::Msg::KeyDown,In::VkF1+9,0,chord,false);CHECK(!key.take(true));
    key.message(In::Msg::KeyDown,In::VkF1+9,0,{true,false,false},true);CHECK(!key.take(true));
    key.message(In::Msg::KeyDown,In::VkF1+8,0,chord,true);CHECK(!key.take(true));
    press();key.message(In::Msg::KillFocus,0,0,{},false);CHECK(!key.take(true));
    press();key.message(In::Msg::ActivateApp,0,0,{},false);CHECK(!key.take(true));
    press();CHECK(!key.take(false));CHECK(!key.take(true));
    // Alt is accepted as by the original polling shortcut, including system keys.
    key.message(In::Msg::SysKeyDown,In::VkF1+9,0,{true,true,true},true);CHECK(key.take(true));
    press();key.clear();CHECK(!key.take(true));
}

static void routing(){
    In::Modifiers hot;hot.ctrl=hot.shift=true;
    {   // Closed: everything reaches the game and nothing is queued.
        In::State s;
        for(unsigned msg:{In::Msg::MouseMove,In::Msg::LButtonDown,In::Msg::LButtonUp,In::Msg::MouseWheel,In::Msg::KeyDown,In::Msg::KeyUp,In::Msg::Char}){
            const auto d=route(msg,s,'A');CHECK(!d.swallow&&!d.queue&&!d.toggle);}
    }
    {   // The hotkey toggles once per press and never reaches the game; its release and plain F11 do.
        In::State s;
        auto d=route(In::Msg::KeyDown,s,In::VkF11,0,hot);CHECK(d.toggle&&d.swallow);
        d=route(In::Msg::KeyDown,s,In::VkF11,std::intptr_t(1)<<30,hot);CHECK(!d.toggle&&d.swallow);   // auto-repeat
        d=route(In::Msg::SysKeyDown,s,In::VkF11,0,hot);CHECK(d.toggle&&d.swallow);
        d=route(In::Msg::KeyUp,s,In::VkF11,0,hot);CHECK(!d.swallow);
        In::Modifiers ctrl;ctrl.ctrl=true;
        d=route(In::Msg::KeyDown,s,In::VkF11,0,ctrl);CHECK(!d.toggle&&!d.swallow);
        d=route(In::Msg::KeyDown,s,In::VkF11);CHECK(!d.toggle&&!d.swallow);
    }
    {   // Open, cursor away from the window: ImGui sees input, the game keeps it.
        In::State s;s.open=true;
        for(unsigned msg:{In::Msg::MouseMove,In::Msg::LButtonDown,In::Msg::RButtonDown,In::Msg::MouseWheel,In::Msg::KeyDown,In::Msg::KeyUp,In::Msg::Char}){
            const auto d=route(msg,s);CHECK(d.queue&&!d.swallow);}
        CHECK(s.heldButtons==0);
        const auto up=route(In::Msg::LButtonUp,s);CHECK(up.queue&&!up.swallow);
    }
    {   // Open, cursor over the window: presses and the wheel are ImGui's; moves and key-ups still reach the game.
        In::State s;s.open=true;s.captureMouse=true;
        auto d=route(In::Msg::LButtonDown,s);CHECK(d.queue&&d.swallow&&s.heldButtons==1u);
        CHECK(!route(In::Msg::MouseMove,s).swallow);
        CHECK(route(In::Msg::MouseWheel,s).swallow&&route(In::Msg::MouseHWheel,s).swallow);
        CHECK(!route(In::Msg::KeyUp,s).swallow&&!route(In::Msg::SysKeyUp,s).swallow);
        CHECK(!route(In::Msg::KeyDown,s,'W').swallow);   // no text field: movement keys keep working
        // The release of an ImGui press stays with ImGui even after the window closed (the game never saw the press).
        s.open=false;s.captureMouse=false;
        d=route(In::Msg::LButtonUp,s);CHECK(d.swallow&&d.queue&&s.heldButtons==0);
        d=route(In::Msg::LButtonUp,s);CHECK(!d.swallow&&!d.queue);
    }
    {   // A drag that began in the game ends in the game even if the cursor is now over the window.
        In::State s;s.open=true;
        CHECK(!route(In::Msg::RButtonDown,s).swallow);
        s.captureMouse=true;
        CHECK(!route(In::Msg::RButtonUp,s).swallow);
    }
    {   // X buttons map to their own bits.
        In::State s;s.open=true;s.captureMouse=true;
        CHECK(In::button(In::Msg::XButtonDown,std::uintptr_t(2)<<16)==4&&In::button(In::Msg::XButtonDown,std::uintptr_t(1)<<16)==3);
        route(In::Msg::XButtonDown,s,std::uintptr_t(2)<<16);CHECK(s.heldButtons==(1u<<4));
        CHECK(route(In::Msg::XButtonUp,s,std::uintptr_t(2)<<16).swallow&&s.heldButtons==0);
    }
    {   // A text field takes key downs and characters; key-ups still pass.
        In::State s;s.open=true;s.captureText=true;
        CHECK(route(In::Msg::KeyDown,s,'A').swallow&&route(In::Msg::Char,s,'a').swallow&&route(In::Msg::SysKeyDown,s,'A').swallow);
        CHECK(!route(In::Msg::KeyUp,s,'A').swallow);
        CHECK(route(In::Msg::KillFocus,s).queue&&!route(In::Msg::KillFocus,s).swallow);
        CHECK(route(In::Msg::ActivateApp,s,0).queue&&!route(In::Msg::ActivateApp,s,1).queue);
    }
    {   // Stuck release: a press goes to the panel, focus is lost, the panel closes; the game's next press and release both reach it.
        In::State s;s.open=true;s.captureMouse=true;s.self=0x1234;
        CHECK(route(In::Msg::LButtonDown,s).swallow&&s.heldButtons==1u);
        const auto lost=route(In::Msg::KillFocus,s);CHECK(lost.lost&&lost.queue&&!lost.swallow&&s.heldButtons==0);
        s.open=false;s.captureMouse=false;
        CHECK(!route(In::Msg::LButtonDown,s).swallow&&!route(In::Msg::LButtonUp,s).swallow);
        // The same with the window closed by the hotkey, and with capture or activation lost.
        s.open=true;s.captureMouse=true;route(In::Msg::RButtonDown,s);
        In::Modifiers hot2;hot2.ctrl=hot2.shift=true;CHECK(route(In::Msg::KeyDown,s,In::VkF11,0,hot2).toggle&&s.heldButtons==0);
        s.open=true;route(In::Msg::MButtonDown,s);CHECK(route(In::Msg::CaptureChanged,s).lost&&s.heldButtons==0);
        route(In::Msg::MButtonDown,s);route(In::Msg::ActivateApp,s,0);CHECK(s.heldButtons==0);
        s.open=false;CHECK(route(In::Msg::KillFocus,s).lost&&!route(In::Msg::KillFocus,s).queue);   // closed: forgotten, not queued
        // A press that reaches the game clears a stale mark, so its release reaches the game too.
        s.open=true;s.captureMouse=false;s.heldButtons=1u;
        CHECK(!route(In::Msg::LButtonDown,s).swallow&&s.heldButtons==0&&!route(In::Msg::LButtonUp,s).swallow);
    }
    {   // Mouse capture: taken for the first overlay press, kept while overlay buttons are held, given back with the last release.
        In::State s;s.open=true;s.captureMouse=true;s.self=0x1234;
        auto d=route(In::Msg::LButtonDown,s);CHECK(d.swallow&&d.capture&&s.captured);
        // Our own SetCapture re-enters with WM_CAPTURECHANGED naming this window: nothing changes.
        d=route(In::Msg::CaptureChanged,s,0,0x1234);CHECK(!d.lost&&!d.queue&&s.captured&&s.heldButtons==1u);
        d=route(In::Msg::RButtonDown,s);CHECK(d.swallow&&!d.capture&&s.heldButtons==3u);
        s.captureMouse=false;   // the cursor left the window mid-drag: the releases still belong to the overlay
        d=route(In::Msg::LButtonUp,s);CHECK(d.swallow&&!d.release&&s.captured);
        d=route(In::Msg::RButtonUp,s);CHECK(d.swallow&&d.release&&!s.captured&&s.heldButtons==0);
        // Our own ReleaseCapture re-enters with WM_CAPTURECHANGED (to nobody): nothing is held, nothing changes.
        d=route(In::Msg::CaptureChanged,s,0,0);CHECK(!d.lost&&!d.queue&&!d.release);
        // The game's presses are never captured by us.
        d=route(In::Msg::LButtonDown,s);CHECK(!d.swallow&&!d.capture&&!s.captured);
        CHECK(!route(In::Msg::LButtonUp,s).swallow);
        // Another window takes the capture mid-drag: held state cleared, ImGui told, no ReleaseCapture of a capture we lost.
        s.captureMouse=true;route(In::Msg::LButtonDown,s);
        d=route(In::Msg::CaptureChanged,s,0,0x9999);CHECK(d.lost&&d.queue&&!d.release&&!s.captured&&s.heldButtons==0);
        CHECK(!route(In::Msg::LButtonUp,s).swallow);
        // Focus loss and the hotkey give a capture back.
        route(In::Msg::LButtonDown,s);CHECK(s.captured);
        d=route(In::Msg::KillFocus,s);CHECK(d.lost&&d.release&&!s.captured);
        route(In::Msg::LButtonDown,s);In::Modifiers h;h.ctrl=h.shift=true;
        d=route(In::Msg::KeyDown,s,In::VkF11,0,h);CHECK(d.toggle&&d.release&&!s.captured&&s.heldButtons==0);
        // A press that could not be queued goes to the game instead: no mark, no capture.
        s.open=true;s.captureMouse=true;d=route(In::Msg::LButtonDown,s);In::dropped(In::Msg::LButtonDown,0,d,s);
        CHECK(!d.swallow&&!d.capture&&!s.captured&&s.heldButtons==0);
    }
    {   // Queue overflow: moves coalesce, releasing events survive a full queue, anything dropped raises the flag once.
        In::Queue q;In::Event move;move.msg=In::Msg::MouseMove;
        for(int i=0;i<1000;++i){move.lparam=i;CHECK(q.push(move));}
        CHECK(q.size()==1);
        In::Event up;up.msg=In::Msg::LButtonUp;CHECK(q.push(up));
        std::vector<In::Event> out;CHECK(!q.drain(out));
        CHECK(out.size()==2&&out[0].msg==In::Msg::MouseMove&&out[0].lparam==999&&out[1].msg==In::Msg::LButtonUp);
        In::Event down;down.msg=In::Msg::LButtonDown;
        for(std::size_t i=0;i<In::Queue::Capacity;++i)CHECK(q.push(down));
        CHECK(!q.push(down));                               // a press is dropped when full
        In::Event key;key.msg=In::Msg::KeyUp;CHECK(q.push(up)&&q.push(key));   // releases still fit
        for(std::size_t i=0;i<In::Queue::Reserve;++i){if(!q.push(up))break;}
        CHECK(!q.push(up));                                 // the reserve is bounded too
        CHECK(q.drain(out)&&out.size()==In::Queue::Capacity+In::Queue::Reserve&&out[In::Queue::Capacity].msg==In::Msg::LButtonUp);
        CHECK(q.push(down)&&!q.drain(out));                 // the flag is consumed by the drain that reports it
    }
    {   // SettingsOverlayKey.
        In::Hotkey k;
        CHECK(In::parseHotkey("Ctrl+Shift+F11",k)&&k==In::Hotkey{}&&In::hotkeyName(k)=="Ctrl+Shift+F11");
        CHECK(In::parseHotkey(" alt + f5 ",k)&&k.vk==In::VkF1+4&&k.mods.alt&&!k.mods.ctrl&&!k.mods.shift&&In::hotkeyName(k)=="Alt+F5");
        CHECK(In::parseHotkey("Control+F1",k)&&k.vk==In::VkF1&&k.mods.ctrl);
        CHECK(In::parseHotkey("Ctrl+Shift+Alt+F12",k)&&k.vk==In::VkF1+11);
        for(const char* bad:{"","Ctrl+Shift","F13","F0","Ctrl+Ctrl+F2","Ctrl+X","Ctrl++F2","Ctrl+Shift+F4","Ctrl+Shift+F7","Ctrl+Shift+F10","Ctrl+Shift+F12","F1+F2"}){
            In::Hotkey before;CHECK(!In::parseHotkey(bad,before)&&before==In::Hotkey{});}
        In::State s;CHECK(In::parseHotkey("Alt+F5",s.hotkey));
        In::Modifiers alt;alt.alt=true;In::Modifiers hot2;hot2.ctrl=hot2.shift=true;
        CHECK(route(In::Msg::SysKeyDown,s,In::VkF1+4,0,alt).toggle);
        CHECK(!route(In::Msg::KeyDown,s,In::VkF11,0,hot2).swallow);   // the default no longer toggles
        In::Modifiers altCtrl=alt;altCtrl.ctrl=true;CHECK(!route(In::Msg::SysKeyDown,s,In::VkF1+4,0,altCtrl).toggle);   // modifiers match exactly
    }
    // Client pixels scale to the back buffer.
    CHECK(In::mapCoordinate(960,1920,3840)==1920.f&&In::mapCoordinate(10,0,100)==10.f);
    {   // The queue is bounded.
        In::Queue q;In::Event e;std::size_t accepted=0;
        for(std::size_t i=0;i<In::Queue::Capacity+10;++i)accepted+=q.push(e)?1:0;
        CHECK(accepted==In::Queue::Capacity);std::vector<In::Event> out;CHECK(q.drain(out));CHECK(out.size()==In::Queue::Capacity&&q.size()==0);
    }
}

static Field field(unsigned file,const char* section,const char* key,const char* kind,const char* options,const char* inherited,const char* override_="~",ApplyMode apply=ApplyMode::FrameBoundary){
    Field f;f.file=file;f.section=section;f.key=key;f.kind=kind;f.options=options;f.inherited=inherited;f.overrideValue=override_;f.apply=apply;
    f.saved=f.active=f.factory=override_[0]=='~'?inherited:override_;f.low="0";f.high=std::string(kind)=="rgb"?"4":"100";return f;
}

static void draft(){
    std::vector<Field> fields={
        field(D::Quality,"Quality","Preset","enum","Quality,Balanced,Performance","Quality"),
        field(D::Quality,"Quality","GI","check","1,1,0","1"),
        field(D::Quality,"Quality","GIStrength","slider","100,80,60","100"),
        field(D::Quality,"Quality","AOMethod","enum","SSAO,HDAO,HBAOPlus,GTAO,ASSAO,VBAO","SSAO"),
        field(D::Quality,"Quality","AutoBumpTerrain","slider","2,1,0","2"),
        field(D::Quality,"Quality","CommandStream","check","1,1,1","1","~",ApplyMode::Restart),
        field(D::Renderer,"Renderer","Backend","enum","native,dxvk","legacy","dxvk",ApplyMode::Restart),
        field(D::Renderer,"Renderer","ExperimentalHDR","check","","0","~",ApplyMode::Restart),
        field(D::Renderer,"Renderer","HDRExposure","slider","","0"),
        field(D::Celestial,"default","sun_disc","rgb","","1,1,1","1,0.9,0.8"),
        field(D::Celestial,"Azeroth:12","sun_disc","rgb","","1,0.9,0.8"),
        field(D::ShadowRange,"Azeroth:12","terrain_radius","slider","","1000","1500"),
        field(D::Quality,"Quality","PointShadows","check","1,1,1","1"),
        field(D::Quality,"Quality","PointShadowDistance","slider","48,48,48","48"),
        field(D::Renderer,"Renderer","HDRWideBloom","check","","0"),
        field(D::Renderer,"Renderer","HDRBloomStrength","slider","","1"),
    };
    fields[3].presetNames={"ASSAO","HBAOPlus","SSAO"};
    fields[4].high="2";fields[1].high="1";
    D::Draft d;d.bind(&fields);
    const Field &preset=fields[0],&gi=fields[1],&strength=fields[2],&ao=fields[3],&bump=fields[4],&stream=fields[5],&backend=fields[6],&hdr=fields[7],&exposure=fields[8],
        &sunDefault=fields[9],&sunRegion=fields[10],&range=fields[11];
    // Quality keys follow the (drafted) preset.
    CHECK(d.effective(strength)=="100"&&d.effective(gi)=="1"&&d.effective(ao)=="ASSAO");
    d.set(preset,"Balanced");CHECK(d.effective(ao)=="HBAOPlus");
    {
        std::vector<Field> water;
        for(auto key:{"ReflectionScenery","ReflectionResolution","ReflectionDistance","FineHighlights","SurfaceBlur"})
            water.push_back(field(NorthlightSettings::WaterFile,"Water",key,"slider","","0"));
        D::Draft wd;wd.bind(&water);
        auto select=[&](const char* name){wd.waterTier(name,[&](const Field& f,const char* value){wd.set(f,value);});};
        select("Performance");CHECK(wd.effective(water[0])=="0"&&wd.effective(water[1])=="50"&&wd.effective(water[2])=="1");
        select("Balanced");CHECK(wd.effective(water[0])=="1"&&wd.effective(water[1])=="75"&&wd.effective(water[4])=="1");
        select("Quality");CHECK(wd.effective(water[1])=="100"&&wd.effective(water[2])=="0");
        water[1].available=false;select("Performance");CHECK(wd.effective(water[0])=="1"&&wd.effective(water[1])=="100");
    }
    d.set(preset,"Performance");CHECK(d.edited(preset)&&d.effective(strength)=="60"&&d.effective(gi)=="0"&&d.effective(ao)=="SSAO");
    d.set(strength,"60");CHECK(!d.edited(strength));            // equal to what it inherits: no entry
    d.set(strength,"70");CHECK(d.edited(strength)&&d.effective(strength)=="70"&&d.overrides(strength));
    {unsigned mask=0;d.forEachEdit([&](std::size_t i){mask|=1u<<i;});CHECK(mask==5);}
    d.set(strength,"60");CHECK(!d.edited(strength));            // back to the baseline removes the edit
    d.set(preset,"Quality");CHECK(!d.edited(preset)&&d.empty());
    // Mode fields read as Off / Normal maps / Normal maps + POM.
    CHECK(D::modeField(bump)&&D::modeOptions(bump).size()==3&&!D::modeField(strength));
    {auto filter=bump;filter.key="AutoNormalFilter";filter.high="1";
     CHECK(D::modeField(filter)&&D::modeOptions(filter)==std::vector<std::string>({"0","1"}));}
    {auto model=bump;model.key="AutoBumpModels";model.high="3";CHECK(D::modeField(model)&&D::modeOptions(model)==std::vector<std::string>({"0","1","2","3"}));
     auto terrain=bump;terrain.options="3,2,0";CHECK(d.effective(terrain)=="2");
     terrain.high="3";CHECK(D::modeOptions(terrain).size()==4&&d.effective(terrain)=="3");
     auto grass=bump;grass.key="AutoBumpGrass";grass.high="1";CHECK(D::modeOptions(grass)==std::vector<std::string>({"0","1"}));}
    // Regional Sun/Moon keys inherit the default profile, including its draft.
    CHECK(d.effective(sunRegion)=="1,0.9,0.8"&&!d.overrides(sunRegion)&&d.overrides(sunDefault));
    d.set(sunDefault,"0.5,0.5,0.5");CHECK(d.effective(sunRegion)=="0.5,0.5,0.5");
    d.set(sunRegion,"0.50,0.5,0.500");CHECK(!d.edited(sunRegion));   // numerically the same
    // Right-click: a saved override becomes "~", an inherited field needs no entry.
    d.inherit(sunDefault);CHECK(d.edited(sunDefault)&&d.effective(sunDefault)=="1,1,1"&&!d.overrides(sunDefault));
    d.inherit(strength);CHECK(!d.edited(strength));
    d.factory(range);CHECK(d.edited(range));
    // Dependencies and availability.
    std::string missing;
    CHECK(D::blocked(d,exposure,missing)==D::Block::NeedsHdr);
    d.set(hdr,"1");CHECK(D::blocked(d,exposure,missing)==D::Block::None);
    const auto& wide=fields[14];const auto& bloom=fields[15];CHECK(D::blocked(d,wide,missing)==D::Block::None);
    d.set(wide,"1");d.set(bloom,"0");CHECK(D::blocked(d,wide,missing)==D::Block::NeedsKey&&missing=="HDRBloomStrength");
    d.set(hdr,"0");CHECK(D::blocked(d,wide,missing)==D::Block::NeedsHdr&&d.effective(wide)=="1");
    d.set(hdr,"1");d.set(bloom,"1");CHECK(D::blocked(d,wide,missing)==D::Block::None);d.inherit(wide);
    CHECK(D::blocked(d,strength,missing)==D::Block::None);
    d.set(gi,"0");CHECK(D::blocked(d,strength,missing)==D::Block::NeedsKey&&missing=="GI");
    Field gone=strength;gone.available=false;CHECK(D::blocked(d,gone,missing)==D::Block::Unavailable);
    CHECK(!D::canInherit(backend));                          // no legacy backend installed: Backend cannot be removed
    // Restart-only keys whose shown value differs from the running one.
    CHECK(d.restartPending(hdr)&&!d.restartPending(exposure)&&!d.restartPending(stream));
    d.set(fields[13],"96");CHECK(!d.restartPending(fields[13])&&D::blocked(d,fields[13],missing)==D::Block::None);
    d.set(fields[12],"0");CHECK(D::blocked(d,fields[13],missing)==D::Block::NeedsKey&&missing=="PointShadows");
    // Changes go out as id/value pairs; a new snapshot without a field drops its edit.
    const auto changes=d.changes();bool sawHdr=false;for(const auto& c:changes)if(c.first==hdr.id())sawHdr=c.second=="1";CHECK(sawHdr);
    std::vector<Field> fewer(fields.begin(),fields.begin()+8);d.bind(&fewer);
    for(const auto& c:d.changes())CHECK(c.first!=sunDefault.id()&&c.first!=range.id());
    CHECK(D::same(strength,"1.50","1.5")&&!D::same(ao,"SSAO","HDAO")&&!D::same(strength,"1,2","1"));
}

static void shadowRange(){
    using namespace NorthlightSettings;
    Documents docs{Document(""),Document(""),Document(""),Document("# keep\r\n[Azeroth:12]\r\nterrain_radius=2048\r\n[Azeroth:9999]\r\nterrain_radius=1500\r\n")};
    const auto initial=docs;const auto active=configOf(docs,"");
    auto fields=schema(docs,initial,active,"");D::Draft d;d.bind(&fields);
    const auto *base=d.field(D::ShadowRange,"default","terrain_radius"),*westfall=d.field(D::ShadowRange,"Azeroth:40","terrain_radius"),
        *elwynn=d.field(D::ShadowRange,"Azeroth:12","terrain_radius");
    CHECK(base&&westfall&&elwynn);if(!base||!westfall||!elwynn)return;
    for(const auto& r:Regions)CHECK(d.field(D::ShadowRange,r.first,"terrain_radius"));
    CHECK(d.field(D::ShadowRange,"Azeroth:9999","terrain_radius"));
    CHECK(d.effective(*base)=="1120"&&d.effective(*westfall)=="1120"&&!d.overrides(*westfall));
    d.set(*base,"3000");CHECK(d.effective(*westfall)=="3000"&&d.saved(*westfall)=="1120"&&d.restartPending(*westfall));
    CHECK(d.effective(*elwynn)=="2048");
    d.set(*westfall,"3000");CHECK(!d.edited(*westfall));
    d.set(*westfall,"3500");CHECK(d.overrides(*westfall)&&d.effective(*westfall)=="3500");
    d.inherit(*westfall);CHECK(!d.edited(*westfall)&&d.effective(*westfall)=="3000");
    d.inherit(*elwynn);CHECK(d.effective(*elwynn)=="3000"&&!d.overrides(*elwynn));
    auto changed=applyChanges(docs,fields,"S\tdefault\tterrain_radius\t3000\nS\tAzeroth:40\tterrain_radius\t3500\nS\tAzeroth:12\tterrain_radius\t~\n");
    std::string error;NorthlightRegionalShadow::Table ranges;std::istringstream input(changed[3].text());
    CHECK(NorthlightRegionalShadow::parse(input,ranges,error));
    CHECK(ranges.at("Azeroth",12)==3000&&ranges.at("Azeroth",40)==3500&&ranges.at("Azeroth",9999)==1500&&ranges.at("Kalimdor",1)==3000);
    CHECK(changed[3].bytes().find("# keep\r\n")!=std::string::npos);
    fields=schema(changed,initial,active,"");d.bind(&fields);d.clear();
    base=d.field(D::ShadowRange,"default","terrain_radius");westfall=d.field(D::ShadowRange,"Azeroth:40","terrain_radius");
    const auto* inherited=d.field(D::ShadowRange,"Kalimdor:405","terrain_radius");CHECK(inherited&&inherited->saved=="3000"&&inherited->active=="1120");
    CHECK(base->saved=="3000"&&base->active=="1120"&&westfall->saved=="3500");
    d.set(*base,"4096");CHECK(d.effective(*inherited)=="4096"&&d.effective(*westfall)=="3500");
    d.clear();CHECK(d.effective(*inherited)=="3000");
    d.factory(*base);CHECK(d.effective(*base)=="1120"&&d.effective(*inherited)=="1120");
    auto reset=applyChanges(changed,fields,"S\tdefault\tterrain_radius\t~\nS\tAzeroth:40\tterrain_radius\t~\n");
    std::istringstream cleared(reset[3].text());CHECK(NorthlightRegionalShadow::parse(cleared,ranges,error));CHECK(ranges.fallback==1120&&ranges.at("Azeroth",40)==1120);
    for(const char* bad:{"[default]\n", "[default]\nterrain_radius=927", "[default]\nterrain_radius=4097", "[default]\nterrain_radius=nan",
        "[default]\nterrain_radius=2048\n[default]\nterrain_radius=3000"}){
        std::istringstream invalid(bad);CHECK(!NorthlightRegionalShadow::parse(invalid,ranges,error));CHECK(ranges.fallback==1120);
    }
    for(const char* bad:{"927","4097","NaN"}){bool rejected=false;try{applyChanges(changed,fields,std::string("S\tdefault\tterrain_radius\t")+bad+"\n");}catch(...){rejected=true;}CHECK(rejected);}
}

static void pointShadowDistance(){
    using namespace NorthlightSettings;
    const auto docs=factoryDocuments();const auto active=configOf(docs,"");
    const auto fields=schema(docs,docs,active,"");D::Draft draft;draft.bind(&fields);
    const auto* field=draft.field(D::Quality,"Quality","PointShadowDistance");
    CHECK(field&&field->low=="8"&&field->high=="192"&&field->factory=="48"&&field->apply==ApplyMode::FrameBoundary);
    for(const auto* value:{"8","96","192"}){
        auto edited=applyChanges(docs,fields,std::string("Q\tQuality\tPointShadowDistance\t")+value+"\n");
        edited[0]=Document(edited[0].bytes()); // save/reload preserves the override
        const auto config=configOf(edited,"");CHECK(liveQualityUpdate(active.quality,config.quality).pointShadowDistance==std::stoul(value));
    }
    for(const auto* value:{"0","7","193","-1","nan"}){
        bool rejected=false;try{applyChanges(docs,fields,std::string("Q\tQuality\tPointShadowDistance\t")+value+"\n");}catch(...){rejected=true;}
        CHECK(rejected);
    }
}

static void disableOriginalTerrainShadows(){
    using namespace NorthlightSettings;
    const auto docs=factoryDocuments();const auto active=configOf(docs,"");const auto fields=schema(docs,docs,active,"");D::Draft draft;draft.bind(&fields);
    const auto* checkbox=draft.field(D::Quality,"Quality","DisableOriginalTerrainShadows");
    CHECK(checkbox&&checkbox->kind=="check"&&checkbox->factory=="1"&&checkbox->apply==ApplyMode::FrameBoundary);
    draft.set(*draft.field(D::Quality,"Quality","WorldShadows"),"0");std::string missing;
    CHECK(D::blocked(draft,*checkbox,missing)==D::Block::None);
    for(const auto* value:{"1","0"}){
        auto edited=applyChanges(docs,fields,checkbox->id()+"\t"+value+"\n");edited[0]=Document(edited[0].bytes());
        const auto config=configOf(edited,"");CHECK(liveQualityUpdate(active.quality,config.quality).disableOriginalTerrainShadows==std::stoul(value));
    }
}
struct WarmupClock {
    inline static std::chrono::microseconds time{};
    static auto now(){return time;}
};
static void checkWarmupProgress(){
    unsigned completed=0,attempts=0;
    const auto run=[&](unsigned cost,bool success=true){
        NorthlightShaderWarmup::advance<WarmupClock>(completed,7,[&](unsigned index){
            CHECK(index==completed);
            ++attempts;
            WarmupClock::time+=std::chrono::microseconds(cost);
            return success;
        });
    };
    run(1500);
    CHECK(completed==2&&attempts==2); // Exact deadline.
    run(5000);
    CHECK(completed==3&&attempts==3); // Never starve a slow driver call.
    run(1,false);
    CHECK(completed==3&&attempts==4); // Retry the same D3D9 job after device loss.
    run(1499);
    CHECK(completed==6&&attempts==7);
    run(1);
    run(1);
    CHECK(completed==7&&attempts==8);
}
int main(){
    checkWarmupProgress();
    {using namespace NorthlightQaScene;
     History history;unsigned first=0;std::uint64_t duration=0;
     requestSave();CHECK(state.load()==State::Disabled);
     state.store(State::Recording);
     for(unsigned i=0;i<2000;++i)CHECK(!history.present(i,10ull*i,false,first,duration));
     requestSave();requestSave();
     CHECK(history.present(2000,20000,state.load()==State::Requested,first,duration));
     CHECK(first==500&&duration==15000);
     CHECK(history.present(2001,20001,true,first,duration)&&first==501&&duration==14991);
     history.clear();
     for(unsigned i=0;i<100000;++i){
         CHECK(history.present(i,i*5ull,true,first,duration));
         CHECK(first==(i>3000?i-3000:0)&&duration<=15000);
     }
     CHECK(history.present(100000,600000,true,first,duration)&&first==100000&&duration==0);
     for(auto terminal:{State::Sealing,State::Ready,State::Limit,State::Failed,State::Unavailable}){
         state.store(terminal);requestSave();CHECK(state.load()==terminal);
     }
     state.store(State::Disabled);}
    {using namespace NorthlightSettings;const auto docs=factoryDocuments();const auto fields=schema(docs,docs,configOf(docs,""),"");D::Draft draft;draft.bind(&fields);std::string missing;
     const auto* qa=draft.quality("QaSceneCapture");
#if defined(_WIN64) || defined(NORTHLIGHT_REPLAY_STAND)
     CHECK(qa&&D::blocked(draft,*qa,missing)==D::Block::Unavailable);
#else
     CHECK(qa&&D::blocked(draft,*qa,missing)==D::Block::None);
     draft.set(*draft.quality("CommandStream"),"0");
     CHECK(qa&&D::blocked(draft,*qa,missing)==D::Block::NeedsKey&&missing=="CommandStream");
#endif
     draft.set(*draft.field(D::Renderer,"Renderer","ExperimentalHDR"),"0");
     for(const char* key:{"NativeLightStay","NativeMoreLights","NativeModelLightLimit","NativeTerrainLightLimit"}){
         const auto* field=draft.field(D::Renderer,"Renderer",key);CHECK(field&&D::blocked(draft,*field,missing)==D::Block::None);}}
    {
        using namespace NorthlightSettings;
        const auto docs=factoryDocuments();const auto active=configOf(docs,"");const auto fields=schema(docs,docs,active,"");
        D::Draft draft;draft.bind(&fields);const auto* brightness=draft.quality("GIBrightness");const auto* aurora=draft.quality("AuroraStrength");
        CHECK(brightness&&aurora&&brightness->low=="-100"&&brightness->high=="200");
        for(const char* value:{"-100","-50","0","100","200"}){draft.set(*brightness,value);CHECK(draft.effective(*brightness)==value);}
        draft.clear();std::string missing;
        for(const char* parent:{"GI","GIStrength"}){
            draft.set(*draft.quality(parent),"0");
            CHECK(D::blocked(draft,*brightness,missing)==D::Block::NeedsKey&&missing==parent);
            CHECK(D::blocked(draft,*aurora,missing)==D::Block::None);draft.clear();
        }
        for(const char* parent:{"Weather","WorldFog"}){
            draft.set(*draft.quality(parent),"0");CHECK(D::blocked(draft,*aurora,missing)==D::Block::None);draft.clear();
        }
    }
    disableOriginalTerrainShadows();
    catalogCoverage();indexNavigation();masterHotkey();routing();draft();shadowRange();pointShadowDistance();
    if(failures){std::fprintf(stderr,"%d failure(s)\n",failures);return 1;}
    std::puts("settings overlay: routing and draft OK");
    return 0;
}
