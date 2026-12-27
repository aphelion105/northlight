#pragma once
#include "d3d11_geometry_jobs.h"
#include "world_gi.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace nl11 {
// A completed stream-output readback. Each source triangle has four
// coverage samples, in the same order as the material's colour texels.
struct ActorPacket {
    static constexpr size_t Grain=1024;
    struct Vertex { NorthlightGI::Vec3 p; uint32_t rgb; };
    struct Batch { unsigned first,count; };
    std::vector<Vertex> vertices;
    std::vector<uint16_t> coverage;
    std::vector<Batch> batches;

    NorthlightGI::WorldScene decode(NorthlightJobs::System *pool) const {
        using namespace NorthlightGI;
        struct Patch {
            Vec3 normal;
            unsigned samples=0,triangle=0,material=0,pixel=0;
        };
        std::vector<Patch> patches(vertices.size()/4);
        auto ranges=[&](const auto& work) {
            if (pool) NorthlightJobs::parallelFloatRanges(*pool,patches.size(),Grain,work);
            else work(0,patches.size());
        };
        ranges([&](size_t first,size_t end) {
            for (size_t i=first;i<end;++i) {
                const auto *v=vertices.data()+4*i;
                const auto *z=coverage.data()+4*i;
                if (std::all_of(z,z+4,[](uint16_t depth){return depth==65535;})) continue;
                const Vec3 normal=normalized(cross(v[1].p-v[0].p,v[2].p-v[0].p));
                if (!std::isfinite(dot(normal,normal)) || dot(normal,normal)<.5f) continue;
                unsigned samples=0;
                for (unsigned j=0;j<4;++j) samples+=z[j]!=65535;
                patches[i]={normal,samples};
            }
        });
        // Assign offsets in draw order. Empty batches have no material and
        // uncovered samples keep their white texels in a nonempty batch.
        WorldScene scene;
        unsigned triangles=0;
        for (const auto batch:batches) {
            const unsigned before=triangles;
            for (unsigned i=0;i<batch.count;++i) {
                auto &patch=patches[batch.first+i];
                patch.triangle=triangles;
                patch.material=unsigned(scene.materials.size());
                patch.pixel=4*i;
                triangles+=patch.samples;
            }
            if (before==triangles) continue;
            WorldMaterial mat;
            mat.width=std::min(256u,batch.count*4); mat.height=(batch.count*4+mat.width-1)/mat.width;
            mat.rgba.resize(size_t(mat.width)*mat.height*4,255);
            mat.alphaCutoff=0; mat.addressU=mat.addressV=3; mat.albedo={1,1,1};
            scene.materials.push_back(std::move(mat));
        }
        scene.triangles.resize(triangles);
        scene.vertices.resize(3*triangles);
        ranges([&](size_t first,size_t end) {
            constexpr unsigned indices[4][3]={{0,3,5},{3,1,4},{5,4,2},{3,4,5}};
            for (size_t i=first;i<end;++i) {
                const auto &patch=patches[i];
                if (!patch.samples) continue;
                const auto *v=vertices.data()+4*i;
                auto &mat=scene.materials[patch.material];
                const Vec3 points[]={v[0].p,v[1].p,v[2].p,(v[0].p+v[1].p)*.5f,(v[1].p+v[2].p)*.5f,(v[2].p+v[0].p)*.5f};
                unsigned triangle=patch.triangle;
                for (unsigned j=0;j<4;++j) if (coverage[4*i+j]!=65535) {
                    unsigned pixel=patch.pixel+j; auto *rgba=mat.rgba.data()+pixel*4;
                    rgba[0]=uint8_t(v[j].rgb); rgba[1]=uint8_t(v[j].rgb>>8); rgba[2]=uint8_t(v[j].rgb>>16);
                    float u=(float(pixel%mat.width)+.5f)/mat.width,w=(float(pixel/mat.width)+.5f)/mat.height;
                    unsigned start=3*triangle;
                    for (unsigned k=0;k<3;++k) scene.vertices[start+k]={points[indices[j][k]],patch.normal,u,w};
                    scene.triangles[triangle++]={start,start+1,start+2,patch.material};
                }
            }
        });
        return scene;
    }
};
}
