#pragma once
#include "host_liquid.h"
#include "frame/reflection_object.h"
#include "render/ripple_grid.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace NorthlightTideglassX64 {
inline float goldenHour(float dayFraction) {
    // Stock Sun/Moon selection boundaries, shared by the source-linked x64 renderers.
    constexpr float dayStart = 0.2013889f, dayEnd = 0.9236111f;
    constexpr float insideDay = 0.042f;
    const auto bump = [dayFraction](float centre) {
        constexpr float width = 0.065f;
        const float t = std::clamp(1.f - std::abs(dayFraction - centre) / width, 0.f, 1.f);
        return t * t * (3.f - 2.f * t);
    };
    return std::max(bump(dayStart + insideDay), bump(dayEnd - insideDay));
}

inline WaterHostLiquidKind liquidKind(int bank){
    switch(bank){
        case 0:case 1:return WaterHostLiquidWater;
        case 2:return WaterHostLiquidMagma;
        case 3:return WaterHostLiquidSlime;
        default:return WaterHostLiquidUnknown;
    }
}
struct Ship {
    std::uintptr_t identity=0;
    float position[3]={},speed=0;
    // Its pose, when the client's transport layout is verified (display is then nonzero):
    // GUID, GameObject display, route time and world matrix with scale (row vectors).
    std::uint64_t guid=0;
    std::uint32_t display=0,routeTime=0;
    float transform[16]={};
    // Known to the object manager, so on the current map whether or not the client moves it.
    bool known=false;
};
struct Material {
    std::uintptr_t texture=0;
    WaterHostLiquidKind kind=WaterHostLiquidUnknown;
    int ramp=-1;
};
struct Inputs {
    std::int32_t mapId=-1;
    std::uint32_t zoneId=0,modelMilliseconds=0;
    std::uint32_t skyPalette[6]{};
    bool skyPaletteKnown=false;
    WaterHostLiquidKind camera=WaterHostLiquidUnknown;
    unsigned cameraId=0;
    float depth=0;
    std::array<Ship,16> ships{};
    std::array<Material,256> materials{};
    unsigned shipCount=0,materialCount=0;
    // Poses a source-linked client gives directly. They need no route proof.
    unsigned transportCount=0;
    ReflectionObject transports[kMaxReflectionObjects]{};
    // Layout groups found (1 liquid, 2 materials, 4 ships, 8 poses, 32 type 11 transports, 64 object manager)
    // and the transports the last object table walk kept.
    unsigned layout=0,knownTransports=0;
    Material material(std::uintptr_t texture)const{
        Material found{};
        for(unsigned i=0;i<materialCount;++i){
            const auto& candidate=materials[i];
            if(candidate.texture!=texture)continue;
            if(found.texture&&(candidate.kind!=found.kind||candidate.ramp!=found.ramp))return {};
            found=candidate;
        }
        return found;
    }
};

// What disturbs the ripples, from where the model draws of a frame put their roots. A draw carries no unit id, so each
// contact is matched to the nearest one of the frame before.
class Contacts {
    struct Track {
        float at[3]={};
        unsigned seen=0;
        bool moved=false;
        ripples::UnitMotion unit;
        ripples::UnitPulses pulses;
    };
    struct Contact {unsigned liquid=0;float distance=0;WaterMover mover{};};
    std::vector<Track> tracks;
    std::vector<Contact> contacts;
    static float flat(const float* a,const float* b){return std::hypot(a[0]-b[0],a[1]-b[1]);}
public:
    // A track without a draw for this long is gone.
    static constexpr unsigned ForgetMs=500;
    // Weapons, mounts and riders have roots of their own. The lowest one within this many yards stands for them all.
    static constexpr float BodyRadius=1.f;
    struct Surface {unsigned liquid=0;float height=0;};   // liquid: 0 none, otherwise the liquid archive's kind

    void reset(){tracks.clear();contacts.clear();}

