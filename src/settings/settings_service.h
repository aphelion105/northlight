#pragma once
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include "settings_schema.h"
#include "settings_introduction.h"

namespace NorthlightSettings {
// Renderer side: a pending config for the frame boundary. preview=true marks a draft that is not in the INIs.
struct Update{Config config;std::string revision;std::shared_ptr<const Config> runtime;bool preview=false;};
// Menu side (in-process; all calls are non-blocking and thread-safe, the worker thread does every file access).
struct Snapshot{
    std::string revision,activeRevision;
    std::vector<Field> fields;
    std::string hdrProfile;
    std::vector<std::string> presetErrors;
    bool canSkipIntroduction=false;
    // The menu options can also include unavailable saved or active names.
    bool vibrant=false,atmospheric=false;
    FieldIndex byId=indexFields(fields);
};
struct Change{std::string id,value;}; // value: literal, "~" = remove the override (inherit), "@factory"
struct Status{
    enum class State{Idle,Busy,Saved,Error} state=State::Idle;
    std::string message;        // human readable, English
    uint64_t serial=0;          // increments on every completed job (snapshot, preview, commit)
    bool restartRequired=false; // a saved restart-only field differs from what the running renderer uses
};
struct HdrStatus{bool active=false;unsigned code=0;std::string reason,display,profile,peakSource,colorSpace;float detectedPeak=0,effectivePeak=1000,paperWhite=203,uiWhite=160;std::uint64_t payloadBytes=0;};
class Service {
    struct Commit{std::string base;std::vector<Change> changes;bool introduction=false;};
    struct Preview{bool clear=false;std::vector<Change> draft;};
    struct PresetSave{std::string name,base;std::vector<Change> changes;bool replace=false;};
    struct PresetDelete{std::string name,base;};
    std::filesystem::path directory;
    Store store;
    const std::optional<bool> waterAtStartup;
    const std::function<bool(Field&)> availableOnBackend;
    const bool embeddedRenderer;
    const bool extendedWaterControls;
    std::string legacy;HdrStatus hdr;
    mutable std::mutex mutex;std::condition_variable wake;bool stopping=false,busy=false,snapshotJob=false;
    std::optional<Commit> commitJob;std::optional<PresetSave> presetSaveJob;std::optional<PresetDelete> presetDeleteJob;
    std::optional<Preview> previewJob; // latest wins; a commit is never replaced
    std::string hdrProfile;std::optional<std::string> profileJob;
    Documents initial;std::string initialRevision;          // creation-time state of the running renderer (restart-only fields compare against it)
    std::string activeRevision;std::shared_ptr<const Config> active;std::shared_ptr<const Update> update;
    std::shared_ptr<const Snapshot> latest;Status last;bool previewing=false,committing=false,restart=false;uint64_t previewSeq=0;
    std::shared_ptr<const Snapshot> retired;
    std::atomic<bool> introductionDone{false},introductionError{false};
    bool introductionJob=false;
    std::thread worker;
    struct Loaded{Images images;Documents docs;std::string revision,problem,profile;Config runtime;std::vector<Field> fields;NorthlightAppearancePresets::Catalog presets;};
    static bool restartNeeded(const std::vector<Field>& fields){for(const auto& f:fields)if(f.available&&f.apply==ApplyMode::Restart&&f.saved!=f.active)return true;return false;}
    std::string backends()const{
        std::string out="native";for(auto name:{"dxvk","dxvk2","legacy"}){std::error_code ec;const auto file=directory/"renderer-backends"/name/(std::string(name)+"_d3d9.dll");if(std::filesystem::is_regular_file(file,ec))out+=","+std::string(name);}return out;
    }
    std::vector<Field> fieldsOf(const Documents& docs,const Documents& base,const Config& runtime,const std::string& profile,
                                const NorthlightAppearancePresets::Catalog& presets)const{
        auto fields=schema(docs,base,runtime,legacy,backends(),profile,store.hasWaterSettings(),embeddedRenderer,directory,true,&presets,extendedWaterControls);
        if(availableOnBackend){
            for(auto& field:fields)field.available=field.available&&availableOnBackend(field);
            fields.erase(std::remove_if(fields.begin(),fields.end(),[](const Field& field){return field.hidden;}),fields.end());
        }
        return fields;
    }
    void populateFields(Loaded& l){
        Documents base;
        {std::lock_guard<std::mutex> lock(mutex);base=initial;}
        l.presets=NorthlightAppearancePresets::load(directory);
        l.fields=fieldsOf(l.docs,base,l.runtime,l.profile,l.presets);
    }
    Loaded load(bool buildFields=true){
        Loaded l;l.images=store.readLenient(l.problem);l.docs=documents(l.images);l.revision=Store::revision(l.images);
        {std::lock_guard<std::mutex> lock(mutex);l.runtime=*active;l.profile=hdrProfile;}
        if(buildFields)populateFields(l);
        return l;
    }
    static std::string text(const std::vector<Change>& changes){
        std::string out;for(const auto& c:changes){
            if(c.id.find_first_of("\r\n")!=c.id.npos||c.value.find_first_of("\r\n")!=c.value.npos)throw std::runtime_error("Invalid settings change");out+=c.id+"\t"+c.value+"\n";}return out;
    }
    // Live part of a parsed config on top of what the renderer runs: Restart-only keys keep their running values.
    static std::shared_ptr<Config> effective(const Config& runtime,const Config& config){
        auto out=std::make_shared<Config>(runtime);out->quality=liveQualityUpdate(runtime.quality,config.quality);out->celestial=config.celestial;
        out->hdr=config.hdr;out->nativeLightLimits=config.nativeLightLimits;
        out->puddles=config.puddles;
        out->drawDistanceYards=config.drawDistanceYards;out->tideglassDaylight=config.tideglassDaylight;return out;
    }
    // Caller holds no lock. Publishes the update the renderer applies at its next frame boundary.
    void publish(Config config,std::string revision,std::shared_ptr<const Config> runtime,bool preview){
        auto pending=std::make_shared<Update>(Update{std::move(config),std::move(revision),std::move(runtime),preview});
        std::lock_guard<std::mutex> lock(mutex);
        // A display profile can lengthen the revision. Grow its storage on the
        // worker before the renderer receives the update to acknowledge.
        if(!preview&&pending->revision.size()>activeRevision.capacity())activeRevision.reserve(pending->revision.size());
        update=std::move(pending);previewing=preview;
    }
    void publishSnapshot(const std::string& revision,const std::string& activeRev,std::vector<Field> fields,
                         const NorthlightAppearancePresets::Catalog& presets,bool canSkipIntroduction=false){
        const bool needed=restartNeeded(fields);
        std::shared_ptr<const Snapshot> s=std::make_shared<Snapshot>(Snapshot{revision,activeRev,std::move(fields),hdrProfile,presets.errors,
            canSkipIntroduction,presets.find("Vibrant")!=nullptr,presets.find("Atmospheric")!=nullptr});
        std::lock_guard<std::mutex> lock(mutex);latest.swap(s);restart=needed;
    }
    // The snapshot (read-only view of the current files) is still delivered; saving stays blocked until the user resolves the leftovers.
    static std::string blocked(const std::string& cause){
        return "An interrupted save could not be rolled back ("+cause+"). Saving is disabled. In the game folder, restore the INI from its .northlight.bak copy, then delete northlight-settings.journal and the *.northlight.bak/*.northlight.tmp files, and reopen the menu.";
    }
    Status doSnapshot(){
        auto l=load();std::string activeRev;{std::lock_guard<std::mutex> lock(mutex);activeRev=activeRevision;}
        publishSnapshot(l.revision,activeRev,std::move(l.fields),l.presets,
                        needsIntroduction()&&Introduction::hasPreviousSettings(l.docs[0],l.docs[1]));
        Status s;if(!l.problem.empty()){s.state=Status::State::Error;s.message=blocked(l.problem);}return s;
    }
    Status doPreview(const Preview& job){
        Status s;
        if(job.clear){bool was;{std::lock_guard<std::mutex> lock(mutex);was=previewing;}
            if(!was)return s;
            auto l=load(false);auto config=configOf(l.docs,legacy,false,l.profile,directory);auto runtime=effective(l.runtime,config);
            publish(std::move(config),l.revision,std::move(runtime),false);s.message="Preview cleared";return s;}
        auto l=load(false);
        const auto cached=snapshot();
        const bool reuse=cached&&cached->revision==l.revision&&cached->hdrProfile==l.profile;
        if(!reuse)populateFields(l);
        const auto local=reuse?FieldIndex{}:indexFields(l.fields);
        const auto& fields=reuse?cached->fields:l.fields;
        const auto& index=reuse?cached->byId:local;
        std::vector<Change> live;
        for(const auto& change:job.draft){
            const auto found=index.find(change.id);
            if(found==index.end())continue;
            const auto& field=fields[found->second];
            if(field.apply==ApplyMode::FrameBoundary&&field.available)live.push_back(change);
        }
        auto next=applyChanges(std::move(l.docs),fields,text(live),&index);
        auto config=configOf(next,legacy,true,l.profile,directory,reuse?nullptr:&l.presets);auto runtime=effective(l.runtime,config);
        uint64_t seq;{std::lock_guard<std::mutex> lock(mutex);seq=++previewSeq;}
        publish(std::move(config),l.revision+"+preview"+std::to_string(seq),std::move(runtime),true);s.message="Preview applied";return s;
    }
    Status doCommit(const Commit& job){
        auto l=load();
        if(!l.problem.empty())throw std::runtime_error(blocked(l.problem));
        if(job.base!=l.revision)throw std::runtime_error("INI files changed externally; refresh before saving");
        auto next=applyChanges(l.docs,l.fields,text(job.changes));auto config=configOf(next,legacy,true,l.profile,directory,&l.presets);auto after=l.images;
        for(unsigned i=0;i<FileCount;++i){auto bytes=next[i].bytes();if(bytes!=l.images[i].raw)after[i]={true,std::move(bytes)};}
        auto runtime=effective(l.runtime,config);const auto revision=Store::revision(after);
        store.commit(l.images,after); // throws before anything is published; on failure the files are unchanged
        publish(config,revision,runtime,false);
        Documents base;{std::lock_guard<std::mutex> lock(mutex);base=initial;}
        publishSnapshot(revision,revision,fieldsOf(next,base,*runtime,l.profile,l.presets),l.presets);
        Status s;s.state=Status::State::Saved;{std::lock_guard<std::mutex> lock(mutex);s.message=restart?"Saved; some changes apply after a restart":"Saved";}return s;
    }
    Status doSavePreset(const PresetSave& job){
        std::string error;if(!NorthlightAppearancePresets::validName(job.name,error))throw std::runtime_error(error);
        auto l=load();if(!l.problem.empty())throw std::runtime_error(blocked(l.problem));
        if(job.base!=l.revision)throw std::runtime_error("Settings changed externally; refresh before saving this look");
        auto next=applyChanges(l.docs,l.fields,text(job.changes));auto config=configOf(next,legacy,true,l.profile,directory,&l.presets);
        const auto bytes=NorthlightAppearancePresets::serialize(config.celestial);NorthlightAppearancePresets::Table check;
        if(!NorthlightAppearancePresets::parse(bytes,check,error))throw std::runtime_error("Cannot save look: "+error);
        const auto folder=directory/"appearance-presets";std::error_code ec;std::filesystem::create_directories(folder,ec);
        if(ec)throw std::runtime_error("Cannot create appearance-presets: "+ec.message());
        const auto existing=presetFiles(folder,job.name);
        if(!existing.empty()){
            if(NorthlightAppearancePresets::packaged(job.name)||!job.replace)throw std::runtime_error("A look with that name already exists");
            if(existing.size()!=1)throw std::runtime_error("Two files share that look's name; remove one from appearance-presets first");
            NorthlightAppearancePresets::writeReplacing(existing.front(),bytes);
        }else NorthlightAppearancePresets::writeNew(folder/(job.name+".ini"),bytes);
        republishPresets();
        Status s;s.state=Status::State::Saved;s.message=(existing.empty()?"Saved look: ":"Replaced look: ")+job.name;return s;
    }
    // Every .ini in the folder whose name matches, whatever its letter case.
    std::vector<std::filesystem::path> presetFiles(const std::filesystem::path& folder,const std::string& name)const{
        std::vector<std::filesystem::path> out;const auto wanted=lower(name);std::error_code ec;
        for(std::filesystem::directory_iterator it(folder,ec),end;!ec&&it!=end;it.increment(ec)){
            const auto& path=it->path();
            if(lower(path.extension().string())==".ini"&&lower(path.stem().string())==wanted)out.push_back(path);
        }
        if(ec)throw std::runtime_error("Cannot inspect appearance-presets: "+ec.message());
        return out;
    }
    void republishPresets(){
        auto latest=load();std::string activeRev;{std::lock_guard<std::mutex> lock(mutex);activeRev=activeRevision;}
        publishSnapshot(latest.revision,activeRev,std::move(latest.fields),latest.presets);
    }
    Status doDeletePreset(const PresetDelete& job){
        std::string error;if(!NorthlightAppearancePresets::validName(job.name,error))throw std::runtime_error(error);
        if(NorthlightAppearancePresets::packaged(job.name))throw std::runtime_error("Looks that come with Northlight cannot be deleted");
        auto l=load();if(!l.problem.empty())throw std::runtime_error(blocked(l.problem));
        if(job.base!=l.revision)throw std::runtime_error("Settings changed externally; refresh before deleting this look");
        const auto files=presetFiles(directory/"appearance-presets",job.name);
        if(files.empty())throw std::runtime_error("That look is no longer in appearance-presets");
        // A deleted look must not stay selected: the world goes back to Default in the same step, before the file goes.
        if(lower(explicitValue(l.docs[2],"Appearance","Palette"))==lower(job.name)){
            const auto palette=std::find_if(l.fields.begin(),l.fields.end(),[](const Field& f){return f.file==2&&f.section=="Appearance"&&f.key=="Palette";});
            if(palette==l.fields.end())throw std::runtime_error("Cannot return to Default before deleting this look");
            doCommit(Commit{l.revision,{Change{palette->id(),"Default"}}});
        }
        for(const auto& path:files){std::error_code ec;if(!std::filesystem::remove(path,ec)||ec)throw std::runtime_error("Cannot delete "+path.filename().string()+(ec?": "+ec.message():""));}
        republishPresets();
        Status s;s.state=Status::State::Saved;s.message="Deleted look: "+job.name;return s;
    }
    void work(){
        for(;;){
            std::optional<Commit> commit;std::optional<PresetSave> presetSave;std::optional<PresetDelete> presetDelete;
            std::optional<Preview> preview;
            bool profileChanged=false;
            {std::unique_lock<std::mutex> lock(mutex);wake.wait(lock,[&]{return stopping||introductionJob||commitJob||presetSaveJob||presetDeleteJob||previewJob||snapshotJob||profileJob||retired;});
             // The acknowledgement is independent of preview/commit serials.
             // Drain it on shutdown even if the player immediately closes the panel.
             if(introductionJob){
                 introductionJob=false;lock.unlock();
                 introductionError.store(!Introduction::remember(directory));
                 continue;
             }
             if(stopping)return;
             // Destruction of a regional snapshot can free hundreds of
             // thousands of strings. Keep it outside the lock and job serials.
             if(retired){
                 auto previous=std::move(retired);
                 lock.unlock();
                 continue;
             }
             if(commitJob){commit=std::move(commitJob);commitJob.reset();committing=true;}
             else if(presetSaveJob){presetSave=std::move(presetSaveJob);presetSaveJob.reset();committing=true;}
             else if(presetDeleteJob){presetDelete=std::move(presetDeleteJob);presetDeleteJob.reset();committing=true;}
             else if(profileJob){hdrProfile=std::move(*profileJob);profileJob.reset();profileChanged=true;}
             else if(previewJob){preview=std::move(previewJob);previewJob.reset();}else snapshotJob=false;
             busy=true;}
            Status result;
            try{
                if(profileChanged){auto l=load();auto config=configOf(l.docs,legacy,false,l.profile,directory);auto runtime=effective(l.runtime,config);
                    publish(std::move(config),l.revision+"+display:"+l.profile,std::move(runtime),false);}
                result=commit?doCommit(*commit):presetSave?doSavePreset(*presetSave):presetDelete?doDeletePreset(*presetDelete):preview?doPreview(*preview):doSnapshot();
                if(commit&&commit->introduction&&result.state==Status::State::Saved)finishIntroduction();
            }
            catch(const std::exception& e){result.state=Status::State::Error;result.message=e.what();}
            catch(...){result.state=Status::State::Error;result.message="Settings allocation failed";}
            {std::lock_guard<std::mutex> lock(mutex);result.serial=last.serial+1;last=std::move(result);busy=committing=false;}
        }
    }
public:
    // No file access that can fail for good: the creation-time snapshot is read unlocked (the renderer's own loaders do the same).
    explicit Service(const std::filesystem::path& root,std::optional<bool> water=std::nullopt,
                     std::function<bool(Field&)> backendAvailability={},WaterSettings waterMode=WaterSettings::External,bool embedded=false,bool extendedWater=false)
        :directory(root),store(root,2000,water.has_value()||waterMode==WaterSettings::Embedded?waterMode:WaterSettings::Disabled),waterAtStartup(water),availableOnBackend(std::move(backendAvailability)),embeddedRenderer(embedded),extendedWaterControls(extendedWater){
        attach();introductionDone.store(Introduction::seen(directory));
        worker=std::thread([this]{work();});
    }
    ~Service(){{std::lock_guard<std::mutex> lock(mutex);stopping=true;}wake.notify_one();if(worker.joinable())worker.join();}
    // A (re)created device reads the INIs afresh: re-baseline what "running" means and drop any draft aimed at the previous device.
    void attach(){
        Images images;std::string leg;try{images=store.readUnlocked();leg=NorthlightQuality::narrow(readImage(directory/"shadow-experiment.ini").raw);}catch(...){images={};}
        Documents docs;Config config;try{docs=documents(images);config=configOf(docs,leg,false,"",directory);}catch(...){docs=documents(Images{});config=configOf(docs,leg);}
        // The host switch is read once per process, even if a new D3D device attaches.
        if(waterAtStartup){
            const std::string enabled=*waterAtStartup?"1":"0";
            docs[WaterHostFile].set("WaterIntegration","Enable",&enabled);
        }
        std::lock_guard<std::mutex> lock(mutex);legacy=leg;initial=std::move(docs);initialRevision=Store::revision(images);activeRevision=initialRevision;
        active=std::make_shared<Config>(std::move(config));update=nullptr;previewing=false;
    }
    void setHdrStatus(bool active,unsigned code,const std::string& reason=""){std::lock_guard<std::mutex> lock(mutex);hdr={};hdr.active=active;hdr.code=code;hdr.reason=reason;}
    void setHdrStatus(HdrStatus status){std::lock_guard<std::mutex> lock(mutex);hdr=std::move(status);}
    void selectHdrProfile(const std::string& profile){
        std::lock_guard<std::mutex> lock(mutex);
        if(profile!=(profileJob?*profileJob:hdrProfile)){profileJob=profile;wake.notify_one();}
    }
    HdrStatus hdrStatus()const{std::lock_guard<std::mutex> lock(mutex);return hdr;}
    std::array<float,NorthlightHdrSettingsContract::Count> hdrValues()const{
        std::lock_guard<std::mutex> lock(mutex);
        return active->hdr;
    }
    unsigned drawDistanceYards()const{std::lock_guard<std::mutex> lock(mutex);return active->drawDistanceYards;}
    PuddleSettings puddles()const{std::lock_guard<std::mutex> lock(mutex);return active->puddles;}
    bool tideglassDaylight()const{std::lock_guard<std::mutex> lock(mutex);return active->tideglassDaylight;}
    std::string revision()const{std::lock_guard<std::mutex> lock(mutex);return activeRevision;}
    bool needsIntroduction()const{return !introductionDone.load();}
    bool introductionNotSaved()const{return introductionError.load();}
    void finishIntroduction(){
        std::lock_guard<std::mutex> lock(mutex);
        if(introductionDone.exchange(true))return;
        introductionJob=true;wake.notify_one();
    }
    // false while any job is queued or running; the overlay retries next frame.
    bool requestSnapshot(){std::lock_guard<std::mutex> lock(mutex);if(busy||snapshotJob||commitJob||presetSaveJob||presetDeleteJob||previewJob||profileJob)return false;snapshotJob=true;wake.notify_one();return true;}
    std::shared_ptr<const Snapshot> snapshot()const{std::lock_guard<std::mutex> lock(mutex);return latest;}
    // At most one displaced snapshot is queued, even with multiple panels.
    // If the slot is busy, the caller's reference drops after unlocking.
    void retireSnapshot(std::shared_ptr<const Snapshot> previous){
        if(!previous)return;
        std::lock_guard<std::mutex> lock(mutex);
        if(!retired){retired=std::move(previous);wake.notify_one();}
    }
    // Live-only draft, no file writes. Coalesced: a newer draft replaces one that has not started. Only "F" fields take part.
    bool preview(std::vector<Change> draft){
        if(draft.size()>1024)return false;std::lock_guard<std::mutex> lock(mutex);previewJob=Preview{false,std::move(draft)};wake.notify_one();return true;
    }
    bool clearPreview(){std::lock_guard<std::mutex> lock(mutex);previewJob=Preview{true,{}};wake.notify_one();return true;}
    bool commit(const std::string& baseRevision,std::vector<Change> changes,bool introduction=false){
        if(changes.size()>1024)return false;std::lock_guard<std::mutex> lock(mutex);if(commitJob||presetSaveJob||presetDeleteJob||committing||profileJob)return false;
        commitJob=Commit{baseRevision,std::move(changes),introduction};
        // Saves run before previews. Drop the older draft here so a preview
        // queued after the save still reaches the renderer.
        previewJob.reset();wake.notify_one();return true;
    }
    // The current look, with the draft, as a named file. `replace` allows writing over one of the player's own looks.
    bool savePreset(const std::string& name,const std::string& baseRevision,std::vector<Change> changes,bool replace=false){
        std::string error;if(!NorthlightAppearancePresets::validName(name,error)||changes.size()>1024)return false;
        std::lock_guard<std::mutex> lock(mutex);if(presetSaveJob||presetDeleteJob||commitJob||committing||profileJob)return false;
        presetSaveJob=PresetSave{name,baseRevision,std::move(changes),replace};wake.notify_one();return true;
    }
    // Removes one of the player's own looks. If it is the saved choice, the world returns to Default first.
    bool deletePreset(const std::string& name,const std::string& baseRevision){
        std::string error;if(!NorthlightAppearancePresets::validName(name,error)||NorthlightAppearancePresets::packaged(name))return false;
        std::lock_guard<std::mutex> lock(mutex);if(presetSaveJob||presetDeleteJob||commitJob||committing||profileJob)return false;
        presetDeleteJob=PresetDelete{name,baseRevision};wake.notify_one();return true;
    }
    Status status()const{std::lock_guard<std::mutex> lock(mutex);Status s=last;s.restartRequired=restart;if(busy||snapshotJob||commitJob||presetSaveJob||presetDeleteJob||previewJob||profileJob)s.state=Status::State::Busy;return s;}
    std::shared_ptr<const Update> after(const std::string& revision)const{std::lock_guard<std::mutex> lock(mutex);return update&&update->revision!=revision?update:nullptr;}
    void acknowledge(const Update& value){
        std::lock_guard<std::mutex> lock(mutex);
        // A failed revision allocation must leave the active runtime untouched.
        if(!value.preview)activeRevision=value.revision;
        active=value.runtime;
    }
};
inline std::mutex serviceMutex;
inline std::weak_ptr<Service> activeService;
inline std::shared_ptr<Service> acquire(const std::filesystem::path& root,std::optional<bool> water=std::nullopt,bool embedded=false,bool drawDistanceSupported=true){
    std::lock_guard<std::mutex> lock(serviceMutex);auto s=activeService.lock();
    if(s)s->attach();else{
        s=std::make_shared<Service>(root,water,[drawDistanceSupported](Field& f){return f.key!="GIRayQuery"&&(drawDistanceSupported||f.key!=NativeFarClipOverride);},
            WaterSettings::External,embedded);activeService=s;
    }
    return s;
}
} // namespace NorthlightSettings
