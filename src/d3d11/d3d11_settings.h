#pragma once
#include "settings_store.h"
#include "quality_settings.h"
#include "hdr_settings_contract.h"

namespace nl11 {
struct SettingsOverlay {
    using Images=std::array<NorthlightSettings::FileImage,NorthlightSettings::FileCount>;
    NorthlightSettings::Store store;
    Images saved;
    NorthlightQuality::Settings quality;
    std::map<std::pair<unsigned,std::string>,std::string> edits;
    std::array<std::map<std::string,std::string>,3> values;
    std::string status;
    bool loaded=false,reload=false;

    explicit SettingsOverlay(const std::filesystem::path &root):
        store(root,200,NorthlightSettings::WaterSettings::Embedded) {}

    static constexpr unsigned files[]={0,1,NorthlightSettings::WaterFile};
    static constexpr const char *sections[]={"Quality","Renderer","Water"};
    void read() {
        auto next=store.read();
        for (unsigned i=0;i<3;++i) {
            const NorthlightSettings::Document doc(next[files[i]].raw);
            values[i]=doc.values()[NorthlightSettings::lower(sections[i])];
            if (i==0) {
                std::istringstream input(doc.text());
                std::vector<std::string> warnings;
                quality=NorthlightQuality::load(&input,nullptr,warnings);
            }
        }
        saved=std::move(next); loaded=true; edits.clear();
    }
    void save() {
        auto after=saved;
        for (unsigned i=0;i<3;++i) {
            NorthlightSettings::Document doc(saved[files[i]].raw);
            bool changed=false;
            for (const auto &[field,value]:edits) if (field.first==i) {
                doc.set(sections[i],field.second,&value); changed=true;
            }
            if (changed) after[files[i]]={true,doc.bytes()};
        }
        store.commit(saved,after);
        const bool outputChange=edits.count({1,"ExperimentalHDR"})!=0;
        reload=true; read();
        status=outputChange?"Settings saved. Restart the client to change the HDR output mode.":"Settings saved.";
    }
    const std::string &value(unsigned group,const char *key) {
        auto found=edits.find({group,key});
        return found!=edits.end()?found->second:values[group][NorthlightSettings::lower(key)];
    }
    void control(unsigned group,const char *key,const char *label,float initial,float low,float high,bool integer) {
        const std::string &current=value(group,key);
        float v=initial;
        if (!current.empty()) {
            float parsed;
            if (NorthlightHdrSettingsContract::parse(current,parsed)) v=std::clamp(parsed,low,high);
        }
        bool changed;
        if (integer && low==0 && high==1) {
            bool b=v!=0; changed=ImGui::Checkbox(label,&b); v=b?1.f:0.f;
        } else if (integer) {
            int n=int(v); changed=ImGui::SliderInt(label,&n,int(low),int(high)); v=float(n);
        } else changed=ImGui::SliderFloat(label,&v,low,high,"%.2f");
        if (changed) edits[{group,key}]=integer?std::to_string(int(v)):std::to_string(v);
    }
    void qualityControl(const char *key,const char *label) {
        for (const auto &field:NorthlightQuality::Keys) if (!std::strcmp(field.name,key)) {
            control(0,key,label,float(field.get(quality)),float(field.low),float(field.high),true);
            return;
        }
    }
    void draw() {
        try {
            if (!loaded) read();
            qualityControl("Effects","Enable world effects");
            if (ImGui::CollapsingHeader("World lighting")) {
                qualityControl("WorldShadows","Directional shadows");
                qualityControl("ShadowStrength","Shadow strength (%)");
                qualityControl("ActorShadows","Character shadows");
                qualityControl("PointShadows","Local light shadows");
                qualityControl("DisableOriginalTerrainShadows","Disable original terrain shadows");
                qualityControl("BlobShadows","Round ground shadows");
                qualityControl("BlobShadowStrength","Ground shadow strength (%)");
                qualityControl("LocalLights","Local lighting");
                qualityControl("GI","Global illumination");
                qualityControl("GIStrength","Indirect light strength");
                qualityControl("ContactAO","Ambient occlusion");
                qualityControl("AOStrength","Ambient occlusion strength (%)");
            }
            if (ImGui::CollapsingHeader("Sky and weather")) {
                qualityControl("CelestialEffects","Enhanced sun and moon");
                qualityControl("SkyClouds","Show sky clouds");
                qualityControl("SkyCloudCoverage","Cloud cover (%)");
                qualityControl("WorldFog","Atmospheric fog");
                qualityControl("SpellFog","Fog on spell effects");
                qualityControl("FogClouds","Ground fog banks");
                qualityControl("Godrays","Light shafts");
                qualityControl("Weather","Enhanced weather");
                qualityControl("RainLens","Rain on the lens");
                qualityControl("SnowLens","Snow on the lens");
            }
            if (ImGui::CollapsingHeader("Materials and water")) {
                qualityControl("AutoBump","Material detail");
                qualityControl("AutoBumpStrength","Normal map strength (%)");
                qualityControl("AutoCavity","Material cavity shading");
                qualityControl("AutoCavityStrength","Cavity shading strength (%)");
                qualityControl("AutoMaterialOcclusionDistance","Material occlusion range (yd)");
                control(2,"WaveStrength","Wave strength",1,0,4,false);
                control(2,"FoamStrength","Foam strength",1,0,4,false);
                control(2,"RainRingStrength","Rain ring strength",1,0,10,false);
                control(2,"Underwater","Underwater effects",1,0,1,true);
            }
            if (ImGui::CollapsingHeader("HDR output")) {
                using namespace NorthlightHdrSettingsContract;
                const char *labels[]={"Enable HDR (restart required)","World white (nits)","HUD white (nits)","Manual peak (nits)",
                    "Contrast","Exposure (EV)","Automatic exposure","Use display peak","Bloom strength","Legacy highlight expansion (EV)",
                    "Minimum automatic exposure (EV)","Maximum automatic exposure (EV)","Light adaptation (seconds)",
                    "Dark adaptation (seconds)","Wide bloom",nullptr}; // D3D11 presents HDR in scRGB.
                static_assert(std::size(labels)==Count);
                for (unsigned i=0;i<Count;++i) {
                    if (!labels[i]) continue;
                    const auto &k=Keys[i];
                    const float initial=i==Enabled && value(1,k.name).empty()?0:NorthlightHdrSettingsContract::read(k,value(1,k.name));
                    control(1,k.name,labels[i],initial,k.low,k.high,k.step==1);
                }
            }
            ImGui::BeginDisabled(edits.empty());
            const bool apply=ImGui::Button("Save and apply");
            ImGui::EndDisabled();
            if (apply) save();
            ImGui::SameLine();
            if (ImGui::Button("Reload saved settings")) { read(); status.clear(); }
        } catch (const std::exception &error) { status=error.what(); }
        if (!status.empty()) ImGui::TextWrapped("%s",status.c_str());
    }
};
}