    // surfaceAt(position) gives the liquid surface nearest to a position.
    template<class SurfaceAt> void sample(const float* roots,std::size_t count,const float* camera,unsigned now,SurfaceAt surfaceAt){
        contacts.clear();
        std::vector<const float*> roundCamera;
        for(std::size_t i=0;i<count;++i){
            const float* root=roots+3*i;
            if(std::all_of(root,root+3,[](float v){return std::isfinite(v);})&&flat(root,camera)<=ripples::kMoverRange)roundCamera.push_back(root);
        }
        std::sort(roundCamera.begin(),roundCamera.end(),[](const float* a,const float* b){return a[2]<b[2];});
        std::vector<const float*> bodies;
        for(const float* root:roundCamera)
            if(std::none_of(bodies.begin(),bodies.end(),[&](const float* body){return flat(root,body)<BodyRadius;}))bodies.push_back(root);

        tracks.erase(std::remove_if(tracks.begin(),tracks.end(),[&](const Track& t){return now-t.seen>ForgetMs;}),tracks.end());
        struct Pair {float distance;std::size_t body,track;};
        std::vector<Pair> pairs;
        for(std::size_t b=0;b<bodies.size();++b)for(std::size_t t=0;t<tracks.size();++t){
            const float distance=std::hypot(flat(bodies[b],tracks[t].at),bodies[b][2]-tracks[t].at[2]);
            if(distance<=std::min(.5f+40.f*float(now-tracks[t].seen)*.001f,5.f))pairs.push_back({distance,b,t});
        }
        std::sort(pairs.begin(),pairs.end(),[](const Pair& a,const Pair& b){return a.distance<b.distance;});
        constexpr std::size_t none=~std::size_t(0);
        std::vector<std::size_t> matched(bodies.size(),none);
        std::vector<char> taken(tracks.size());
        for(const auto& pair:pairs)if(matched[pair.body]==none&&!taken[pair.track]){matched[pair.body]=pair.track;taken[pair.track]=1;}

        for(std::size_t b=0;b<bodies.size();++b){
            const float* body=bodies[b];
            if(matched[b]==none){
                matched[b]=tracks.size();
                Track added;
                std::copy(body,body+3,added.unit.position);
                added.unit.seen=now;
                tracks.push_back(added);
            }
            Track& track=tracks[matched[b]];
            std::copy(body,body+3,track.at);
            track.seen=now;
            ripples::TrackUnit(track.unit,body,now);
            // Posts, buoys and other props are drawn like units. Only what has moved makes rings.
            track.moved=track.moved||track.unit.speed>ripples::kMovingSpeed;
            if(!track.moved)continue;
            const Surface surface=surfaceAt(body);
            if(!surface.liquid||!(body[2]>surface.height-ripples::kContactBelow&&body[2]<surface.height+ripples::kContactAbove))continue;
            const auto mover=ripples::UnitMover(body,track.unit.speed,track.unit.verticalSpeed,track.unit.heading,{},now,track.pulses);
            if(mover.strength!=0.f)contacts.push_back({surface.liquid,flat(body,camera),mover});
        }
        std::sort(contacts.begin(),contacts.end(),[](const Contact& a,const Contact& b){return a.distance<b.distance;});
    }
    template<class Window> void sampleWindow(const float* roots,std::size_t count,const float* camera,unsigned now,const Window& window){
        sample(roots,count,camera,now,[&](const float* at){
            const auto liquid=window.sample(at[0],at[1],at[2]);
            return Surface{liquid.kind,liquid.surface};
        });
    }
    // The nearest contacts of the last sample in one liquid.
    int movers(unsigned liquid,WaterMover (&out)[kWaterMaxMovers])const{
        int count=0;
        for(const auto& contact:contacts)if(contact.liquid==liquid&&count<kWaterMaxMovers)out[count++]=contact.mover;
        return count;
    }
};

