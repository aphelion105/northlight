// The whitelist is read at startup. A malformed file disables only model
// shimmer, keeping lava and the weather lens independent.
using ShimmerModels=nlvk::AoSettings::ShimmerModels;
// Fixed scenery uses map coordinates in yards. It never enters the lighting catalogue.
bool parseFixedHeat(NorthlightLightOverrides::detail::JsonParser& json,ShimmerModels::FixedSource& source){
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

bool parseShimmerModels(const std::string& text,ShimmerModels& models){
    using Options=nlvk::AoSettings::HeatShimmer;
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
                if(!models.models.emplace(name,ShimmerModels::Category{choice->second,distance}).second)return false;
        }while(json.consume(','));
        if(!json.consume('}'))return false;
    }
    json.skipSpace();
    return json.pos==text.size();
}

std::shared_ptr<const ShimmerModels> loadShimmerModels(const std::filesystem::path& root){
    try{
        const auto file=NorthlightSettings::readImage(root/"northlight-heat-shimmer.json");
        auto models=std::make_shared<ShimmerModels>();
        if(file.exists&&parseShimmerModels(file.raw,*models))return models;
    }catch(const std::exception&){}
    logf("Heat shimmer: missing or invalid northlight-heat-shimmer.json, model shimmer disabled");
    return {};
}

float shimmerDistance(std::string_view asset,const nlvk::AoSettings& settings){
    const auto slash=asset.find_last_of("/\\");
    if(slash!=asset.npos)asset.remove_prefix(slash+1);
    if(asset.size()<3||asset.substr(asset.size()-3)!=".m2")return 0.f;
    asset.remove_suffix(3);
    const auto& models=settings.shimmerModels->models;
    const auto it=models.find(asset);
    return it!=models.end()&&(settings.shimmer.*(it->second.enabled))?it->second.distance:0.f;
}

bool nearbyFixedHeat(const nlvk::FrameState& state,const nlvk::AoSettings& settings){
    if(!settings.shimmerModels||!settings.shimmer.burningScenery)return false;
    for(const auto& source:settings.shimmerModels->fixed){
        if(source.map!=state.map)continue;
        float d2=0;
        for(int i=0;i<3;++i){
            const float delta=source.position[i]-state.position[i];
            d2+=delta*delta;
        }
        if(d2<settings.shimmerModels->sceneryDistance*settings.shimmerModels->sceneryDistance)return true;
    }
    return false;
}

