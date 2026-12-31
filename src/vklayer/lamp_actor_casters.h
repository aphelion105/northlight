#pragma once

#include "../gi/world_gi.h"
#include "../lights/point_light_shadow.h"
#include "../shadows/actor_shadow_selection.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

// Which actor draws join which faces of the lamp cubes. Pure: the layer reads the roots and records the passes
// (lamp_actor_shadow.inl).
namespace nlvk::lamp_actors {
// Every face replays its actors on the CPU.
constexpr unsigned FaceBudget=48;
// A placed model draws with its root at the placement's origin and with its rotation. Kept tight: someone sitting on a placed chair still casts.
constexpr float PlacedRadius=.25f,PlacedAxis=.01f;
// A model whose bounds come this close to the lamp counts as the lamp's own.
constexpr float LampModelMargin=.5f;
// The stream has no bounds, so a mount-sized box around the root stands in for the body.
constexpr float BodyRadius=2.5f,BodyBelow=1.5f,BodyAbove=5.f;
inline NorthlightGI::Vec3 bodyLow(const NorthlightGI::Vec3& root){return {root.x-BodyRadius,root.y-BodyRadius,root.z-BodyBelow};}
inline NorthlightGI::Vec3 bodyHigh(const NorthlightGI::Vec3& root){return {root.x+BodyRadius,root.y+BodyRadius,root.z+BodyAbove};}

// One draw or indirect sub-draw: `count` roots from `first` in Casters::roots.
struct Caster {size_t command=0;uint32_t sub=0;size_t first=0;uint32_t count=0;};
using Axes=std::array<float,9>;   // the world directions of a root's x, y and z, one after the other
struct Casters {std::vector<Caster> draws;std::vector<NorthlightGI::Vec3> roots;std::vector<Axes> axes;};

inline float squaredDistance(const NorthlightGI::Vec3& a,const NorthlightGI::Vec3& b){
    const float x=a.x-b.x,y=a.y-b.y,z=a.z-b.z;
    return x*x+y*y+z*z;
}
// True for an upright body in the camera's line of sight. The camera orbits the player, so that includes the player.
inline bool inSight(const NorthlightGI::Vec3& root,const NorthlightGI::Vec3& eye,const NorthlightGI::Vec3& forward){
    namespace S=NorthlightActorShadowSelection;
    for(unsigned step=0;step<=6;++step){
        const NorthlightGI::Vec3 at(root.x,root.y,root.z+S::SelfAxis*float(step)/6);
        const float along=(at.x-eye.x)*forward.x+(at.y-eye.y)*forward.y+(at.z-eye.z)*forward.z;
        if(along>=S::SelfMinT&&along<=S::SelfMaxT&&squaredDistance(at,eye)-along*along<=S::SelfRay*S::SelfRay)return true;
    }
    return false;
}
// True for whoever carries one of the lamps in `lit`: the light is inside their body box.
template<class Cubes> bool carriesLamp(const NorthlightGI::Vec3& root,const Cubes& lit){
    const auto low=bodyLow(root),high=bodyHigh(root);
    return std::any_of(lit.begin(),lit.end(),[&](const auto& cube){
        const auto& at=cube.light.position;
        return (cube.light.flags&NorthlightLocalLights::Attached)&&at[0]>=low.x&&at[0]<=high.x&&at[1]>=low.y&&at[1]<=high.y&&
            at[2]>=low.z&&at[2]<=high.z;
    });
}
// Keeps the draws within `radius` of the camera or of anyone in its line of sight. Counted from the camera alone, zooming out
// drops the player. `forward` has unit length. A torch's carrier stays at any distance: next to the light, their missing shadow
// shows from far away.
template<class Cubes> void limitRadius(Casters& casters,const NorthlightGI::Vec3& eye,const NorthlightGI::Vec3& forward,float radius,
                                       const Cubes& lit){
    if(radius<=0)return;
    std::vector<NorthlightGI::Vec3> centres{eye};
    // One body has many draws with the same root.
    for(const auto& root:casters.roots)if(squaredDistance(root,centres.back())>0&&inSight(root,eye,forward))centres.push_back(root);
    casters.draws.erase(std::remove_if(casters.draws.begin(),casters.draws.end(),[&](const Caster& draw){
        for(uint32_t k=0;k<draw.count;++k){
            const auto& root=casters.roots[draw.first+k];
            for(const auto& centre:centres)if(squaredDistance(root,centre)<=radius*radius)return false;
            if(carriesLamp(root,lit))return false;
        }
        return true;
    }),casters.draws.end());
}
// Removes the draws no lamp in `lit` can reach. Same range test as staticCasterFaces, so reach() finds the same faces.
template<class Cubes> void dropUnreachable(Casters& casters,const Cubes& lit){
    const NorthlightGI::Vec3* last=nullptr;
    bool lastInRange=false;
    const auto inRange=[&](const NorthlightGI::Vec3& root){
        // One body has many draws with the same root.
        if(last&&last->x==root.x&&last->y==root.y&&last->z==root.z)return lastInRange;
        last=&root;
        const auto low=bodyLow(root),high=bodyHigh(root);
        return lastInRange=std::any_of(lit.begin(),lit.end(),[&](const auto& cube){
            return !NorthlightPointShadow::recordOutsideSphere(low,high,cube.light,NorthlightPointShadow::FaceContentSphereMargin);
        });
    };
    casters.draws.erase(std::remove_if(casters.draws.begin(),casters.draws.end(),[&](const Caster& draw){
        return std::none_of(casters.roots.begin()+draw.first,casters.roots.begin()+draw.first+draw.count,inRange);
    }),casters.draws.end());
}
struct Box {NorthlightGI::Vec3 low,high;};
// Marks the boxes that may hold a body limitRadius and dropUnreachable keep, or one that limitRadius counts from. `roots` are the
// bodies already read. A box may miss its body's root, so it is grown first. One unusable box keeps them all: its body may be
// one that others are counted from.
template<class Cubes> std::vector<char> nearBoxes(const std::vector<Box>& boxes,const std::vector<NorthlightGI::Vec3>& roots,const NorthlightGI::Vec3& eye,
                                                  const NorthlightGI::Vec3& forward,float radius,const Cubes& lit){
    using NorthlightGI::Vec3;
    namespace S=NorthlightActorShadowSelection;
    constexpr float RootMargin=3.f;
    const auto grow=[](const Box& box,float below,float side,float above){
        return Box{Vec3(box.low.x-side,box.low.y-side,box.low.z-below),Vec3(box.high.x+side,box.high.y+side,box.high.z+above)};
    };
    std::vector<Box> grown;
    grown.reserve(boxes.size());
    for(const auto& box:boxes){
        const float x=box.high.x-box.low.x,y=box.high.y-box.low.y,z=box.high.z-box.low.z,longest=std::max({x,y,z});
        const float reach=std::fabs(box.low.x)+std::fabs(box.low.y)+std::fabs(box.low.z)+longest;
        if(!(x>=0&&y>=0&&z>=0&&longest>0&&std::isfinite(reach)))return std::vector<char>(boxes.size(),1);
        const float margin=RootMargin+longest/2;
        grown.push_back(grow(box,margin,margin,margin));
    }
    // Slab test of the camera's line of sight, over the bodies inSight() accepts.
    const auto watched=[&](const Box& box){
        const auto wide=grow(box,S::SelfRay,S::SelfRay,S::SelfRay+S::SelfAxis);
        const float from[3]={eye.x,eye.y,eye.z},along[3]={forward.x,forward.y,forward.z};
        const float low[3]={wide.low.x,wide.low.y,wide.low.z},high[3]={wide.high.x,wide.high.y,wide.high.z};
        float first=0,last=S::SelfMaxT;
        for(unsigned k=0;k<3;++k){
            if(std::fabs(along[k])<1e-6f){if(from[k]<low[k]||from[k]>high[k])return false;continue;}
            const float a=(low[k]-from[k])/along[k],b=(high[k]-from[k])/along[k];
            first=std::max(first,std::min(a,b));last=std::min(last,std::max(a,b));
        }
        return first<=last;
    };
    std::vector<char> out(boxes.size(),0);
    std::vector<Box> centres{{eye,eye}};
    if(radius>0){
        for(const auto& root:roots)if(inSight(root,eye,forward))centres.push_back({root,root});
        for(std::size_t i=0;i<grown.size();++i)if(watched(grown[i])){out[i]=1;centres.push_back(grown[i]);}
    }
    const auto closeBy=[&](const Box& box){
        return std::any_of(centres.begin(),centres.end(),[&](const Box& centre){
            const float x=std::max({box.low.x-centre.high.x,centre.low.x-box.high.x,0.f}),y=std::max({box.low.y-centre.high.y,centre.low.y-box.high.y,0.f}),
                        z=std::max({box.low.z-centre.high.z,centre.low.z-box.high.z,0.f});
            return x*x+y*y+z*z<=radius*radius;
        });
    };
    for(std::size_t i=0;i<grown.size();++i){
        if(out[i])continue;
        const auto body=grow(grown[i],BodyBelow,BodyRadius,BodyAbove);
        bool reached=false,carried=false;
        for(const auto& cube:lit){
            const auto& at=cube.light.position;
            reached=reached||!NorthlightPointShadow::recordOutsideSphere(body.low,body.high,cube.light,NorthlightPointShadow::FaceContentSphereMargin);
            carried=carried||((cube.light.flags&NorthlightLocalLights::Attached)&&at[0]>=body.low.x&&at[0]<=body.high.x&&
                              at[1]>=body.low.y&&at[1]<=body.high.y&&at[2]>=body.low.z&&at[2]<=body.high.z);
        }
        out[i]=reached&&(radius<=0||carried||closeBy(grown[i]));
    }
    return out;
}
using Placements=std::vector<NorthlightGI::WorldPlacementCoverage>;
// Adds the number of models it looked at to `tests`.
inline bool placed(const Placements& models,const NorthlightGI::Vec3& root,const Axes& axes,const NorthlightGI::Vec3& lamp,size_t& tests){
    const auto found=std::find_if(models.begin(),models.end(),[&](const auto& model){
        if(squaredDistance(model.translation,root)>PlacedRadius*PlacedRadius)return false;
        // The lamp's own model may swing. A missed match would block all the light.
        if(lamp.x>=model.low.x-LampModelMargin&&lamp.x<=model.high.x+LampModelMargin&&lamp.y>=model.low.y-LampModelMargin&&
           lamp.y<=model.high.y+LampModelMargin&&lamp.z>=model.low.z-LampModelMargin&&lamp.z<=model.high.z+LampModelMargin)return true;
        float scale=1;
        for(const float value:model.matrix)scale=std::max(scale,std::fabs(value));
        for(unsigned axis=0;axis<3;++axis)for(unsigned w=0;w<3;++w)
            if(!(std::fabs(axes[3*axis+w]-model.matrix[3*w+axis])<=PlacedAxis*scale))return false;
        return true;
    });
    tests+=size_t(found-models.begin())+(found!=models.end());
    return found!=models.end();
}

struct Lamp {
    unsigned slot=0,faces=0;            // faces: those any caster touches
    float score=0;
    size_t placementTests=0;            // placed models compared with a root
    std::vector<unsigned char> masks;   // per caster: the faces it touches
};
// `models` are the placed models already in the lamp's static cube. Drawing one again would let a lantern block its own light.
inline Lamp reach(const NorthlightLocalLights::Light& light,const Casters& casters,const Placements& models,unsigned resolution){
    Lamp lamp;
    float matrices[6][16];
    for(unsigned face=0;face<6;++face)
        if(!NorthlightPointShadow::faceMatrix(light.position,NorthlightPointShadow::CubeNear,light.attenuationEnd,face,matrices[face],resolution))return lamp;
    const NorthlightPointShadow::FaceClip clip(matrices);
    const NorthlightGI::Vec3 eye(light.position[0],light.position[1],light.position[2]);
    float nearest=std::numeric_limits<float>::max();
    // Consecutive draws often describe different parts of the same body.
    // Only the placement test depends on the axes. Both results belong to this lamp.
    const NorthlightGI::Vec3* previous=nullptr;
    const Axes* previousAxes=nullptr;
    unsigned touched=0;
    bool wasPlaced=false;
    lamp.masks.assign(casters.draws.size(),0);
    for(size_t i=0;i<casters.draws.size();++i){
        const auto& draw=casters.draws[i];
        unsigned mask=0;
        float distance=nearest;
        for(uint32_t k=0;k<draw.count;++k){
            const auto& root=casters.roots[draw.first+k];
            if(!previous||previous->x!=root.x||previous->y!=root.y||previous->z!=root.z){
                touched=NorthlightPointShadow::staticCasterFaces(clip,light,bodyLow(root),bodyHigh(root));
                previous=&root;
                previousAxes=nullptr;
            }
            if(!touched)continue;
            const auto& axes=casters.axes[draw.first+k];
            if(!previousAxes||*previousAxes!=axes){
                wasPlaced=placed(models,root,axes,eye,lamp.placementTests);
                previousAxes=&axes;
            }
            // An instanced draw cannot be split, so one placed instance keeps the whole draw out.
            if(wasPlaced){mask=0;break;}
            mask|=touched;distance=std::min(distance,squaredDistance(root,eye));
        }
        if(!mask)continue;
        lamp.masks[i]=static_cast<unsigned char>(mask);
        lamp.faces|=mask;nearest=distance;
    }
    if(lamp.faces)lamp.score=std::max({light.diffuse[0],light.diffuse[1],light.diffuse[2]})*light.attenuationEnd*light.attenuationEnd/(1.f+nearest);
    return lamp;
}
inline unsigned faceCount(unsigned mask){unsigned n=0;for(;mask;mask&=mask-1)++n;return n;}
// Clears the `drawn` flags admit() reads, for the lamps in `refreshed`. The others keep theirs until their own refresh.
template<class Cubes> void forgetDrawn(std::vector<bool>& drawn,unsigned slots,const Cubes& refreshed){
    drawn.resize(slots);
    for(const auto& cube:refreshed)drawn[cube.slot]=false;
}
// Keeps whole lamps within the budget, those that light an actor most first. The camera plays no part, so turning it
// never changes the set. A lamp in `drawn` last time wins close calls.
inline void admit(std::vector<Lamp>& lamps,const std::vector<bool>& drawn,unsigned budget=FaceBudget){
    const auto rank=[&](const Lamp& lamp){return lamp.score*(lamp.slot<drawn.size()&&drawn[lamp.slot]?1.25f:1.f);};
    std::stable_sort(lamps.begin(),lamps.end(),[&](const Lamp& a,const Lamp& b){return rank(a)>rank(b);});
    size_t kept=0;
    for(;kept<lamps.size();++kept){
        const unsigned faces=faceCount(lamps[kept].faces);
        if(faces>budget)break;
        budget-=faces;
    }
    lamps.resize(kept);
}

// The stock clip position (x, y, w, 1) to a cube face's clip position, column-major. `light` is relative to the camera:
// world coordinates in the thousands would cost the depth its precision.
template<class State> bool faceFromClip(const State& state,const float (&light)[3],float range,unsigned face,unsigned resolution,float (&matrix)[4][4]){
    float m[16];
    if(!NorthlightPointShadow::faceMatrix(light,NorthlightPointShadow::CubeNear,range,face,m,resolution))return false;
    const float scale[3]={1.f/state.projection.px,-1.f/state.projection.py,1.f};
    for(unsigned row=0;row<4;++row){
        for(unsigned axis=0;axis<3;++axis){
            float value=0;
            for(unsigned k=0;k<3;++k)value+=m[4*k+row]*state.inverseView[axis*4+k];
            matrix[axis][row]=value*scale[axis];
        }
        matrix[3][row]=m[12+row];
    }
    return true;
}
}
