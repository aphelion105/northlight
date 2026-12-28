#pragma once
#include "heat_shimmer_settings.h"
#include "light_emitter_overrides.h"
#include "local_light_scissor.h"
#include "settings_store.h"
#include <memory>
#include <optional>
#include <string_view>

namespace NorthlightHeat {
struct Models {
    struct FixedSource {
        std::string map;
        float position[3]{};
        float radius=0;
    };
    struct Category {bool Options::*enabled;float distance;};
    std::map<std::string,Category,std::less<>> models;
    float sceneryDistance=24, lavaDistance=65, catalogueDistance=24;
    std::vector<FixedSource> fixed;
};

// Fixed scenery uses map coordinates in yards. It never enters the lighting catalogue.
inline bool parseFixedHeat(NorthlightLightOverrides::detail::JsonParser& json,Models::FixedSource& source){
    std::set<std::string> seen;
    do{
        std::string key;
        if(!json.parseString(key)||!seen.insert(key).second||!json.consume(':'))return false;
        if(key=="name"){
            std::string label;
            if(!json.parseString(label))return false;
        }else if(key=="map"){
            if(!json.parseString(source.map)||!NorthlightLocalLights::safeMap(source.map))return false;
        }else if(key=="position"){
            if(!json.consume('['))return false;
            for(int i=0;i<3;++i){
                double value=0;
                if((i&&!json.consume(','))||!json.parseNumber(value)||!(std::abs(value)<100000))return false;
                source.position[i]=float(value);
            }
            if(!json.consume(']'))return false;
        }else if(key=="radius"){
            double radius=0;
            if(!json.parseNumber(radius)||!(radius>0&&radius<=10))return false;
            source.radius=float(radius);
        }else return false;
    }while(json.consume(','));
    return json.consume('}')&&seen.count("position")&&!source.map.empty()&&source.radius>0;
}

inline bool parseModels(const std::string& text,Models& models){
    static const std::map<std::string,bool Options::*> categories={
        {"campfires",&Options::campfires},{"forges",&Options::forges},{"bonfires",&Options::bonfires},
        {"burningScenery",&Options::burningScenery},{"volcanic",&Options::volcanic},{"braziers",&Options::braziers}
    };
    NorthlightLightOverrides::detail::JsonParser json{text,0};
    if(text.compare(0,3,"\xef\xbb\xbf")==0)json.pos=3;
    std::set<std::string> seen;
    if(!json.consume('{'))return false;
    if(!json.consume('}')){
        do{
            std::string category;
            if(!json.parseString(category)||!json.consume(':')||!seen.insert(category).second)return false;
            const auto choice=categories.find(category);
            const bool lava=category=="lava";
            if(!lava&&choice==categories.end())return false;
            float distance=lava?65.f:24.f;
            std::vector<std::string> names;
            auto readModels=[&](){
                if(!json.consume('['))return false;
                if(json.consume(']'))return true;
                do{
                    if(category=="burningScenery"&&json.consume('{')){
                        if(!parseFixedHeat(json,models.fixed.emplace_back()))return false;
                        continue;
                    }
                    std::string name;
                    if(!json.parseString(name)||name.empty()||name.find_first_of("/\\.")!=name.npos)return false;
                    for(char& c:name)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
                    names.push_back(std::move(name));
                }while(json.consume(','));
                return json.consume(']');
            };
            if(json.consume('{')){
                std::set<std::string> fields;
                do{
                    std::string key;
                    if(!json.parseString(key)||!fields.insert(key).second||!json.consume(':'))return false;
                    if(key=="distanceYards"){
                        double value=0;
                        if(!json.parseNumber(value)||!(value>=0&&value<=1000))return false;
                        distance=float(value);
                    }else if(key!="models"||lava||!readModels())return false;
                }while(json.consume(','));
                if(!json.consume('}'))return false;
            }else if(lava||!readModels())return false; // Original array-only whitelists.
            if(lava){models.lavaDistance=distance;continue;}
            if(category=="burningScenery")models.sceneryDistance=distance;
            if(!names.empty())models.catalogueDistance=std::max(models.catalogueDistance,distance);
            for(const auto& name:names)
                if(!models.models.emplace(name,Models::Category{choice->second,distance}).second)return false;
        }while(json.consume(','));
        if(!json.consume('}'))return false;
    }
    json.skipSpace();
    return json.pos==text.size();
}

inline std::shared_ptr<const Models> loadModels(const std::filesystem::path& root){
    try{
        const auto file=NorthlightSettings::readImage(root/"northlight-heat-shimmer.json");
        auto models=std::make_shared<Models>();
        if(file.exists&&parseModels(file.raw,*models))return models;
    }catch(const std::exception&){}
    return {};
}

// Resolve the catalogue on the region worker. Only the matching plumes
// travel with a published region, never the full map metadata.
struct Fire {
    std::array<float,3> position;
    float radius;
    Models::Category category;
};
using Fires=std::vector<Fire>;
inline std::optional<Fire> classify(const Models& models,const NorthlightLightOverrides::Metadata& metadata,
                     const NorthlightLocalLights::Light& light){
    if(!(light.flags&NorthlightLocalLights::FirePulse)||!NorthlightLocalLights::valid(light))return {};
    const auto* type=metadata.find(light.sourceId);
    if(!type)return {};
    std::string_view asset=type->id;
    const auto slash=asset.find_last_of("/\\");
    if(slash!=asset.npos)asset.remove_prefix(slash+1);
    if(asset.size()<3||asset.substr(asset.size()-3)!=".m2")return {};
    asset.remove_suffix(3);
    const auto it=models.models.find(asset);
    if(it==models.models.end()||it->second.distance<=0)return {};
    const float power=std::max({light.diffuse[0],light.diffuse[1],light.diffuse[2]});
    if(!(power>0))return {};
    return Fire{{light.position[0],light.position[1],light.position[2]},
                   std::clamp(.48f*std::sqrt(power),.25f,.85f),it->second};
}

struct Catalogue {
    std::string loaded;
    NorthlightLightOverrides::Metadata metadata;
    Fires select(const Models* models,const std::string& root,const std::string& map,
                 const std::vector<NorthlightLocalLights::Light>& lights){
        Fires out;
        if(!models||models->models.empty()||lights.empty()||!NorthlightLocalLights::safeMap(map))return out;
        const auto path=root+"/"+map+".fgm";
        if(path!=loaded){
            metadata.clear();
            NorthlightLightOverrides::readMetadata(path,metadata);
            loaded=path;
        }
        if(!metadata.empty())for(const auto& light:lights)
            if(auto fire=classify(*models,metadata,light))out.push_back(*fire);
        return out;
    }
};

// The first four rows hold screen size, depth mapping, controls and ranges.
// Keep the nearest eight visible centres in forward depth order.
inline constexpr unsigned MaxHeatSources=8;
struct Frame {
    float data[4+MaxHeatSources+MaxHeatSources/4][4]{};
    NorthlightLocalLightScissor::View view;
    float nearZ;
    unsigned count=0;
    Frame(const NorthlightLocalLightScissor::View& camera,float nearPlane,float farPlane,
          float minDepth,float maxDepth,float seconds,bool lava,const Models* models)
        :view(camera),nearZ(nearPlane){
        if(!view.valid||!(nearPlane>0&&farPlane>nearPlane&&maxDepth>minDepth&&view.projY>0)){
            view.valid=false;
            return;
        }
        const float a=(maxDepth-minDepth)*farPlane/(farPlane-nearPlane);
        data[0][0]=float(view.fullW);data[0][1]=float(view.fullH);
        data[0][2]=1.f/view.fullW;data[0][3]=1.f/view.fullH;
        data[1][0]=minDepth+a;data[1][1]=-nearPlane*a;data[1][2]=float(view.projY);
        data[2][0]=seconds;data[2][1]=float(lava&&(!models||models->lavaDistance>0));
        data[3][0]=models?models->lavaDistance:65.f;
    }
    bool active() const {return view.valid&&(data[2][1]>0||count);}
    void addFire(const Options& options,const Fire& fire){
        if(options.*fire.category.enabled)project(fire.position.data(),fire.radius,fire.category.distance);
    }
    void add(const Models* models,const Options& options,std::string_view map,const Fires* fires){
        if(models&&options.burningScenery){
            for(const auto& source:models->fixed)if(source.map==map){
                // Lift the centre above the floor so the coals do not occlude their own plume.
                const float centre[]={source.position[0],source.position[1],source.position[2]+.25f};
                project(centre,source.radius,models->sceneryDistance);
            }
        }
        if(fires)for(const auto& fire:*fires)addFire(options,fire);
    }
private:
    float& fraction(unsigned i){return data[4+MaxHeatSources+i/4][i%4];}
    void project(const float* position,float radius,float distance){
        if(!view.valid||!(distance>0))return;
        const auto w=view.fullW,h=view.fullH;
        double d2=0;
        for(int i=0;i<3;++i){
            const double d=position[i]-view.eye[i];
            d2+=d*d;
        }
        if(d2>=distance*distance)return;
        double c[3]{};
        for(int i=0;i<3;++i)for(int j=0;j<3;++j)
            c[i]+=view.inverse[i][j]*(position[j]-view.eye[j]);
        if(c[2]<=std::max(0.6f,nearZ))return;
        const float x=float((.5+.5*view.projX*c[0]/c[2])*w);
        const float y=float((.5-.5*view.projY*c[1]/c[2])*h);
        if(!(x>=0&&x<w&&y>=0&&y<h))return;
        auto* rows=data+4;
        unsigned slot=0;
        while(slot<count&&rows[slot][2]<=c[2])++slot;
        if(slot==MaxHeatSources)return;
        count=std::min(count+1,MaxHeatSources);
        data[2][3]=float(count);
        for(unsigned i=count-1;i>slot;--i){
            std::memcpy(rows[i],rows[i-1],sizeof rows[i]);
            fraction(i)=fraction(i-1);
        }
        fraction(slot)=float(std::sqrt(d2)/distance);
        rows[slot][0]=x;rows[slot][1]=y;rows[slot][2]=float(c[2]);
        rows[slot][3]=std::min(.18f*h,float(.5*h*view.projY*radius/c[2]));
    }
};
}
