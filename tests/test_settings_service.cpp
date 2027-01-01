#undef NDEBUG
#include "settings_service.h"
#include "settings_draft.h"
#include "vulkan_settings_fields.h"
#include <sys/stat.h>
#include <cassert>
#include <iostream>
#include <chrono>
#include <future>
#include <limits>
#include <set>
#ifdef _WIN32
static int chmod(const wchar_t* path,int mode){return _wchmod(path,mode);}
static int access(const wchar_t* path,int mode){return _waccess(path,mode);}
#endif
using namespace NorthlightSettings;
template<class F> void fails(F f){bool failed=false;try{f();}catch(...){failed=true;}assert(failed);}
static void previewBeforeSave(const std::filesystem::path& root){
    using Preset=NorthlightQuality::Preset;
    enum class Case {Save,Conflict,Rejected,Newer,Display,Introduction};
    for(auto test:{Case::Save,Case::Conflict,Case::Rejected,Case::Newer,Case::Display,Case::Introduction}){
        const auto folder=root/("preview-order-"+std::to_string(int(test)));
        std::filesystem::create_directories(folder);
        // Hold the first preview in schema construction, outside the service mutex.
        // Both the superseded draft and the save then enter the queue in a known order.
        std::promise<void> entered,resume;
        auto release=resume.get_future();
        bool first=true;
        Service service(folder,std::nullopt,[&](Field&){
            if(first){first=false;entered.set_value();release.wait();}
            return true;
        });
        const auto base=service.revision();
        const char* id="Q\tQuality\tPreset";
        assert(service.preview({{id,"Balanced"}}));
        assert(entered.get_future().wait_for(std::chrono::seconds(5))==std::future_status::ready);
        assert(service.preview({{id,"Quality"}}));
        if(test==Case::Rejected)assert(!service.commit(base,std::vector<Change>(1025)));
        else assert(service.commit(test==Case::Conflict?"stale":base,{{id,"Performance"}},test==Case::Introduction));
        if(test==Case::Newer)assert(service.preview({{id,"Balanced"}}));
        if(test==Case::Display)service.selectHdrProfile("second");
        resume.set_value();
        for(unsigned n=0;n<2500&&service.status().state==Status::State::Busy;++n)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        const auto status=service.status();
        const auto update=service.after(base);
        const auto saved=readImage(folder/FileNames[0]);
        assert(status.state!=Status::State::Busy&&update&&service.revision()==base);
        if(test==Case::Conflict||test==Case::Rejected){
            assert(!saved.exists&&update->preview);
            assert((status.state==Status::State::Error)==(test==Case::Conflict));
            assert(update->runtime->quality.preset==(test==Case::Rejected?Preset::Quality:Preset::Balanced));
            continue;
        }
        assert(explicitValue(Document(saved.raw),"Quality","Preset")=="Performance");
        assert(update->preview==(test==Case::Newer));
        assert(update->runtime->quality.preset==(test==Case::Newer?Preset::Balanced:Preset::Performance));
        if(test==Case::Display)assert(update->revision==service.snapshot()->revision+"+display:second");
        else if(test!=Case::Newer)assert(status.state==Status::State::Saved&&update->revision==service.snapshot()->revision);
        service.acknowledge(*update);
        assert(service.revision()==(update->preview?base:update->revision));
        assert(service.needsIntroduction()==(test!=Case::Introduction));
    }
}
static void lightLimits(){
    for(const char* preset:{"Quality","Balanced","Performance"}){
        const auto limit=std::string(preset)=="Quality"?64u:std::string(preset)=="Balanced"?40u:24u;
        Document d(std::string("[Quality]\nPreset=")+preset+"\n");assert(qualityOf(d,"").localLightLimit==limit);
        assert(upgradeLightLimits(d));const auto saved=d.bytes();assert(!upgradeLightLimits(d)&&d.bytes()==saved);
        assert(qualityOf(d,"").localLightLimit==limit);
    }
    for(auto pair:{std::pair<unsigned,unsigned>{48,64},{128,16},{0,128},{8,16}}){
        const auto raw=std::string("; keep\r\n[Quality]\r\nLocalLightLimit=")+std::to_string(pair.first)+"\r\nPointShadowLimit="+std::to_string(pair.second)+"\r\nUnknown=preserve\r\n";
        Document old(raw);const auto expected=pair.first?std::max(pair.first,pair.second):0;assert(qualityOf(old,"").localLightLimit==expected);
        assert(upgradeLightLimits(old));assert(old.bytes().find("Unknown=preserve\r\n")!=std::string::npos);assert(qualityOf(old,"").localLightLimit==expected);
        auto docs=factoryDocuments();docs[0]=old;const auto runtime=configOf(docs,"");const auto fields=schema(docs,docs,runtime,"");
        const auto edited=applyChanges(docs,fields,"Q\tQuality\tLocalLightLimit\t8\n");
        const auto next=configOf(edited,"");assert(next.quality.localLightLimit==8&&NorthlightQuality::localShadowLimit(next.quality)==std::min(8u,pair.second));
    }
    Document off("[Quality]\nWorldShadows=0\nLocalLightLimit=48\nPointShadowLimit=64\n");assert(upgradeLightLimits(off)&&qualityOf(off,"").localLightLimit==48);
    Document modern("[Quality]\nLocalLightLimitsVersion=2\nLocalLightLimit=8\nPointShadowLimit=128\n");const auto q=qualityOf(modern,"");assert(q.localLightLimit==8&&NorthlightQuality::localShadowLimit(q)==8&&!upgradeLightLimits(modern));
}
int main(int argc,char** argv){
    lightLimits();
    {
        // Reusing a formatted column cannot merge close values, the sign
        // of zero, or a curve with different handles at the same stop.
        NorthlightCelestialProfiles::Profile p;
        std::vector<std::string> keys=AppearanceKeys;
        for(const auto* name:CelestialMaterialKeys)keys.emplace_back(name);
        for(const auto* body:{"sun_","moon_"})for(const auto* name:CelestialNames)keys.emplace_back(std::string(body)+name);
        for(const auto& key:keys){
            ProfileColumn column(key);
            unsigned n=0;float lo=0,hi=0;
            auto* values=NorthlightCelestialProfiles::keyTarget(p,key,n,lo,hi);
            assert(values&&n>0);
            const auto saved=p;
            if(n==NorthlightTone::CurveWords)values[0]=1;
            for(float value:{0.f,-0.f,.0010001f,.0010002f,1.f}){
                values[n==NorthlightTone::CurveWords?3:n-1]=value;
                const auto expected=profileValue(p,key);
                assert(column.value(p)==expected&&column.value(p)==expected);
            }
            p=saved;
            assert(column.value(p)==profileValue(p,key));
        }
    }
    {
        Field field;
        field.section="Quality";
        field.key="Weather";
        field.saved=field.active=field.factory=field.inherited="1";
        std::vector<Field> fields(3,field);
        fields[0].apply=ApplyMode::FrameBoundary;
        fields[1].apply=ApplyMode::OnSave;
        const std::string row="F\tQ\tQuality\tWeather\tslider\t0\t1\t1\t1\t1\t1\t~\t";
        const std::string tail="\t\t\t1\t~\t1\n";
        assert(serialize(fields,"saved","active")=="NLS1\tsaved\tactive\n"+
               row+"F"+tail+row+"S"+tail+row+"R"+tail);
    }
    {
        namespace HDR=NorthlightHdrSettingsContract;
        auto values=HDR::defaults();
        values[HDR::MaxNits]=80;
        const auto fallback=HDR::outputNits(values,std::numeric_limits<float>::quiet_NaN());
        assert(fallback.peak==1000&&fallback.paperWhite==203&&fallback.uiWhite==160&&!fallback.measured);
        const auto measured=HDR::outputNits(values,120);
        assert(measured.peak==120&&measured.paperWhite==120&&measured.uiWhite==120&&measured.measured);
        values[HDR::PeakMode]=0;
        const auto manual=HDR::outputNits(values,120);
        assert(manual.peak==80&&manual.paperWhite==80&&manual.uiWhite==80&&!manual.measured);
    }
    {
        const auto initial=factoryDocuments();
        const auto config=configOf(initial,"");
        const auto native=schema(initial,initial,config,"","native","",false,true);
        const auto backend=std::find_if(native.begin(),native.end(),[](const auto& field){return field.key=="NativeGraphicsApi";});
        assert(backend!=native.end()&&backend->saved=="auto"&&backend->active=="auto"&&backend->apply==ApplyMode::Restart);
        assert(std::none_of(native.begin(),native.end(),[](const auto& field){return field.key=="Backend";}));
        for(const std::string api:{"vulkan","d3d9ex","d3d9"}){
            const auto saved=applyChanges(initial,native,backend->id()+"\t"+api+"\n");
            assert(nativeGraphicsApi(saved[1].values())==api);
            assert(explicitValue(saved[1],"Renderer","Backend")=="dxvk");
            const auto pending=schema(saved,initial,config,"","native","",false,true);
            const auto field=std::find_if(pending.begin(),pending.end(),[](const auto& f){return f.key=="NativeGraphicsApi";});
            assert(field!=pending.end()&&field->saved==api&&field->active=="auto");
            assert(nativeGraphicsApi(applyChanges(saved,pending,field->id()+"\t@factory\n")[1].values())=="auto");
        }
        assert(nativeGraphicsApi(Document("[Renderer]\nNativeGraphicsApi=VULKAN\n").values())=="vulkan");
        assert(nativeGraphicsApi(Document("[Renderer]\nNativeGraphicsApi=dxvk\n").values())=="auto");

        const auto distanceField=[](const auto& fields){
            return std::find_if(fields.begin(),fields.end(),[](const auto& field){return field.key==NativeFarClipOverride;});
        };
        const auto distance=distanceField(native);
        assert(distance!=native.end()&&distance->kind=="slider"&&distance->low=="0"&&distance->high=="10000"&&distance->step=="250"&&distance->saved=="0"&&distance->active=="0"&&distance->apply==ApplyMode::FrameBoundary);
        const auto proxy=schema(initial,initial,config,"");
        assert(distanceField(proxy)!=proxy.end()&&distanceField(proxy)->apply==ApplyMode::FrameBoundary);
        const auto saved=applyChanges(initial,native,distance->id()+"\t3750\n");
        const auto pending=schema(saved,initial,config,"","native","",false,true);
        assert(distanceField(pending)->saved=="3750"&&distanceField(pending)->active=="0");
        const auto applied=schema(saved,initial,configOf(saved,""),"","native","",false,true);
        assert(distanceField(applied)->active=="3750");
        const auto reset=applyChanges(saved,applied,distance->id()+"\t@factory\n");
        assert(!nativeFarClipOverride(reset[1].values()));
        for(const char* invalid:{"2","-250","10001","12500"})
            fails([&]{applyChanges(initial,native,distance->id()+"\t"+invalid+"\n");});
        for(const char* stored:{"0","1","250","10000"}){
            auto legacy=initial;
            legacy[1]=Document(std::string("[Renderer]\nNativeFarClipOverride=")+stored+"\n");
            const auto fields=schema(legacy,legacy,configOf(legacy,""),"");
            const auto control=distanceField(fields);
            const std::string expected=std::string(stored)=="1"?"10000":stored;
            assert(control->saved==expected&&control->active==expected&&control->overrideValue==expected);
        }
    }
    {const auto docs=factoryDocuments();const auto config=configOf(docs,"");const auto fields=schema(docs,docs,config,"");
     auto f=std::find_if(fields.begin(),fields.end(),[](const Field& value){return value.key=="GIPrelitMix";});
     assert(f!=fields.end()&&f->low=="0"&&f->high=="100"&&f->saved=="100"&&f->apply==ApplyMode::FrameBoundary);
     for(const char* value:{"0","50","100"}){const auto changed=applyChanges(docs,fields,f->id()+"\t"+value+"\n");
         const auto next=configOf(changed,"",true);assert(next.quality.giPrelitMix==unsigned(std::stoul(value)));
         assert(next.quality.giStrength==config.quality.giStrength&&next.quality.giBrightness==config.quality.giBrightness);
         const Document reloaded(changed[0].bytes());assert(qualityOf(reloaded,"").giPrelitMix==next.quality.giPrelitMix);}
     fails([&]{applyChanges(docs,fields,f->id()+"\t101\n");});fails([&]{applyChanges(docs,fields,f->id()+"\t-1\n");});}
    {const auto docs=factoryDocuments();const auto config=configOf(docs,"");const auto fields=schema(docs,docs,config,"");
     const auto f=std::find_if(fields.begin(),fields.end(),[](const Field& value){return value.key=="GIRoomLightRetention";});
     assert(f!=fields.end()&&f->low=="0"&&f->high=="100"&&f->saved=="20"&&f->apply==ApplyMode::FrameBoundary);
     for(const char* value:{"0","10","20","100"}){
         const auto changed=applyChanges(docs,fields,f->id()+"\t"+value+"\n");
         const auto next=configOf(changed,"");
         const auto live=liveQualityUpdate(config.quality,next.quality);
         assert(live.giRoomLightRetention==unsigned(std::stoul(value))&&live.giPrelitMix==config.quality.giPrelitMix);
         assert(!giRequestChanged(config.quality,next.quality,config.celestial,next.celestial));
         assert(qualityOf(Document(changed[0].bytes()),"").giRoomLightRetention==live.giRoomLightRetention);
     }
     fails([&]{applyChanges(docs,fields,f->id()+"\t101\n");});
     fails([&]{applyChanges(docs,fields,f->id()+"\t-1\n");});}
    {const auto docs=factoryDocuments();const auto config=configOf(docs,"");const auto fields=schema(docs,docs,config,"");
     const auto f=std::find_if(fields.begin(),fields.end(),[](const Field& value){return value.key=="GIPreserveRigidRoomLight";});
     assert(f!=fields.end()&&f->kind=="check"&&f->saved=="1"&&f->apply==ApplyMode::FrameBoundary);
     const auto changed=applyChanges(docs,fields,f->id()+"\t0\n");const auto next=configOf(changed,"");
     assert(liveQualityUpdate(config.quality,next.quality).giPreserveRigidRoomLight==0);
     assert(!giRequestChanged(config.quality,next.quality,config.celestial,next.celestial));
     assert(qualityOf(Document(changed[0].bytes()),"").giPreserveRigidRoomLight==0);}
    {const auto initial=factoryDocuments();const auto config=configOf(initial,"");const auto fields=schema(initial,initial,config,"");
     for(const char* key:{"NativeMoreLights","NativeModelLightLimit","NativeTerrainLightLimit"}){
         auto f=std::find_if(fields.begin(),fields.end(),[&](const Field& value){return value.key==key;});assert(f!=fields.end());
         if(f->kind=="check"){assert(f->saved=="1"&&f->factory=="1"&&f->apply==ApplyMode::Restart);continue;}
         assert(f->saved=="8"&&f->factory=="8"&&f->apply==ApplyMode::FrameBoundary&&f->high=="8");
         const auto edited=applyChanges(initial,fields,f->id()+"\t"+f->low+"\n");const auto next=configOf(edited,"",true);
         assert(next.nativeLightLimits[f->key=="NativeTerrainLightLimit"]==unsigned(std::stoul(f->low)));
         fails([&]{applyChanges(initial,fields,f->id()+"\t9\n");});fails([&]{applyChanges(initial,fields,f->id()+"\t2\n");});
     }}
    assert(argc==2||argc==3);auto root=std::filesystem::path(argv[1]);std::filesystem::create_directories(root);
    previewBeforeSave(root);
    {
        // A stock installation already has quality, backend and startup HDR
        // values. No generated value or transient preview should enable Skip.
        const auto installed=root/"welcome-installed";
        std::filesystem::create_directories(installed);
        assert(!Introduction::hasPreviousSettings({},{}));
        assert(!Introduction::hasPreviousSettings(Document("; Preset=Performance\n[Quality]\n"),{}));
        if(argc==3){
            const auto assets=std::filesystem::path(argv[2]);
            std::filesystem::copy_file(assets.parent_path()/"renderer/windows-package/northlight-quality.ini",installed/FileNames[0]);
            for(unsigned i=2;i<FileCount;++i)std::filesystem::copy_file(assets/FileNames[i],installed/FileNames[i]);
        }
        writeImage(installed/FileNames[1],"[Renderer]\r\nBackend=dxvk\r\nDxvkEngineNameWorkaround=1\r\n");
        assert(migrateHdr(installed).empty()&&migrateLightLimits(installed).empty());
        auto canSkip=[](Service& service){
            assert(service.requestSnapshot());
            for(unsigned n=0;n<500&&!service.snapshot();++n)std::this_thread::sleep_for(std::chrono::milliseconds(5));
            assert(service.snapshot());
            return service.snapshot()->canSkipIntroduction;
        };
        {
            Service fresh(installed,true,{},WaterSettings::Embedded);
            assert(fresh.needsIntroduction()&&!canSkip(fresh));
        }
        assert(Introduction::hasPreviousSettings({},Document("[Renderer]\nBackend=native\nHDRPaperWhite=300\n")));
        assert(Introduction::hasPreviousSettings(Document("[Quality]\nGIStrength=87\n"),{}));
        assert(Introduction::hasPreviousSettings(Document("[Quality]\nPreset=Balanced\n"),{}));
        const auto folder=root/"welcome";
        std::filesystem::create_directories(folder);
        const auto quality=folder/"northlight-quality.ini";
        writeImage(quality,"[Quality]\nPreset=Balanced\nGIStrength=87\n");
        const auto before=readImage(quality);
        {Service first(folder);assert(first.needsIntroduction()&&canSkip(first));}
        assert(!Introduction::seen(folder));
        {
            Service skipped(folder);
            const auto serial=skipped.status().serial;
            skipped.finishIntroduction();skipped.finishIntroduction();
            assert(!skipped.needsIntroduction()&&skipped.status().serial==serial);
        }
        // A different renderer opening the same installation shares completion.
        Service again(folder,true,{},WaterSettings::Embedded,true);
        assert(!again.needsIntroduction()&&readImage(quality)==before);
        const auto apply=root/"welcome-apply";
        std::filesystem::create_directories(apply);
        {
            Service pending(apply);
            auto completed=[&]{
                for(unsigned n=0;n<1500&&pending.status().state==Status::State::Busy;++n)
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                return pending.status().state;
            };
            const std::vector<Change> pick={{"Q\tQuality\tPreset","Performance"}};
            assert(pending.commit("stale revision",pick,true));
            assert(completed()==Status::State::Error&&pending.needsIntroduction()&&!Introduction::seen(apply));
            assert(pending.requestSnapshot());
            const std::vector<Change> balanced={{"Q\tQuality\tPreset","Balanced"}};
            assert(pending.preview(balanced)&&completed()!=Status::State::Error);
            auto first=pending.after("");
            assert(first&&first->preview&&first->runtime->quality.preset==NorthlightQuality::Preset::Balanced);
            pending.acknowledge(*first);
            assert(pending.preview(pick)&&pending.preview(balanced)&&pending.clearPreview());
            assert(completed()!=Status::State::Error);
            auto restored=pending.after(first->revision);
            assert(restored&&!restored->preview&&restored->runtime->quality.preset==NorthlightQuality::Preset::Quality);
            assert(!Introduction::seen(apply)&&!readImage(apply/"northlight-quality.ini").exists);
            pending.acknowledge(*restored);
            assert(pending.preview(balanced));
            assert(pending.commit(pending.revision(),pick,true));
            assert(completed()!=Status::State::Error&&!pending.needsIntroduction());
            auto final=pending.after(restored->revision);
            assert(final&&!final->preview&&final->runtime->quality.preset==NorthlightQuality::Preset::Performance);
        }
        assert(Introduction::seen(apply));
        assert(explicitValue(Document(readImage(apply/"northlight-quality.ini").raw),"Quality","Preset")=="Performance");
        const auto blocked=root/"welcome-blocked";
        std::filesystem::create_directories(blocked/Introduction::marker);
        Service unavailable(blocked);assert(unavailable.needsIntroduction());
        unavailable.finishIntroduction();
        for(unsigned n=0;n<200&&!unavailable.introductionNotSaved();++n)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        assert(unavailable.introductionNotSaved()&&!unavailable.needsIntroduction());
    }
    if(argc==3){
        const auto assets=std::filesystem::path(argv[2]);
        // Remove the shipped overrides first so a no-op reset cannot pass.
        auto shipped=factoryDocuments();
        shipped[2]=Document(readImage(assets/FileNames[2]).raw);
        const auto values=shipped[2].values();
        const auto controls=schema(shipped,shipped,configOf(shipped,"",true),"");
        std::string removals,resets;
        for(const auto& f:controls)if(f.file==2&&explicitValue(values,f.section,f.key)!="~"){
            assert(f.saved==f.factory);
            removals+=f.id()+"\t~\n";
            resets+=f.id()+"\t@factory\n";
        }
        assert(!resets.empty());
        const auto cleared=applyChanges(shipped,controls,removals);
        const auto pending=schema(cleared,shipped,configOf(shipped,"",true),"");
        const auto restored=applyChanges(cleared,pending,resets);
        const auto clearedValues=cleared[2].values();
        const auto resetValues=restored[2].values();
        for(const auto& f:controls)if(f.file==2&&explicitValue(values,f.section,f.key)!="~"){
            assert(explicitValue(clearedValues,f.section,f.key)=="~");
            assert(explicitValue(resetValues,f.section,f.key)==explicitValue(values,f.section,f.key));
        }
        const auto docs=factoryDocuments();
        const auto original=configOf(docs,"");
        const auto fields=schema(docs,docs,original,"","native","",false,true,assets);
        const auto palette=std::find_if(fields.begin(),fields.end(),[](const auto& field){
            return field.section=="Appearance"&&field.key=="Palette";
        });
        assert(palette!=fields.end()&&palette->saved=="Default"&&palette->apply==ApplyMode::FrameBoundary);
        const auto presets=NorthlightAppearancePresets::load(assets);
        for(const std::string preset:{"Default","Vibrant","Atmospheric"}){
            const auto* entry=presets.find(preset);
            assert(preset=="Default"||entry);
            const auto& expected=(preset=="Default"?original.celestial:entry->table).fallbackFor("Azeroth");
            const auto selected=applyChanges(docs,fields,palette->id()+"\t"+preset+"\n");
            assert(explicitValue(selected[2],"Appearance","Palette")==preset);
            for(const std::string sky:{"Default","Forever"}){
                const auto styled=applyChanges(selected,fields,"Q\tQuality\tCelestialStyle\t"+sky+"\n");
                assert(explicitValue(styled[0],"Quality","CelestialStyle")==sky);
                assert(styled[2].bytes()==selected[2].bytes());
                const auto config=configOf(styled,"",true,"",assets);
                assert(config.quality.celestialStyle==unsigned(sky=="Forever")&&config.celestial.palette==preset);
                const auto& actual=config.celestial.fallbackFor("Azeroth");
                assert(actual.toneStrength==expected.toneStrength);
                assert(actual.grade[0].vibrance==expected.grade[0].vibrance);
                assert(actual.grade[2].vibrance==expected.grade[2].vibrance);
                if(preset=="Default")continue;
                assert(config.celestial.needsLiveZone());
                const auto graded=[](const auto& profile){return profile.toneStrength>0;};
                assert(graded(config.celestial.fallback)||std::any_of(config.celestial.zones.begin(),config.celestial.zones.end(),
                    [&](const auto& zone){return graded(zone.second);}));
            }
        }
    }
    {
        auto legacy=factoryDocuments();
        legacy[WaterFile]=Document("[Water]\nShortReflectionDistance=1\nWaveStrength=2\n");
        const auto fields=schema(legacy,legacy,configOf(legacy,""),"","native","",true);
        const auto distance=std::find_if(fields.begin(),fields.end(),[](const Field& f){return f.key=="ReflectionDistance";});
        assert(distance!=fields.end()&&distance->saved=="1");
        const auto changed=applyChanges(legacy,fields,distance->id()+"\t2\n");
        assert(explicitValue(changed[WaterFile],"Water","ShortReflectionDistance")=="~");
        assert(explicitValue(changed[WaterFile],"Water","ReflectionDistance")=="2");
        assert(explicitValue(changed[WaterFile],"Water","WaveStrength")=="2");
    }
    {
        const auto folder=root/"appearance-presets";
        std::filesystem::create_directories(folder);
        writeImage(folder/"Vibrant.ini","[default]\ntone_curve_strength=1\nday_vibrance=0.4\n");
        const auto docs=factoryDocuments();
        const auto active=configOf(docs,"");
        const auto fields=schema(docs,docs,active,"","native","",false,false,root);
        const auto changed=applyChanges(docs,fields,"C\tAppearance\tPalette\tVibrant\n");
        const auto config=configOf(changed,"",true,"",root);
        assert(config.celestial.fallback.toneStrength==1.f);
        assert(config.celestial.fallback.grade[0].vibrance==0.4f);
        assert(config.celestial.fallback.fogGain[0]==active.celestial.fallback.fogGain[0]);
    }
    std::string raw="\xef\xbb\xbf; note\r\n[Quality]\r\n  Weather = 1  ; keep\r\nUnknown=future\r\n";Document d(raw);assert(d.bytes()==raw);
    std::string zero="0";d.set("Quality","Weather",&zero);assert(d.bytes().find("  Weather = 0  ; keep")!=std::string::npos);d.set("Quality","Weather",nullptr);assert(d.bytes().find("; keep")!=std::string::npos&&d.bytes().find("Unknown=future")!=std::string::npos);
    Document u;u.encoding=Document::Utf16LE;u.lines={{"# caf\xc3\xa9","\r\n"},{"[Quality]","\r\n"},{"Weather=1","\r\n"}};auto unicode=u.bytes();Document u2(unicode);assert(u2.bytes()==unicode);u2.set("Quality","Weather",&zero);assert(u2.bytes().substr(0,2)=="\xff\xfe"&&u2.text().find("# caf")!=std::string::npos);
    {std::string astral="[Quality]\n# \xf0\x9f\x98\x80 caf\xc3\xa9\n";Document a(astral);a.encoding=Document::Utf16LE;auto bytes=a.bytes();assert(bytes.rfind("\xff\xfe",0)==0&&bytes.find(std::string("\x3d\xd8\x00\xde",4))!=bytes.npos);Document back(bytes);assert(back.text()==astral&&back.bytes()==bytes);
     fails([&]{Document bad(std::string("\xff\xfe\x00\xd8[\0",6));}); // lone high surrogate
     fails([&]{Document bad(std::string("\xff\xfe\x00\xdc",4));});      // lone low surrogate
     for(auto invalid:{"\xc0\x80","\xed\xa0\x80","\xf5\x80\x80\x80","\xe2\x82","\xff"}){Document e;e.encoding=Document::Utf16LE;e.lines={{invalid,""}};fails([&]{e.bytes();});}}
    Document encodedProfile("[default]\nsun_fog_gain=2.5\n");encodedProfile.encoding=Document::Utf16LE;writeImage(root/"profile-encoding.ini",encodedProfile.bytes());NorthlightCelestialProfiles::Table palette;std::string error;
    assert(NorthlightCelestialProfiles::load((root/"profile-encoding.ini").string(),palette,error)&&palette.fallback.fogGain[0]==2.5f);
    Document encodedRange("[Azeroth:12]\nterrain_radius=2048\n");encodedRange.encoding=Document::Utf16LE;writeImage(root/"range-encoding.ini",encodedRange.bytes());NorthlightRegionalShadow::Table range;
    assert(NorthlightRegionalShadow::load((root/"range-encoding.ini").string(),range,error)&&range.at("Azeroth",12)==2048);
    Store store(root,50);auto before=store.read(),after=before;after[0]={true,"[Quality]\nWeather=0\n"};after[1]={true,"[Renderer]\nBackend=native\n"};
    {TransactionLock lease(root);bool blocked=false;std::thread other([&]{try{store.read();}catch(...){blocked=true;}});other.join();assert(blocked);}
    fails([&]{store.commit(before,after,1);});assert(store.read()==before);assert(!std::filesystem::exists(root/"northlight-settings.journal"));
    store.commit(before,after);assert(store.read()==after);fails([&]{store.commit(before,after);});
    auto docs=documents(after);Config active=configOf(docs,"");auto fields=schema(docs,docs,active,"");unsigned q=0,c=0;for(auto& f:fields){q+=f.file==0;c+=f.file==2;}
    assert(q==std::size(NorthlightQuality::Keys)+1&&c>=22*28);fails([&]{applyChanges(docs,fields,"Q\tQuality\tWeather\t2\n");});fails([&]{applyChanges(docs,fields,"Q\tQuality\t../path\t1\n");});
#if defined(_WIN32) && defined(__i386__)
    {const auto findMode=[](const std::vector<Field>& list)->Field{for(const auto& f:list)if(f.key=="EngineMode")return f;assert(false);return {};};
     const auto m=findMode(fields);
     assert(m.saved=="standard"&&m.active=="standard"&&m.apply==ApplyMode::Restart);
     for(const char* setting:{"off","accelerated"}){
         const auto next=applyChanges(docs,fields,m.id()+"\t"+setting+"\n");
         const auto pending=findMode(schema(next,docs,active,""));
         assert(pending.saved==setting&&pending.active=="standard");
         assert(findMode(schema(next,next,configOf(next,""),"")).active==setting);
     }
     fails([&]{applyChanges(docs,fields,m.id()+"\tinvalid\n");});}
#endif
    {const auto findStay=[](const std::vector<Field>& list)->Field{for(const auto& f:list)if(f.key=="NativeLightStay")return f;assert(false);return {};};
     const auto initial=findStay(fields);assert(initial.saved=="1"&&initial.active=="1"&&initial.factory=="1"&&initial.apply==ApplyMode::Restart);
     const auto disabled=applyChanges(docs,fields,initial.id()+"\t0\n");
     const auto pending=findStay(schema(disabled,docs,active,""));assert(pending.saved=="0"&&pending.active=="1");
     const auto restarted=findStay(schema(disabled,disabled,configOf(disabled,""),""));assert(restarted.active=="0");
     fails([&]{applyChanges(docs,fields,initial.id()+"\t2\n");});}
    auto changed=applyChanges(docs,fields,"Q\tQuality\tWeather\t~\n");assert(explicitValue(changed[0],"Quality","Weather")=="~");assert(qualityOf(changed[0],"").weather==1);
    for(const auto* value:{"-100","-50","0","+100","200"}){
        auto adjusted=applyChanges(docs,fields,std::string("Q\tQuality\tGIBrightness\t")+value+"\n");
        const auto config=configOf(adjusted,"");const auto live=liveQualityUpdate(active.quality,config.quality);
        assert(live.giBrightness==std::stoi(value));
        assert(!giRequestChanged(active.quality,live,active.celestial,active.celestial));
        adjusted=applyChanges(adjusted,fields,"Q\tQuality\tGIBrightness\t@factory\n");assert(configOf(adjusted,"").quality.giBrightness==0);
    }
    for(const auto* value:{"-101","201","-1.5","--1","+","99999999999999999"})
        fails([&]{applyChanges(docs,fields,std::string("Q\tQuality\tGIBrightness\t")+value+"\n");});
    {auto edited=applyChanges(docs,fields,"Q\tQuality\tColdLampBounds\t1\n");
     assert(!active.quality.coldLampBounds&&liveQualityUpdate(active.quality,configOf(edited,"").quality).coldLampBounds);}
    auto next=active.quality;next.weather=1;next.commandStream=0;auto applied=liveQualityUpdate(active.quality,next);assert(applied.weather==1&&applied.commandStream==active.quality.commandStream);
    // Preserve the local material and AO schema through the new in-process service.
    for(const auto* mode:{"0","1"}){
        const auto selected=applyChanges(docs,fields,std::string("Q\tQuality\tAutoNormalFilter\t")+mode+"\n");
        assert(liveQualityUpdate(active.quality,configOf(selected,"").quality).autoNormalFilter==unsigned(*mode-'0'));
    }
    for(const auto* key:{"AutoBumpModels","AutoDisplacementStrength","AutoDisplacementDistance","AutoDisplacementDetail","AutoModelDisplacementStrength","AutoModelDisplacementDistance","AutoModelDisplacementDetail","AutoHeightBalance","AutoMaterialOcclusionDistance","AOQuality"}){
        unsigned found=0;for(const auto& f:fields)if(f.file==0&&f.key==key){++found;assert(f.available&&f.apply==ApplyMode::FrameBoundary);auto changed=applyChanges(docs,fields,f.id()+"\t"+f.factory+"\n");assert(configOf(changed,"").quality.preset==active.quality.preset);}assert(found==1);
    }
    for(const auto* value:{"High","Medium","Low"}){auto selected=applyChanges(docs,fields,std::string("Q\tQuality\tAOQuality\t")+value+"\n");auto config=configOf(selected,"");assert(std::string(NorthlightQuality::aoQualityName(liveQualityUpdate(active.quality,config.quality).aoQuality))==value);}
    // Numeric, named and legacy INI values must display the same menu labels.
    {const char* methods[]={"SSAO","HDAO","HBAOPlus","GTAO","ASSAO","VBAO"};
     assert(canonicalOption("ssaovb",AoMethodOptions)=="VBAO"&&canonicalOption("HBAO+",AoMethodOptions)=="HBAOPlus");
     assert(canonicalOption("6",AoMethodOptions)=="6"&&canonicalOption("~",AoMethodOptions)=="~");
     for(unsigned method=0;method<std::size(methods);++method)for(bool numeric:{false,true}){
      const auto value=numeric?std::to_string(method):std::string(methods[method]);
      auto edited=applyChanges(docs,fields,"Q\tQuality\tAOMethod\t"+std::string(methods[method])+"\n");
      edited[0].set("Quality","AOMethod",&value);
      auto config=configOf(edited,"");assert(config.quality.aoMethod==method&&liveQualityUpdate(active.quality,config.quality).aoMethod==method);
      bool found=false;for(const auto& f:schema(edited,edited,config,""))if(f.key=="AOMethod"){
       found=true;assert(f.variesByPreset&&f.overrideValue==methods[method]&&f.presetNames[0]=="VBAO"&&f.presetNames[1]=="HBAOPlus"&&f.presetNames[2]=="SSAO");
       assert(f.saved==methods[method]&&f.active==methods[method]&&f.factory=="VBAO"&&f.apply==ApplyMode::FrameBoundary);}assert(found);
     }}
    unsigned live=0;for(const auto& k:NorthlightQuality::Keys)live+=liveQuality(k.name);assert(live>40&&live<std::size(NorthlightQuality::Keys));
    for(const auto& f:fields)if(f.file==2&&f.section=="default"&&f.key=="sun_fog_gain")assert(f.inherited=="1"&&std::stof(f.factory)==4.3f);
    {auto edited=applyChanges(docs,fields,"C\tdefault\tsun_fog_density\t1.8\n");
     auto reloaded=configOf(edited,"");assert(reloaded.celestial.fallback.fogDensity[0]==1.8f);
     assert(reloaded.celestial.fallback.fogDensity[1]==active.celestial.fallback.fogDensity[1]);
     bool found=false;for(const auto& f:fields)if(f.file==2&&f.section=="default"&&f.key=="sun_fog_density"){
         found=true;assert(f.apply==ApplyMode::FrameBoundary&&f.low=="0"&&f.high=="4"&&f.factory=="1");}assert(found);
     fails([&]{applyChanges(docs,fields,"C\tdefault\tsun_fog_density\t4.1\n");});}
    {
        std::string changes;
        for(const char* key:CelestialMaterialKeys)changes+="C\tdefault\t"+std::string(key)+"\t0.25\n";
        const auto edited=applyChanges(docs,fields,changes);
        const auto config=configOf(edited,"",true);
        for(const char* key:CelestialMaterialKeys)assert(profileValue(config.celestial.fallback,key)=="0.25");
        fails([&]{applyChanges(docs,fields,"C\tdefault\tlocal_surface_specular\t1.1\n");});
    }
    {
        const auto initial=factoryDocuments();
        const auto config=configOf(initial,"");
        const auto ordinary=schema(initial,initial,config,"");
        const auto combined=schema(initial,initial,config,"","native,dxvk","",true);
        assert(std::none_of(ordinary.begin(),ordinary.end(),[](const Field& f){return f.file>=WaterFile;}));
        const auto edit=applyChanges(initial,combined,"W\tWater\tWaveStrength\t2.5\nW\tWater\tAntiAliasing\t0\nH\tWaterIntegration\tEnable\t0\n");
        assert(explicitValue(edit[WaterFile],"Water","WaveStrength")=="2.5");
        assert(explicitValue(edit[WaterFile],"Water","AntiAliasing")=="0");
        const auto saved=schema(edit,initial,config,"","native,dxvk","",true);
        for(const auto& f:saved){
            if(f.key=="WaveStrength")assert(f.apply==ApplyMode::OnSave&&f.saved=="2.5");
            if(f.key=="AntiAliasing")assert(f.apply==ApplyMode::OnSave&&f.saved=="0"&&f.inherited=="1");
            if(f.file==WaterHostFile&&f.key=="Enable")assert(f.apply==ApplyMode::Restart&&f.saved=="0"&&f.active=="1");
        }
        fails([&]{applyChanges(initial,combined,"W\tWater\tWaveStrength\t5\n");});
        fails([&]{applyChanges(initial,combined,"W\tWater\tNearReflection\t1.05\n");});
        auto legacy=initial;
        const std::string excessive="2.5";
        legacy[WaterFile].set("Water","NearReflection",&excessive);
        for(const bool embedded:{false,true}){
            const auto settings=schema(legacy,legacy,config,"","native,dxvk","",true,embedded);
            const auto field=std::find_if(settings.begin(),settings.end(),[](const Field& f){return f.key=="NearReflection";});
            assert(field!=settings.end()&&field->high=="1"&&field->saved=="1"&&field->active=="1"&&field->overrideValue=="1");
            assert(explicitValue(legacy[WaterFile],"Water","NearReflection")==excessive);
            const auto edited=applyChanges(legacy,settings,"W\tWater\tNearReflection\t0.75\n");
            assert(explicitValue(edited[WaterFile],"Water","NearReflection")=="0.75");
        }
    }
    {
        const auto path=root/"proxy-puddles";
        std::filesystem::create_directories(path);
        writeImage(path/"water-core.dll","fixture");
        writeImage(path/"water.ini","[Water]\nPuddles=1.5\nPuddleFillSeconds=5\nPuddleDrySeconds=12\n");
        Service service(path,true);
        const auto settings=service.puddles();
        assert(settings.strength==1.5f&&settings.fillSeconds==5&&settings.drySeconds==12&&settings.testRain==-1);
        assert(service.requestSnapshot());
        for(unsigned i=0;i<1500&&!service.snapshot();++i)std::this_thread::sleep_for(std::chrono::milliseconds(2));
        const auto snap=service.snapshot();assert(snap);
        for(const auto* key:{"Puddles","PuddleFillSeconds","PuddleDrySeconds"}){
            const auto field=std::find_if(snap->fields.begin(),snap->fields.end(),[&](const Field& f){return f.key==key;});
            assert(field!=snap->fields.end()&&field->available&&field->file==WaterFile&&field->apply==ApplyMode::OnSave);
        }
        const auto revision=service.revision();
        assert(service.commit(revision,{{"W\tWater\tPuddles","0"}}));
        for(unsigned i=0;i<1500&&!service.after(revision);++i)std::this_thread::sleep_for(std::chrono::milliseconds(2));
        const auto update=service.after(revision);
        assert(update&&update->runtime->puddles.strength==0);
        service.acknowledge(*update);
        assert(service.puddles().strength==0);
    }
    // Slow snapshot destruction must leave status polling and job submission
    // available. Only a single extra panel snapshot may wait behind it.
    {
        const auto path=root/"retire-panel";
        std::filesystem::create_directories(path);
        std::promise<std::thread::id> thread;
        std::promise<void> release;
        auto started=thread.get_future();
        auto resume=release.get_future();
        Service service(path);
        const auto before=service.status();
        service.retireSnapshot(std::shared_ptr<const Snapshot>(new Snapshot{},[&](const Snapshot* old){
            thread.set_value(std::this_thread::get_id());
            resume.wait();
            delete old;
        }));
        assert(started.wait_for(std::chrono::seconds(5))==std::future_status::ready);
        assert(started.get()!=std::this_thread::get_id());
        auto first=std::make_shared<Snapshot>(),second=std::make_shared<Snapshot>();
        std::weak_ptr<const Snapshot> queued=first,dropped=second;
        service.retireSnapshot(std::move(first));
        service.retireSnapshot(std::move(second));
        assert(!queued.expired()&&dropped.expired());
        assert(service.status().serial==before.serial&&service.status().state==before.state);
        assert(service.requestSnapshot());
        release.set_value();
        for(unsigned i=0;i<1500&&service.status().state==Status::State::Busy;++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        assert(service.snapshot()&&queued.expired()&&service.status().serial==before.serial+1);
    }
    // The source-linked Vulkan renderer owns Tideglass without water-core.dll.
    {
        auto path=root/"hidden-filter";
        std::filesystem::create_directories(path);
        writeImage(path/"northlight-quality.ini","[Quality]\nPreset=Quality\n");
        Service service(path,false,[&](Field& field){if(field.key=="Effects"){field.hidden=true;return false;}return true;});
        assert(service.requestSnapshot());
        for(unsigned i=0;i<1500&&!service.snapshot();++i)std::this_thread::sleep_for(std::chrono::milliseconds(2));
        const auto snap=service.snapshot();
        assert(snap);
        bool hasPreset=false;
        for(const auto& f:snap->fields){assert(f.key!="Effects");hasPreset|=f.key=="Preset";}
        assert(hasPreset);
        assert(snap->byId.size()==snap->fields.size());
        NorthlightSettingsDraft::Draft draft;
        draft.bind(&snap->fields,&snap->byId);
        for(const auto& f:snap->fields)assert(draft.lookup(f.id())==&f);
        assert(!draft.quality("Effects"));
        draft.set(*draft.quality("Weather"),"0");
        // A subsequent snapshot can hide even the last field. Do not retain
        // its edits or consult an earlier index after rebinding.
        const std::vector<Field> empty;
        const auto none=indexFields(empty);
        draft.bind(&empty,&none);
        assert(!draft.size()&&!draft.quality("Weather"));
        draft.bind(&snap->fields);
        assert(draft.quality("Weather"));
        draft.bind(nullptr);
        assert(!draft.quality("Weather"));
    }
    {
        const auto path=root/"preview-external";
        std::filesystem::create_directories(path);
        const auto file=path/"northlight-quality.ini";
        writeImage(file,"[Quality]\nPreset=Quality\nWeather=1\n");
        std::atomic<bool> hidden{false};
        Service service(path,false,[&](Field& f){f.hidden=hidden.load();return !f.hidden;});
        auto idle=[&]{
            for(unsigned i=0;i<1500&&service.status().state==Status::State::Busy;++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            assert(service.status().state==Status::State::Idle);
        };
        assert(service.requestSnapshot());idle();
        const auto snap=service.snapshot();
        assert(snap&&snap->byId.count("Q\tQuality\tWeather"));
        assert(service.preview({{"Q\tQuality\tWeather","0"}}));idle();
        const auto first=service.after("");
        assert(first&&first->preview&&!first->runtime->quality.weather);
        hidden=true;
        writeImage(file,"[Quality]\nPreset=Quality\nWeather=1\nWorldFog=0\n");
        assert(service.preview({{"Q\tQuality\tWeather","0"}}));idle();
        const auto second=service.after(first->revision);
        assert(second&&second->preview&&second->runtime->quality.weather&&!second->runtime->quality.worldFog);
        assert(second->revision.rfind(snap->revision+"+preview",0)!=0);
    }
    for(const bool embedded:{false,true})for(const bool drawDistance:{false,true}){
        auto path=root/("ray-query-proxy-"+std::to_string(embedded)+std::to_string(drawDistance));
        std::filesystem::create_directories(path);
        writeImage(path/"northlight-quality.ini","[Quality]\nGIRayQuery=1\n");
        const auto service=acquire(path,false,embedded,drawDistance);
        assert(service->requestSnapshot());
        for(unsigned i=0;i<1500&&!service->snapshot();++i)std::this_thread::sleep_for(std::chrono::milliseconds(2));
        const auto snap=service->snapshot();
        assert(snap);
        const auto available=[&](const char* key){
            const auto found=std::find_if(snap->fields.begin(),snap->fields.end(),[&](const Field& f){return f.key==key;});
            assert(found!=snap->fields.end());
            return found->available;
        };
        assert(!available("GIRayQuery")&&available("GIFastBVH")&&available(NativeFarClipOverride)==drawDistance);
    }
    {
        auto path=root/"ray-query-layer";
        std::filesystem::create_directories(path);
        writeImage(path/"northlight-quality.ini","[Quality]\nPreset=Quality\n");
        Service service(path,true,[](Field& f){return f.key=="GIRayQuery";},WaterSettings::Embedded,true,true);
        const auto settle=[&]{
            for(unsigned i=0;i<1500&&service.status().state==Status::State::Busy;++i)std::this_thread::sleep_for(std::chrono::milliseconds(2));
            assert(service.status().state!=Status::State::Busy);
        };
        const auto rayQuery=[&]{
            const auto fields=service.snapshot()->fields;
            const auto found=std::find_if(fields.begin(),fields.end(),[](const Field& f){return f.key=="GIRayQuery";});
            assert(found!=fields.end()&&found->available&&found->kind=="check"&&found->apply==ApplyMode::Restart);
            return *found;
        };
        assert(service.requestSnapshot());settle();
        const auto before=rayQuery();
        assert(before.saved=="0"&&before.active=="0"&&!service.status().restartRequired);
        const auto startup=service.revision();
        assert(service.commit(service.snapshot()->revision,{{before.id(),"1"}}));settle();
        assert(service.status().state==Status::State::Saved&&service.status().restartRequired);
        const auto pending=rayQuery();
        assert(pending.saved=="1"&&pending.active=="0");
        const auto update=service.after(startup);
        assert(update&&update->config.quality.giRayQuery==1&&update->runtime->quality.giRayQuery==0);
        Service restarted(path,true,[](Field& f){return f.key=="GIRayQuery";},WaterSettings::Embedded,true,true);
        assert(restarted.requestSnapshot());
        for(unsigned i=0;i<1500&&(!restarted.snapshot()||restarted.status().state==Status::State::Busy);++i)std::this_thread::sleep_for(std::chrono::milliseconds(2));
        const auto fields=restarted.snapshot()->fields;
        const auto found=std::find_if(fields.begin(),fields.end(),[](const Field& f){return f.key=="GIRayQuery";});
        assert(found!=fields.end()&&found->saved=="1"&&found->active=="1"&&!restarted.status().restartRequired);
    }
    {
        auto path=root/"embedded-water";
        std::filesystem::create_directories(path);
        writeImage(path/"water.ini","[Water]\nWaveStrength=1.75\n");
        writeImage(path/"northlight-renderer.ini","[Renderer]\nBackend=dxvk\nHDRExposure=0\n");
        writeImage(path/"northlight-quality.ini","[Quality]\nModelNormalSampleGrid=1\n");
        assert(!Store(path).hasWaterSettings());
        writeImage(path/"water-host.ini","[WaterIntegration]\nEnable=0\n");
        NorthlightNativeClient::VulkanSettingsHost complete{};
        complete.wallRelief=complete.terrainRelief=complete.grassRelief=complete.modelRelief=true;
        complete.wallDisplacement=complete.terrainDisplacement=complete.grassDisplacement=complete.modelDisplacement=true;
        complete.spellFog=complete.canopy=complete.nativeModelLights=complete.nativeTerrainLights=true;
        complete.tideglassFineHighlights=true;
        complete.hdr10Supported=true;
        Service service(path,false,[&](Field& field){return availableVulkanSetting(field,complete);},WaterSettings::Embedded,true);
        assert(service.tideglassDaylight());
        const auto startup=service.revision();
        auto waitIdle=[&](const char* operation){
            for(unsigned i=0;i<1500&&service.status().state==Status::State::Busy;++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            const auto result=service.status();
            if(result.state==Status::State::Busy)std::cerr<<"Settings worker still busy after "<<operation<<" (last completed job "<<result.serial<<")\n";
            assert(result.state!=Status::State::Busy);
        };
        assert(service.requestSnapshot());
        waitIdle("snapshot");
        const auto snap=service.snapshot();
        assert(snap);
        const auto configDocs=documents(Store(path).read());
        const auto presets=NorthlightAppearancePresets::load(path);
        const auto runtime=configOf(configDocs,"",false,"",path,&presets);
        const auto proxyFields=schema(configDocs,configDocs,runtime,"","native,dxvk","",true,false,path,false,&presets);
        const auto regional=std::count_if(snap->fields.begin(),snap->fields.end(),[](const Field& f){
            if(f.section!="RegionalSlime")return false;
            assert(!f.available);
            return true;
        });
        const auto engineMode=[](const Field& f){return f.key=="EngineMode";};
        const auto proxyOnly=std::count_if(proxyFields.begin(),proxyFields.end(),engineMode);
        assert(std::none_of(snap->fields.begin(),snap->fields.end(),engineMode));
        assert(regional>0&&snap->fields.size()+proxyOnly==proxyFields.size()+4);
        std::set<std::string> ids;
        for(const auto& f:snap->fields)assert(ids.insert(f.id()).second);
        const auto grid=std::find_if(snap->fields.begin(),snap->fields.end(),[](const Field& f){return f.key=="ModelNormalSampleGrid";});
        assert(grid!=snap->fields.end()&&!grid->available&&grid->kind=="check"&&grid->saved=="1");
        assert(service.commit(snap->revision,{{grid->id(),"0"}}));
        waitIdle("unsupported proxy-only save");
        assert(service.status().state==Status::State::Error&&!service.after(startup));
        for(const auto& expected:proxyFields){
            if(engineMode(expected))continue;
            const auto found=std::find_if(snap->fields.begin(),snap->fields.end(),[&](const Field& f){
                return expected.key=="Backend"?f.key=="NativeGraphicsApi":f.id()==expected.id();
            });
            assert(found!=snap->fields.end()&&found->kind==expected.kind&&found->apply==expected.apply);
            const bool supported=expected.section!="RegionalSlime"&&expected.key!="ReflectionDistance"&&
                expected.key!="ReflectionSceneryDetails"&&expected.key!="ColdLampBounds"&&expected.key!="ModelNormalSampleGrid"&&expected.key!="GIRayQuery"&&expected.key!="QaSceneCapture"&&
                expected.key!="SkyClouds"&&expected.key!="WorldShadowResolution";
            if(found->available!=supported)std::cerr<<"Unexpected Vulkan setting availability for "<<expected.id()<<"\n";
            assert(found->available==supported);
        }
        auto fullTideglass=complete;
        fullTideglass.tideglassExtendedConfig=true;
        for(const auto& f:snap->fields){
            if(f.file!=WaterFile)continue;
            auto field=f;
            assert(availableVulkanSetting(field,fullTideglass)==(f.key!="ShortReflectionDistance"));
        }
        for(const char* api:{"vulkan","d3d9ex","d3d9","auto"}){
            const auto updated=applyChanges(configDocs,snap->fields,std::string("R\tRenderer\tNativeGraphicsApi\t")+api+"\n");
            assert(nativeGraphicsApi(updated[1].values())==api);
            assert(explicitValue(updated[1],"Renderer","Backend")=="dxvk");
        }
        const auto field=[&](const std::string& key)->const Field&{
            const auto found=std::find_if(snap->fields.begin(),snap->fields.end(),[&](const Field& f){return f.key==key;});
            assert(found!=snap->fields.end()&&found->available);
            return *found;
        };
        for(const auto* key:{"Puddles","PuddleFillSeconds","PuddleDrySeconds"}){
            const auto& puddles=field(key);
            assert(puddles.file==WaterFile&&puddles.apply==ApplyMode::OnSave&&puddles.kind=="slider");
        }
        auto limited=complete;
        limited.modelDisplacement=limited.spellFog=limited.canopy=limited.nativeTerrainLights=false;
        limited.tideglassFineHighlights=false;
        auto model=field("AutoBumpModels");
        model.active="3";
        assert(availableVulkanSetting(model,limited)&&model.high=="2"&&model.active=="2");
        for(const char* key:{"AutoModelDisplacementStrength","SpellFog","TreeCanopy","NativeTerrainLightLimit","FineHighlights"}){
            auto unsupported=field(key);
            assert(!availableVulkanSetting(unsupported,limited));
        }
        for(const char* key:{"GI","ActorShadows","HDRExposure","WaveStrength","Slime","Lava","NativeModelLightLimit","SurfaceBlur"}){
            auto supported=field(key);
            assert(availableVulkanSetting(supported,limited));
        }
        const auto& wave=field("WaveStrength");
        assert(wave.saved=="1.75"&&wave.apply==ApplyMode::OnSave);
        NorthlightSettingsDraft::Draft draft;
        draft.bind(&snap->fields);
        assert(draft.waterReflectionDistance()==&field("ShortReflectionDistance"));
        draft.bind(&proxyFields);
        assert(draft.waterReflectionDistance()&&draft.waterReflectionDistance()->key=="ReflectionDistance");
        const auto& enable=field("Enable");
        assert(enable.file==WaterHostFile&&enable.saved=="0"&&enable.active=="0"&&enable.apply==ApplyMode::Restart);
        const auto& worldDistance=field(NativeFarClipOverride);
        assert(worldDistance.saved=="0"&&worldDistance.active=="0"&&worldDistance.apply==ApplyMode::FrameBoundary);
        const std::vector<Change> edits={{enable.id(),"1"},{wave.id(),"2.25"},{field("NativeGraphicsApi").id(),"vulkan"},
            {worldDistance.id(),"7500"},
            {field("UnderwaterDaylight").id(),"0"},
            {field("WorldFog").id(),"0"},{field("HDRExposure").id(),"1.25"}};
        assert(service.preview(edits));
        waitIdle("preview");
        auto update=service.after(startup);
        assert(update&&update->preview&&!update->runtime->quality.worldFog);
        assert(update->runtime->tideglassDaylight);
        assert(update->runtime->drawDistanceYards==7500);
        assert(update->runtime->hdr[NorthlightHdrSettingsContract::Exposure]==1.25f);
        assert(explicitValue(Document(readImage(path/"water.ini").raw),"Water","WaveStrength")=="1.75");
        service.acknowledge(*update);
        assert(service.clearPreview());
        waitIdle("revert");
        auto reverted=service.after(update->revision);
        assert(reverted&&!reverted->preview&&reverted->runtime->quality.worldFog);
        assert(!reverted->runtime->drawDistanceYards);
        assert(reverted->runtime->hdr[NorthlightHdrSettingsContract::Exposure]==0.0f);
        service.acknowledge(*reverted);
        assert(service.commit(snap->revision,edits));
        waitIdle("save");
        assert(service.status().state==Status::State::Saved&&service.status().restartRequired);
        const auto committed=service.after(reverted->revision);
        assert(committed&&!committed->preview&&!committed->runtime->quality.worldFog);
        assert(!committed->runtime->tideglassDaylight);
        assert(committed->runtime->drawDistanceYards==7500);
        assert(committed->runtime->hdr[NorthlightHdrSettingsContract::Exposure]==1.25f);
        assert(explicitValue(Document(readImage(path/"water.ini").raw),"Water","WaveStrength")=="2.25");
        assert(explicitValue(Document(readImage(path/"water.ini").raw),"Water","UnderwaterDaylight")=="0");
        assert(explicitValue(Document(readImage(path/"water-host.ini").raw),"WaterIntegration","Enable")=="1");
        assert(explicitValue(Document(readImage(path/"northlight-quality.ini").raw),"Quality","ModelNormalSampleGrid")=="1");
        const auto afterSave=service.snapshot();
        const auto host=std::find_if(afterSave->fields.begin(),afterSave->fields.end(),[&](const Field& f){return f.id()==enable.id();});
        assert(host!=afterSave->fields.end()&&host->saved=="1"&&host->active=="0");
        const auto renderer=Document(readImage(path/"northlight-renderer.ini").raw).values();
        assert(explicitValue(renderer,"Renderer","Backend")=="dxvk");
        assert(nativeGraphicsApi(renderer)=="vulkan");
        assert(nativeFarClipOverride(renderer)==7500);
    }
    {
        auto docs=factoryDocuments();
        docs[WaterFile]=Document("[Water]\nShortReflectionDistance=1\n");
        const auto config=configOf(docs,"");
        auto fields=schema(docs,docs,config,"","native","",true,true);
        NorthlightNativeClient::VulkanSettingsHost host{};
        host.tideglassExtendedConfig=true;
        for(auto& f:fields)f.available=availableVulkanSetting(f,host);
        const auto distance=std::find_if(fields.begin(),fields.end(),[](const Field& f){return f.key=="ReflectionDistance";});
        const auto legacy=std::find_if(fields.begin(),fields.end(),[](const Field& f){return f.key=="ShortReflectionDistance";});
        const auto detail=std::find_if(fields.begin(),fields.end(),[](const Field& f){return f.key=="ReflectionSceneryDetails";});
        assert(distance!=fields.end()&&distance->available&&distance->saved=="1"&&distance->overrideValue=="1");
        assert(legacy!=fields.end()&&!legacy->available);
        assert(detail!=fields.end()&&detail->available&&detail->saved=="0");
        NorthlightSettingsDraft::Draft draft;
        draft.bind(&fields);
        assert(draft.waterReflectionDistance()==&*distance);
        const auto updated=applyChanges(docs,fields,"W\tWater\tReflectionDistance\t2\nW\tWater\tReflectionSceneryDetails\t1\n");
        assert(explicitValue(updated[WaterFile],"Water","ReflectionDistance")=="2");
        assert(explicitValue(updated[WaterFile],"Water","ShortReflectionDistance")=="~");
        assert(explicitValue(updated[WaterFile],"Water","ReflectionSceneryDetails")=="1");
    }
    {
        assert(liquidAreaKey("Azeroth:1497/990001@inside")=="990001");
        auto docs=factoryDocuments();
        docs[2]=Document("[default]\n[Azeroth:1497]\n[Azeroth:1497/990001]\n");
        docs[WaterFile]=Document("[Water]\nRegionalSlimeStrength=0.8\n[RegionalSlime]\n"
                                "default=0.2\n1497=0.6\n009999=0.4\n");
        auto fields=schema(docs,docs,configOf(docs,""),"","native","",true,true);
        NorthlightNativeClient::VulkanSettingsHost host{};
        const auto regional=std::find_if(fields.begin(),fields.end(),[](const Field& f){return f.section=="RegionalSlime";});
        assert(regional!=fields.end()&&!availableVulkanSetting(*regional,host));
        host.tideglassExtendedConfig=true;
        for(auto& f:fields)f.available=availableVulkanSetting(f,host);
        NorthlightSettingsDraft::Draft draft;
        draft.bind(&fields);
        const auto region=[&](const char* key)->const Field&{
            const auto* f=draft.field(WaterFile,"RegionalSlime",key);
            assert(f&&f->available);
            return *f;
        };
        const auto& child=region("990001");
        const auto& parent=region("1497");
        const auto& general=region("default");
        const auto& custom=region("009999");
        assert(child.saved=="0.6"&&draft.effective(child)=="0.6");
        assert(draft.effective(region("1519"))=="0.2");
        draft.pin(child,draft.effective(child));
        assert(draft.overrides(child)&&draft.edited(child));
        draft.set(parent,"0.3");
        assert(draft.effective(child)=="0.6");
        draft.inherit(child);
        assert(draft.effective(child)=="0.3");
        draft.inherit(parent);
        assert(draft.effective(child)=="0.2");
        draft.inherit(general);
        assert(draft.effective(child)=="0.8");
        const auto updated=applyChanges(docs,fields,custom.id()+"\t0.5\n");
        assert(explicitValue(updated[WaterFile],"RegionalSlime","009999")=="0.5");
        assert(explicitValue(updated[WaterFile],"RegionalSlime","9999")=="~");
        fails([&]{applyChanges(docs,fields,child.id()+"\t1.25\n");});
    }
    // Four more Tideglass keys, listed only for a host that asks for them.
    {
        const auto docs=factoryDocuments();
        const auto config=configOf(docs,"");
        const auto water=[&](const Documents& saved,bool extended,bool embedded=true){
            return schema(saved,docs,config,"","native","",true,embedded,{},embedded,nullptr,extended);
        };
        const auto find=[](const std::vector<Field>& fields,const std::string& key)->const Field*{
            const auto found=std::find_if(fields.begin(),fields.end(),[&](const Field& f){return f.file==WaterFile&&f.section=="Water"&&f.key==key;});
            return found==fields.end()?nullptr:&*found;
        };
        struct Extra{const char *key,*kind,*low,*high,*step,*inherited,*factory,*options;};
        const Extra extras[]={
            {"ScreenReflections","check","0","1","1","1","1",""},
            {"ReflectionProducer","enum","0","3","1","0","3","0,2,3"},
            {"RainRingStrength","slider","0","10","0.05","1","1",""},
            {"RegionalSlimeStrength","slider","0","1","0.01","1","1",""},
        };
        const auto fields=water(docs,true);
        for(const bool embedded:{false,true}){
            const auto plain=water(docs,false,embedded);
            assert(water(docs,true,embedded).size()==plain.size()+2);
            assert(!find(plain,"ScreenReflections")&&!find(plain,"ReflectionProducer"));
            for(auto key:{"RainRingStrength","RegionalSlimeStrength","ShoreWaves","SlimeShoreWaves"})
                assert(find(plain,key)&&find(plain,key)->available);
        }
        auto blank=docs;
        blank[WaterFile]=Document("[Water]\n");
        const auto unset=water(blank,true);
        for(const auto& extra:extras){
            const auto* f=find(fields,extra.key);
            assert(f&&f->kind==extra.kind&&f->low==extra.low&&f->high==extra.high&&f->step==extra.step);
            assert(f->inherited==extra.inherited&&f->factory==extra.factory&&f->saved==extra.factory&&f->options==extra.options);
            assert(f->apply==ApplyMode::OnSave);
            const auto* absent=find(unset,extra.key);
            assert(absent&&absent->origin=="inherited"&&absent->saved==extra.inherited&&absent->factory==extra.factory);
        }

        const std::string prefix="W\tWater\t";
        for(const char* bad:{"ScreenReflections\t2","ScreenReflections\ton","ReflectionProducer\t1","ReflectionProducer\t4","ReflectionProducer\tsky",
                             "RainRingStrength\t10.05","RainRingStrength\t-0.05","RainRingStrength\tnan","RegionalSlimeStrength\t1.01","RegionalSlimeStrength\t-0.01"})
            fails([&]{applyChanges(docs,fields,prefix+bad+"\n");});
        const auto edited=applyChanges(docs,fields,prefix+"ScreenReflections\t0\n"+prefix+"ReflectionProducer\t2\n"+
                                       prefix+"RainRingStrength\t10\n"+prefix+"RegionalSlimeStrength\t0.25\n");
        const auto after=water(edited,true);
        assert(find(after,"ScreenReflections")->saved=="0"&&find(after,"ReflectionProducer")->saved=="2");
        assert(find(after,"RainRingStrength")->saved=="10"&&find(after,"RegionalSlimeStrength")->saved=="0.25");
        std::string inherit,factory;
        for(const auto& extra:extras){inherit+=prefix+extra.key+"\t~\n";factory+=prefix+extra.key+"\t@factory\n";}
        const auto inherited=applyChanges(edited,after,inherit),reset=applyChanges(edited,after,factory);
        for(const auto& extra:extras){
            assert(explicitValue(inherited[WaterFile],"Water",extra.key)=="~");
            assert(explicitValue(reset[WaterFile],"Water",extra.key)==explicitValue(docs[WaterFile],"Water",extra.key));
        }
        assert(explicitValue(reset[WaterFile],"Water","ReflectionProducer")=="3");

        auto wide=docs;
        wide[WaterFile]=Document("[Water]\nRainRingStrength=25\nRegionalSlimeStrength=-1\n");
        const auto clamped=water(wide,true);
        assert(find(clamped,"RainRingStrength")->saved=="10"&&find(clamped,"RegionalSlimeStrength")->saved=="0");
        assert(explicitValue(wide[WaterFile],"Water","RainRingStrength")=="25");
    }
    // Scenery and the screen reflection switch are separate rows on the Vulkan layer.
    {
        const std::string prefix="W\tWater\t";
        const auto parse=[](const std::string& text){auto docs=factoryDocuments();docs[WaterFile]=Document("[Water]\n"+text);return docs;};
        const auto fieldsOf=[](const Documents& docs,bool extended=true){
            return schema(docs,docs,configOf(docs,""),"","native","",true,true,{},true,nullptr,extended);
        };
        const auto field=[](const std::vector<Field>& fields,const char* key)->const Field&{
            const auto found=std::find_if(fields.begin(),fields.end(),[&](const Field& f){return f.file==WaterFile&&f.section=="Water"&&f.key==key;});
            assert(found!=fields.end());
            return *found;
        };
        const auto edit=[&](const Documents& docs,std::initializer_list<const char*> changes){
            std::string text;for(const auto* change:changes)text+=prefix+change+"\n";
            return applyChanges(docs,fieldsOf(docs),text);
        };
        const auto stored=[](const Documents& docs,const char* key){return explicitValue(docs[WaterFile],"Water",key);};

        const auto split=parse("ReflectionProducer=3\nReflectionScenery=1\nScreenReflections=0\n");
        const auto shown=fieldsOf(split);
        assert(field(shown,"ReflectionScenery").saved=="1"&&field(shown,"ScreenReflections").saved=="0");
        assert(field(fieldsOf(split,false),"ReflectionScenery").saved=="0");
        const auto unrelated=edit(split,{"WaveStrength\t2"});
        assert(stored(unrelated,"ReflectionScenery")=="1"&&stored(unrelated,"ScreenReflections")=="0");

        const auto off=parse("ReflectionScenery=0\nScreenReflections=0\n");
        assert(stored(edit(off,{"ReflectionScenery\t1"}),"ScreenReflections")=="~");
        for(const auto& both:{edit(off,{"ReflectionScenery\t1","ScreenReflections\t0"}),edit(off,{"ScreenReflections\t0","ReflectionScenery\t1"})})
            assert(stored(both,"ReflectionScenery")=="1"&&stored(both,"ScreenReflections")=="0");
        const auto on=parse("ReflectionScenery=0\nScreenReflections=1\n");
        const auto sequence=edit(edit(on,{"ReflectionScenery\t1"}),{"ScreenReflections\t0"});
        assert(stored(sequence,"ReflectionScenery")=="1"&&stored(sequence,"ScreenReflections")=="0");

        // Without a scenery key the reference follows the reflection source.
        for(const auto& [text,scenery]:{std::pair<const char*,const char*>{"ReflectionProducer=3\n","1"},{"ReflectionProducer=2\n","0"},{"","0"},
                                       {"ReflectionProducer=3\nScreenReflections=0\n","1"}}){
            const auto fields=fieldsOf(parse(text));
            assert(field(fields,"ReflectionScenery").saved==scenery&&field(fields,"ReflectionScenery").origin=="inherited");
        }

        // ReflectionDistance outranks the old Short switch in a file. Within saves the latest edit counts.
        const auto conflict=parse("ReflectionDistance=2\nShortReflectionDistance=1\n");
        assert(field(fieldsOf(conflict),"ReflectionDistance").saved=="2");
        assert(stored(edit(conflict,{"WaveStrength\t2"}),"ShortReflectionDistance")=="1");
        const auto shortOn=edit(conflict,{"ShortReflectionDistance\t1"}),shortOff=edit(shortOn,{"ShortReflectionDistance\t0"});
        assert(stored(shortOn,"ReflectionDistance")=="1"&&stored(shortOn,"ShortReflectionDistance")=="1");
        assert(stored(shortOff,"ReflectionDistance")=="0"&&stored(shortOff,"ShortReflectionDistance")=="0");
        const auto longest=edit(shortOn,{"ReflectionDistance\t2"});
        assert(stored(longest,"ReflectionDistance")=="2"&&stored(longest,"ShortReflectionDistance")=="~");
        for(const auto& both:{edit(conflict,{"ReflectionDistance\t0","ShortReflectionDistance\t1"}),edit(conflict,{"ShortReflectionDistance\t1","ReflectionDistance\t0"})})
            assert(stored(both,"ReflectionDistance")=="0"&&stored(both,"ShortReflectionDistance")=="~");
        const auto cleared=edit(conflict,{"ShortReflectionDistance\t~"});
        assert(stored(cleared,"ReflectionDistance")=="2"&&stored(cleared,"ShortReflectionDistance")=="~");
        // A host that only reads the old switch keeps the file free of the new key.
        {
            const auto old=parse("ShortReflectionDistance=0\n");
            auto fields=fieldsOf(old,false);
            for(auto& f:fields)if(f.key=="ReflectionDistance")f.available=false;
            const auto updated=applyChanges(old,fields,prefix+"ShortReflectionDistance\t1\n");
            assert(stored(updated,"ShortReflectionDistance")=="1"&&stored(updated,"ReflectionDistance")=="~");
        }
        for(const auto& tier:NorthlightSettingsDraft::WaterTiers){
            const auto docs=parse("ReflectionProducer=3\nReflectionDistance=2\nShortReflectionDistance=1\nReflectionResolution=75\nReflectionScenery=1\n");
            const auto fields=fieldsOf(docs);
            NorthlightSettingsDraft::Draft draft;
            draft.bind(&fields);
            draft.waterTier(tier.name,[&](const Field& f,const char* value){draft.set(f,value);});
            assert(!draft.edited(field(fields,"ShortReflectionDistance")));
            for(auto key:{"ShoreWaves","SlimeShoreWaves","Caustics","Ripples","RainRingStrength","UnderwaterDaylight","AntiAliasing"}){
                const auto& option=field(fields,key);
                assert(option.available&&draft.effective(option)==tier.surfaceEffects);
            }
            std::string changes;
            for(const auto& change:draft.changes())changes+=change.first+"\t"+change.second+"\n";
            const auto saved=applyChanges(docs,fields,changes);
            assert(stored(saved,"ReflectionDistance")==tier.distance&&stored(saved,"ReflectionScenery")==tier.scenery);
            assert(tier.distance==std::string("2")||stored(saved,"ShortReflectionDistance")=="~");
        }

        const auto path=root/"split-reflections";
        std::filesystem::create_directories(path);
        writeImage(path/"northlight-quality.ini","[Quality]\nPreset=Quality\n");
        writeImage(path/"water.ini","[Water]\nReflectionProducer=3\nReflectionScenery=1\nScreenReflections=1\n");
        for(const bool reopened:{false,true}){
            Service service(path,true,{},WaterSettings::Embedded,true,true);
            const auto finish=[&]{
                for(unsigned i=0;i<1500&&service.status().state==Status::State::Busy;++i)std::this_thread::sleep_for(std::chrono::milliseconds(2));
                return service.status().state;
            };
            assert(service.requestSnapshot());
            assert(finish()==Status::State::Idle);
            if(!reopened){
                assert(service.commit(service.snapshot()->revision,{{prefix+"ScreenReflections","0"}}));
                assert(finish()==Status::State::Saved);
            }
            const auto snap=service.snapshot();
            assert(field(snap->fields,"ReflectionScenery").saved=="1"&&field(snap->fields,"ScreenReflections").saved=="0");
            const Document file(readImage(path/"water.ini").raw);
            assert(explicitValue(file,"Water","ReflectionScenery")=="1"&&explicitValue(file,"Water","ScreenReflections")=="0");
        }
    }
    // A hand-written ReflectionProducer=1 outlives saves of other settings.
    {
        const auto path=root/"extended-water";
        std::filesystem::create_directories(path);
        writeImage(path/"northlight-quality.ini","[Quality]\nPreset=Quality\n");
        writeImage(path/"water.ini","[Water]\nReflectionProducer=1\nWaveStrength=1.5\n");
        const std::string producer="W\tWater\tReflectionProducer",wave="W\tWater\tWaveStrength";
        const auto saved=[&](const char* key){return explicitValue(Document(readImage(path/"water.ini").raw),"Water",key);};
        for(const bool reopened:{false,true}){
            Service service(path,true,{},WaterSettings::Embedded,true,true);
            const auto finish=[&]{
                for(unsigned i=0;i<1500&&service.status().state==Status::State::Busy;++i)std::this_thread::sleep_for(std::chrono::milliseconds(2));
                return service.status().state;
            };
            assert(service.requestSnapshot());
            assert(finish()==Status::State::Idle);
            auto snap=service.snapshot();
            const auto shown=[&]{
                const auto found=std::find_if(snap->fields.begin(),snap->fields.end(),[&](const Field& f){return f.id()==producer;});
                assert(found!=snap->fields.end());
                return found->saved;
            };
            assert(shown()=="1");
            assert(service.commit(snap->revision,{{producer,"1"}}));
            assert(finish()==Status::State::Error&&saved("ReflectionProducer")=="1");
            const std::string next=reopened?"2.5":"2";
            assert(service.commit(snap->revision,{{wave,next}}));
            assert(finish()==Status::State::Saved);
            snap=service.snapshot();
            assert(shown()=="1"&&saved("ReflectionProducer")=="1"&&saved("WaveStrength")==next);
            if(!reopened)continue;
            assert(service.commit(snap->revision,{{producer,"2"}}));
            assert(finish()==Status::State::Saved&&saved("ReflectionProducer")=="2");
        }
        Service plain(path,true,{},WaterSettings::Embedded,true);
        assert(plain.requestSnapshot());
        for(unsigned i=0;i<1500&&!plain.snapshot();++i)std::this_thread::sleep_for(std::chrono::milliseconds(2));
        const auto snap=plain.snapshot();
        assert(snap&&std::none_of(snap->fields.begin(),snap->fields.end(),[&](const Field& f){return f.id()==producer;}));
    }
    // HDR mode and grading both participate in live preview and Revert.
    {unsigned hdrFields=0;for(const auto& f:fields)if(f.file==1&&f.section=="Renderer"&&(f.key=="ExperimentalHDR"||f.key.rfind("HDR",0)==0)){++hdrFields;assert(f.available&&f.apply==ApplyMode::FrameBoundary);auto edited=applyChanges(docs,fields,f.id()+"\t"+f.factory+"\n");assert(configOf(edited,"").hdr.size()==NorthlightHdrSettingsContract::Count);}assert(hdrFields==NorthlightHdrSettingsContract::Count);
     auto unavailable=fields;for(auto& f:unavailable)if(f.key=="HDRMaxNits")f.available=false;fails([&]{applyChanges(docs,unavailable,"R\tRenderer\tHDRMaxNits\t600\n");});
     Document hdrDoc("[Renderer]\nHDRContrast=1.35\nHDRExposure=-1.25\nHDRPaperWhite=240\n");auto g=configOf({Document(""),hdrDoc,Document(""),Document("")},"");assert(g.hdr[4]==1.35f&&g.hdr[5]==-1.25f&&g.hdr[1]==240);}
    // Wide bloom is opt-in, persisted globally while HDR is off, and live.
    {using namespace NorthlightHdrSettingsContract;
     assert(configOf(Documents{},"").hdr[WideBloom]==0);
     auto path=root/"wide-bloom";std::filesystem::create_directories(path);Store wide(path);auto before=wide.read();auto documentsBefore=documents(before);
     auto config=configOf(documentsBefore,"");auto available=schema(documentsBefore,documentsBefore,config,"");
     bool checkbox=false;for(const auto& f:available)if(f.key=="HDRWideBloom"){checkbox=true;assert(f.kind=="check"&&f.factory=="0"&&f.apply==ApplyMode::FrameBoundary);}assert(checkbox);
     auto changed=applyChanges(documentsBefore,available,"R\tRenderer\tHDRWideBloom\t1\nR\tRenderer\tExperimentalHDR\t0\n");
     auto after=before;after[1]={true,changed[1].bytes()};wide.commit(before,after);auto reloaded=configOf(documents(wide.read()),"");
     assert(reloaded.hdr[WideBloom]==1&&reloaded.hdr[Enabled]==0);
     assert(configOf(documents(wide.read()),"",false,"another-display").hdr[WideBloom]==1);
    }
    // Lock waits: a holder that lets go within the wait is tolerated, one that does not is not.
    {std::thread holder([&]{TransactionLock lease(root);std::this_thread::sleep_for(std::chrono::milliseconds(150));});std::this_thread::sleep_for(std::chrono::milliseconds(30));
     TransactionLock waited(root,2000);holder.join();}
    // Read-only INI (POSIX chmod): the commit names the file, leaves no transaction files and does not poison later saves.
    {auto ro=root/FileNames[0];auto now=store.read();auto edit=now;edit[0]={true,"[Quality]\nWeather=1\n"};
     chmod(ro.c_str(),0444);bool writable=access(ro.c_str(),W_OK)==0; // running as root ignores the mode
     if(!writable){try{store.commit(now,edit);assert(false);}catch(const std::runtime_error& e){assert(std::string(e.what()).find("northlight-quality.ini is read-only")!=std::string::npos);}
      assert(store.read()==now);for(auto s:{".northlight.tmp",".northlight.bak"})assert(!std::filesystem::exists(root/(std::string(FileNames[0])+s)));assert(!std::filesystem::exists(root/"northlight-settings.journal"));}
     chmod(ro.c_str(),0644);store.commit(now,edit);store.commit(edit,now);assert(store.read()==now);}
    // Journal recovery. Build a "prepared" journal by hand, as a crash would leave it.
    {auto ini=root/FileNames[0];auto base=store.read();const auto oldRaw=base[0].raw;const std::string newRaw="[Quality]\nWeather=1\n";
     auto journal=[&](const std::string& state){writeImage(root/"northlight-settings.journal",state+"\n0 1 "+hash(oldRaw)+" "+hash(newRaw)+"\n");};
     auto leftovers=[&]{writeImage(root/(std::string(FileNames[0])+".northlight.tmp"),newRaw);writeImage(root/(std::string(FileNames[0])+".northlight.bak"),oldRaw);};
     auto clean=[&]{for(auto s:{".northlight.tmp",".northlight.bak"})assert(!std::filesystem::exists(root/(std::string(FileNames[0])+s)));assert(!std::filesystem::exists(root/"northlight-settings.journal"));};
     // 1. crash before any replace: the file is still at its old hash, so nothing is restored and everything is cleaned (this used to throw forever).
     journal("prepared");leftovers();assert(Store::recoverAtStartup(root).empty());clean();assert(store.read()==base);
     // ...also when the old file is read-only
     journal("prepared");leftovers();chmod(ini.c_str(),0444);assert(Store::recoverAtStartup(root).empty());chmod(ini.c_str(),0644);clean();assert(store.read()==base);
     // 2. crash after the replace: rolled back from the backup, on the next locked read.
     journal("prepared");leftovers();writeImage(ini,newRaw);assert(store.read()==base);clean();
     // 3. an external edit is never overwritten; the error names the file and keeps the evidence, and the store reports it instead of throwing at construction.
     journal("prepared");leftovers();writeImage(ini,"[Quality]\nWeather=0\n; mine\n");auto mine=readImage(ini);
     auto error=Store::recoverAtStartup(root);assert(error.find("external edit of northlight-quality.ini")!=std::string::npos);Store lazy(root,50);bool threw=false;try{lazy.read();}catch(const std::runtime_error&){threw=true;}assert(threw&&readImage(ini)==mine);
     assert(std::filesystem::exists(root/(std::string(FileNames[0])+".northlight.bak")));
     writeImage(ini,oldRaw);assert(lazy.read()==base);clean(); // once the user restores the file, the same store recovers by itself
     // 4. a committed journal is just cleaned; stale files without a journal do not block a later commit.
     journal("committed");leftovers();assert(Store::recoverAtStartup(root).empty());clean();
     leftovers();auto edit=base;edit[0]={true,newRaw};store.commit(base,edit);store.commit(edit,base);clean();assert(store.read()==base);}
    // Service: snapshot, preview coalescing, clearPreview, commit, recovery of status.
    {Service service(root);auto waitFor=[&](auto pred){for(unsigned i=0;i<1500;++i){if(pred())return true;std::this_thread::sleep_for(std::chrono::milliseconds(2));}return false;};
     auto idle=[&]{return service.status().state!=Status::State::Busy;};
     assert(!service.snapshot());assert(waitFor([&]{return service.requestSnapshot();}));assert(waitFor([&]{return service.snapshot()&&idle();}));
     auto snap=service.snapshot();const auto diskBefore=store.read();assert(snap->revision==Store::revision(diskBefore)&&snap->activeRevision==snap->revision);
     unsigned q=0,r=0;for(const auto& f:snap->fields){q+=f.file==0;r+=f.apply==ApplyMode::Restart;}assert(q==std::size(NorthlightQuality::Keys)+1&&r>0);
     assert(!service.status().restartRequired);
     auto find=[&](const std::shared_ptr<const Snapshot>& s,const char* key){for(const auto& f:s->fields)if(f.key==key)return f;assert(false);return Field{};};
     assert(find(snap,"Weather").apply==ApplyMode::FrameBoundary&&find(snap,"CommandStream").apply==ApplyMode::Restart&&find(snap,"EquipmentLights").apply==ApplyMode::FrameBoundary&&find(snap,"AOMethod").apply==ApplyMode::FrameBoundary);
     assert(find(snap,"QaSceneCapture").apply==ApplyMode::Restart&&find(snap,"QaSceneCapture").saved=="0");
     // preview: no file writes; "R" and unknown ids are ignored; the latest draft wins
     const auto distance=find(snap,NativeFarClipOverride);
     assert(distance.kind=="slider"&&distance.apply==ApplyMode::FrameBoundary&&distance.saved=="0"&&distance.active=="0"&&distance.available);
     assert(!service.drawDistanceYards());
     const auto serial0=service.status().serial;
     std::vector<Change> d1={{"Q\tQuality\tWeather","1"},{"Q\tQuality\tCommandStream","0"},{"Q\tQuality\tNoSuchKey","1"}},d2={{"Q\tQuality\tWeather","0"}};
     assert(service.preview(d1));assert(service.preview(d2));
     assert(waitFor([&]{auto u=service.after("");return idle()&&service.status().serial>serial0&&u&&u->preview;}));
     auto u=service.after("");assert(u->preview&&u->config.quality.weather==0&&u->runtime->quality.commandStream==qualityOf(documents(diskBefore)[0],"").commandStream);
     assert(store.read()==diskBefore);assert(u->revision.rfind(snap->revision+"+preview",0)==0);
     assert(service.preview({{"Q\tQuality\tWeather","1"},{"Q\tQuality\tCommandStream","0"},{distance.id(),"4250"}}));
     assert(waitFor([&]{auto v=service.after(u->revision);return idle()&&v&&v->preview&&v->config.quality.weather==1;}));
     auto v=service.after(u->revision);assert(v->config.quality.commandStream==qualityOf(documents(diskBefore)[0],"").commandStream); // "R" key not previewed
     assert(v->runtime->drawDistanceYards==4250&&store.read()==diskBefore);
     service.acknowledge(*v);assert(service.drawDistanceYards()==4250&&!service.after(v->revision));assert(service.revision()==snap->revision);
     // an invalid draft is an error, not a crash, and does not replace the active preview
     const auto serial1=service.status().serial;assert(service.preview({{"Q\tQuality\tWeather","9"}}));
     assert(waitFor([&]{return idle()&&service.status().serial>serial1;}));assert(service.status().state==Status::State::Error&&!service.status().message.empty()&&!service.after(v->revision));
     // clearPreview returns the renderer to the saved configuration under the real revision
     assert(service.clearPreview());assert(waitFor([&]{auto c=service.after(v->revision);return idle()&&c&&!c->preview;}));
     auto cleared=service.after(v->revision);assert(cleared->revision==snap->revision&&cleared->config.quality.weather==qualityOf(documents(diskBefore)[0],"").weather);service.acknowledge(*cleared);
     assert(!service.drawDistanceYards());
     const auto serial2=service.status().serial;assert(service.clearPreview());assert(waitFor([&]{return service.status().serial>serial2;}));assert(!service.after(cleared->revision)); // nothing previewed: no update
     // commit: transactional, then the live part reaches the renderer
     const int savedWeather=qualityOf(documents(diskBefore)[0],"").weather;const std::string flipped=savedWeather?"0":"1";
     assert(service.commit(snap->revision,{{"Q\tQuality\tWeather",flipped},{"Q\tQuality\tCommandStream","0"},{distance.id(),"4250"}}));
     assert(waitFor([&]{return idle();}));
     if(service.status().state!=Status::State::Saved)std::cerr<<service.status().message<<std::endl;
     assert(service.status().state==Status::State::Saved);
     auto saved=service.after(cleared->revision);auto disk=store.read();assert(saved&&!saved->preview&&saved->revision==Store::revision(disk)&&saved->revision!=snap->revision);
     assert(saved->config.quality.weather==(flipped=="1")&&saved->config.quality.commandStream==0&&saved->runtime->quality.weather==(flipped=="1"));
     assert(saved->runtime->drawDistanceYards==4250&&configOf(documents(disk),"").drawDistanceYards==4250);
     assert(saved->runtime->quality.commandStream==qualityOf(documents(diskBefore)[0],"").commandStream);
     assert(service.status().restartRequired&&service.status().message.find("restart")!=std::string::npos);
     auto after=service.snapshot();assert(after->revision==saved->revision&&find(after,"Weather").saved==flipped&&find(after,"CommandStream").saved=="0"&&find(after,"CommandStream").active!="0");
     service.acknowledge(*saved);assert(service.revision()==saved->revision);
     // HDR preview changes the running grading while preserving every saved byte.
     {bool listed=false;for(const auto& f:service.snapshot()->fields)if(f.key=="HDRMaxNits"){listed=true;assert(f.available);}assert(listed);
      const auto before=store.read();const auto serial=service.status().serial;assert(service.preview({{"R\tRenderer\tHDRMaxNits","600"},{"R\tRenderer\tExperimentalHDR","1"},{"R\tRenderer\tHDRWideBloom","1"},{"R\tRenderer\tHDRColorSpace","1"}}));
      assert(waitFor([&]{return idle()&&service.status().serial>serial;}));auto p=service.after(saved->revision);assert(p&&p->preview&&p->runtime->hdr[3]==600&&p->runtime->hdr[0]==1&&p->runtime->hdr[NorthlightHdrSettingsContract::WideBloom]==1&&store.read()==before);
      assert(p->runtime->hdr[NorthlightHdrSettingsContract::ColorSpace]==1);
      service.acknowledge(*p);assert(service.clearPreview());assert(waitFor([&]{auto v=service.after(p->revision);return idle()&&v&&!v->preview;}));auto restored=service.after(p->revision);assert(restored->runtime->hdr==saved->runtime->hdr&&store.read()==before);service.acknowledge(*restored);
      const auto bad=service.status().serial;assert(service.commit(saved->revision,{{"R\tRenderer\tHDRMaxNits","99999999"}}));assert(waitFor([&]{return idle()&&service.status().serial>bad;}));assert(service.status().state==Status::State::Error&&store.read()==before);
      service.setHdrStatus(true,0,"active scRGB");const auto status=service.hdrStatus();assert(status.active&&status.code==0&&status.reason=="active scRGB");}
     // stale base and bad values fail without touching the files
     const auto committed=store.read();const auto serial3=service.status().serial;
     assert(service.commit(snap->revision,{{"Q\tQuality\tWeather",savedWeather?"1":"0"}}));assert(waitFor([&]{return idle()&&service.status().serial>serial3;}));
     assert(service.status().state==Status::State::Error&&store.read()==committed);
     const auto serial4=service.status().serial;assert(service.commit(saved->revision,{{"Q\tQuality\tWeather","2"}}));assert(waitFor([&]{return idle()&&service.status().serial>serial4;}));assert(service.status().state==Status::State::Error&&store.read()==committed);
     // a read-only INI surfaces as the cause, then saving works again
     const auto ro=root/FileNames[0];chmod(ro.c_str(),0444);
     if(access(ro.c_str(),W_OK)!=0){const auto serial5=service.status().serial;assert(service.commit(saved->revision,{{"Q\tQuality\tWeather",savedWeather?"1":"0"}}));assert(waitFor([&]{return idle()&&service.status().serial>serial5;}));
      assert(service.status().message.find("northlight-quality.ini is read-only")!=std::string::npos&&store.read()==committed);}
     chmod(ro.c_str(),0644);const auto serial6=service.status().serial;assert(service.commit(saved->revision,{{"Q\tQuality\tWeather",savedWeather?"1":"0"}}));assert(waitFor([&]{return idle()&&service.status().serial>serial6;}));assert(service.status().state==Status::State::Saved);
     // an external edit between snapshot and save is refused
     auto stale=service.snapshot()->revision;auto image=readImage(ro);image.raw+="\n; edited elsewhere\n";writeImage(ro,image.raw);
     const auto serial7=service.status().serial;assert(service.commit(stale,{{"Q\tQuality\tWeather","1"}}));assert(waitFor([&]{return idle()&&service.status().serial>serial7;}));assert(service.status().state==Status::State::Error);}
    // Unresolvable recovery (external edit after a crash): the menu still gets a read-only snapshot and an actionable error; saving is blocked until resolved.
    {auto ini=root/FileNames[0];auto base=store.read();const std::string newRaw="[Quality]\nWeather=1\n";
     writeImage(root/"northlight-settings.journal","prepared\n0 1 "+hash(base[0].raw)+" "+hash(newRaw)+"\n");
     writeImage(root/(std::string(FileNames[0])+".northlight.bak"),base[0].raw);writeImage(ini,"[Quality]\nWeather=0\n; edited by hand\n");
     Service svc(root);auto waitFor=[&](auto pred){for(unsigned i=0;i<1500;++i){if(pred())return true;std::this_thread::sleep_for(std::chrono::milliseconds(2));}return false;};
     assert(waitFor([&]{return svc.requestSnapshot();}));assert(waitFor([&]{return svc.snapshot()&&svc.status().state!=Status::State::Busy;}));
     auto st=svc.status();assert(st.state==Status::State::Error&&st.message.find("northlight-settings.journal")!=std::string::npos&&st.message.find(".northlight.bak")!=std::string::npos&&st.message.find("external edit")!=std::string::npos);
     assert(svc.snapshot()->revision==Store::revision(Store(root).readUnlocked()));
     assert(svc.commit(svc.snapshot()->revision,{{"Q\tQuality\tWeather","1"}}));assert(waitFor([&]{return svc.status().state!=Status::State::Busy;}));
     assert(svc.status().state==Status::State::Error&&readImage(ini).raw.find("edited by hand")!=std::string::npos);
     // after the user resolves it (restore the INI, drop the leftovers) the menu recovers by itself
     writeImage(ini,base[0].raw);std::filesystem::remove(root/"northlight-settings.journal");std::filesystem::remove(root/(std::string(FileNames[0])+".northlight.bak"));
     assert(waitFor([&]{return svc.requestSnapshot();}));assert(waitFor([&]{return svc.status().state!=Status::State::Busy;}));assert(svc.status().state==Status::State::Idle);}
    // Enum values are normalized to the canonical option spelling in the snapshot; the INI text is untouched.
    {Document q("[Quality]\nPreset=performance\nAOMethod=gtao\nNoSuchKey=1\n"),r("[Renderer]\nBackend=DXVK\n");Documents d={q,r,Document(""),Document("")};
     auto f=schema(d,d,configOf(d,""),"","native,dxvk,legacy");unsigned seen=0;
     for(const auto& x:f){auto is=[&](const char* key,const char* value){return x.key==key&&x.overrideValue==value;};
      if(x.key=="Preset"){assert(is("Preset","Performance")&&x.saved=="Performance");++seen;}
      if(x.key=="AOMethod"){assert(is("AOMethod","GTAO")&&x.saved=="GTAO"&&x.options=="SSAO,HDAO,HBAOPlus,GTAO,ASSAO,VBAO");++seen;}
      if(x.key=="Backend"){assert(is("Backend","dxvk")&&x.saved=="dxvk");++seen;}}
     assert(seen==3);assert(d[0].text().find("Preset=performance")!=std::string::npos);
     Documents bad={Document("[Quality]\nPreset=Turbo\n"),Document("[Renderer]\nBackend=nope\n"),Document(""),Document("")};
     for(const auto& x:schema(bad,bad,configOf(bad,""),"","native,dxvk,legacy"))if(x.key=="Preset")assert(x.overrideValue=="Turbo");else if(x.key=="Backend")assert(x.overrideValue=="nope");}
    // A display profile changes only its calibration; stale or hidden profile edits cannot be committed to another display.
    {Documents profiles=factoryDocuments();std::string p="350",q="700",manual="Manual",ev=".5";
     profiles[1].set("HDR.first","HDRPaperWhite",&p);profiles[1].set("HDR.second","HDRMaxNits",&q);profiles[1].set("HDR.second","HDRPeakMode",&manual);profiles[1].set("Renderer","HDRExposure",&ev);
     const auto first=configOf(profiles,"",true,"first"),second=configOf(profiles,"",true,"second");
     assert(first.hdr[1]==350&&second.hdr[1]==203&&second.hdr[3]==700&&second.hdr[7]==0&&first.hdr[5]==second.hdr[5]);
     const auto a=schema(profiles,profiles,first,"","native,dxvk","first"),b=schema(profiles,profiles,second,"","native,dxvk","second");
     fails([&]{applyChanges(profiles,b,"R\tHDR.first\tHDRPaperWhite\t300\n");});
     const auto edited=applyChanges(profiles,a,"R\tHDR.first\tHDRPaperWhite\t300\n");assert(configOf(edited,"",false,"first").hdr[1]==300&&configOf(edited,"",false,"second").hdr[3]==700);}
    // One-time reset is one transaction. A failed migration cannot set its marker or modify other renderer settings.
    {auto path=root/"hdr-migration";std::filesystem::create_directories(path);Store migrating(path);auto before=migrating.read(),after=before;
     after[1]={true,"[Renderer]\nBackend=dxvk2\nExperimentalHDR=0\nHDRExposure=3\nHDRLegacyExpansion=2\n[HDR.old]\nHDRMaxNits=500\n"};migrating.commit(before,after);
     { // Windows named mutexes are recursive on the owning thread.
      std::atomic<bool> held{false},done{false};std::thread holder([&]{TransactionLock lock(path);held=true;while(!done)std::this_thread::sleep_for(std::chrono::milliseconds(2));});
      while(!held)std::this_thread::sleep_for(std::chrono::milliseconds(2));
      assert(!migrateHdr(path).empty());assert(migrating.readUnlocked()==after);done=true;holder.join();}
     assert(migrateHdr(path).empty());auto migrated=migrating.read();auto docs=documents(migrated);const auto config=configOf(docs,"");
     assert(config.hdr[0]==1&&config.hdr[5]==0&&config.hdr[6]==1&&config.hdr[7]==1&&config.hdr[9]==0);
     assert(config.hdr[NorthlightHdrSettingsContract::Deband]==1&&config.hdr[NorthlightHdrSettingsContract::LightBoost]==1);
     auto custom=docs;
     const std::string disabled="0",boost="1.5",expand=".75";
     custom[1].set("Renderer","HDRLegacyExpansion",&expand);
     custom[1].set("Renderer","HDRDeband",&disabled);
     custom[1].set("Renderer","HDRLightBoost",&boost);
     const auto adjusted=configOf(custom,"");
     assert(adjusted.hdr[NorthlightHdrSettingsContract::LegacyExpansion]==.75f&&adjusted.hdr[NorthlightHdrSettingsContract::Deband]==0&&adjusted.hdr[NorthlightHdrSettingsContract::LightBoost]==1.5f);
     assert(explicitValue(docs[1],"Renderer","Backend")=="dxvk2"&&explicitValue(docs[1],"Renderer","HDRPipelineVersion")=="2"&&explicitValue(docs[1],"HDR.old","HDRMaxNits")=="~");
     const std::string value="1.25";docs[1].set("Renderer","HDRExposure",&value);auto changed=migrated;changed[1]={true,docs[1].bytes()};migrating.commit(migrated,changed);assert(migrateHdr(path).empty()&&migrating.read()==changed);
     Service svc(path);auto waitFor=[&](auto pred){for(unsigned i=0;i<1500;++i){if(pred())return true;std::this_thread::sleep_for(std::chrono::milliseconds(2));}return false;};
     svc.selectHdrProfile("first");assert(waitFor([&]{auto snap=svc.snapshot();return snap&&snap->hdrProfile=="first"&&svc.status().state!=Status::State::Busy;}));
     auto first=svc.after("");assert(first&&first->runtime->hdr[1]==203);svc.acknowledge(*first);
     assert(svc.preview({{"R\tHDR.first\tHDRPaperWhite","300"}}));assert(waitFor([&]{auto u=svc.after(first->revision);return u&&u->preview&&svc.status().state!=Status::State::Busy;}));
     auto preview=svc.after(first->revision);assert(preview->runtime->hdr[1]==300);svc.acknowledge(*preview);
     svc.selectHdrProfile("second");assert(waitFor([&]{auto snap=svc.snapshot();return snap&&snap->hdrProfile=="second"&&svc.status().state!=Status::State::Busy;}));
     auto second=svc.after(preview->revision);assert(second&&!second->preview&&second->runtime->hdr[1]==203&&migrating.read()==changed);
     const auto serial=svc.status().serial;assert(svc.commit(svc.snapshot()->revision,{{"R\tHDR.first\tHDRPaperWhite","300"}}));assert(waitFor([&]{return svc.status().serial>serial&&svc.status().state!=Status::State::Busy;}));assert(svc.status().state==Status::State::Error&&migrating.read()==changed);}
    // The startup baseline: a new Service (or attach) sees the files as they are now.
    {Service again(root);auto s=again.revision();assert(s==Store::revision(store.read()));}
    // Appearance-copy save includes a draft without committing it, and a cold service waits for the menu snapshot.
    {const auto presetRoot=root/"appearance-save";std::filesystem::create_directories(presetRoot/"appearance-presets");
     const std::string profile="[Appearance]\nPalette=Vibrant\n[default]\nfog_tint=1,1,1\n";
     writeImage(presetRoot/"celestial-profiles.ini",profile);
     writeImage(presetRoot/"appearance-presets"/"Default.ini","[default]\nfog_tint=1,1,1\nshadow_contrast=0\n");
     writeImage(presetRoot/"appearance-presets"/"Vibrant.ini","[default]\nfog_tint=1,1,1\nshadow_contrast=0\n[Expansion01:3430]\nfog_tint=0.975,0.675,0.625\nshadow_contrast=0.04\n");
     Service svc(presetRoot);assert(!svc.snapshot());auto waitFor=[&](auto pred){for(unsigned i=0;i<1500;++i){if(pred())return true;std::this_thread::sleep_for(std::chrono::milliseconds(2));}return false;};
     assert(waitFor([&]{return svc.requestSnapshot();}));assert(waitFor([&]{return svc.snapshot()&&svc.status().state!=Status::State::Busy;}));
     const auto snap=svc.snapshot();auto tint=std::find_if(snap->fields.begin(),snap->fields.end(),[](const Field& f){return f.file==2&&f.section=="Expansion01:3430"&&f.key=="shadow_contrast";});
     assert(tint!=snap->fields.end());const auto before=readImage(presetRoot/"celestial-profiles.ini").raw;
     const auto serial=svc.status().serial;assert(svc.savePreset("Evening",snap->revision,{{tint->id(),"0.6"}}));
     assert(waitFor([&]{return svc.status().serial>serial&&svc.status().state!=Status::State::Busy;}));assert(svc.status().state==Status::State::Saved);
     NorthlightAppearancePresets::Table exported;std::string presetError;
     const auto exportedImage=readImage(presetRoot/"appearance-presets"/"Evening.ini");assert(exportedImage.exists&&NorthlightAppearancePresets::parse(exportedImage.raw,exported,presetError));
     assert(std::fabs(exported.at("Expansion01",3430).shadowContrast-.6f)<1e-5f);
     assert(readImage(presetRoot/"celestial-profiles.ini").raw==before);
     assert(std::any_of(svc.snapshot()->fields.begin(),svc.snapshot()->fields.end(),[](const Field& f){return f.file==2&&f.section=="Appearance"&&f.key=="Palette"&&f.options.find("Evening")!=std::string::npos;}));
     const auto duplicateSerial=svc.status().serial;assert(svc.savePreset("vIbRaNt",snap->revision,{}));
     assert(waitFor([&]{return svc.status().serial>duplicateSerial&&svc.status().state!=Status::State::Busy;}));
     assert(svc.status().state==Status::State::Error&&svc.status().message.find("already exists")!=std::string::npos);
     unsigned vibrantFiles=0;for(const auto& item:std::filesystem::directory_iterator(presetRoot/"appearance-presets"))
         if(NorthlightSettings::lower(item.path().stem().string())=="vibrant")++vibrantFiles;
     assert(vibrantFiles==1);
     auto run=[&](auto request){const auto before=svc.status().serial;assert(request());
         assert(waitFor([&]{return svc.status().serial>before&&svc.status().state!=Status::State::Busy;}));return svc.status();};
     auto offered=[&](const char* name){const auto now=svc.snapshot();return std::any_of(now->fields.begin(),now->fields.end(),[&](const Field& f){
         return f.file==2&&f.section=="Appearance"&&f.key=="Palette"&&(","+f.options+",").find(std::string(",")+name+",")!=std::string::npos;});};
     auto contrast=[&](const char* file){NorthlightAppearancePresets::Table t;std::string e;
         assert(NorthlightAppearancePresets::parse(readImage(presetRoot/"appearance-presets"/file).raw,t,e));return t.at("Expansion01",3430).shadowContrast;};
     // A player's own look is replaced only when asked, in the file it already has; a shipped look never is.
     assert(run([&]{return svc.savePreset("evening",svc.snapshot()->revision,{{tint->id(),"0.3"}});}).state==Status::State::Error);
     assert(std::fabs(contrast("Evening.ini")-.6f)<1e-5f);
     auto replaced=run([&]{return svc.savePreset("evening",svc.snapshot()->revision,{{tint->id(),"0.3"}},true);});
     assert(replaced.state==Status::State::Saved&&replaced.message=="Replaced look: evening");
     assert(std::fabs(contrast("Evening.ini")-.3f)<1e-5f);
     unsigned eveningFiles=0;
     for(const auto& item:std::filesystem::directory_iterator(presetRoot/"appearance-presets")){
         const auto filename=item.path().filename().string();
         if(NorthlightSettings::lower(filename)=="evening.ini"){assert(filename=="Evening.ini");++eveningFiles;}
         assert(filename!="Evening.ini.new");
     }
     assert(eveningFiles==1);
     const auto vibrantBefore=readImage(presetRoot/"appearance-presets"/"Vibrant.ini").raw;
     assert(run([&]{return svc.savePreset("Vibrant",svc.snapshot()->revision,{{tint->id(),"0.3"}},true);}).state==Status::State::Error);
     assert(readImage(presetRoot/"appearance-presets"/"Vibrant.ini").raw==vibrantBefore);
     // Shipped looks are refused before any job is queued. Deleting a look that is not selected leaves the choice alone.
     assert(!svc.deletePreset("Vibrant",svc.snapshot()->revision)&&!svc.deletePreset("Default",svc.snapshot()->revision)&&!svc.deletePreset("atmospheric",svc.snapshot()->revision));
     assert(run([&]{return svc.deletePreset("Missing",svc.snapshot()->revision);}).state==Status::State::Error);
     assert(run([&]{return svc.savePreset("Spare",svc.snapshot()->revision,{});}).state==Status::State::Saved&&offered("Spare"));
     auto deleted=run([&]{return svc.deletePreset("spare",svc.snapshot()->revision);});
     assert(deleted.state==Status::State::Saved&&!std::filesystem::exists(presetRoot/"appearance-presets"/"Spare.ini")&&!offered("Spare")&&offered("Evening"));
     assert(readImage(presetRoot/"celestial-profiles.ini").raw==before);
     // Deleting the look in use returns the saved choice to Default, so no restart finds a missing file.
     const auto paletteField=std::find_if(snap->fields.begin(),snap->fields.end(),[](const Field& f){return f.file==2&&f.section=="Appearance"&&f.key=="Palette";});
     assert(paletteField!=snap->fields.end());const auto paletteId=paletteField->id();
     {const auto serialBefore=svc.status().serial;assert(svc.commit(svc.snapshot()->revision,{{paletteId,"Evening"}}));
      assert(waitFor([&]{return svc.status().serial>serialBefore&&svc.status().state!=Status::State::Busy;}));assert(svc.status().state==Status::State::Saved);}
     assert(readImage(presetRoot/"celestial-profiles.ini").raw.find("Palette=Evening")!=std::string::npos);
     assert(run([&]{return svc.deletePreset("Evening",svc.snapshot()->revision);}).state==Status::State::Saved);
     assert(!std::filesystem::exists(presetRoot/"appearance-presets"/"Evening.ini")&&!offered("Evening")&&offered("Vibrant"));
     const auto afterDelete=readImage(presetRoot/"celestial-profiles.ini").raw;
     assert(afterDelete.find("Evening")==std::string::npos);
     {Service restarted(presetRoot);assert(waitFor([&]{return restarted.requestSnapshot();}));assert(waitFor([&]{return restarted.snapshot()&&restarted.status().state!=Status::State::Busy;}));
      assert(restarted.snapshot()->presetErrors.empty());}}
    std::cout<<"Settings: encoding (incl. astral and invalid input), comments, inheritance, bounded schema, rollback, read-only, journal recovery, snapshot, preview coalescing, commit, conflicts and appearance-preset checks passed\n";
}
