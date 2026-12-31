#pragma once
#include "adaptive_geometry_array.h"
#include "windows_worker_policy.h"
#include "../sky/aurora_source.h"
#include "../sky/moon_cloud_field.h"

#include <cstdint>
#include <functional>
#include <string>
#include <cstring>
#include <vector>
#include <memory>
#include <atomic>
#include <array>
#include "memory_footprint.h"
#include "gi_texel_window.h"

// Independent, portable world-geometry transport. No D3D or game addresses.
namespace NorthlightGI {
namespace detail {template<bool> struct PairRay;}

struct Vec3 {
    float x = 0, y = 0, z = 0;
    Vec3() = default;
    Vec3(float X, float Y, float Z) : x(X), y(Y), z(Z) {}
};
Vec3 operator+(Vec3 a, Vec3 b);
Vec3 operator-(Vec3 a, Vec3 b);
Vec3 operator-(Vec3 a);
Vec3 operator*(Vec3 a, float b);
Vec3 operator*(float b, Vec3 a);
Vec3 operator*(Vec3 a, Vec3 b);
Vec3 operator/(Vec3 a, float b);
float dot(Vec3 a, Vec3 b);
Vec3 cross(Vec3 a, Vec3 b);
Vec3 normalized(Vec3 a);

struct WorldVertex { Vec3 position, normal; float u = 0, v = 0; };
struct TexelView {
    const uint8_t* pointer=nullptr;size_t count=0;
#if defined(_WIN32) && !defined(_WIN64)
    TexelWindow::Pin pin{};
#endif
    const uint8_t* data()const{return pointer;}size_t size()const{return count;}bool empty()const{return !count;}
    const uint8_t* begin()const{return pointer;}const uint8_t* end()const{return count?pointer+count:pointer;}
    const uint8_t& operator[](size_t i)const{return pointer[i];}
    bool operator==(TexelView other)const{return count==other.count&&(!count||pointer==other.pointer||!std::memcmp(pointer,other.pointer,count));}
    bool operator!=(TexelView other)const{return !(*this==other);}
};
enum class ProbeAlpha : uint8_t { First, Second, Product, Sum, AddThenMultiply };
enum class ProbeColor : uint8_t { First, Multiply, Add, AddThenMultiply, Vertex, MaskedDiffuse };

struct ProbeMaterialTexture {
    std::shared_ptr<const uint8_t> pixels;
    uint32_t width = 0, height = 0, addressU = 1, addressV = 1;
    TexelView texels() const { return {pixels.get(), size_t(width) * height * 4}; }
};
struct ProbeMaterialCombiner {
    ProbeMaterialTexture second;
    ProbeAlpha alpha = ProbeAlpha::First;
    ProbeColor color = ProbeColor::First;
    uint8_t alphaScale = 1, colorScale = 1;
};

struct MaterialTexelSlab {
    static constexpr size_t Capacity=64u*1024u,MaxSlice=Capacity/2;
};

struct WorldMaterial {
    // Linear diffuse reflectance multiplied by decoded sRGB texture color.
    Vec3 albedo = Vec3(.5f, .5f, .5f);
    Vec3 roomDiffuse; // Linear authored WMO fill per unit diffuse reflectance.
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> rgba;
    // Pressure builds share only completed, byte-identical immutable texels.
    std::shared_ptr<const uint8_t> sharedTexels;size_t sharedTexelBytes=0;
#if defined(_WIN32) && !defined(_WIN64)
    std::shared_ptr<const TexelWindow::Slice> window;
#endif
    bool windowed()const{
#if defined(_WIN32) && !defined(_WIN64)
        return bool(window);
#else
        return false;
#endif
    }
    size_t texelBytes()const{return sharedTexels||windowed()?sharedTexelBytes:rgba.size();}
    TexelView texels()const{
#if defined(_WIN32) && !defined(_WIN64)
        if(window){
            TexelWindow::Pin pin(window->section->acquire(0,true));
            return {pin.view->address+window->offset,sharedTexelBytes,std::move(pin)};
        }
#endif
        return {sharedTexels?sharedTexels.get():rgba.data(),texelBytes()};
    }
    size_t texelCapacity()const{return sharedTexels||windowed()?sharedTexelBytes:rgba.capacity();}
    // Identity of the allocation containing an immutable slice. sharedTexels
    // owns the allocation; the base is used only for footprint accounting.
    const uint8_t* texelSlab=nullptr;
    void shareTexelsFrom(const WorldMaterial& other){
        sharedTexels=other.sharedTexels;sharedTexelBytes=other.sharedTexelBytes;texelSlab=other.texelSlab;
#if defined(_WIN32) && !defined(_WIN64)
        window=other.window;
#endif
    }
    const void* texelIdentity()const{
#if defined(_WIN32) && !defined(_WIN64)
        if(window)return window.get();
#endif
        return sharedTexels.get();
    }
    const void* texelStorage()const{
#if defined(_WIN32) && !defined(_WIN64)
        if(window)return window->section.get();
#endif
        return sharedTexels&&texelSlab?texelSlab:sharedTexels.get();
    }
    size_t texelStorageCapacity()const{
#if defined(_WIN32) && !defined(_WIN64)
        if(window)return window->section->size;
#endif
        return sharedTexels&&texelSlab?MaterialTexelSlab::Capacity:texelCapacity();
    }
    void accountTexels(NorthlightMemoryFootprint::Counter& memory)const{
        using namespace NorthlightMemoryFootprint;
        if(!texelIdentity()){memory.vector(Texels,rgba);return;}
        if(memory.visit(texelStorage())){memory.add(Texels,texelStorageCapacity());memory.add(Metadata,64);}
    }
    float alphaCutoff = .5f;
    // Runtime sampler modes, matching D3DTEXTUREADDRESS: wrap=1, mirror=2, clamp=3.
    // Not serialized; cached FGS2/FGS3 materials retain the wrap default.
    uint32_t addressU = 1, addressV = 1;
    // Runtime FGS3 descriptor metadata. Category 0 is ADT terrain; plain FGS2
    // has no category field and remains false. Not serialized in FGS2.
    bool terrain = false;
    // Runtime-only FGS3 category 2. Needed to distinguish city streets/roofs
    // from trees, actors and doodads when constructing the outdoor fog floor.
    bool wmo = false;
    bool pointOnly = false; // Runtime auxiliary transmission geometry; never part of the GI BVH.
    uint32_t lampLocalId = 0; // FGS2 lamp fixture tag, zero for ordinary materials.
    uint64_t lampSourceId = 0; // Exact FGL source for this FGS3 instance, or zero when unknown.
    std::shared_ptr<const ProbeMaterialCombiner> probeCombiner; // Dynamic actors only.
};
// FGL identity for a tagged material in an FGS3 placement. Zero is unknown.
uint64_t lampIdentity(const std::string& key,uint64_t uid,uint32_t category,uint32_t localId);
inline void decodeLampMaterial(WorldMaterial& m){
    // Positive exact tags encoded as negative cutoffs: WMO fixtures below
    // 0x800000; then 4096 native M2 and 64 renderer-owned M2 source indices.
    // Adding 0x400000 to an M2 tag preserves its original 0.5 alpha test.
    if(m.alphaCutoff<=-1.f&&m.alphaCutoff>=-12587071.f){
        const uint32_t raw=uint32_t(-m.alphaCutoff);
        const bool cutout=raw>=0xc00000u&&raw<0xc01040u;
        if(float(raw)==-m.alphaCutoff&&(raw<0x801040u||cutout)){
            m.lampLocalId=cutout?raw-0x400000u:raw;m.alphaCutoff=cutout?.5f:0.f;
        }
    }
}
struct WorldTriangle { uint32_t v0 = 0, v1 = 0, v2 = 0, material = 0; };
// Exact placements whose entire model triangle set survived the local crop.
// Runtime-only ownership evidence; FGS cache files are immutable during play.
struct WorldPlacementCoverage {
    uint64_t uid=0; uint32_t category=0; std::string modelKey;
    float matrix[9]={}; Vec3 translation,low,high;
};
struct SourcePieceRange {
    uint64_t sourceIdentity=0,membership[2]={};
    WorldPlacementCoverage placement;
    uint32_t vertexBase=0,vertexCount=0,triangleBase=0,triangleCount=0;
    std::vector<uint32_t> materialMap; // Ordered global material IDs for preparation signatures; may omit unused slots.
    bool complete=false;
};
struct WorldScene {
    uint64_t sourceIdentity=0; // Validated decoded-source revision; 0 means unknown.
    AdaptiveGeometryArray<WorldVertex> vertices;
    AdaptiveGeometryArray<WorldTriangle> triangles;
    std::vector<WorldMaterial> materials;
    std::vector<std::array<float, 2>> secondUv; // Dynamic actor vertex indices; empty for static scenes.
    std::vector<uint32_t> mirrorVertexLight; // Packed RGB, populated by Tideglass' model provider only.
    std::vector<WorldPlacementCoverage> completePlacements;
    std::vector<SourcePieceRange> sourcePieces; // Lightweight loader provenance; no raw source ownership.
    // Dynamic storage only: the containing BVH/cache already counts the object.
    void accountMemory(NorthlightMemoryFootprint::Counter& memory)const {
        using namespace NorthlightMemoryFootprint;
        vertices.accountMemory(memory,Vertices);triangles.accountMemory(memory,Triangles);memory.vector(Metadata,materials);
        for(const auto& material:materials)material.accountTexels(memory);
        memory.vector(Vertices,secondUv);
        memory.vector(Vertices,mirrorVertexLight);
        for(const auto& m:materials)if(m.probeCombiner&&memory.visit(m.probeCombiner.get())){
            memory.add(Metadata,sizeof(ProbeMaterialCombiner)+64);
            const auto& second=m.probeCombiner->second;
            if(second.pixels&&memory.visit(second.pixels.get())){memory.add(Texels,second.texels().size());memory.add(Metadata,64);}
        }
        memory.vector(Metadata,completePlacements);for(const auto& p:completePlacements)memory.string(p.modelKey);
        memory.vector(Metadata,sourcePieces);for(const auto& p:sourcePieces){memory.string(p.placement.modelKey);memory.vector(Metadata,p.materialMap);}
    }
    // One cursor per append-only assembly. Nested allocations of previously
    // counted elements must stay immutable. Vector capacities can still grow.
    struct AppendFootprint {
        size_t materials=0,placements=0,sources=0,bytes=0;
    };
    size_t measureAppendOnly(AppendFootprint& cursor)const {
        size_t n=sizeof(*this)+vertices.capacity()*sizeof(WorldVertex)+vertices.overhead()+triangles.capacity()*sizeof(WorldTriangle)+triangles.overhead()+materials.capacity()*sizeof(WorldMaterial)+completePlacements.capacity()*sizeof(WorldPlacementCoverage);
        n+=secondUv.capacity()*sizeof(secondUv[0])+mirrorVertexLight.capacity()*sizeof(uint32_t);
        n+=sourcePieces.capacity()*sizeof(SourcePieceRange);
        for(size_t i=cursor.materials;i<materials.size();++i){
            const auto& m=materials[i];const auto* storage=m.texelStorage();
            bool seen=false;
            if(storage)for(size_t j=0;j<i;++j)if(materials[j].texelStorage()==storage){seen=true;break;}
            if(!seen)cursor.bytes+=m.texelStorageCapacity()+(storage?64:0);
            if(m.probeCombiner){
                cursor.bytes+=sizeof(ProbeMaterialCombiner)+64;
                const auto& second=m.probeCombiner->second;
                if(second.pixels)cursor.bytes+=second.texels().size()+64;
            }
        }
        for(size_t i=cursor.placements;i<completePlacements.size();++i)
            cursor.bytes+=completePlacements[i].modelKey.capacity();
        for(size_t i=cursor.sources;i<sourcePieces.size();++i){
            const auto& p=sourcePieces[i];
            cursor.bytes+=p.placement.modelKey.capacity()+p.materialMap.capacity()*sizeof(uint32_t);
        }
        cursor.materials=materials.size();cursor.placements=completePlacements.size();cursor.sources=sourcePieces.size();
        return n+cursor.bytes;
    }
    size_t retainedBytes()const {AppendFootprint cursor;return measureAppendOnly(cursor);}
};

// FGS2 little-endian binary produced by world_scene_builder.py. Failure leaves
// output unchanged. Limits prevent corrupt counts from requesting unbounded RAM.
using AllocationAdmission = std::function<bool(uint64_t)>;
using SceneInstanceFilter = std::function<bool(uint32_t category,Vec3 low,Vec3 high)>;
// Optional worker checkpoint between tiles and bounded runs of placements.
// False abandons this request without replacing the caller's scene.
using SceneBuildCheck = std::function<bool()>;
// Single-worker latch. A quick return to the same region cannot revive a
// partial build or turn its cancellation into a missing-file failure.
template<class Applicable>
auto regionCheck(bool& cancelled,Applicable applicable){
    return [&cancelled,applicable]{
        if(!cancelled)cancelled=!applicable();
        return !cancelled;
    };
}
using SceneSourceRevision = std::function<uint64_t(const std::string&)>;
using SceneSourceProvider = std::function<std::shared_ptr<const WorldScene>(const std::string&,std::string&,const AllocationAdmission&)>;
// Optional stage-local guard immediately before actual large allocations.
bool loadScene(const char* path, WorldScene& output, std::string& error,
               const AllocationAdmission& admit = {});
// Opaque depth casters use material flags but never sample the FGS2 texels.
bool loadSceneWithoutTexels(const char* path, WorldScene& output, std::string& error,
                           const AllocationAdmission& admit = {});
// Shadow coverage needs image data only for alpha-tested materials.
bool loadSceneWithCutoutTexels(const char* path, WorldScene& output, std::string& error,
                             const AllocationAdmission& admit = {});
// Keep triangles whose AABBs overlap the local-world region. Remaps referenced
// vertices/materials and moves textures. The box should include a caster/indirect
// margin around the probe grid. Returns false without modifying data on error.
bool cropScene(WorldScene& scene, Vec3 low, Vec3 high, std::string& error);
// FGS3 tile descriptors reference shared FGS2 models by SHA-256 filename. The
// caller selects existing nearby tile descriptor paths from one map. Instances
// are culled by world bounds and deduplicated across tiles by category and UID.
// Shared models are loaded once per request, one at a time to bound peak RAM.
// modelDirectory is the cache's "models" directory, without a required slash.
// Optional in/out sizing hint for repeated builds of one overlapping region (the world terrain builder). The
// caller sets `key` (e.g. map + reach) before the call; the hint applies only when it equals `sizedKey` and the
// requested region overlaps the recorded one (IoU >= 1/2): vertices/triangles are then reserved once at the
// recorded counts + 1/16 (caps 4,000,000 / 6,000,000, under `admit`) and later growth is +1/4 instead of x2.
// A denied reserve falls back to normal growth without an error. Success records counts/region/key; `hinted` is
// an out flag for the last call. Failure leaves everything but `hinted` untouched.
struct SceneSizeHint {
    uint64_t key=0,sizedKey=0;bool sized=false,hinted=false;
    uint64_t vertices=0,triangles=0;Vec3 low,high;
};
// Optional point-caster assembly. Charge overlapping allocations within a
// model/instance and release scratch charges at the next lifetime boundary.
struct PointTransmissionBudget {
    uint64_t limit=8ull<<20, live=0, peak=0, refusedBytes=0;
    bool systemRefused=false,lastQuotaRefusal=false;
    bool reserve(uint64_t bytes){
        lastQuotaRefusal=live>limit||bytes>limit-live;
        if(lastQuotaRefusal){refusedBytes=bytes;return false;}
        live+=bytes;peak=std::max(peak,live);return true;
    }
};
inline constexpr char RegionGeometryLimit[]="FGS3 local region geometry limit exceeded";
bool loadInstancedScenes(const std::vector<std::string>& tileFiles,
                         const std::string& modelDirectory,
                         Vec3 low, Vec3 high, WorldScene& output,
                         std::string& error, uint32_t categoryMask = 15,
                         const AllocationAdmission& admit = {},
                         const std::function<bool(Vec3,Vec3)>& instanceFilter = {},
                         const std::function<bool(Vec3,Vec3)>& terrainChunkFilter = {},
                         SceneSizeHint* sizeHint = nullptr,
                         const SceneSourceProvider& sourceProvider = {},
                         bool terrainChunkProvenance = false, bool chunkedTerrain = false, bool spooledTerrain = false,
                         const SceneBuildCheck& current = {});
// A depth-only consumer can project each accepted material to a compact
// side buffer while its source model is alive. Output materials retain
// metadata only. The caller publishes the side buffer only on success.
using MaterialProjection = std::function<bool(uint32_t, const WorldMaterial&, std::string&)>;
bool loadDepthCasters(const std::vector<std::string>& tiles, const std::string& models,
                      Vec3 low, Vec3 high, WorldScene& output, std::string& error,
                      uint32_t mask, const AllocationAdmission& admit, const MaterialProjection& project,
                      const std::function<bool(Vec3,Vec3)>& instanceFilter = {},
                      const std::function<bool(Vec3,Vec3)>& terrainChunkFilter = {});
bool loadPointTransmission(const std::vector<std::string>& tiles,const std::string& models,Vec3 low,Vec3 high,
                           WorldScene& output,std::string& error,const AllocationAdmission& admission,PointTransmissionBudget& budget,
                           const SceneBuildCheck& current = {});

// Counts actual live optional acceleration storage, including published regions
// after a cache reset. A refused reservation selects the legacy full-scene path.
struct SceneMemoryBudget {
    const uint64_t limit;
    std::atomic<uint64_t> used{0};
    explicit SceneMemoryBudget(uint64_t bytes):limit(bytes){}
};
struct SceneMemoryCharge {
    std::shared_ptr<SceneMemoryBudget> budget;uint64_t bytes=0;
    ~SceneMemoryCharge(){if(budget)budget->used.fetch_sub(bytes,std::memory_order_relaxed);}
    static std::shared_ptr<const SceneMemoryCharge> acquire(const std::shared_ptr<SceneMemoryBudget>& budget,uint64_t bytes){
        auto used=budget->used.load(std::memory_order_relaxed);
        do{if(bytes>budget->limit||used>budget->limit-bytes)return {};}
        while(!budget->used.compare_exchange_weak(used,used+bytes,std::memory_order_relaxed));
        try{auto charge=std::make_shared<SceneMemoryCharge>();charge->budget=budget;charge->bytes=bytes;return charge;}
        catch(...){budget->used.fetch_sub(bytes,std::memory_order_relaxed);throw;}
    }
};

struct RayHit {
    bool hit = false;
    // Original outward shading-normal side, before double-sided face forwarding.
    bool backFace = false;
    float distance = 0;
    Vec3 position, normal, geometricNormal, albedo, roomDiffuse;
    uint32_t triangle = UINT32_MAX;
};

#if defined(_M_X64)||defined(__x86_64__)
#define NORTHLIGHT_PROBE_FIRST_HITS 1
// First hits of one static probe along the solver's own ray directions for seed, over
// .0005..maxDistance. The solver traces every ray whose ready bit is clear.
struct ProbeFirstHits {
    Vec3 position;
    uint32_t seed = 0;
    unsigned rays = 0;
    float maxDistance = 0;
    uint64_t ready = 0;
    std::array<RayHit,64> hits;
    bool matches(Vec3 p,uint32_t key,unsigned count,float reach)const{
        return seed==key&&rays==count&&maxDistance==reach&&std::memcmp(&position,&p,sizeof position)==0;
    }
};
// The solver's own directions for one static probe's rays.
void probeFirstHitDirections(uint32_t seed,unsigned rays,std::array<Vec3,64>& out);
// Hits from another request or geometry revision must never reach a solve.
struct ProbeFirstHitBatch {
    uint64_t request = 0, geometry = 0;
    std::vector<ProbeFirstHits> probes;
    const ProbeFirstHits* find(uint64_t wantedRequest,uint64_t wantedGeometry,Vec3 p,uint32_t seed,unsigned rays,float maxDistance)const{
        if(request!=wantedRequest||geometry!=wantedGeometry)return nullptr;
        for(const auto& probe:probes)if(probe.matches(p,seed,rays,maxDistance))return &probe;
        return nullptr;
    }
};
#endif

#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
class SolvePool;
#endif
class BVH {
public:
    struct PieceReference {
        std::shared_ptr<const BVH> geometry;
        uint32_t vertexBase=0,triangleBase=0;
        std::vector<uint32_t> materialMap;
        WorldPlacementCoverage placement;
        bool complete=false;
    };
    BVH()=default;
    BVH(const BVH&)=delete;BVH& operator=(const BVH&)=delete;
    BVH(BVH&&)=default;BVH& operator=(BVH&&)=default;
    // Takes scene ownership. A completed BVH is immutable and concurrent reads
    // are safe. Do not call build concurrently with trace/solveProbe.
    // fast=false (northlight-quality GIFastBVH=0) builds the 0.3.137 median tree;
    // every RayHit and Probe is then bit-identical to 0.3.137. fast=true builds
    // the SAH tree: equal-distance ties go to the lowest triangle index.
    bool build(WorldScene&& scene, std::string& error, bool fast = true,const AllocationAdmission& admit = {});
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
    bool buildActor(WorldScene&& scene,std::string& error,bool fast,SolvePool* pool);
#endif
    // Direction is normalized internally, so distances are in world units.
    // Surfaces are double-sided; texture alpha cutouts apply to every ray type.
    RayHit trace(Vec3 origin, Vec3 direction, float minDistance = .001f,
                 float maxDistance = 256.f) const;
    // Closest alpha-tested surface for visibility. Only hit, distance,
    // position, geometricNormal and triangle are populated; no material colour.
    RayHit tracePlane(Vec3 origin, Vec3 direction, float minDistance = .001f,
                      float maxDistance = 256.f) const;
    bool occluded(Vec3 origin, Vec3 direction, float maxDistance = 256.f,
                  float minDistance = .001f) const;
    const WorldScene& scene() const { return scene_; }
    const std::vector<PieceReference>& pieces()const{return pieces_;}
    const WorldMaterial& material(size_t index)const;
#ifdef NORTHLIGHT_PROBE_FIRST_HITS
    // trace()'s answer when this triangle is known to win. False when trace() would reject the triangle
    // or has to test its alpha. alwaysOpaque comes from opaqueMaterials().
    bool surfaceHit(uint32_t triangle,Vec3 origin,Vec3 direction,float minDistance,float maxDistance,
                    const std::vector<uint8_t>& alwaysOpaque,RayHit& hit)const;
    // Per scene material: 1 when no texel can fail the alpha test.
    std::vector<uint8_t> opaqueMaterials()const;
    // The median tree (GIFastBVH=0) can miss surfaces at its unpadded boxes; the fast one cannot.
    bool fast()const{return sah_;}
    // False for the near-zero-area triangles the tree leaves out.
    bool traceable(uint32_t triangle)const;
#endif
    size_t triangleCount() const { return region_?regionTriangles_:order_.size(); }
    size_t fallbackTriangleCount()const{return region_?order_.size():0;}
    // Preorder boxes skip to 'end' on a miss. Leaves index global scene triangles,
    // including the shared placement trees and the region's remaining triangles.
    struct RayNode { Vec3 low; uint32_t end; Vec3 high; uint32_t first,count; };
    void exportRayTree(std::vector<RayNode>& boxes,std::vector<uint32_t>& triangles) const;
    // Call only on a completed pressure candidate before publication.
    void shareMaterialTexels();
    size_t ownBytes()const;
    size_t retainedBytes()const;
    void accountMemory(NorthlightMemoryFootprint::Counter&)const;
    static uint64_t buildScratchBytes(size_t triangles);
private:
    friend class LocalSceneCache;
    template<bool AnyHit,bool Sah,bool PlaneOnly=false>
    RayHit traceImpl(Vec3 origin,Vec3 direction,float minDistance,float maxDistance,bool normalizedRay=false,float checkedEntry=-1,float* barycentricOut=nullptr,const detail::PairRay<Sah>* preparedRay=nullptr)const;
    template<bool AnyHit,bool PlaneOnly=false> RayHit traceRegion(Vec3 origin,Vec3 direction,float minDistance,float maxDistance)const;
    struct MaterialBank {std::vector<WorldMaterial> values;std::shared_ptr<const SceneMemoryCharge> charge;};
    std::shared_ptr<const MaterialBank> materialBank_;
    std::vector<uint32_t> materialSources_;
    std::shared_ptr<const SceneMemoryCharge> retainedCharge_;
    std::vector<PieceReference> pieces_;
    std::vector<uint32_t> regionOrder_;
    bool region_=false;size_t regionTriangles_=0;
    bool buildImpl(WorldScene&&,std::string&,bool,std::shared_ptr<const MaterialBank>,std::vector<uint32_t>,const AllocationAdmission& admit={}
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
        ,SolvePool* actorPool=nullptr
#endif
    );
    bool buildRegion(WorldScene&&,std::vector<PieceReference>&&,std::string&,const AllocationAdmission&,const std::shared_ptr<SceneMemoryBudget>&);
    void buildSahTree(const AllocationAdmission&);
    template<bool PlaneOnly=false> void shadeHit(RayHit&,Vec3 origin,Vec3 direction,uint32_t triangle,float u,float v,float distance)const;
    uint32_t makeRegionNode(uint32_t start,uint32_t count,uint32_t depth=0);
    struct Node { Vec3 low, high; uint32_t start = 0, count = 0, left = 0, right = 0; };
    // Interior node holding both child boxes (lanes per axis: left low, right
    // low, left high, right high) so one fetch serves one two-box slab test.
    // Median tree (identical to Node) or SAH tree (TraceSah, world_gi.cpp).
    // child: pair index, or LeafBit|start<<3|count.
    struct Pair { float axis[3][4]; uint32_t child[2]; uint32_t pad[2]; };
    static constexpr uint32_t LeafBit = 0x80000000u;
    WorldScene scene_;
    AdaptiveGeometryArray<Node> nodes_;
    AdaptiveGeometryArray<Pair> pairs_;
    AdaptiveGeometryArray<Pair> regionPairs_;
    Vec3 regionLow_,regionHigh_;uint32_t regionRoot_=0;
    Vec3 rootLow_, rootHigh_;
    uint32_t root_ = 0, depth_ = 0;
    bool sah_ = false;
    AdaptiveGeometryArray<uint32_t> order_;
    // Per material: no bilinear alpha sample can be below alphaCutoff.
    std::vector<uint8_t> opaque_;
    AdaptiveGeometryArray<Vec3> centers_; // build-time only
    uint32_t partition(uint32_t start, uint32_t count, Vec3& low, Vec3& high);
    struct BuildBox { Vec3 low, high, cl, ch; };
    struct TriangleBox { Vec3 low, high; };
    TriangleBox triangleBox(uint32_t index,const TriangleBox* cached)const;
    Vec3 triangleCenter(uint32_t index)const{
        if(!centers_.empty())return centers_[index];
        const auto& t=scene_.triangles[index];
        return (scene_.vertices[t.v0].position+scene_.vertices[t.v1].position+scene_.vertices[t.v2].position)/3.f;
    }
    BuildBox bounds(uint32_t start, uint32_t count,const TriangleBox* cached) const;
    struct SahBatch;
    struct WideBins;
    static Pair branch(const BuildBox (&child)[2],uint32_t left,uint32_t right);
    uint32_t sahSplit(uint32_t start,uint32_t count,const BuildBox&,BuildBox (&child)[2],const TriangleBox*,uint32_t depth,uint8_t* labels=nullptr
#if defined(NORTHLIGHT_PARALLEL_SAH)
        ,const WideBins* prepared=nullptr
#endif
    );
    template<class Output> uint32_t makeSah(uint32_t start,uint32_t count,const BuildBox&,const TriangleBox*,uint32_t depth,Output&);
#if defined(NORTHLIGHT_PARALLEL_SAH)
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
    bool actorSah(SolvePool&);
#endif
    bool parallelSah(BuildBox&,TriangleBox*,const AllocationAdmission&);
#endif
    uint32_t makeNode(uint32_t start, uint32_t count);
    uint32_t makePair(uint32_t start, uint32_t count, Vec3& low, Vec3& high);
};

#if defined(_M_X64)||defined(__x86_64__)
struct StaticMaterialSummary {
    Vec3 reflectance,roomDiffuse;
    bool cutout=false,pointOnly=false;
};
bool summarizeStaticMaterial(const WorldMaterial&,StaticMaterialSummary&);

// Full model references, independent of the triangles retained by the CPU crop.
struct StaticPlacement {
    uint64_t uid=0;
    uint32_t category=0;
    Vec3 low,high,translation;
    std::array<float,9> matrix{};
};
struct StaticSelection {
    struct Model {
        std::string hash,path;
        uint64_t sourceIdentity=0;
        std::vector<StaticPlacement> placements;
    };
    enum Reason { Empty, Ready, FastDisabled, CaptureFailed } reason=Empty;
    std::string map;
    Vec3 low,high;
    uint64_t revision=0; // Stamped by the worker when it installs the crop.
    std::vector<Model> models;
};
#endif

// Worker-owned incremental local geometry. Immutable placement pieces share
// transformed geometry between adjacent crops.
// Fast regions reuse admitted piece BLAS and build a TLAS plus a flat fallback
// tree over unadmitted triangles. Median regions retain the original flat BVH.
// scene() remains the exact legacy flat transport used by GPU upload and fog.
class LocalSceneCache {
public:
    void accountMemory(NorthlightMemoryFootprint::Counter&)const;
    struct Limits { size_t retainedBytes=32u*1024u*1024u; };
    struct Stats {
        uint64_t modelReads=0,pieceBuilds=0,pieceReuses=0,reusedTriangles=0,builtTriangles=0,hintedBuilds=0;
        // Capacity-based payload estimate; peak excludes prior published
        // generations, allocator overhead and temporary vector growth.
        uint64_t retainedBytes=0,peakBytes=0,flatBytes=0,bvhBytes=0;
        double loadMs=0,pieceMs=0,assembleMs=0,bvhMs=0,totalMs=0;
        uint64_t blasBuilds=0,blasReuses=0,blasTrianglesBuilt=0,blasTrianglesReused=0,tlasPieces=0,legacyFallbacks=0;
        uint64_t sharedLiveBytes=0,compatibilityBytes=0,tlasBytes=0,fallbackTriangles=0,mandatoryTreeBytes=0;
        uint64_t chunkBuilds=0,chunkReuses=0,chunkTrianglesBuilt=0,chunkTrianglesReused=0;
    };
    LocalSceneCache();
    explicit LocalSceneCache(Limits);
    ~LocalSceneCache();
    LocalSceneCache(const LocalSceneCache&)=delete;
    LocalSceneCache& operator=(const LocalSceneCache&)=delete;
    bool build(const std::vector<std::string>& tiles,const std::string& modelDirectory,
               const std::string& map,Vec3 low,Vec3 high,BVH& output,
               std::string& error,const AllocationAdmission& admit={},bool fast=true,
               const SceneSourceProvider& sourceProvider={},const SceneSourceRevision& sourceRevision={},bool chunked=false,const BVH* reuseTexels=nullptr,
               const SceneInstanceFilter& keep={},const SceneBuildCheck& current={}
#if defined(_M_X64)||defined(__x86_64__)
               ,StaticSelection* selection=nullptr
#endif
               );
    void reset();
    const Stats& stats() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct DirectionalLight { Vec3 direction, irradiance; };
struct PointLight {
    Vec3 position, irradiance;
    // Authored attenuation: full inside start, linear falloff to zero at end.
    float attenuationStart=0, attenuationEnd=0;
};
struct Lighting {
    // Unit vector toward the sun/moon; scene convention is Z up.
    Vec3 sunDirection = Vec3(.35f, -.4f, .85f);
    // Irradiance on a plane perpendicular to the directional light.
    Vec3 sunIrradiance = Vec3(1.f, .95f, .85f);
    // Constant upper-hemisphere environmental radiance. Lower hemisphere is 0.
    Vec3 skyRadiance = Vec3(.10f, .14f, .20f);
    // Immutable world-oriented emission, independently visible in the sky.
    // The producer publishes only complete native-source observations.
    std::shared_ptr<const NorthlightAuroraSource::Snapshot> aurora;
    Vec3 worldUp = Vec3(0, 0, 1);
    float maxDistance = 256.f;
    float rayBias = .006f;
    unsigned maxBounces = 3;
    std::vector<DirectionalLight> additionalDirections;
    // Cloud transmission scales sunlight and the first secondary light at each probe.
    NorthlightMoonClouds::Field moonClouds;
    std::vector<PointLight> points;
    // Borrowed immutable overlay, owned by the solve request's worker scope.
    const BVH* movingGeometry = nullptr;
};

// Immutable solve setup for one static lighting generation. The moving overlay
// is deliberately supplied per solve; preparing never retains a borrowed BVH.
class PreparedLighting {
    Lighting lighting_;
    bool valid_ = false;
    friend PreparedLighting prepareLighting(const Lighting&);
public:
    bool valid() const { return valid_; }
    const Lighting& values() const { return lighting_; }
};
PreparedLighting prepareLighting(const Lighting& lighting);

struct DistanceMoment { float mean = 0, meanSquare = 0; };
struct ProbeLocalVisibility {
    static constexpr unsigned Side=9;
    static constexpr unsigned Count=Side*Side;
    using Plane=std::array<uint16_t,3>;
    using Texel=std::array<uint16_t,4>;
    static constexpr uint16_t Uniform=0x3c00, Missing=0xbc00;

