#pragma once
#include "../gi/world_gi.h"
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace NorthlightMenuBackdrop {
// Shared BVH builder for menu backdrop shelter geometry (used by D3D11 ActorGeometry::build and vklayer menu_geometry.inl).
inline std::shared_ptr<const NorthlightGI::BVH> buildBvh(NorthlightGI::WorldScene&& scene,bool fast=false){
    if(scene.triangles.empty())return {};
    auto result=std::make_shared<NorthlightGI::BVH>();
    std::string error;
    return result->build(std::move(scene),error,fast)?result:nullptr;
}

inline std::shared_ptr<const NorthlightGI::BVH> buildTriangleBvh(const std::vector<NorthlightGI::Vec3>& positions,bool fast=true){
    using namespace NorthlightGI;
    if(positions.size()<3)return {};
    WorldScene scene;
    WorldMaterial mat;
    mat.width=1;mat.height=1;mat.rgba={255,255,255,255};
    mat.alphaCutoff=0;mat.addressU=mat.addressV=3;mat.albedo={1,1,1};
    const size_t tris=positions.size()/3;
    scene.vertices.reserve(tris*3);
    scene.triangles.reserve(tris);
    for(size_t i=0;i<tris;++i){
        const Vec3 &a=positions[i*3],&b=positions[i*3+1],&c=positions[i*3+2];
        const Vec3 normal=normalized(cross(b-a,c-a));
        if(!std::isfinite(dot(normal,normal))||dot(normal,normal)<.5f)continue;
        const unsigned start=unsigned(scene.vertices.size());
        scene.vertices.push_back({a,normal,0.f,0.f});
        scene.vertices.push_back({b,normal,0.f,0.f});
        scene.vertices.push_back({c,normal,0.f,0.f});
        scene.triangles.push_back({start,start+1,start+2,0u});
    }
    if(scene.triangles.empty())return {};
    scene.materials.push_back(std::move(mat));
    return buildBvh(std::move(scene),fast);
}
}