// Match fires[8] and fireFraction[2] in heat_shimmer.frag. Both fixed
// sources and classified flames share the eight closest screen positions.
constexpr unsigned MaxHeatSources=8;
unsigned heatFireRows(Device* dev,const nlvk::FrameState& state,unsigned w,unsigned h,bool exposure,
                      const nlvk::AoSettings& settings,float (*rows)[4]){
    const auto view=catalogueLampView(state,w,h);
    if(!view.valid)return 0;
    unsigned count=0;
    // Two extra rows store each plume's fraction of its configured range.
    auto fraction=[&](unsigned i)->float&{return rows[MaxHeatSources+i/4][i%4];};
    auto project=[&](const float* position,float radius,float distance){
        double d2=0;
        for(int i=0;i<3;++i){
            const double d=position[i]-view.eye[i];
            d2+=d*d;
        }
        if(d2>=distance*distance)return;
        double c[3]{};
        for(int i=0;i<3;++i)for(int j=0;j<3;++j)
            c[i]+=view.inverse[i][j]*(position[j]-view.eye[j]);
        if(c[2]<=std::max(0.6f,state.projection.nearZ))return;
        const float x=float((.5+.5*view.projX*c[0]/c[2])*w);
        const float y=float((.5-.5*view.projY*c[1]/c[2])*h);
        if(!(x>=0&&x<w&&y>=0&&y<h))return;
        unsigned slot=0;
        while(slot<count&&rows[slot][2]<=c[2])++slot;
        if(slot==MaxHeatSources)return;
        count=std::min(count+1,MaxHeatSources);
        for(unsigned i=count-1;i>slot;--i){
            std::memcpy(rows[i],rows[i-1],sizeof rows[i]);
            fraction(i)=fraction(i-1);
        }
        fraction(slot)=float(std::sqrt(d2)/distance);
        rows[slot][0]=x;rows[slot][1]=y;rows[slot][2]=float(c[2]);
        rows[slot][3]=std::min(.18f*h,float(.5*h*view.projY*radius/c[2]));
    };
    if(settings.shimmer.burningScenery){
        for(const auto& source:settings.shimmerModels->fixed)if(source.map==state.map){
            // Lift the centre above the floor so the coals do not occlude their own plume.
            const float centre[]={source.position[0],source.position[1],source.position[2]+.25f};
            project(centre,source.radius,settings.shimmerModels->sceneryDistance);
        }
    }
    if(!settings.lights.on||!settings.lights.limit||settings.shimmerModels->models.empty())return count;
    std::shared_ptr<const NorthlightLightOverrides::Metadata> metadata;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        const auto& lamps=dev->catalogueLamps;
        if(lamps.metadataMap!=state.map||!lamps.metadataCache)return count;
        metadata=lamps.metadataCache;
    }
    std::shared_ptr<const nlvk::LensFires> fires;
    {
        auto& weather=dev->weatherLens;
        std::lock_guard<std::mutex> guard(weather.lock);
        ensureLensWorld(weather);
        if(weather.world)fires=weather.world->update(state.map,state.position,fixtureClockMs(),exposure,settings.shimmerModels->catalogueDistance).fires;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        if(weather.world&&getenv("NORTHLIGHT_TEST_HEAT_WAIT")){
            for(unsigned i=0;i<500&&!fires;++i){
                Sleep(1);
                fires=weather.world->update(state.map,state.position,fixtureClockMs(),exposure,settings.shimmerModels->catalogueDistance).fires;
            }
        }
#endif
    }
    if(!fires)return count;
    for(const auto& light:*fires){
        const auto* type=metadata->find(light.sourceId);
        const float distance=type?shimmerDistance(type->id,settings):0.f;
        if(distance<=0)continue;
        const float power=std::max({light.diffuse[0],light.diffuse[1],light.diffuse[2]});
        if(!(power>0))continue;
        const float radius=std::clamp(.48f*std::sqrt(power),.25f,.85f);
        project(light.position,radius,distance);
    }
    return count;
}

void drawHeatShimmer(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                     const nlvk::AoSettings& s,VkViewport viewport,const HostTarget* lava,const HostTarget* otherLiquids,
                     const HostTarget& effect,const HostTarget* names,bool exposure){
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(getenv("NORTHLIGHT_VKLAYER_MAGMA_RECEIVER_VIEW"))return;
#endif
    const auto w=frame.world.key.w,h=frame.world.key.h;
    float rows[10+MaxHeatSources+MaxHeatSources/4][4]{};
    const unsigned count=s.shimmerModels&&s.shimmer.fires()?
        heatFireRows(dev,state,w,h,exposure,s,rows+10):0;
    if(!lava&&!count)return;
    if(!lava)viewport={0,0,float(w),float(h),0,s.depthMax};
    tideglassViewRows(rows,state,viewport,w,h);
    rows[8][0]=s.shimmerModels?s.shimmerModels->lavaDistance:65.f;
    rows[9][0]=nlvk::liquidSeconds(lava?s.water->config.testSeconds:-1.f,fixtureClockMs());
    rows[9][1]=float(lava!=nullptr);rows[9][2]=float(names!=nullptr);rows[9][3]=float(count);
    const auto family=lava?nlvk::Family::Tideglass:nlvk::Family::Lights;
    const auto* scene=hostSceneCopy(dev,cb,frame,family);
    if(!scene)return;
    HostPass pass;
    pass.name="heat shimmer";pass.code=heat_shimmer_frag_spv;pass.bytes=sizeof heat_shimmer_frag_spv;
    pass.rows=rows;pass.rowCount=std::size(rows);
    pass.textures[0]={scene->view,true};
    pass.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[2]={effect.view};
    pass.textures[3]={lava?lava->view:effect.view};
    pass.textures[4]={names?names->view:effect.view};
    pass.textures[5]={otherLiquids?otherLiquids->view:effect.view};
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(hostDraw(dev,cb,frame,pass,family)){
        static std::atomic<bool> logged{};
        if(!logged.exchange(true))logf("HEATSHIMMER active lava=%d fires=%u",int(lava!=nullptr),count);
        record(cb,"NORTHLIGHT_HEAT_SHIMMER_PASS");
    }
}
