// The layer's per-frame world state (migration plan groundwork G1): camera, view, sun, sky colours and map,
// read from client memory with the backend-neutral readers in src/world, plus the projection and fog the
// layer reads from the draw rows. vk_layer_northlight.cpp fills one FrameState per world pass.
#pragma once
#include "scenery_camera.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>
#ifdef _WIN32
#include "../world/world_context_x64_image.h"
#endif
#include "../world/world_camera_decode.h"
#include "../world/sky_lighting_decode.h"
#include "../world/stock_precipitation_x64.h"
#include "../world/stock_sky_cloud_x64.h"
#include "../sky/weather_memory.h"
#include "vklayer_logic.h"

namespace nlvk {

struct FrameState {
    unsigned long long serial=0;            // world passes read so far
    // The main world camera. Row vectors: p_view = (p_world, 1) * view, p_world = (p_view, 1) * inverseView.
    // View space is D3D's: x right, y up, z forward, the space the contact AO shaders reconstruct.
    bool camera=false;
    enum class Source {None,Stack,Basis} source=Source::None;   // the view stack, or the camera's basis vectors
    float view[16]={},inverseView[16]={},position[3]={};
    char map[64]={};
    // The outdoor light: direction towards the light (world space), direct and ambient colours, day fraction.
    bool sky=false;
    float lightDirection[3]={},direct[3]={},ambient[3]={},dayFraction=0;
    NorthlightUnlitReceiver::OutdoorLightHistory outdoorLightHistory;
    bool outdoorFog=false;
    bool submergedOutdoors=false;           // outdoorFog is off only because the camera is in a liquid
    float fogGround=0,storm=0;
    NorthlightX64World::StockSkyCloudBands cloudBands;
    NorthlightX64World::StockPrecipitationSample cloudWeather;
    // From the draw rows (vk_layer_northlight.cpp).
    bool projectionLive=false;Projection projection;
    float projectionRows[16]={};
    Fog fog;
    bool hazeInputs=false;  // projection and fog from one opaque draw executed in this world pass
    // The sign D3D9 reads as projection[2] for GIProbeAhead. In the layer's row layout (projectionAt) that term is row element [14].
    float handedness()const{return hazeInputs&&projectionRows[14]<0.f?-1.f:1.f;}
};

// The sky block read can fail for a few frames (the engine rewrites the block under the double read, or the block's own camera copy
// lags the camera) while the camera and map read fine, and every effect gated on the outdoor sky (haze, sun shadows, fog) would
// switch off with it. This keeps the last good sky for a bounded number of frames (1800: about 15 s at 120 frames/s) while the map
// is the same and the camera is within the sky block's own camera tolerance of where the sky was last read.
class SkyHold {
public:
    static constexpr unsigned long long HoldFrames=1800;
    // Call once per frame's world effects right after the world read. A good sky is remembered; a frame whose sky read failed gets
    // the held sky when it is still good. Returns whether the held sky was used.
    bool use(FrameState& s,unsigned long long serial){
        if(!s.camera){valid_=false;return false;}
        if(s.sky){held_=s;seen_=serial;valid_=true;return false;}
        if(valid_&&std::strncmp(held_.map,s.map,sizeof s.map)!=0)valid_=false;
        if(!valid_||serial-seen_>HoldFrames){valid_=false;return false;}
        float away=0;
        for(unsigned i=0;i<3;++i){const float d=s.position[i]-held_.position[i];away+=d*d;}
        const float range=NorthlightWmoContext::SkyCameraTolerance;
        if(!(away<=range*range))return false;
        s.sky=true;s.outdoorFog=held_.outdoorFog;
        std::memcpy(s.lightDirection,held_.lightDirection,sizeof s.lightDirection);
        std::memcpy(s.direct,held_.direct,sizeof s.direct);
        std::memcpy(s.ambient,held_.ambient,sizeof s.ambient);
        s.dayFraction=held_.dayFraction;s.fogGround=held_.fogGround;s.storm=held_.storm;
        s.cloudBands=held_.cloudBands;s.cloudWeather=held_.cloudWeather;
        return true;
    }
private:
    FrameState held_;
    unsigned long long seen_=0;
    bool valid_=false;
};

// The camera the client's draws of this frame were made with. A memory read during the world pass's recording can already
// return the next frame's camera: while it moves, the depth then belongs to the previous read. Vertex registers c0 and c1 of a
// world draw (rows shadowBaseOffset+17 and +18) are the world x and y rows of view x projection: x*px, y*py, z*A, z.
inline bool viewMatchesDrawRows(const float* view,const float (&rows)[2][4],const Projection& p,float tolerance=.002f){
    if(!(p.px>0.f&&p.py>0.f))return false;
    for(unsigned r=0;r<2;++r){
        const float* v=view+4*r;
        if(!(std::fabs(rows[r][0]/p.px-v[0])<=tolerance&&std::fabs(rows[r][1]/p.py-v[1])<=tolerance&&std::fabs(rows[r][3]-v[2])<=tolerance))return false;
    }
    return true;
}
// Only a world draw's rows hold the camera: each row of the view's rotation is a unit vector, and a draw outside the world
// camera (a UI or portrait model) holds identity rows.
inline bool drawRowsHoldCamera(const float (&rows)[2][4],const Projection& p){
    static const float identity[16]={1,0,0,0, 0,1,0,0};
    if(!(p.px>0.f&&p.py>0.f)||viewMatchesDrawRows(identity,rows,p,1e-4f))return false;
    for(unsigned r=0;r<2;++r){
        const float x=rows[r][0]/p.px,y=rows[r][1]/p.py,z=rows[r][3];
        if(!(std::fabs(x*x+y*y+z*z-1.f)<=.01f))return false;
    }
    return true;
}
// A placed building never moves, so the world matrix its draws give back is right only under the camera they were drawn with.
// Placements are learned from frames whose camera is certain. A steady turn makes every wrong camera look consistent too.
class BuildingPlacements {
public:
    static constexpr float Tolerance=.02f;
    void clear(){known_.clear();pending_.clear();}
    // How far the draws are from a known placement under this camera, infinity when none is known.
    float error(const BuildingRows* rows,unsigned count,const float* inverseView)const{
        float best=std::numeric_limits<float>::infinity();
        World world;
        for(unsigned i=0;i<count;++i)if(resolve(rows[i],inverseView,world))for(const auto& known:known_)best=std::min(best,difference(world,known));
        return best;
    }
    // The camera that puts one of the draws at a known placement, the nearest to `around` and within Reach of it.
    bool solve(const BuildingRows* rows,unsigned count,const float (&around)[3],float (&view)[16],float (&inverseView)[16])const{
        float least=Reach;
        for(unsigned i=0;i<count;++i)for(const auto& known:known_){
            float axes[3][3],at[3],away=0;
            bool rigid=true;
            for(unsigned k=0;k<3;++k){
                float length=0;
                for(unsigned j=0;j<3;++j){
                    axes[k][j]=0;
                    for(unsigned column=0;column<3;++column)axes[k][j]+=known.m[column][j]*rows[i].m[k][column];
                    length+=axes[k][j]*axes[k][j];
                }
                rigid=rigid&&std::fabs(length-1.f)<=.01f;
            }
            if(!rigid)continue;
            for(unsigned j=0;j<3;++j){
                at[j]=known.m[3][j];
                for(unsigned k=0;k<3;++k)at[j]-=rows[i].m[k][3]*axes[k][j];
                away=std::max(away,std::fabs(at[j]-around[j]));
            }
            if(!(away<least))continue;
            least=away;
            for(unsigned k=0;k<3;++k){
                float moved=0;
                for(unsigned j=0;j<3;++j){view[4*j+k]=inverseView[4*k+j]=axes[k][j];moved-=at[j]*axes[k][j];}
                view[12+k]=moved;inverseView[12+k]=at[k];view[4*k+3]=inverseView[4*k+3]=0;
            }
            view[15]=inverseView[15]=1;
        }
        return least<Reach;
    }
    void learn(const BuildingRows* rows,unsigned count,const float* inverseView){
        std::vector<World> seen;
        for(unsigned i=0;i<count;++i){
            World world;
            if(!resolve(rows[i],inverseView,world)||contains(known_,world))continue;
            // A lift or a ship gives a new matrix every frame.
            if(!contains(pending_,world)){seen.push_back(world);continue;}
            if(known_.size()==MaxKnown)known_.erase(known_.begin());
            known_.push_back(world);
        }
        pending_=std::move(seen);
    }
private:
    static constexpr size_t MaxKnown=16;
    static constexpr float Reach=1.f;   // yards
    struct World {float m[4][3];};   // the building's axes and origin in world space
    static bool resolve(const BuildingRows& rows,const float* inverseView,World& out){
        for(unsigned column=0;column<4;++column){
            float length=0;
            for(unsigned i=0;i<3;++i){
                float value=column==3?inverseView[12+i]:0.f;
                for(unsigned k=0;k<3;++k)value+=rows.m[k][column]*inverseView[4*k+i];
                out.m[column][i]=value;length+=value*value;
            }
            if(column<3&&!(std::fabs(length-1.f)<=.01f))return false;
        }
        return true;
    }
    static float difference(const World& a,const World& b){
        float most=0;
        for(unsigned column=0;column<4;++column)for(unsigned i=0;i<3;++i)
            most=std::max(most,std::fabs(a.m[column][i]-b.m[column][i])*(column<3?10.f:1.f));
        return most;
    }
    static bool contains(const std::vector<World>& list,const World& world){
        return std::any_of(list.begin(),list.end(),[&](const World& item){return difference(item,world)<=Tolerance;});
    }
    std::vector<World> known_,pending_;
};
// The largest difference between two views' rotations, per matrix entry.
inline float viewTurn(const float* a,const float* b){
    float most=0;
    for(unsigned i=0;i<12;++i)most=std::max(most,std::fabs(a[i]-b[i]));
    return most;
}
class DrawCameraHold {
public:
    static constexpr int Unmatched=-1,NoDraw=-2,Solved=4;
    // Call once per world read, after the projection: rows are this frame's c0 and c1, or null when no draw was read.
    // Returns 1 when they match the previous read, else 0 when they match this one, Unmatched when they match neither (WMO and M2
    // shaders never read c0 and c1, so their rows can hold an older draw's camera), NoDraw when there is nothing to compare.
    // Without a match the previous read is normally used too: the render thread runs a frame behind the memory read.
    // Building draws at a known placement decide before c0 and c1 do. They also recognise the read before the previous one (2)
    // and the last read they picked (3), which covers a run of reads of a camera that was never drawn.
    // When no read fits, the camera is worked out from a building at a known placement (Solved).
    int use(FrameState& s,const float (*rows)[2][4],const Projection* drawProjection=nullptr,const BuildingRows* buildings=nullptr,unsigned buildingCount=0,
            const SceneryCamera* scenery=nullptr){
        const Projection& projection=drawProjection?*drawProjection:s.projection;
        byRows_=byBuilding_=byScenery_=false;
        if(!s.camera){consecutive_=older_=picked_=stillOnStack_=false;still_=0;return NoDraw;}
        Read now{s.source,{},{},{},{}};
        std::memcpy(now.map,s.map,sizeof now.map);
        std::memcpy(now.view,s.view,sizeof now.view);std::memcpy(now.inverseView,s.inverseView,sizeof now.inverseView);
        std::memcpy(now.position,s.position,sizeof now.position);
        // A draw can still match the last read after a gap, but rotation alone cannot bridge maps.
        const bool sameMap=held_&&!std::strncmp(previous_.map,s.map,sizeof s.map);
        const bool follows=consecutive_&&sameMap;
        int age=NoDraw;
        if(rows&&(drawProjection||s.projectionLive)&&drawRowsHoldCamera(*rows,projection)){
            // The rows hold only the rotation. While the camera moves without turning both reads match; the read is
            // normally a frame ahead of the draws, so the previous one wins a tie (its position is the drawn one).
            if(sameMap&&viewMatchesDrawRows(previous_.view,*rows,projection))age=1;
            else if(viewMatchesDrawRows(s.view,*rows,projection))age=0;
            else age=Unmatched;
        }
        byRows_=age>=0;
        if(!follows){placements_.clear();older_=picked_=false;}
        still_=follows&&sameCamera(previous_,now)?still_+1:0;
        stillOnStack_=(still_&&stillOnStack_)||now.source==FrameState::Source::Stack;
        if(const int building=buildingAge(now,follows,buildings,buildingCount);building>=0){age=building;byBuilding_=true;}
        Read solved=now;
        // Placed models do the same out of sight of buildings. They need no learning.
        if(scenery&&!byBuilding_)if(const int seen=sceneryAge(*scenery,follows,solved);seen>=0){age=seen;byScenery_=true;}
        if(age<0&&follows){
            age=solve(buildings,buildingCount,solved,age);
            // Nothing to go by: the previous read, unless it jumped away from the last frame and this one did not.
            if(age<0&&viewTurn(previous_.view,lastDrawn_.view)>viewTurn(now.view,lastDrawn_.view)+.1f)age=0;
        }
        const Read drawn=age==Solved?solved:age==3?lastPicked_:age==2?beforePrevious_:age==1||(age<0&&follows)?previous_:now;
        lastDrawn_=drawn;
        if(byBuilding_||byScenery_||age==Solved){lastPicked_=drawn;picked_=true;}
        // Reads that stayed equal for this long cover the render thread's lag, but one has to come from the view stack: the
        // basis alone can stay on a pitch the game never draws. A solved camera teaches nothing, its rounding would add up.
        if(byBuilding_||(age!=Solved&&(byScenery_||(still_>=3&&stillOnStack_))))placements_.learn(buildings,buildingCount,drawn.inverseView);
        s.source=drawn.source;
        std::memcpy(s.view,drawn.view,sizeof s.view);std::memcpy(s.inverseView,drawn.inverseView,sizeof s.inverseView);
        std::memcpy(s.position,drawn.position,sizeof s.position);
        if(byRows_&&drawProjection){
            s.projection=*drawProjection;
            s.projectionLive=true;
        }
        beforePrevious_=previous_;older_=follows;
        previous_=now;held_=consecutive_=true;
        return age;
    }
    bool byRows()const{return byRows_;}           // c0 and c1 matched a read in the last call
    bool byBuilding()const{return byBuilding_;}   // building draws picked the read in the last call
    bool byScenery()const{return byScenery_;}     // placed models picked the read or gave the camera in the last call
private:
    struct Read {FrameState::Source source;float view[16],inverseView[16],position[3];char map[64];};
    static bool sameCamera(const Read& a,const Read& b){
        float moved=0;
        for(unsigned i=0;i<3;++i)moved=std::max(moved,std::fabs(a.position[i]-b.position[i]));
        return moved<=.002f&&viewTurn(a.view,b.view)<=1e-5f;   // the stack and the basis round differently
    }
    // Call with the current read, which becomes the solved camera when the result is Solved. A read that already has the solved
    // rotation is used as it is (its age): it is only slightly off, or the building moved (a lift). Otherwise returns unknown.
    int solve(const BuildingRows* rows,unsigned count,Read& read,int unknown)const{
        Read solved=read;
        if(!placements_.solve(rows,count,read.position,solved.view,solved.inverseView))return unknown;
        const Read* reads[3]={&read,&previous_,older_?&beforePrevious_:nullptr};
        for(const int age:{1,0,2})if(reads[age]&&viewTurn(solved.view,reads[age]->view)<=.002f)return age;
        std::memcpy(solved.position,solved.inverseView+12,sizeof solved.position);
        read=solved;
        return Solved;
    }
    // Same as solve(), from the placed models: the read that fits them best, or the camera they give.
    int sceneryAge(const SceneryCamera& scenery,bool follows,Read& read)const{
        const Read* reads[4]={&read,follows?&previous_:nullptr,follows&&older_?&beforePrevious_:nullptr,picked_?&lastPicked_:nullptr};
        int best=-1;
        SceneryCamera::Fit most{SceneryCamera::Needed-1,0};
        for(const int age:{1,0,2,3})if(reads[age]){
            const auto fit=scenery.fit(reads[age]->inverseView);
            if(fit.count>most.count||(best>=0&&fit.count==most.count&&fit.error<most.error-.002f)){most=fit;best=age;}
        }
        if(best>=0)return best;
        Read solved=read;
        if(!scenery.solve(read.position,solved.view,solved.inverseView))return -1;
        std::memcpy(solved.position,solved.inverseView+12,sizeof solved.position);
        read=solved;
        return Solved;
    }
    int buildingAge(const Read& now,bool follows,const BuildingRows* rows,unsigned count)const{
        const Read* reads[4]={&now,follows?&previous_:nullptr,follows&&older_?&beforePrevious_:nullptr,picked_?&lastPicked_:nullptr};
        int best=-1;
        float least=BuildingPlacements::Tolerance;
        for(const int age:{1,0,2,3})if(reads[age]){
            const float error=placements_.error(rows,count,reads[age]->inverseView);
            // Reads this close are the same camera as far as rounding can tell, and the previous one is the usual one.
            if(error<least-(best<0?0.f:.002f)){least=error;best=age;}
        }
        return best;
    }
    Read previous_{},beforePrevious_{};   // the last two raw reads
    Read lastPicked_{};                   // the last read building draws picked, valid while picked_
    Read lastDrawn_{};                    // the camera the last call gave back
    BuildingPlacements placements_;
    unsigned still_=0;   // calls in a row that read the same camera
    bool stillOnStack_=false,picked_=false;   // stillOnStack_: one of those reads came from the view stack
    bool held_=false,consecutive_=false,older_=false;   // consecutive_: previous_ is from the last call; older_: beforePrevious_ from the one before
    bool byRows_=false,byBuilding_=false,byScenery_=false;
};

enum class WorldRead {Ok,NoClient,NoVulkanDevice,Scene,AttachedCamera,View};
inline const char* worldReadName(WorldRead r){
    switch(r){
    case WorldRead::Ok:return "ok";
    case WorldRead::NoClient:return "client not verified";
    case WorldRead::NoVulkanDevice:return "no Vulkan Gx device in this client";
    case WorldRead::Scene:return "no world camera (loading or glue screen)";
    case WorldRead::AttachedCamera:return "camera attached to a transport";
    case WorldRead::View:return "view stack and camera basis both rejected";
    }
    return "unknown";
}

#ifdef _WIN32
// Reads the camera, map and sky into out (other fields untouched). get is bool(uintptr_t, void*, size_t).
// The view comes from the Gx view stack when its top is the world view; at other moments of the frame (UI,
// sky, a portrait) it is rebuilt from the camera's basis, with the side axis's sign learned from a stack read.
// reject receives decode()'s reason when both fail.
template<class Reader> WorldRead readWorldWith(Reader&& get,const NorthlightX64World::WorldImage& image,uintptr_t vulkanDeviceVtable,
                                               FrameState& out,NorthlightWorldCamera::Reject* reject=nullptr,NorthlightX64World::CloudLayout stockCloudBands={}){
    using namespace NorthlightX64World;
    out.camera=out.sky=out.outdoorFog=false;out.source=FrameState::Source::None;
    out.cloudBands={};out.cloudWeather={};
    if(!image.base)return WorldRead::NoClient;
    if(!vulkanDeviceVtable)return WorldRead::NoVulkanDevice;
    Scene scene;
    if(!readSceneWith(get,image,scene)||!std::memchr(scene.map,0,sizeof scene.map))return WorldRead::Scene;
    if(scene.transformed)return WorldRead::AttachedCamera;
    NorthlightWorldCamera::Camera camera;NorthlightWorldCamera::Diagnostics why;
    float stack[16];
    if(readViewWith(get,image,vulkanDeviceVtable,stack)&&NorthlightWorldCamera::decode(scene.pose,stack,1.f,camera,&why)){
        NorthlightWorldCamera::learnSideColumn(scene.pose,stack);
        out.source=FrameState::Source::Stack;
    }else if(NorthlightWorldCamera::decodeBasis(scene.pose,1.f,camera,&why))out.source=FrameState::Source::Basis;
    else{if(reject)*reject=why.reason;return WorldRead::View;}
    out.camera=true;
    std::memcpy(out.view,camera.view,sizeof out.view);
    std::memcpy(out.inverseView,camera.inverseView,sizeof out.inverseView);
    std::memcpy(out.position,camera.camera,sizeof out.position);
    std::memcpy(out.map,scene.map,sizeof out.map);
    unsigned char bytes[SkyVisible+sizeof(uint32_t)];
    NorthlightWmoContext::Lighting light;
    if(readSkyWith(get,image,bytes)&&
       NorthlightWmoContext::decodeSkyLighting(bytes,sizeof bytes,out.position,SkyDirection,SkyDirect,SkyAmbient,light)){
        out.sky=true;
        std::memcpy(out.lightDirection,light.lightDirection,sizeof out.lightDirection);
        std::memcpy(out.direct,light.direct,sizeof out.direct);
        std::memcpy(out.ambient,light.ambient,sizeof out.ambient);
        out.dayFraction=light.dayFraction;
        using NorthlightWmoContext::scalar;
        const float dx=scalar(bytes,SkyLightReference)-out.position[0];
        const float dy=scalar(bytes,SkyLightReference+4)-out.position[1];
        const float ground=scalar(bytes,SkyLightReference+8);
        const float weather=scalar(bytes,SkyWeatherIntensity);
        out.outdoorFog=NorthlightWmoContext::packed(bytes,SkyVisible)==1&&dx*dx+dy*dy<=160000.f&&
            std::abs(ground)<=100000.f&&weather>=0.f&&weather<=1.f;
        if(out.outdoorFog){
            out.fogGround=ground;out.storm=weather;
            if(stockCloudBands.valid())out.cloudBands=decodeStockSkyCloudBands(bytes,sizeof bytes,stockCloudBands);
        }
    }
    return WorldRead::Ok;
}

inline NorthlightX64World::StockPrecipitationStatus readStockWeather(NorthlightX64World::StockPrecipitationSample& sample){
    using namespace NorthlightX64World;
    const auto get=static_cast<bool(*)(uintptr_t,void*,size_t)>(read);
    static const auto source=stockPrecipitationSource(verifiedImage());
    return probeStockPrecipitation(get,source,sample);
}
#endif

// One frame of weather for the fog, the sky and the water: the client's own value if it can be read, else the counted draws.
// rain, snow: how much of a full storm the frame drew, 0 to 1.
inline NorthlightWeather::Sample weatherSample(float rain,float snow,const NorthlightWeatherMemory::Reading& client){
    using NorthlightWeather::Kind;
    NorthlightWeather::Sample sample;
    const float drawn=std::max(rain,snow);
    if(drawn>0.f)sample.kind=rain>=snow?Kind::Rain:Kind::Snow;
    sample.draws=drawn>0.f;
    sample.primitives=uint32_t(drawn*NorthlightWeather::kFullPrimitives+.5f);
    sample.memory=client.valid;sample.memoryKind=client.kind;sample.memoryIntensity=client.intensity;
    return sample;
}

// The weather for the view from below. The rain draws don't count there, so it comes from the client's own value.
class SubmergedWeather {
public:
    static constexpr uint64_t HoldMs=2000;
    // read: null if this frame's read failed. drawn: the weather seen in the draws, for clients whose value can't be read.
    NorthlightWeather::State update(const NorthlightX64World::StockPrecipitationSample* read,const NorthlightWeather::State& drawn,uint64_t now){
        if(read){last_={read->kind,read->intensity,1.f};readAt_=now;}
        else if(!readAt_||now-readAt_>HoldMs)return drawn;
        return last_;
    }
private:
    NorthlightWeather::State last_;
    uint64_t readAt_=0;
};

#ifdef _WIN32
// Cloud bands and weather come from one open renderer frame and one game update.
inline WorldRead readWorld(FrameState& out,NorthlightWorldCamera::Reject* reject=nullptr,bool cloudInputs=false){
    using namespace NorthlightX64World;
    const auto& image=verifiedImage();
    const auto get=static_cast<bool(*)(uintptr_t,void*,size_t)>(read);
    CloudLayout cloudBands{};
    StockPrecipitationSample early,current;
    if(cloudInputs&&image.cloudBands.valid()&&readStockWeather(early)==StockPrecipitationStatus::Ready)
        cloudBands=image.cloudBands;
    const auto result=readWorldWith(get,image.world,image.vulkanDeviceVtable,out,reject,cloudBands);
    if(out.cloudBands.valid&&readStockWeather(current)==StockPrecipitationStatus::Ready&&
       admitStockPrecipitation(early,current,early.frameSerial))out.cloudWeather=current;
    return result;
}
#endif

// The world grid debug view's Regs rows (world_grid.frag): src/core/effect_registers.h's camera rows (the
// projection, the viewport's depth range [0, depthMax] and the inverse view) and c7 = spacing, on (0 without
// a camera: nothing is drawn).
constexpr unsigned GridRows=NorthlightEffectRegisters::TargetSize+1;
inline void gridRows(const FrameState& s,const Projection& p,float depthMax,unsigned width,unsigned height,float spacing,float (*c)[4]){
    for(unsigned i=0;i<GridRows;++i)c[i][0]=c[i][1]=c[i][2]=c[i][3]=0.f;
    NorthlightEffectRegisters::cameraRows({width,height,p.px,p.py,p.nearZ,p.farZ,0.f,depthMax},s.inverseView,c);
    c[7][0]=spacing;c[7][1]=s.camera?1.f:0.f;
}

} // namespace nlvk
