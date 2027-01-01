#pragma once
#define NORTHLIGHT_BUILDING_PAGES 1
#include "world_gi.h"
#include "static_shadow_alpha.h"
#include "transient_storage.h"
#include "point_shadow_ownership.h"
#include "shadow_cascades.h"
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

// Portable, camera-independent static caster transport. GPU resources belong to
// the consumer; this worker only reads the already-filtered FGS2/FGS3 cache.
namespace StaticShadow {
using NorthlightGI::Vec3;
struct Vertex { float x=0,y=0,z=0,u=0,v=0; };
static_assert(sizeof(Vertex)==20,"Compact shadow vertex ABI");
struct Batch { uint32_t firstIndex=0,indexCount=0,material=0; Vec3 low,high; };
// The caller keeps the mesh, transform, shader path and scissor fixed.
// Only a guaranteed solid shader can ignore a change of material.
inline bool contiguous(const Batch& first,uint32_t primitives,const Batch& next,bool bothSolid,
                       uint32_t limit=UINT32_MAX){
    return (bothSolid||next.material==first.material)&&first.indexCount%3==0&&next.indexCount%3==0&&
           uint64_t(first.firstIndex)+uint64_t(primitives)*3==next.firstIndex&&
           primitives<limit&&next.indexCount/3<=limit-primitives;
}
struct Model {
    std::string key;
    uint64_t contentRevision=0;
    NorthlightTransient::Vector<Vertex> vertices;
    NorthlightTransient::Vector<uint32_t> indices;
    // Indices and compact alpha masks are prepared by the file worker.
    std::vector<uint16_t> uploadIndices16;
    std::vector<std::shared_ptr<const AlphaMask>> uploadAlpha;
    std::shared_ptr<const Model> drawModel;
    bool uploadPrepared=false;
    std::vector<Batch> batches;
    std::vector<NorthlightGI::WorldMaterial> materials;
    std::vector<uint64_t> materialKeys;
    size_t bytes=0;
    bool index16=false;
    // A paged source is held only by the file worker. Consumers get individual
    // immutable pages, with the original placement transform and lamp identity.
    struct Page { Vec3 low,high; std::shared_ptr<const Model> mesh; };
    std::vector<Page> pages;
    std::vector<Vec3> positions;
    size_t vertexCount()const{return positions.empty()?vertices.size():positions.size();}
    Vertex vertexAt(size_t i)const{
        if(positions.empty())return vertices[i];
        const auto& p=positions[i];return {p.x,p.y,p.z,0,0};
    }
    void copyVertices(void* target,size_t offset,size_t count)const{
        if(positions.empty()){std::memcpy(target,reinterpret_cast<const char*>(vertices.data())+offset,count);return;}
        // Stream budgets can split a vertex at any byte.
        auto* out=static_cast<char*>(target);
        while(count){
            const auto v=vertexAt(offset/sizeof(Vertex));
            const size_t start=offset%sizeof(Vertex),n=std::min(count,sizeof(Vertex)-start);
            std::memcpy(out,reinterpret_cast<const char*>(&v)+start,n);
            offset+=n;out+=n;count-=n;
        }
    }
    size_t indexCount()const{return uploadPrepared&&index16?uploadIndices16.size():indices.size();}
    uint32_t indexAt(size_t i)const{return uploadPrepared&&index16?uploadIndices16[i]:indices[i];}
    uint8_t alphaAt(size_t material,size_t pixel)const{
        if(uploadPrepared&&material<uploadAlpha.size()&&uploadAlpha[material]){
            const auto& alpha=*uploadAlpha[material];AlphaRead read(&alpha);
            if(!read.data)throw std::bad_alloc();
            return pixel<alpha.size()?read.data[pixel]:255;
        }
        const auto& rgba=materials[material].texels();
        return pixel<rgba.size()/4?rgba[pixel*4+3]:255;
    }
};
struct Placement {
    uint64_t uid=0;
    uint32_t category=0;
    std::string modelKey;
    float matrix[9]={1,0,0,0,1,0,0,0,1}; // row-major, column vector
    Vec3 translation,low,high;
};
struct Request {
    static constexpr unsigned MaxDirections=3;
    std::string map;
    Vec3 center;
    float groundOffset=0,farRadius=NorthlightShadowCascades::FarRadius;
    Vec3 directions[MaxDirections]={{0,0,1},{0,0,1}}; // toward the source
    bool active[MaxDirections]={true}; // may include an upcoming source for prewarm
    bool smallLoads=false;
    bool allowLoads=true; // admission pressure never removes already-ready casters
    uint32_t diagnosticTick=0; // fixed visual clock for audited retries
    bool recordCoverage=false;
};
struct Stats {
    uint32_t pagedBuildings=0,selectedPages=0;uint64_t pageBytes=0,sharedMaskBytes=0;
    uint64_t sharedModelSources=0,compactDecodes=0,smallModels=0,smallDeferred=0;
    uint64_t metadataReads=0,modelReads=0,modelReuses=0,publications=0,cancellations=0,failures=0,deferred=0;
    uint64_t bytesRead=0,cpuBytes=0,cpuPeak=0,transientPeak=0,largestModel=0,metadataBytes=0,metadataPeak=0;
    uint32_t cells=0,tiles=0,placements=0,models=0,pendingModels=0,pendingTiles=0;
    double readMs=0,packMs=0,selectionMs=0,maxJobMs=0,latencyMs=0;
    bool complete=false;
};
struct Snapshot {
    uint64_t mapGeneration=0,revision=0;
    std::string map;
    std::vector<Placement> placements;
    std::map<std::string,std::shared_ptr<const Model>> models;
    Stats stats;
    // Index-based groups survive vector relocation. The identity marker rejects
    // copied snapshots whose placements may have been edited by a caller.
    std::map<std::string,std::vector<size_t>> placementGroups;
    // Sparse, populated by the geometry worker for tagged placements only.
    NorthlightPointShadow::EmitterIndex<std::pair<size_t,size_t>> lampOwners;
    const Snapshot* preparedIdentity=nullptr;
    uint64_t geometryRevision=0;
    Vec3 coverage[Request::MaxDirections]{};
    size_t retirementBytes=0;
};
struct Limits {
    size_t residentBytes=96u*1024u*1024u;
    size_t maxDecodeBytes=64u*1024u*1024u;
    size_t metadataBytes=32u*1024u*1024u;
    unsigned cellSize=128;
    unsigned retainSeconds=30;
    bool pageBuildings=sizeof(void*)==4;
};
// Same conservative light-space box as the admitted far shadow cache,
// plus 96u publication/cache drift margin. No camera vector is an input.
bool selected(const Request&,Vec3 low,Vec3 high,float margin=96.f);
Vec3 transformPoint(const Placement&,Vec3);
// Conservative drawable bounds, including local/world float cancellation and
// shader roundoff. Invalid inputs return nonfinite bounds (culling fails open).
void transformBounds(const Placement&,Vec3 low,Vec3 high,Vec3& outLow,Vec3& outHigh);
bool packModel(NorthlightGI::WorldScene&&,const std::string& key,Model&,std::string& error);
// Reads an already validated immutable decode without taking its payload ownership.
bool packSharedModel(const NorthlightGI::WorldScene&,const std::string& key,Model&,std::string& error);
class Streamer {
public:
    explicit Streamer(std::string cacheRoot,Limits limits=Limits(),NorthlightGI::SceneSourceProvider sourceProvider={});
    ~Streamer();
    Streamer(const Streamer&)=delete;
    Streamer& operator=(const Streamer&)=delete;
    void request(const Request&);
    // Frame-boundary recovery when the consumer has no drawable world. Cancels
    // publication, frees worker-owned caches asynchronously, and prevents reads
    // until resumed. External immutable snapshot holders stay valid.
    void setPaused(bool);
    std::shared_ptr<const Snapshot> snapshot() const;
    // Offline tests and opt-in image parity diagnostics only.
    bool waitIdle(unsigned timeoutMs=30000) const;
private:
    struct State;
    std::unique_ptr<State> state_;
};
}