// Where and over what a ripple grid was last stepped.
struct RippleView {
    char map[64]={};
    unsigned width=0,height=0;
    // Why the waves of an earlier view cannot go on in this one, or null when they can.
    const char* breaks(const RippleView& earlier,double seconds)const{
        if(std::strcmp(map,earlier.map))return "map";
        if(width!=earlier.width||height!=earlier.height)return "resize";
        return seconds>5.?"gap":nullptr;
    }
};

class Wakes {
    struct Track {
        Ship ship{};
        float heading[2]={};
        unsigned seen=0,lastSailing=0;
        float sailingSpeed=0;
        struct Point {float x,y,speed;unsigned tick;};
        std::array<Point,kWaterBoatTrailPoints-1> trail{};
        unsigned count=0;
    };
    std::array<Track,16> tracks{};
    static float distance(float x,float y){return x*x+y*y;}
public:
    void reset(){tracks={};}
    void sample(const Inputs& inputs, unsigned now, WaterFrameValues& output){
        constexpr unsigned settleTime=45000;
        constexpr float speedThreshold=.6f;
        for(auto& track:tracks){
            if(track.ship.identity&&now-track.seen>4000&&
               (!track.sailingSpeed||now-track.lastSailing>settleTime))track={};
        }
        for(unsigned i=0;i<inputs.shipCount;++i){
            const auto& ship=inputs.ships[i];
            if(!ship.identity||!std::isfinite(ship.speed)||ship.speed<0||ship.speed>200||
               !std::all_of(ship.position,ship.position+3,[](float v){return std::isfinite(v)&&std::fabs(v)<100000.f;}))continue;
            const float cameraX=ship.position[0]-output.cameraPosition[0],cameraY=ship.position[1]-output.cameraPosition[1];
            if(distance(cameraX,cameraY)>600.f*600.f)continue;
            auto track=std::find_if(tracks.begin(),tracks.end(),[&](const Track& t){return t.ship.identity==ship.identity;});
            if(track==tracks.end())track=std::find_if(tracks.begin(),tracks.end(),[](const Track& t){return !t.ship.identity;});
            if(track==tracks.end())continue;
            const float dx=ship.position[0]-track->ship.position[0],dy=ship.position[1]-track->ship.position[1];
            const float movement=distance(dx,dy);
            if(!track->ship.identity||now-track->seen>4000||movement>80.f*80.f||
               std::fabs(ship.position[2]-track->ship.position[2])>20.f)*track={};
            else if(movement>.000001f&&ship.speed>=speedThreshold){
                const float length=std::sqrt(movement);
                track->heading[0]=dx/length;track->heading[1]=dy/length;
                if(!track->count||distance(ship.position[0]-track->trail[0].x,ship.position[1]-track->trail[0].y)>=64.f){
                    track->count=std::min<unsigned>(track->count+1,track->trail.size());
                    std::move_backward(track->trail.begin(),track->trail.begin()+track->count-1,track->trail.begin()+track->count);
                    track->trail[0]={track->ship.position[0],track->ship.position[1],ship.speed,track->seen};
                }
            }
            track->ship=ship;track->seen=now;
            if(ship.speed>=speedThreshold&&distance(track->heading[0],track->heading[1])>=.5f){
                track->lastSailing=now;
                track->sailingSpeed=ship.speed;
            }
        }
        // The bow wake ages with the trail even when the hull is stopped or leaves the visible set.
        auto emit=[&](const Track& track, bool sailing){
            if(output.boatCount==kWaterMaxBoats||!track.sailingSpeed||now-track.lastSailing>settleTime)return;
            const auto& ship=track.ship;
            if(distance(ship.position[0]-output.cameraPosition[0],ship.position[1]-output.cameraPosition[1])>600.f*600.f)return;
            const float since=float(now-track.lastSailing)*.001f;
            const float fade=track.seen==now?4.f:1.f;
            auto& boat=output.boats[output.boatCount++];
            boat.trailCount=0;
            std::copy_n(ship.position,3,boat.position);
            std::copy_n(track.heading,2,boat.direction);
            boat.speed=sailing?ship.speed:track.sailingSpeed*std::max(0.f,1.f-since/fade);
            boat.trail[boat.trailCount++]={ship.position[0],ship.position[1],since,track.sailingSpeed};
            for(unsigned j=0;j<track.count;++j){
                const auto& point=track.trail[j];
                if(track.lastSailing-point.tick>30000)break;
                boat.trail[boat.trailCount++]={point.x,point.y,float(now-point.tick)*.001f,point.speed};
            }
        };
        for(const auto& track:tracks)
            if(track.seen==now&&track.ship.speed>=speedThreshold)emit(track,true);
        for(const auto& track:tracks)
            if(track.seen!=now||track.ship.speed<speedThreshold)emit(track,false);
    }
};

