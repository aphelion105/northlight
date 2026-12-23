#include "world_mesh_plan.h"
#if defined(_WIN32) && defined(__i386__) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_NATIVE_GX)
#include <windows.h>
#include <atomic>
#endif
#include "material_byte_ops.h"
#include "world_mesh_pages.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <cstring>
#include <unordered_map>
#include <utility>
#include <map>
#include <list>

namespace NorthlightWorldMesh {
namespace {
using NorthlightGI::Vec3;
bool finite(Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
template<class Scene,class Allowed>
bool prepareLampTriangles(const Scene& scene,WorldMeshUploadPlan& plan,Allowed allowed){
    for(auto& batch:plan.batches){
        if(!batch.lampSourceId||scene.materials[batch.material].lampLocalId<0x800000u||!batch.count||batch.count>4096)continue;
        if(!allowed(sizeof(Batch::LampTriangles)+batch.count*sizeof(Batch::LampTriangles::value_type)))return false;
        auto triangles=std::make_shared<Batch::LampTriangles>();
        triangles->reserve(batch.count);
        for(size_t i=batch.start;i<size_t(batch.start)+batch.count*3;i+=3)
            triangles->push_back({scene.vertices[plan.pagingIndex(i)].position,scene.vertices[plan.pagingIndex(i+1)].position,scene.vertices[plan.pagingIndex(i+2)].position});
        batch.lampTriangles=std::move(triangles);
    }
    return true;
}
struct Group {uint64_t key=0;uint32_t count=0,cursor=0;};
struct ContentCell {
    int x=0,y=0,z=0,chunkX=-1,chunkY=-1;bool terrain=false,pointOnly=false;
    bool operator==(const ContentCell& b)const{return x==b.x&&y==b.y&&z==b.z&&chunkX==b.chunkX&&chunkY==b.chunkY&&terrain==b.terrain&&pointOnly==b.pointOnly;}
};
struct CellHash {size_t operator()(const ContentCell& c)const{
    uint64_t h=1469598103934665603ull;
    for(auto v:{c.x,c.y,c.z,c.chunkX,c.chunkY,int(c.terrain),int(c.pointOnly)}){h^=uint32_t(v);h*=1099511628211ull;}return size_t(h);
}};
int cellCoordinate(float a,float b,float c,bool fast){
    const double scaled=(double(a)+b+c)/(3.0*64.0);
    if(fast)return signedCell(scaled);
    const double value=std::floor(scaled);
    // Finite asset vertices can still exceed the indexing domain. A shared
    // overflow cell is conservative: it only causes extra invalidations.
    return value>=INT32_MIN&&value<=INT32_MAX?int(value):0;
}
NorthlightLocalShadowSignature::Digest materialIdentity(const NorthlightGI::WorldMaterial& meta,const NorthlightGI::WorldMaterial& m){
    NorthlightLocalShadowSignature::Hasher hash;
    hash.scalar(meta.alphaCutoff);hash.word(meta.addressU);hash.word(meta.addressV);
    if(meta.lampSourceId){hash.word(uint32_t(meta.lampSourceId));hash.word(uint32_t(meta.lampSourceId>>32));}
    if(meta.pointOnly)hash.word(0x504f494e); // Nearest-sampled transmission has distinct coverage semantics.
    // This is the upload's actual coverage texture, including implicit white.
    const bool cutout=meta.alphaCutoff>0&&m.texelBytes()!=0;
    hash.word(cutout?m.width:1);hash.word(cutout?m.height:1);
    if(cutout){const auto pixels=m.texels();for(size_t i=3;i<pixels.size();i+=4)hash.word(pixels[i]);}else hash.word(255);
    return hash.finish();
}

// Material slots encode independent cutoffs/owners, not independent images.
// Share exact cutout pixels through preparation, spooling and GPU upload.
template<class Texel,class Allowed>
bool prepareMaterials(const std::vector<NorthlightGI::WorldMaterial>& materials,Texel texel,
                      bool spooled,bool alphaOnly,WorldMeshUploadPlan& next,Allowed allowed){
    next.materials.resize(materials.size());
    std::unordered_map<NorthlightMeshPageKey::Key,std::vector<uint32_t>,NorthlightMeshPageKey::KeyHash> owners;
    for(size_t i=0;i<materials.size();++i){
        const auto& meta=materials[i];const auto& source=texel(i);auto& dest=next.materials[i];
        dest.alphaCutoff=meta.alphaCutoff;dest.terrain=meta.terrain;dest.alphaOnly=alphaOnly;
        const auto pixels=source.texels();
        if(meta.alphaCutoff<=0||pixels.empty()||(alphaOnly&&NorthlightMaterialBytes::minimumAlpha(pixels.data(),pixels.size())==255))
            dest.bgra.assign(dest.stride(),255);
        else{
            dest.width=source.width;dest.height=source.height;
            // Hash the shader input. For coverage-only plans, RGB can differ even
            // when the same texture can be bound for both material slots.
            const size_t count=pixels.size()/4;
            std::array<uint8_t,4096> alpha;
            auto coverageBlocks=[&](auto consume){
                for(size_t pos=0;pos<count;pos+=alpha.size()){
                    const auto n=std::min(alpha.size(),count-pos);
                    for(size_t j=0;j<n;++j)alpha[j]=pixels[(pos+j)*4+3];
                    consume(alpha.data(),n);
                }
            };
            NorthlightMeshPageKey::Hasher identity;
            if(alphaOnly)coverageBlocks([&](const uint8_t* p,size_t n){identity.bytes(p,n);});
            else identity.bytes(pixels.data(),pixels.size());
            const auto key=identity.finish(dest.width,dest.height);
            auto& candidates=owners[key];
            auto identical=[&](uint32_t index){
                const auto other=texel(index).texels();
                if(!alphaOnly||other.data()==pixels.data())return other==pixels;
                for(size_t p=3;p<pixels.size();p+=4)if(other[p]!=pixels[p])return false;
                return true;
            };
            for(uint32_t index:candidates)if(identical(index)){
                auto& owner=next.materials[index];dest.textureOwner=index;dest.textureIdentity=owner.textureIdentity;
                dest.spooled=owner.spooled;dest.fileOffset=owner.fileOffset;
                if(!owner.spooled){
                    if(!owner.sharedBgra)owner.sharedBgra=std::make_shared<const std::vector<uint8_t>>(std::move(owner.bgra));
                    dest.sharedBgra=owner.sharedBgra;
                }
                break;
            }
            if(dest.textureOwner!=UINT32_MAX)continue;
            dest.sourceTexels=source.sharedTexels;
#if defined(_WIN32) && !defined(_WIN64)
            // The slice identity survives eviction. Never use a mapped
            // address as the identity of an upload.
            if(source.window)dest.sourceTexels=source.window;
#endif
            candidates.push_back(uint32_t(i));
            if(alphaOnly){
                if(spooled){
                    if(!next.temporary)next.temporary=std::make_shared<NorthlightGI::TemporaryGeometryFile>();
                    dest.spooled=true;dest.fileOffset=next.temporary->size();
                    coverageBlocks([&](const uint8_t* p,size_t n){next.temporary->append(p,n);});
                }else{
                    if(!allowed(count))return false;
                    dest.bgra.resize(count);
                    for(size_t j=0;j<count;++j)dest.bgra[j]=pixels[j*4+3];
                }
                dest.textureIdentity.words={key.lo,key.hi};next.textureBytes+=dest.bgraBytes();continue;
            }
            if(spooled){
                if(!next.temporary)next.temporary=std::make_shared<NorthlightGI::TemporaryGeometryFile>();
                dest.spooled=true;dest.fileOffset=next.temporary->size();
                NorthlightLocalShadowSignature::Hasher hash;hash.word(dest.width);hash.word(dest.height);
                std::array<uint8_t,65536> converted;
                for(size_t offset=0;offset<pixels.size();){
                    const auto bytes=std::min(converted.size(),pixels.size()-offset);
                    NorthlightMaterialBytes::swapRedBlue(pixels.data()+offset,converted.data(),bytes);
                    for(size_t p=0;p<bytes;p+=4){uint32_t pixel;std::memcpy(&pixel,converted.data()+p,4);hash.word(pixel);}
                    next.temporary->append(converted.data(),bytes);offset+=bytes;
                }
                dest.textureIdentity=hash.finish();next.textureBytes+=dest.pixelBytes();continue;
            }
            if(!allowed(pixels.size()))return false;
            dest.bgra.resize(pixels.size());
            NorthlightMaterialBytes::swapRedBlue(pixels.data(),dest.bgra.data(),pixels.size());
        }
        NorthlightLocalShadowSignature::Hasher hash;hash.word(dest.width);hash.word(dest.height);
        if(alphaOnly)hash.word(255);
        else for(size_t p=0;p<dest.bgra.size();p+=4){uint32_t pixel;std::memcpy(&pixel,dest.bgra.data()+p,4);hash.word(pixel);}
        dest.textureIdentity=hash.finish();next.textureBytes+=dest.bgraBytes();
    }
    return true;
}

bool terrainChunk(Vec3 a,Vec3 b,Vec3 c,int& x,int& y,bool fast){
    // Identical grid origin, step and tolerance to terrain_capture_bounds.h.
    constexpr double origin=17066.666666666666,step=100.0/3.0,tolerance=.03;
    double centerX=(double(a.x)+b.x+c.x)/3,centerY=(double(a.y)+b.y+c.y)/3;
    int cx,cy;
    if(!gridCell((origin-centerY)/step,(origin-centerX)/step,cx,cy,fast))return false;
    double lowX=origin-(cy+1)*step,highX=origin-cy*step;
    double lowY=origin-(cx+1)*step,highY=origin-cx*step;
    for(Vec3 p:{a,b,c})if(p.x<lowX-tolerance||p.x>highX+tolerance||p.y<lowY-tolerance||p.y>highY+tolerance)return false;
    x=cx;y=cy;return true;
}
// Sort key: [cell 22][low 42]. low = (y+1, x+1, material) chunk-major or (material, y+1, x+1) material-major.
constexpr uint32_t MaterialBits=20,NoCell=0x3FFFFF;
uint64_t key(uint32_t cell,uint32_t material,int x,int y,bool chunkMajor){
    const uint64_t chunk=(uint64_t(y+1)<<11)|uint64_t(x+1);
    return (uint64_t(cell)<<42)|(chunkMajor?(chunk<<MaterialBits)|material:(uint64_t(material)<<22)|chunk);
}
// Coarse cell of a triangle's centroid in the terrain chunk grid (terrain_capture_bounds.h convention).
uint32_t spatialCell(Vec3 a,Vec3 b,Vec3 c,unsigned cellChunks,int x,int y,bool fast){
    if(!cellChunks)return 0;
    constexpr double origin=17066.666666666666,step=100.0/3.0;
    // A validated terrain chunk already used the identical grid and centroid.
    if((!fast||x<0)&&!gridCell((origin-(double(a.y)+b.y+c.y)/3)/step,
                               (origin-(double(a.x)+b.x+c.x)/3)/step,x,y,fast))return NoCell;
    return (uint32_t(y)/cellChunks<<11)|(uint32_t(x)/cellChunks);
}
}

static inline void hashVertex(NorthlightLocalShadowSignature::Hasher& h,const NorthlightGI::WorldVertex& v){
    h.scalar(v.position.x);h.scalar(v.position.y);h.scalar(v.position.z);h.scalar(v.u);h.scalar(v.v);
}
#if defined(_WIN32) && defined(__i386__) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_NATIVE_GX)
// One owner assigns cells and batches in original order. Workers only read
// validated, resident triangle ranges. File-backed arrays have a mutable
// cursor and must stay on the serial path. No D3D calls on these workers.
template<class Scene> class ShadowDigests {
    using Digest=NorthlightLocalShadowSignature::Digest;
    static constexpr unsigned Block=8192,Grain=256;
    struct Storage {std::array<Digest,Block> pages[2];};
    const Scene& scene;
    const std::vector<Digest>& materials;
    const size_t first,count;
    std::unique_ptr<Storage> data;
    PTP_WORK work=nullptr;
    unsigned lanes=0;
    std::atomic<unsigned> cursor{0};
    size_t base=0;
    void compute(){
        const auto limit=std::min<size_t>(Block,count-base);
        auto& dst=data->pages[(base/Block)&1];
        for(;;){
            const auto start=cursor.fetch_add(Grain,std::memory_order_relaxed);
            if(start>=limit)return;
            const auto end=std::min<size_t>(limit,start+Grain);
            for(size_t i=start;i<end;++i){
                const auto& t=scene.triangles[first+base+i];
                NorthlightLocalShadowSignature::Hasher content(materials[t.material]);
                for(uint32_t vertex:{t.v0,t.v1,t.v2}){
                    hashVertex(content,scene.vertices[vertex]);
                }
                dst[i]=content.finish(1);
            }
        }
    }
    static void CALLBACK worker(PTP_CALLBACK_INSTANCE,void* context,PTP_WORK){
        static_cast<ShadowDigests*>(context)->compute();
    }
    void submit(size_t at){
        base=at;cursor.store(0,std::memory_order_relaxed);
        for(unsigned i=0;i<lanes;++i)SubmitThreadpoolWork(work);
    }
public:
    ShadowDigests(const Scene& s,const std::vector<Digest>& materials_,size_t start,size_t n,
                  const NorthlightGI::AllocationAdmission& admit,bool parallel)
        :scene(s),materials(materials_),first(start),count(n){
        if(count<65536||!parallel||s.vertices.spooled()||s.triangles.spooled())return;
        SYSTEM_INFO info{};GetSystemInfo(&info);
        lanes=std::min(3u,unsigned(info.dwNumberOfProcessors)/4);
        if(!lanes||(admit&&!admit(sizeof(Storage))))return;
        data.reset(new(std::nothrow) Storage);
        if(!data)return;
        work=CreateThreadpoolWork(worker,this,nullptr);
        if(work)submit(0);
    }
    void finish(){
        if(work){WaitForThreadpoolWorkCallbacks(work,TRUE);CloseThreadpoolWork(work);work=nullptr;}
        data.reset();
    }
    ~ShadowDigests(){finish();}
    const Digest* get(size_t i){
        if(!work)return nullptr;
        if(!(i%Block)){
            // Finish any unclaimed grain locally so delayed callbacks can be
            // canceled. Drain running callbacks before recycling their page.
            compute();
            WaitForThreadpoolWorkCallbacks(work,TRUE);
            if(i+Block<count)submit(i+Block);
        }
        return &data->pages[(i/Block)&1][i%Block];
    }
};
#endif
template<class Scene> static bool buildCore(const Scene& scene,WorldMeshUploadPlan& output,std::string& error,const NorthlightGI::AllocationAdmission& admit,const std::vector<NorthlightGI::WorldMaterial>* textures,const PlanOptions& order,
    size_t first=0,size_t count=SIZE_MAX,bool geometryOnly=false,const std::vector<uint32_t>* textureMap=nullptr,
    const std::vector<NorthlightLocalShadowSignature::Digest>* preparedIdentities=nullptr,std::vector<uint32_t>* batchCells=nullptr,std::vector<ContentCell>* recordCells=nullptr,std::vector<uint32_t>* triangleOrder=nullptr,bool validateVertices=true){
    const size_t triangleCount=count==SIZE_MAX?scene.triangles.size():count;
    if(first>scene.triangles.size()||triangleCount>scene.triangles.size()-first){error="Invalid prepared triangle range";return false;}
    static_assert(sizeof(NorthlightGI::WorldVertex)==32,"D3D world vertex layout must remain 32 bytes");
    error.clear();WorldMeshUploadPlan next;
    const uint64_t vertexBytes=uint64_t(scene.vertices.size())*sizeof(NorthlightGI::WorldVertex);
    const uint64_t indexBytes=uint64_t(triangleCount)*3*sizeof(uint32_t);
    if(vertexBytes>UINT32_MAX||indexBytes>UINT32_MAX||scene.materials.size()>UINT32_MAX){
        error="Mesh upload exceeds D3D9 32-bit buffer size";return false;
    }
    if(validateVertices)for(const auto& v:scene.vertices)if(!finite(v.position)||!finite(v.normal)||!std::isfinite(v.u)||!std::isfinite(v.v)){
        error="Nonfinite upload vertex";return false;
    }
    // Texel data of material i (width, height, rgba): textures[i] when supplied, else the scene's own.
    auto texel=[&](size_t i)->const NorthlightGI::WorldMaterial&{return textureMap?(*textures)[(*textureMap)[i]]:textures&&i<textures->size()?(*textures)[i]:scene.materials[i];};
    if(!textureMap&&textures&&textures->size()>scene.materials.size()){error="Invalid upload material";return false;}
    for(size_t i=0;i<scene.materials.size();++i){
        const auto& m=scene.materials[i];const auto& x=texel(i);
        if(x.width>4096||x.height>4096||((x.width==0)!=(x.height==0))||
           uint64_t(x.width)*x.height*4!=x.texelBytes()||!std::isfinite(m.alphaCutoff)||m.alphaCutoff<0||m.alphaCutoff>1){
            error="Invalid upload material";return false;
        }
    }
    auto allowed=[&](uint64_t bytes){if(!admit||admit(bytes))return true;error="Geometry allocation deferred";return false;};
    if(scene.materials.size()>=(1u<<MaterialBits)){error="Too many upload materials";return false;}
    try{
        auto records=std::make_shared<NorthlightLocalShadowSignature::Records>();
        std::unordered_map<ContentCell,uint32_t,CellHash> cells;
        cells.reserve(std::min<size_t>(triangleCount,4096));
        ContentCell previousCell;uint32_t previousRecord=0;bool previousValid=false;
        std::vector<NorthlightLocalShadowSignature::Digest> materialIdentities;
        const auto* identities=preparedIdentities;
        if(!identities){
            if(!allowed(scene.materials.size()*sizeof(NorthlightLocalShadowSignature::Digest)))return false;
            materialIdentities.reserve(scene.materials.size());
            for(size_t i=0;i<scene.materials.size();++i)materialIdentities.push_back(materialIdentity(scene.materials[i],texel(i)));
            identities=&materialIdentities;
        }
        // Group counts first, then prefix allocation and stable linear scatter.
        // This avoids one temporary vector/allocation chain for every batch and
        // moves all sorting/packing away from the game's render thread.
        auto keys=[&](){if constexpr(std::is_same_v<Scene,NorthlightGI::WorldScene>)return std::vector<uint32_t>{};else return ChunkedBuffer<uint32_t>{&admit,scene.vertices.spooled()};}();
        if constexpr(std::is_same_v<Scene,NorthlightGI::WorldScene>){if(!allowed(triangleCount*sizeof(uint32_t)))return false;keys.reserve(triangleCount);}
        std::unordered_map<uint64_t,Group> counts;
        counts.reserve(std::min({scene.materials.size()+512,size_t(16384),triangleCount}));
        uint64_t previousKey=0;Group* previousCount=nullptr;
        for(size_t triangle=first;triangle<first+triangleCount;++triangle){const auto& t=scene.triangles[triangle];
            if(t.v0>=scene.vertices.size()||t.v1>=scene.vertices.size()||t.v2>=scene.vertices.size()||t.material>=scene.materials.size()){
                error="Invalid upload triangle index";return false;
            }
            int x=-1,y=-1;
            if(scene.materials[t.material].terrain&&!terrainChunk(scene.vertices[t.v0].position,scene.vertices[t.v1].position,scene.vertices[t.v2].position,x,y,order.fastCells))
                ++next.unmaskableTerrainTriangles;
            // Keep a proven lamp enclosure together even across cell edges.
            // Multiple instances then share a larger batch and fail closed.
            const uint32_t cell=scene.materials[t.material].lampSourceId?0:spatialCell(scene.vertices[t.v0].position,scene.vertices[t.v1].position,scene.vertices[t.v2].position,order.cellChunks,x,y,order.fastCells);
            uint64_t k=key(cell,t.material,x,y,order.chunkMajor);
            if(!previousCount||k!=previousKey){previousCount=&counts[k];previousKey=k;}
            if(!previousCount->count){previousCount->key=k;previousCount->cursor=uint32_t(counts.size()-1);}
            keys.push_back(previousCount->cursor);++previousCount->count; // references survive a rehash
        }
        std::vector<Group> groups;groups.reserve(counts.size());
        for(const auto& pair:counts)groups.push_back(pair.second);
        std::sort(groups.begin(),groups.end(),[](const Group&a,const Group&b){return a.key<b.key;});
        if(!allowed(groups.size()*sizeof(uint32_t)))return false;
        std::vector<uint32_t> lookup(groups.size());
        std::shared_ptr<ChunkedBuffer<uint32_t>> chunkIndices;
        if constexpr(std::is_same_v<Scene,NorthlightGI::WorldScene>){if(!allowed(triangleCount*3*sizeof(uint32_t)))return false;next.indices.resize(triangleCount*3);}
        else{chunkIndices=std::make_shared<ChunkedBuffer<uint32_t>>(&admit,scene.vertices.spooled());chunkIndices->resize(triangleCount*3);}
        if(triangleOrder)triangleOrder->resize(triangleCount);
        if(!allowed(groups.size()*sizeof(Batch)))return false;next.batches.reserve(groups.size());
        uint32_t offset=0;
        for(uint32_t i=0;i<groups.size();++i){
            auto& g=groups[i];lookup[g.cursor]=i;g.cursor=offset;
            const uint64_t low=g.key&((1ull<<42)-1);
            const uint32_t material=order.chunkMajor?uint32_t(low&((1u<<MaterialBits)-1)):uint32_t(low>>22);
            const uint64_t chunk=order.chunkMajor?low>>MaterialBits:low&((1u<<22)-1);
            int x=int(chunk&2047)-1,y=int((chunk>>11)&2047)-1;
            next.batches.push_back({offset,g.count,material,x,y,scene.materials[material].terrain});next.batches.back().pointOnly=scene.materials[material].pointOnly;next.batches.back().lampSourceId=scene.materials[material].lampSourceId;if(batchCells)batchCells->push_back(uint32_t(g.key>>42));offset+=g.count*3;
        }
        uint32_t groupIndex=0;
#if defined(_WIN32) && defined(__i386__) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_NATIVE_GX)
        ShadowDigests<Scene> prepared(scene,*identities,first,triangleCount,admit,order.fastCells);
#endif
        for(size_t i=0;i<triangleCount;++i){
#if defined(_WIN32) && defined(__i386__) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_NATIVE_GX)
            const auto* digest=prepared.get(i);
#else
            constexpr const NorthlightLocalShadowSignature::Digest* digest=nullptr;
#endif
            if(!i||keys[i]!=previousKey){groupIndex=lookup[keys[i]];previousKey=keys[i];}
            auto& group=groups[groupIndex];auto& batch=next.batches[groupIndex];const auto& t=scene.triangles[first+i];
            if(triangleOrder)(*triangleOrder)[group.cursor/3]=uint32_t(i);
            if constexpr(std::is_same_v<Scene,NorthlightGI::WorldScene>){next.indices[group.cursor++]=t.v0;next.indices[group.cursor++]=t.v1;next.indices[group.cursor++]=t.v2;}
            else{(*chunkIndices)[group.cursor++]=t.v0;(*chunkIndices)[group.cursor++]=t.v1;(*chunkIndices)[group.cursor++]=t.v2;}
            NorthlightLocalShadowSignature::Record* record=nullptr;
            if(records){
                const auto a=scene.vertices[t.v0].position,b=scene.vertices[t.v1].position,c=scene.vertices[t.v2].position;
                ContentCell cell{cellCoordinate(a.x,b.x,c.x,order.fastCells),cellCoordinate(a.y,b.y,c.y,order.fastCells),cellCoordinate(a.z,b.z,c.z,order.fastCells),batch.chunkX,batch.chunkY,batch.terrain,batch.pointOnly};
                auto found=previousValid&&cell==previousCell?cells.end():cells.find(cell);
                if(previousValid&&cell==previousCell)record=&(*records)[previousRecord];
                else if(found==cells.end()){
                    // Optional metadata must not become an unbounded allocation.
                    // Null records retain the old generation invalidation rule.
                    if(records->size()>=65536){records.reset();cells.clear();if(recordCells)recordCells->clear();}
                    else{
                        if(records->size()==records->capacity()){
                            size_t capacity=std::max<size_t>(geometryOnly?1:64,records->capacity()*2);
                            if(!allowed(capacity*sizeof(NorthlightLocalShadowSignature::Record)))return false;
                            records->reserve(capacity);
                        }
                        const uint32_t id=uint32_t(records->size());cells.emplace(cell,id);records->emplace_back();
                        if(recordCells)recordCells->push_back(cell);record=&records->back();record->chunkX=batch.chunkX;record->chunkY=batch.chunkY;record->terrain=batch.terrain;record->pointOnly=batch.pointOnly;
                        previousCell=cell;previousRecord=id;previousValid=true;
                    }
                }else {record=&(*records)[found->second];previousCell=cell;previousRecord=found->second;previousValid=true;}
            }
            NorthlightLocalShadowSignature::Hasher content((*identities)[t.material]);
            for(uint32_t vertex:{t.v0,t.v1,t.v2}){
                const auto& v=scene.vertices[vertex];const auto p=v.position;
                batch.boundsLow.x=std::min(batch.boundsLow.x,p.x);batch.boundsHigh.x=std::max(batch.boundsHigh.x,p.x);
                batch.boundsLow.y=std::min(batch.boundsLow.y,p.y);batch.boundsHigh.y=std::max(batch.boundsHigh.y,p.y);
                batch.boundsLow.z=std::min(batch.boundsLow.z,p.z);batch.boundsHigh.z=std::max(batch.boundsHigh.z,p.z);
                if(record){
                    record->low.x=std::min(record->low.x,p.x);record->high.x=std::max(record->high.x,p.x);
                    record->low.y=std::min(record->low.y,p.y);record->high.y=std::max(record->high.y,p.y);
                    record->low.z=std::min(record->low.z,p.z);record->high.z=std::max(record->high.z,p.z);
                    if(!digest)hashVertex(content,v);
                }
            }
            if(record)record->content.add(digest?*digest:content.finish(1));
        }
#if defined(_WIN32) && defined(__i386__) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_NATIVE_GX)
        prepared.finish();
#endif
        next.localShadowRecords=std::move(records);
        // Per-triangle sort keys are dead after scatter. In a city they can
        // otherwise overlap another ~16 MiB of cutout upload textures.
        if constexpr(std::is_same_v<Scene,NorthlightGI::WorldScene>)std::vector<uint32_t>().swap(keys);else keys=ChunkedBuffer<uint32_t>{};
        if(!geometryOnly&&!prepareMaterials(scene.materials,texel,scene.vertices.spooled(),order.alphaOnly,next,allowed))return false;
        if(next.temporary)next.temporary->flush();
        if(chunkIndices){chunkIndices->detachAdmission();next.pagingIndices=std::move(chunkIndices);}
        if(!prepareLampTriangles(scene,next,allowed))return false;
    }catch(const std::bad_alloc&){error="Geometry allocation deferred";return false;}
     catch(const NorthlightGI::TemporaryGeometryError& failure){error=failure.what();return false;}
     catch(...){error="Cannot allocate world mesh upload plan";return false;}
    if constexpr(std::is_same_v<Scene,NorthlightGI::WorldScene>)next.source=&scene;
    next.vertexCount=uint32_t(scene.vertices.size());next.triangleCount=uint32_t(triangleCount);
    next.vertexBytes=vertexBytes;next.indexBytes=indexBytes;
    output=std::move(next);return true;
}
namespace {
using PreparationCharge=NorthlightGI::SceneMemoryCharge;
struct PreparedGeometry {
    WorldMeshUploadPlan plan;
    std::vector<uint16_t> order16;std::vector<uint32_t> order32,batchCells;
    std::vector<ContentCell> recordCells;
    std::vector<NorthlightLocalShadowSignature::Digest> materials;
    std::weak_ptr<const void> source;bool weakIdentity=false;
    std::shared_ptr<const PreparationCharge> charge;
    uint32_t triangleAt(size_t i)const{return order16.empty()?order32[i]:order16[i];}
    uint64_t bytes()const{return sizeof(*this)+plan.cpuBytes()+order16.capacity()*2+(order32.capacity()+batchCells.capacity())*4+recordCells.capacity()*sizeof(ContentCell)+materials.capacity()*sizeof(materials[0])+256;}
};
struct PreparedPart {std::shared_ptr<const PreparedGeometry> data;uint32_t first=0;std::vector<uint32_t> materials;};
}
struct PreparationCache::Impl {
    std::shared_ptr<NorthlightGI::SceneMemoryBudget> budget=std::make_shared<NorthlightGI::SceneMemoryBudget>(UINT64_MAX);
    uint64_t limit=0;
    struct PageMemo {std::shared_ptr<const PreparationLayout> layout;NorthlightWorldMeshPages::Plan pages;std::shared_ptr<const PreparationCharge> charge;};
    std::shared_ptr<const PageMemo> pageMemo;
    struct Entry {
        std::shared_ptr<const PreparedGeometry> data;
        std::list<std::string>::iterator recent;
        bool protectedThisBuild=true;
    };
    std::map<std::string,Entry> pieces;
    std::list<std::string> recent;
    Stats stats;
    auto erase(std::map<std::string,Entry>::iterator i){recent.erase(i->second.recent);return pieces.erase(i);}
    void evict(){erase(pieces.find(recent.front()));}
    void clean(){
        for(auto i=pieces.begin();i!=pieces.end();){
            if(i->second.data->weakIdentity&&i->second.data->source.expired())i=erase(i);
            else {i->second.protectedThisBuild=false;++i;}
        }
    }
    void protect(Entry& entry){
        entry.protectedThisBuild=true;
        recent.splice(recent.end(),recent,entry.recent);
    }
    void trim(){while(!pieces.empty()&&budget->used.load(std::memory_order_relaxed)>limit)evict();}
    std::shared_ptr<const PreparationCharge> charge(uint64_t bytes){
        if(bytes>limit)return {};
        if(budget->used.load(std::memory_order_relaxed)>limit-bytes)pageMemo.reset();
        while(!pieces.empty()&&budget->used.load(std::memory_order_relaxed)>limit-bytes){
            auto oldest=pieces.find(recent.front());
            // Protected entries form the tail. Unindexing a live owner cannot
            // free its charge, and would force the next build to prepare it again.
            if(oldest->second.protectedThisBuild)return {};
            if(oldest->second.data.use_count()>1)protect(oldest->second);
            else erase(oldest);
        }
        if(budget->used.load(std::memory_order_relaxed)>limit-bytes)return {};
        return NorthlightGI::SceneMemoryCharge::acquire(budget,bytes);
    }
};
void WorldMeshUploadPlan::accountMemory(NorthlightMemoryFootprint::Counter& memory,bool includeObject)const{
    using namespace NorthlightMemoryFootprint;
    if(includeObject){if(!memory.visit(this))return;memory.add(Metadata,sizeof(*this));}
    memory.vector(Upload,indices);memory.vector(Metadata,batches);memory.vector(Metadata,materials);
    for(const auto& batch:batches)if(batch.lampTriangles){memory.allocation(Metadata,batch.lampTriangles.get(),sizeof(*batch.lampTriangles));memory.vector(Metadata,*batch.lampTriangles);}
    for(const auto& material:materials){memory.vector(Texels,material.bgra);if(material.sharedBgra&&memory.visit(material.sharedBgra.get())){memory.add(Metadata,sizeof(*material.sharedBgra)+64);memory.vector(Texels,*material.sharedBgra);}}
    memory.vector(Metadata,completePlacements);for(const auto& p:completePlacements)memory.string(p.modelKey);
    for(const auto& chunk:fixedTerrainChunks)memory.allocation(Metadata,&chunk,sizeof(chunk));
    if(localShadowRecords){memory.allocation(Metadata,localShadowRecords.get(),sizeof(*localShadowRecords));memory.vector(Metadata,*localShadowRecords);}
    if(ownedSource&&memory.visit(ownedSource.get())){memory.add(Metadata,sizeof(*ownedSource));ownedSource->accountMemory(memory);}
    if(pagingVertices){memory.allocation(Metadata,pagingVertices.get(),sizeof(*pagingVertices));memory.vector(Upload,*pagingVertices);}
    if(pagingChunks&&memory.visit(pagingChunks.get())){memory.add(Metadata,sizeof(*pagingChunks));pagingChunks->accountMemory(memory,Upload);}
    if(pagingIndices&&memory.visit(pagingIndices.get())){memory.add(Metadata,sizeof(*pagingIndices));pagingIndices->accountMemory(memory,Upload);}
    if(preparationLayout&&memory.visit(preparationLayout.get())){
        memory.add(Metadata,sizeof(*preparationLayout));memory.vector(Metadata,*preparationLayout);
        for(const auto& part:*preparationLayout)memory.vector(Metadata,part.materials);
        // Opaque preparation owners are reported by the preparation ledger;
        // do not add its inclusive charge again to this capacity-based scope.
    }
    const auto upload=payload.share();
    if(upload&&memory.visit(upload.get())){
        memory.add(Metadata,sizeof(*upload));
        if(upload->pages&&memory.visit(upload->pages.get())){memory.add(Metadata,upload->pageMetadataBytes);memory.add(Upload,upload->pageStorageBytes);}
        if(memory.visit(&upload->materials)){memory.add(Metadata,upload->materialMetadataBytes);memory.add(Texels,upload->materialPixelBytes);}
    }
}
void PreparationCache::accountMemory(NorthlightMemoryFootprint::Counter& memory)const{
    using namespace NorthlightMemoryFootprint;
    if(!memory.visit(impl_.get()))return;
    memory.add(Metadata,sizeof(Impl));
    for(const auto& entry:impl_->pieces){
        memory.allocation(Metadata,&entry,sizeof(entry));memory.string(entry.first);
        const auto& value=*entry.second.data;
        if(!memory.visit(&value))continue;
        memory.add(Metadata,sizeof(value));value.plan.accountMemory(memory,false);
        memory.vector(Metadata,value.order16);memory.vector(Metadata,value.order32);memory.vector(Metadata,value.batchCells);
        memory.vector(Metadata,value.recordCells);memory.vector(Metadata,value.materials);
    }
    for(const auto& key:impl_->recent){memory.allocation(Metadata,&key,sizeof(key));memory.string(key);}
    const auto& memo=impl_->pageMemo;
    if(memo&&memory.visit(memo.get())){
        memory.add(Metadata,sizeof(*memo));memo->pages.accountMemory(memory,false);
        if(memo->layout&&memory.visit(memo->layout.get())){
            memory.add(Metadata,sizeof(*memo->layout));memory.vector(Metadata,*memo->layout);
            for(const auto& part:*memo->layout)memory.vector(Metadata,part.materials);
        }
    }
}
PreparationCache::PreparationCache():impl_(new Impl){}
PreparationCache::~PreparationCache()=default;
void PreparationCache::setLimit(uint64_t bytes){impl_->limit=bytes;if(impl_->budget->used.load()>bytes)impl_->pageMemo.reset();impl_->clean();impl_->trim();impl_->stats.bytes=impl_->budget->used.load();impl_->stats.entries=impl_->pieces.size();}
void PreparationCache::reset(){impl_->pageMemo.reset();impl_->pieces.clear();impl_->recent.clear();impl_->stats.bytes=impl_->budget->used.load();impl_->stats.entries=0;}
const PreparationCache::Stats& PreparationCache::stats()const{impl_->stats.bytes=impl_->budget->used.load(std::memory_order_relaxed);impl_->stats.entries=impl_->pieces.size();return impl_->stats;}
bool PreparationCache::reuseResident(const WorldMeshUploadPlan& input,NorthlightWorldMeshPages::Plan& output,const NorthlightMeshPageKey::KeySet& resident,const NorthlightGI::AllocationAdmission& admit){
    const auto memo=impl_->pageMemo;
    if(!memo||!input.preparationLayout||memo->layout->size()!=input.preparationLayout->size())return false;
    for(size_t i=0;i<memo->layout->size();++i){const auto& a=(*memo->layout)[i];const auto& b=(*input.preparationLayout)[i];
        if(a.owner!=b.owner||a.firstTriangle!=b.firstTriangle||a.triangleCount!=b.triangleCount||a.materials!=b.materials)return false;}
    for(const auto& page:memo->pages.pages)if(!resident.count(page.key))return false;
    // Memo pages have no CPU vertex/index payload. Active GPU residency is
    // checked on every use; a lost/evicted page falls back to ordinary packing.
    if(admit&&!admit(memo->pages.pages.size()*sizeof(NorthlightWorldMeshPages::Page)+(memo->pages.batches.size()+memo->pages.pointSubBatches.size())*sizeof(NorthlightWorldMeshPages::Batch)+memo->pages.pointSubRanges.size()*sizeof(NorthlightWorldMeshPages::PointRange)))return false;
    try{auto next=memo->pages;
    if(NorthlightWorldMeshPages::validatePages(input,next))return false;
    ++impl_->stats.pageHits;impl_->stats.reusedPages+=next.pages.size();impl_->stats.reusedPageBytes+=next.vertexBytes+next.indexBytes;
    output=std::move(next);return true;}catch(const std::bad_alloc&){return false;}
}
void PreparationCache::rememberPages(const WorldMeshUploadPlan& input,const NorthlightWorldMeshPages::Plan& pages){
    if(!input.preparationLayout||NorthlightWorldMeshPages::validatePages(input,pages))return;
    try{
        uint64_t bytes=sizeof(Impl::PageMemo)+pages.pages.size()*sizeof(NorthlightWorldMeshPages::Page)+(pages.batches.size()+pages.pointSubBatches.size())*sizeof(NorthlightWorldMeshPages::Batch)+pages.pointSubRanges.size()*sizeof(NorthlightWorldMeshPages::PointRange)+64;
        if(pages.pointTree)bytes+=pages.pointTree->bytes();
        bytes+=sizeof(PreparationLayout)+input.preparationLayout->capacity()*sizeof(PreparationIdentity)+64;for(const auto& part:*input.preparationLayout)bytes+=part.materials.capacity()*4;
        auto charge=impl_->charge(bytes);if(!charge)return;
        auto memo=std::make_shared<Impl::PageMemo>();memo->charge=std::move(charge);memo->layout=input.preparationLayout;
        memo->pages.vertexBytes=pages.vertexBytes;memo->pages.indexBytes=pages.indexBytes;memo->pages.batches=pages.batches;memo->pages.pointSubBatches=pages.pointSubBatches;memo->pages.pointSubRanges=pages.pointSubRanges;memo->pages.pages.reserve(pages.pages.size());
        memo->pages.pointTree=pages.pointTree;
        for(const auto& page:pages.pages){memo->pages.pages.emplace_back();auto& p=memo->pages.pages.back();p.key=page.key;p.elided=true;}
        impl_->pageMemo=std::move(memo);impl_->stats.bytes=impl_->budget->used.load();
    }catch(const std::bad_alloc&){/* Optional acceleration never refuses a prepared upload. */}
}

bool buildChunkedUploadPlan(const ChunkedShadowScene& scene,WorldMeshUploadPlan& output,std::string& error,const NorthlightGI::AllocationAdmission& admit,const std::vector<NorthlightGI::WorldMaterial>* textures,const PlanOptions& order){return buildCore(scene,output,error,admit,textures,order);}
bool buildUploadPlan(const NorthlightGI::WorldScene& scene,WorldMeshUploadPlan& output,std::string& error,const NorthlightGI::AllocationAdmission& admit,const std::vector<NorthlightGI::WorldMaterial>* textures,const PlanOptions& order,const std::vector<PreparationPiece>* sources,PreparationCache* preparation){
    if(!preparation||!sources||sources->empty()||!preparation->impl_->limit)return buildCore(scene,output,error,admit,textures,order);
    const auto buildShared=[&]()->bool {
    auto& cache=*preparation->impl_;cache.clean();
    auto allowed=[&](uint64_t n){if(!admit||admit(n))return true;error="Geometry allocation deferred";return false;};
    try{
        if(uint64_t(scene.vertices.size())*sizeof(NorthlightGI::WorldVertex)>UINT32_MAX||uint64_t(scene.triangles.size())*12>UINT32_MAX||scene.materials.size()>UINT32_MAX){error="Mesh upload exceeds D3D9 32-bit buffer size";return false;}
        if(scene.materials.size()>=(1u<<MaterialBits)){error="Too many upload materials";return false;}
        // The public builder keeps the baseline validation, including unreferenced
        // vertices. Reused range preparation may then trust these immutable bytes.
        for(const auto& v:scene.vertices)if(!finite(v.position)||!finite(v.normal)||!std::isfinite(v.u)||!std::isfinite(v.v)){error="Nonfinite upload vertex";return false;}
        if(textures&&textures->size()>scene.materials.size()){error="Invalid upload material";return false;}
        std::vector<NorthlightLocalShadowSignature::Digest> identities;
        identities.reserve(scene.materials.size());
        for(size_t i=0;i<scene.materials.size();++i){const auto& m=scene.materials[i];const auto& x=textures&&i<textures->size()?(*textures)[i]:m;
            if(x.width>4096||x.height>4096||((x.width==0)!=(x.height==0))||uint64_t(x.width)*x.height*4!=x.texelBytes()||!std::isfinite(m.alphaCutoff)||m.alphaCutoff<0||m.alphaCutoff>1){error="Invalid upload material";return false;}
            identities.push_back(materialIdentity(m,x));}
        uint64_t end=0;
        for(const auto& p:*sources){if(!p.triangleCount||p.firstTriangle<end||uint64_t(p.firstTriangle)+p.triangleCount>scene.triangles.size())return buildCore(scene,output,error,admit,textures,order);end=uint64_t(p.firstTriangle)+p.triangleCount;
            for(auto material:p.materials)if(material!=UINT32_MAX&&material>=scene.materials.size())return buildCore(scene,output,error,admit,textures,order);}
        auto sourceKey=[&](const PreparationPiece& source){std::string result=source.identity;result.append(reinterpret_cast<const char*>(&order.cellChunks),sizeof(order.cellChunks));result.push_back(char(order.chunkMajor));return result;};
        // Protect current-region hits before an early boundary miss can evict a
        // common directional piece that appears later in legacy triangle order.
        for(const auto& source:*sources){auto found=cache.pieces.find(sourceKey(source));if(found!=cache.pieces.end())cache.protect(found->second);}
        std::vector<PreparedPart> parts;bool allProven=true;
        auto append=[&](uint32_t first,uint32_t count,const PreparationPiece* source)->bool{
            if(!count)return true;
            std::vector<uint32_t> map;
            if(source)map=source->materials;else {allProven=false;map.resize(scene.materials.size());for(uint32_t i=0;i<map.size();++i)map[i]=i;}
            std::vector<NorthlightLocalShadowSignature::Digest> digests;digests.reserve(map.size());
            for(auto i:map){auto digest=i==UINT32_MAX?NorthlightLocalShadowSignature::Digest{}:identities[i];if(i!=UINT32_MAX)digest.triangles=scene.materials[i].terrain;digests.push_back(digest);}
            std::string key;if(source)key=sourceKey(*source);
            auto found=source?cache.pieces.find(key):cache.pieces.end();std::shared_ptr<const PreparedGeometry> prepared;
            if(found!=cache.pieces.end()&&found->second.data->plan.triangleCount==count&&found->second.data->materials==digests&&(!found->second.data->weakIdentity||!found->second.data->source.expired())){
                prepared=found->second.data;cache.recent.splice(cache.recent.end(),cache.recent,found->second.recent);++cache.stats.hits;cache.stats.reusedTriangles+=count;
            }else if(found!=cache.pieces.end())cache.erase(found);
            if(!prepared){
                ++cache.stats.misses;cache.stats.preparedTriangles+=count;
                auto next=std::make_shared<PreparedGeometry>();
                if(!buildCore(scene,next->plan,error,admit,textures,order,first,count,true,nullptr,&identities,&next->batchCells,&next->recordCells,&next->order32,false))return false;
                for(auto& batch:next->plan.batches){auto slot=std::find(map.begin(),map.end(),batch.material);if(slot==map.end()){error="Prepared range material provenance mismatch";return false;}batch.material=uint32_t(slot-map.begin());}
                next->plan.source=nullptr;std::vector<uint32_t>().swap(next->plan.indices);
                if(count<=65536){if(!allowed(next->order32.size()*2))return false;next->order16.reserve(next->order32.size());for(uint32_t i:next->order32)next->order16.push_back(uint16_t(i));std::vector<uint32_t>().swap(next->order32);}
                next->materials=std::move(digests);if(source){next->source=source->owner;next->weakIdentity=source->weakIdentity;}
                if(source&&!key.empty()){
                    // Both the ordered lookup and LRU node own the identity string.
                    next->charge=cache.charge(next->bytes()+2*(key.capacity()+1));
                    if(next->charge){cache.recent.push_back(key);try{cache.pieces.emplace(key,PreparationCache::Impl::Entry{next,std::prev(cache.recent.end())});}catch(...){cache.recent.pop_back();throw;}}
                }
                prepared=std::move(next);
            }
            if(!prepared->charge)allProven=false;parts.push_back({std::move(prepared),first,std::move(map)});return true;
        };
        uint32_t first=0;
        for(const auto& source:*sources){if(!append(first,source.firstTriangle-first,nullptr)||!append(source.firstTriangle,source.triangleCount,&source))return false;first=source.firstTriangle+source.triangleCount;}
        if(!append(first,uint32_t(scene.triangles.size()-first),nullptr))return false;
        struct Span {size_t part=0,batch=0;};
        std::map<uint64_t,std::vector<Span>> groups;
        for(size_t i=0;i<parts.size();++i){const auto& p=parts[i];for(size_t j=0;j<p.data->plan.batches.size();++j){const auto& b=p.data->plan.batches[j];groups[key(p.data->batchCells[j],p.materials[b.material],b.chunkX,b.chunkY,order.chunkMajor)].push_back({i,j});}}
        WorldMeshUploadPlan next;
        if(!allowed(scene.triangles.size()*12)||!allowed(groups.size()*sizeof(Batch)))return false;
        next.indices.reserve(scene.triangles.size()*3);next.batches.reserve(groups.size());
        for(const auto& group:groups){Batch batch;batch.start=uint32_t(next.indices.size());const auto& head=parts[group.second[0].part];const auto& original=head.data->plan.batches[group.second[0].batch];batch.material=head.materials[original.material];batch.chunkX=original.chunkX;batch.chunkY=original.chunkY;batch.terrain=original.terrain;batch.pointOnly=original.pointOnly;batch.lampSourceId=original.lampSourceId;
            for(const auto& span:group.second){const auto& p=parts[span.part];const auto& b=p.data->plan.batches[span.batch];batch.count+=b.count;
                for(uint32_t j=b.start/3;j<b.start/3+b.count;++j){const auto& t=scene.triangles[p.first+p.data->triangleAt(j)];next.indices.insert(next.indices.end(),{t.v0,t.v1,t.v2});}
                batch.boundsLow.x=std::min(batch.boundsLow.x,b.boundsLow.x);batch.boundsLow.y=std::min(batch.boundsLow.y,b.boundsLow.y);batch.boundsLow.z=std::min(batch.boundsLow.z,b.boundsLow.z);
                batch.boundsHigh.x=std::max(batch.boundsHigh.x,b.boundsHigh.x);batch.boundsHigh.y=std::max(batch.boundsHigh.y,b.boundsHigh.y);batch.boundsHigh.z=std::max(batch.boundsHigh.z,b.boundsHigh.z);}
            next.batches.push_back(batch);}
        if(!prepareLampTriangles(scene,next,allowed))return false;
        auto records=std::make_shared<NorthlightLocalShadowSignature::Records>();std::unordered_map<ContentCell,size_t,CellHash> cells;
        for(const auto& p:parts){next.unmaskableTerrainTriangles+=p.data->plan.unmaskableTerrainTriangles;
            if(!records)continue;
            const auto& values=p.data->plan.localShadowRecords;if(!values){records.reset();continue;}
            for(size_t i=0;i<values->size();++i){const auto& cell=p.data->recordCells[i];const auto& value=(*values)[i];auto found=cells.find(cell);
                if(found==cells.end()){if(records->size()>=65536){records.reset();break;}if(!allowed((records->size()+1)*sizeof(value)))return false;cells.emplace(cell,records->size());records->push_back(value);}
                else{auto& record=(*records)[found->second];record.content.add(value.content);
                    record.low.x=std::min(record.low.x,value.low.x);record.low.y=std::min(record.low.y,value.low.y);record.low.z=std::min(record.low.z,value.low.z);
                    record.high.x=std::max(record.high.x,value.high.x);record.high.y=std::max(record.high.y,value.high.y);record.high.z=std::max(record.high.z,value.high.z);}}
        }
        next.localShadowRecords=std::move(records);
        // Texture upload remains one global operation; range caches retain no RGBA/BGRA.
        auto texel=[&](size_t i)->const NorthlightGI::WorldMaterial&{return textures&&i<textures->size()?(*textures)[i]:scene.materials[i];};
        if(!prepareMaterials(scene.materials,texel,false,order.alphaOnly,next,allowed))return false;
        if(allProven){auto layout=std::make_shared<PreparationLayout>();for(const auto& p:parts)layout->push_back({p.data,p.first,p.data->plan.triangleCount,p.data->charge->bytes,p.materials});next.preparationLayout=std::move(layout);}
        next.source=&scene;next.vertexCount=uint32_t(scene.vertices.size());next.triangleCount=uint32_t(scene.triangles.size());next.vertexBytes=scene.vertices.size()*sizeof(NorthlightGI::WorldVertex);next.indexBytes=scene.triangles.size()*12;
        cache.stats.bytes=cache.budget->used.load(std::memory_order_relaxed);cache.stats.entries=cache.pieces.size();output=std::move(next);error.clear();return true;
    }catch(...){error="Cannot allocate shared mesh preparation";return false;}
    };
    if(buildShared())return true;
    // Optional acceleration can require different transient blocks. Its refusal
    // must not remove geometry that the baseline builder can still prepare.
    preparation->reset();return buildCore(scene,output,error,admit,textures,order);
}
} // namespace NorthlightWorldMesh