    ProbeLocalVisibility()=default;
    ProbeLocalVisibility(const ProbeLocalVisibility& other):planes(other.planes),flags(other.flags){}
    ProbeLocalVisibility& operator=(const ProbeLocalVisibility&)=delete;

    uint64_t identity()const noexcept{return identity_;}
    bool uniform(unsigned i)const noexcept{return flag(i)==1;}
    Texel texel(unsigned i)const noexcept{
        const auto& p=planes[i];
        constexpr uint16_t markers[]={0,Uniform,Missing};
        return {p[0],p[1],p[2],markers[flag(i)]};
    }
    void setTexel(unsigned i,const Texel& p)noexcept{
        planes[i]={p[0],p[1],p[2]};
        setFlag(i,p[3]==Missing?2:unsigned(p[3]==Uniform));
    }
    void setUniform(unsigned i,bool same)noexcept{setFlag(i,same);}
    std::array<Plane,Count> planes{};

private:
    // The FP16 plane bits are copied verbatim. The shader receives the same
    // three marker values from two bits per texel.
    std::array<uint8_t,(Count+3)/4> flags{};
    static inline std::atomic<uint64_t> nextIdentity{1};
    const uint64_t identity_=nextIdentity.fetch_add(1,std::memory_order_relaxed);

    unsigned flag(unsigned i)const noexcept{return (flags[i/4]>>(2*(i%4)))&3;}
    void setFlag(unsigned i,unsigned value)noexcept{
        const unsigned shift=2*(i%4);
        flags[i/4]=uint8_t((flags[i/4]&~(3u<<shift))|(value<<shift));
    }
};
struct Probe {
    Vec3 position;
    // Real SH radiance coefficients ordered Y00, Y1x, Y1y, Y1z. Projection uses
    // solid angle 4*pi/N. Evaluate with the cosine convolution below.
    Vec3 sh[4];
    // +X,-X,+Y,-Y,+Z,-Z; cosine-power-weighted first-hit distances.
    DistanceMoment moments[6];
    unsigned samples = 0;
    unsigned backFaceSamples = 0;
    float maxDistance = 0;
    bool valid = false;
    std::shared_ptr<const ProbeLocalVisibility> localVisibility;
    void accountVisibility(NorthlightMemoryFootprint::Counter& memory)const{
        if(localVisibility)memory.allocation(NorthlightMemoryFootprint::Probes,localVisibility.get(),sizeof(ProbeLocalVisibility));
    }
};

// Deterministic stratified sphere rays and cosine-weighted diffuse scattering.
// Each path includes up to maxBounces actual material interactions, directional
// light visibility at every interaction, and sky at escape. No screen buffers.
// Probes with >25% first-hit back faces or a surface within .02 units are marked
// invalid to keep subterranean/inside-solid probes out of interpolation.
Probe solveProbe(const BVH& bvh, Vec3 position, const Lighting& lighting,
                 unsigned rays = 32, uint32_t seed = 1);
Probe solveProbePrepared(const BVH& bvh, Vec3 position, const PreparedLighting& lighting,
                         unsigned rays = 32, uint32_t seed = 1,
                         const BVH* movingGeometry = nullptr
#ifdef NORTHLIGHT_PROBE_FIRST_HITS
                         ,const ProbeFirstHits* supplied = nullptr
#endif
                         );
// Colour-independent transport for the renderer's sun, sky and one secondary
// direction. Point-light irradiance is fixed by the cache's geometry signature.
// Relighting changes only floating-point grouping, not paths or sample counts.
struct ProbeResponse { Probe fixed; Vec3 sources[3][4]; };
// Optional sidecar: ordinary environments retain the original cache layout.
struct AngularSkyResponse { Vec3 sectors[NorthlightAuroraSource::SectorCount][4]; };
Probe solveProbeResponse(const BVH& bvh,Vec3 position,const PreparedLighting& lighting,
                         unsigned rays,uint32_t seed,ProbeResponse& response,AngularSkyResponse* angular=nullptr
#ifdef NORTHLIGHT_PROBE_FIRST_HITS
                         ,const ProbeFirstHits* supplied=nullptr
#endif
                         );
// Without an angular sidecar, that source is fixed at solve time.
Probe relightProbe(const ProbeResponse& response,const PreparedLighting& lighting,const AngularSkyResponse* angular=nullptr);
// Static-only paths of one probe's rays, stored as the exact moving-geometry
// queries a moving solve issues while its path equals the static path. Owned
// per probe by the caller; valid for one static BVH/lighting generation.
struct StaticPathRecord {
    struct Query { Vec3 origin, direction; float maxDistance = 0; };
    struct Ray { Vec3 color; float firstDistance = 0; uint32_t queryEnd = 0; bool backFace = false; };
    std::vector<Ray> rays;
    std::vector<Query> queries;
    uint64_t generation = 0; const BVH* bvh = nullptr; Vec3 position; unsigned rayCount = 0; uint32_t seed = 0;
    bool matches(const BVH& scene,Vec3 p,unsigned count,uint32_t key,uint64_t serial)const{
        return generation==serial&&bvh==&scene&&rayCount==count&&seed==key&&
            std::memcmp(&position,&p,sizeof position)==0&&rays.size()==count;
    }
    size_t retainedBytes() const { return rays.capacity()*sizeof(Ray)+queries.capacity()*sizeof(Query); }
};
struct MovingSolveStats { uint64_t recorded = 0, replayed = 0, retraced = 0; };
// Bit-identical to solveProbePrepared(..., &moving). A ray whose recorded
// moving queries all miss reuses its static result; any hit retraces the ray.
// The record is (re)built when generation (nonzero), bvh, position, rays or
// seed differ. The caller must change generation whenever lighting changes.
Probe solveProbeMoving(const BVH& bvh, Vec3 position, const PreparedLighting& lighting,
                       unsigned rays, uint32_t seed, const BVH& moving,
                       StaticPathRecord& record, uint64_t generation,
                       MovingSolveStats* stats = nullptr);
Vec3 evaluateIrradiance(const Probe& probe, Vec3 surfaceNormal);
// Chebyshev-style leak rejection; a heuristic, not an exact visibility query.
float probeVisibility(const Probe& probe, Vec3 probeToReceiver, float distance,
                      float bias = .05f);

} // namespace NorthlightGI