// The client advances a transport's route time and pose only while its route is on the
// current map. A ship whose route time moved within the last second is here; one sighting
// cannot tell a moving route from a held one. A ship the object manager knows is here without that proof.
class Transports {
    struct Route {std::uint64_t guid=0;std::uint32_t time=0;unsigned moved=0,seen=0;bool changed=false;};
    std::array<Route,16> routes{};
public:
    struct Stats {unsigned posed=0,tracked=0,moving=0,inRange=0;float nearest=-1;std::uint32_t display=0;} stats;
    void reset(){routes={};stats={};}
    // The transports on this map near the camera, with their current poses.
    unsigned select(const Inputs& inputs,unsigned now,const float* camera,ReflectionObject (&out)[kMaxReflectionObjects]){
        unsigned count=0;
        stats={};
        for(unsigned i=0;i<inputs.transportCount&&count<kMaxReflectionObjects;++i)out[count++]=inputs.transports[i];
        for(auto& route:routes)if(route.guid&&now-route.seen>4000)route={};
        for(unsigned i=0;i<inputs.shipCount;++i){
            const auto& ship=inputs.ships[i];
            if(!ship.guid||!ship.display)continue;
            ++stats.posed;
            const float dx=ship.transform[12]-camera[0],dy=ship.transform[13]-camera[1];
            const float distance=std::sqrt(dx*dx+dy*dy);
            if(stats.nearest<0||distance<stats.nearest){stats.nearest=distance;stats.display=ship.display;}
            if(!ship.known){
                auto route=std::find_if(routes.begin(),routes.end(),[&](const Route& r){return r.guid==ship.guid;});
                if(route==routes.end()){
                    route=std::find_if(routes.begin(),routes.end(),[](const Route& r){return !r.guid;});
                    if(route!=routes.end())*route={ship.guid,ship.routeTime,0,now,false};
                    continue;
                }
                route->seen=now;
                ++stats.tracked;
                if(route->time!=ship.routeTime){route->time=ship.routeTime;route->moved=now;route->changed=true;}
                if(!route->changed||now-route->moved>=1000)continue;
            }
            ++stats.moving;
            if(distance>kReflectionObjectRange)continue;
            ++stats.inRange;
            if(count==kMaxReflectionObjects)continue;
            auto& object=out[count++];
            object.identity=ship.guid;object.display=ship.display;
            std::copy_n(ship.transform,16,object.transform);
        }
        return count;
    }
    void sample(const Inputs& inputs,unsigned now,WaterHostWorldFrame& frame){
        static_assert(kWaterHostMaxReflectionObjects>=kMaxReflectionObjects);
        ReflectionObject objects[kMaxReflectionObjects];
        frame.reflectionObjectCount=select(inputs,now,frame.values.cameraPosition,objects);
        for(unsigned i=0;i<frame.reflectionObjectCount;++i){
            auto& object=frame.reflectionObjects[i];
            object.identity=objects[i].identity;object.display=objects[i].display;
            std::copy_n(objects[i].transform,16,object.transform);
        }
    }
};
}
