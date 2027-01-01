#include "utf8_path.h"
#include "../core/color_transfer.h"
#include "world_gi.h"
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
#if defined(__i386__)
#include "native_engine_mode.h"
#endif
#include "parallel_ranges.h"
#include "gi_solve_pool.h"
#endif
#include "material_byte_ops.h"
#include "geometry_validation.h"
#include "probe_moment_pack.h"
#include "gi_trig.h"
#include "mesh_page_key.h"
#include "probe_solve_measure.h"
#include "../core/sha256_digest.h" // shared SHA-256 implementation for FGL source identity
#include <algorithm>
#include <atomic>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <utility>
#include <chrono>
#include <tuple>
#include <type_traits>
#include <unordered_set>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

#ifdef NORTHLIGHT_NATIVE_GI_ABI
// The native client links against the ABI symbol for its copy of world_gi.h.
extern "C" void NORTHLIGHT_NATIVE_GI_ABI() {}
#endif

namespace NorthlightGI {
static constexpr float PI = 3.14159265358979323846f;
// 0.3.138 tracer switches. Each one keeps every RayHit and Probe bit-identical
// to the 0.3.137 tracer (same traversal order, arithmetic and tie precedence).
static constexpr bool TraceCarryEntry=true;   /* reuse the child slab entry instead of re-testing popped boxes */
static constexpr bool TraceDeferShading=true; /* texture color and normals only for the final closest hit */
static constexpr bool TraceOpaqueSkip=true;   /* no alpha fetch where no bilinear sample can fall below the cutoff */
static constexpr bool TracePairNodes=true;    /* both child boxes in one record, two-box SSE2 slab test */
static constexpr bool ProbeRejectBeforeTransport=true; // reject invalid probes before indirect transport
// Faster tree (BVH::build fast=true, northlight-quality GIFastBVH=1), NOT
// bit-identical: binned SAH split, reciprocal-direction slab
// test on boxes inflated by 2^-20 relative (+2^-20 absolute), and the closest
// hit among equal distances is the lowest triangle index. The result is then
// independent of tree shape and traversal order; it can differ from 0.3.137
// only where two triangles have exactly equal hit distance (0.3.137 kept the
// first one visited) or where 0.3.137's exact box test culled a grazing hit.
static constexpr bool TraceSah=true;          /* allow the fast tree; false forces the exact median tree everywhere */
static constexpr float TraceSahPairCost=2.f,TraceSahPairsPerTriangle=.32f;
static constexpr uint32_t TraceSahAllAxesBelow=1024;
static_assert(!TraceSah||TracePairNodes,"the SAH tree is stored as pair nodes");
/* Conservative box inflation, far above slab/intersection rounding (~2^-22). */
static void inflate(Vec3& low,Vec3& high){
    auto pad=[](float x){return (std::fabs(x)+1.f)*(1.f/1048576);};
    low=Vec3(low.x-pad(low.x),low.y-pad(low.y),low.z-pad(low.z));high=Vec3(high.x+pad(high.x),high.y+pad(high.y),high.z+pad(high.z));
}
Vec3 operator+(Vec3 a, Vec3 b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
Vec3 operator-(Vec3 a, Vec3 b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
Vec3 operator-(Vec3 a) { return {-a.x,-a.y,-a.z}; }
Vec3 operator*(Vec3 a, float b) { return {a.x*b,a.y*b,a.z*b}; }
Vec3 operator*(float b, Vec3 a) { return a*b; }
Vec3 operator*(Vec3 a, Vec3 b) { return {a.x*b.x,a.y*b.y,a.z*b.z}; }
Vec3 operator/(Vec3 a, float b) { return a*(1.f/b); }
float dot(Vec3 a, Vec3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
Vec3 cross(Vec3 a, Vec3 b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
Vec3 normalized(Vec3 a) { float q=dot(a,a); return q>1e-20f && std::isfinite(q) ? a/std::sqrt(q) : Vec3(); }
static bool finite(Vec3 a) { return std::isfinite(a.x)&&std::isfinite(a.y)&&std::isfinite(a.z); }
static float component(Vec3 a,unsigned i) { return i==0?a.x:i==1?a.y:a.z; }
static Vec3 minimum(Vec3 a,Vec3 b) {return {std::min(a.x,b.x),std::min(a.y,b.y),std::min(a.z,b.z)};}
static Vec3 maximum(Vec3 a,Vec3 b) {return {std::max(a.x,b.x),std::max(a.y,b.y),std::max(a.z,b.z)};}
static float clamp01(float a) {return std::max(0.f,std::min(1.f,a));}
static Vec3 reflectance(Vec3 a) {return {clamp01(a.x),clamp01(a.y),clamp01(a.z)};}
static Vec3 nonnegative(Vec3 a) {return {std::max(0.f,a.x),std::max(0.f,a.y),std::max(0.f,a.z)};}

namespace {
struct LittleWord {
    uint8_t bytes[4];
    uint32_t value()const{
        return uint32_t(bytes[0])|(uint32_t(bytes[1])<<8)|(uint32_t(bytes[2])<<16)|(uint32_t(bytes[3])<<24);
    }
    float number()const{
        const auto bits=value();float v;std::memcpy(&v,&bits,sizeof v);return v;
    }
};
struct Reader {
    FILE* file=nullptr;
    uint64_t remaining=0;
    ~Reader(){if(file)std::fclose(file);}
    bool bytes(void* p,size_t n) {
        if(n>remaining || (n && std::fread(p,1,n,file)!=n)) return false;
        remaining-=n; return true;
    }
    bool skip(uint64_t n) {
        if(n>remaining || (n && std::fseek(file,static_cast<long>(n),SEEK_CUR)!=0)) return false;
        remaining-=n; return true;
    }
    bool u32(uint32_t& v) {
        LittleWord word;if(!bytes(&word,sizeof word))return false;
        v=word.value();return true;
    }
    bool f32(float& v) {uint32_t u; if(!u32(u))return false; std::memcpy(&v,&u,4);return std::isfinite(v);}
    bool vec(Vec3& v){return f32(v.x)&&f32(v.y)&&f32(v.z);}
};
}

enum class SceneTexels { All, None, Cutouts };

static bool readScene(const char* path,WorldScene& output,std::string& error,const AllocationAdmission& admit,bool materialsOnly,bool immutableTexels=false,SceneTexels texels=SceneTexels::All,bool packSmallTexels=false) {
    error.clear(); Reader r; r.file=NorthlightFiles::open(path,"rb");
    if(!r.file){error="Cannot open FGS2 scene";return false;}
    if(std::fseek(r.file,0,SEEK_END)!=0){error="Cannot seek FGS2 scene";return false;}
    long fileSize=std::ftell(r.file);
    if(fileSize<20 || fileSize>512L*1024L*1024L || std::fseek(r.file,0,SEEK_SET)!=0){error="Invalid FGS2 file size (limit 512 MiB)";return false;}
    r.remaining=uint64_t(fileSize);
    char magic[4];uint32_t version=0,nv=0,nt=0,nm=0;
    if(!r.bytes(magic,4)||std::memcmp(magic,"FGS2",4)||!r.u32(version)||(version!=2&&version!=3)||!r.u32(nv)||!r.u32(nt)||!r.u32(nm)){
        error="Invalid FGS2 header/version";return false;
    }
    if(nv>8000000||nt>12000000||nm>65536||uint64_t(nv)*32+uint64_t(nt)*16+uint64_t(nm)*(version==3?40:28)>r.remaining){
        error="FGS2 count limit or truncated data";return false;
    }
    WorldScene s;
    try {
        // Pressure decoding must not leave a source-sized CRT arena behind.
        if(immutableTexels){s.vertices.chunks(&admit);s.triangles.chunks(&admit);}
        auto allowed=[&](uint64_t bytes){if(!admit||admit(bytes))return true;error="Geometry allocation deferred";return false;};
        if(!materialsOnly){
            auto resizeGeometry=[&](auto& values,size_t count){
                using T=typename std::decay_t<decltype(values)>::value_type;
                if(!values.chunked()&&!allowed(uint64_t(count)*sizeof(T))){values.chunks(&admit);error.clear();}
                try{values.resize(count);}catch(const std::bad_alloc&){if(values.chunked())throw;values.chunks(&admit);values.resize(count);}
            };
            resizeGeometry(s.vertices,nv);resizeGeometry(s.triangles,nt);
        }
        if(!allowed(uint64_t(nm)*sizeof(WorldMaterial)))return false;s.materials.resize(nm);
    }
    catch(...) {error="Cannot allocate FGS2 scene";return false;}
    if(materialsOnly){
        const uint64_t geometryBytes=uint64_t(nv)*32+uint64_t(nt)*16;
        if(!r.skip(geometryBytes)){error="Cannot seek cached FGS2 materials";return false;}
    }
    const uint16_t endian=1;
    if(*reinterpret_cast<const uint8_t*>(&endian)==1&&sizeof(WorldVertex)==32&&sizeof(WorldTriangle)==16){
        // FGS2 matches these plain little-endian records. Read once, then retain
        // every validation performed by the scalar portable decoder below.
        static_assert(std::is_trivially_copyable<WorldVertex>::value&&std::is_trivially_copyable<WorldTriangle>::value,"FGS2 bulk records must be plain values");
        static_assert(offsetof(WorldTriangle,material)==12&&sizeof(float)==4);
        // Chunked storage is not contiguous across block boundaries. Keep
        // read and validation separate to preserve truncation error priority.
        auto blocks=[](auto& values,auto visit){
            using Buffer=std::decay_t<decltype(values)>;
            const size_t block=values.chunked()?Buffer::blockSize():values.size();
            for(size_t offset=0;offset<values.size();){
                const size_t count=std::min(block,values.size()-offset);
                if(!visit(&values[offset],count))return false;
                offset+=count;
            }
            return true;
        };
        auto readBlock=[&](auto* p,size_t count){return r.bytes(p,count*sizeof(*p));};
        if(!blocks(s.vertices,readBlock)||!blocks(s.triangles,readBlock)){error="Invalid/truncated FGS2 geometry";return false;}
        if(!blocks(s.vertices,NorthlightGeometryValidation::vertices)){error="Invalid/truncated FGS2 vertex";return false;}
        if(!blocks(s.triangles,[&](auto* p,size_t n){return NorthlightGeometryValidation::triangles(p,n,nv,nm);})){
            error="Invalid/truncated FGS2 triangle";return false;
        }
    }else{
    for(auto& v:s.vertices)if(!r.vec(v.position)||!r.vec(v.normal)||!r.f32(v.u)||!r.f32(v.v)){
        error="Invalid/truncated FGS2 vertex";return false;
    }
    for(auto& t:s.triangles)if(!r.u32(t.v0)||!r.u32(t.v1)||!r.u32(t.v2)||!r.u32(t.material)||t.v0>=nv||t.v1>=nv||t.v2>=nv||t.material>=nm){
        error="Invalid/truncated FGS2 triangle";return false;
    }
    }
    for(auto& m:s.materials){
        uint32_t bytes=0;
        if(!r.vec(m.albedo)||!r.u32(m.width)||!r.u32(m.height)||!r.f32(m.alphaCutoff)||!r.u32(bytes)||
           m.width>4096||m.height>4096||uint64_t(m.width)*m.height*4!=bytes||bytes>r.remaining||
           ((m.width==0)!=(m.height==0))){
            error="Invalid/truncated FGS2 material";return false;
        }
        decodeLampMaterial(m);
        uint32_t cutoffBits;std::memcpy(&cutoffBits,&m.alphaCutoff,4);
        if(((cutoffBits&0x80000000u)&&(cutoffBits&0x7fffffffu))||m.alphaCutoff>1){error="Invalid/truncated FGS2 material";return false;}
        m.albedo=reflectance(m.albedo);
        if(texels==SceneTexels::None||(texels==SceneTexels::Cutouts&&m.alphaCutoff==0.0f)){
            if(!r.skip(bytes)){error="Cannot seek past FGS2 texture";return false;}
            continue;
        }
        if(admit&&!admit(bytes)){error="Geometry allocation deferred";return false;}
        try {
#if defined(_WIN32) && !defined(_WIN64)
            // A large WMO can carry more than 32 MiB of source images.
            // Decode directly into the shared window before the region crop.
            // Only selected images survive, with their original slice identity.
            if(immutableTexels&&packSmallTexels&&bytes>=TexelWindow::Page&&bytes<=TexelWindow::MaxImage&&
               uint64_t(nv)*32+uint64_t(nt)*16>=4u*1024u*1024u){
                TexelWindow::Writer source;
                m.window=source.reserve(bytes);m.sharedTexelBytes=bytes;
                TexelWindow::Pin pin(m.window->section->acquire(0,true));
                if(!r.bytes(pin.view->address+m.window->offset,bytes)){error="Truncated FGS2 texture";return false;}
                continue;
            }
#endif
            if(immutableTexels&&bytes&&(!packSmallTexels||bytes>MaterialTexelSlab::MaxSlice)){auto pixels=geometryBlock<uint8_t>(bytes);
                if(!r.bytes(pixels.get(),bytes)){error="Truncated FGS2 texture";return false;}
                m.sharedTexels=std::shared_ptr<const uint8_t>(pixels.release(),GeometryBlockDelete<uint8_t>{});m.sharedTexelBytes=bytes;
            }else{m.rgba.resize(bytes);if(!r.bytes(m.rgba.data(),bytes)){error="Truncated FGS2 texture";return false;}}
        }catch(...){error="Cannot allocate FGS2 texture";return false;}
    }
    if(version==3)for(auto& m:s.materials){
        Vec3& rgb=m.roomDiffuse;
        if(!r.vec(rgb)||std::min({rgb.x,rgb.y,rgb.z})<0||std::max({rgb.x,rgb.y,rgb.z})>1){error="Invalid FGS2 room diffuse";return false;}
    }
    if(r.remaining){error="Unexpected trailing FGS2 data";return false;}
    s.vertices.detachAdmission();s.triangles.detachAdmission();output=std::move(s);return true;
}

bool loadScene(const char* path,WorldScene& output,std::string& error,const AllocationAdmission& admit){return readScene(path,output,error,admit,false);}
bool loadSceneWithoutTexels(const char* path,WorldScene& output,std::string& error,const AllocationAdmission& admit){return readScene(path,output,error,admit,false,false,SceneTexels::None);}
bool loadSceneWithCutoutTexels(const char* path,WorldScene& output,std::string& error,const AllocationAdmission& admit){return readScene(path,output,error,admit,false,true,SceneTexels::Cutouts);}

bool cropScene(WorldScene& s,Vec3 low,Vec3 high,std::string& error){
    error.clear();
    if(!finite(low)||!finite(high)||low.x>high.x||low.y>high.y||low.z>high.z){error="Invalid crop bounds";return false;}
    WorldScene result;
    std::vector<uint32_t> vertices,materials,materialSources;
    try{
        vertices.resize(s.vertices.size(),UINT32_MAX);materials.resize(s.materials.size(),UINT32_MAX);
        for(const auto& t:s.triangles){
            if(t.v0>=s.vertices.size()||t.v1>=s.vertices.size()||t.v2>=s.vertices.size()||t.material>=s.materials.size()){
                error="Invalid triangle in crop input";return false;
            }
            Vec3 a=s.vertices[t.v0].position,b=s.vertices[t.v1].position,c=s.vertices[t.v2].position;
            Vec3 tl=minimum(a,minimum(b,c)),th=maximum(a,maximum(b,c));
            if(th.x<low.x||th.y<low.y||th.z<low.z||tl.x>high.x||tl.y>high.y||tl.z>high.z)continue;
            WorldTriangle copy=t;uint32_t* ids[3]={&copy.v0,&copy.v1,&copy.v2};
            for(auto p:ids){uint32_t old=*p;if(vertices[old]==UINT32_MAX){vertices[old]=uint32_t(result.vertices.size());result.vertices.push_back(s.vertices[old]);}*p=vertices[old];}
            if(materials[t.material]==UINT32_MAX){materials[t.material]=uint32_t(materialSources.size());materialSources.push_back(t.material);}
            copy.material=materials[t.material];result.triangles.push_back(copy);
        }
        result.materials.resize(materialSources.size());
    }catch(...){error="Cannot allocate cropped geometry";return false;}
    // No allocations remain: mutation starts only after all validation succeeds.
    for(size_t i=0;i<materialSources.size();++i)result.materials[i]=std::move(s.materials[materialSources[i]]);
    s=std::move(result);return true;
}

uint64_t lampIdentity(const std::string& key,uint64_t uid,uint32_t category,uint32_t localId){
    const bool model=localId>=0x800000u&&localId<0x801040u;
    if(key.size()!=64||!localId||(model?(category!=1&&category!=3):category!=2))return 0;
    unsigned char bytes[48]={};auto digit=[](char c)->int{return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;};
    for(unsigned i=0;i<32;++i){const int a=digit(key[2*i]),b=digit(key[2*i+1]);if(a<0||b<0)return 0;bytes[i]=static_cast<unsigned char>((a<<4)|b);}
    const uint32_t index=model?(localId<0x801000u?localId-0x800000u:0x80000000u+localId-0x801000u):0x90000000u+(localId-1);
    for(unsigned i=0;i<8;++i)bytes[32+i]=static_cast<unsigned char>(uid>>(8*i));
    for(unsigned i=0;i<4;++i){bytes[40+i]=static_cast<unsigned char>(category>>(8*i));bytes[44+i]=static_cast<unsigned char>(index>>(8*i));}
    NorthlightDigest::Sha256 hash;hash.update(bytes,sizeof bytes);const std::string digest=hash.hex();uint64_t value=0;
    for(unsigned i=0;i<8;++i)value|=uint64_t((digit(digest[2*i])<<4)|digit(digest[2*i+1]))<<(8*i);
    return value;
}

namespace {
struct Instance {uint64_t uid=0;uint32_t category=0;Vec3 low,high;float matrix[9];Vec3 translation;bool terrain=false,wmo=false;};
bool boundsOverlap(Vec3 al,Vec3 ah,Vec3 bl,Vec3 bh){return ah.x>=bl.x&&ah.y>=bl.y&&ah.z>=bl.z&&al.x<=bh.x&&al.y<=bh.y&&al.z<=bh.z;}
Vec3 transform(const float* m,Vec3 v){return {m[0]*v.x+m[1]*v.y+m[2]*v.z,m[3]*v.x+m[4]*v.y+m[5]*v.z,m[6]*v.x+m[7]*v.y+m[8]*v.z};}
bool normalMatrix(const float* m,float* n){
    n[0]=m[4]*m[8]-m[5]*m[7];n[1]=m[5]*m[6]-m[3]*m[8];n[2]=m[3]*m[7]-m[4]*m[6];
    n[3]=m[2]*m[7]-m[1]*m[8];n[4]=m[0]*m[8]-m[2]*m[6];n[5]=m[1]*m[6]-m[0]*m[7];
    n[6]=m[1]*m[5]-m[2]*m[4];n[7]=m[2]*m[3]-m[0]*m[5];n[8]=m[0]*m[4]-m[1]*m[3];
    float determinant=m[0]*n[0]+m[1]*n[1]+m[2]*n[2];
    float scale=0;for(unsigned i=0;i<9;++i)scale=std::max(scale,std::fabs(m[i]));
    if(!std::isfinite(determinant)||scale<1e-12f||std::fabs(determinant)<1e-10f*scale*scale*scale)return false;
    for(unsigned i=0;i<9;++i)n[i]/=determinant;
    return true;
}
// True when the two boxes overlap with IoU >= 1/2 (a previous build's counts are a usable size hint).
bool regionsOverlapHalf(Vec3 al,Vec3 ah,Vec3 bl,Vec3 bh){
    double inter=1,va=1,vb=1;const double e[3][4]={{al.x,ah.x,bl.x,bh.x},{al.y,ah.y,bl.y,bh.y},{al.z,ah.z,bl.z,bh.z}};
    for(const auto& a:e){inter*=std::max(0.0,std::min(a[1],a[3])-std::max(a[0],a[2]));va*=a[1]-a[0];vb*=a[3]-a[2];}
    const double uni=va+vb-inter;return uni>0&&inter*2>=uni;
}
// Same conservative MCNK contract as shadow_terrain.h: each vertex must lie
// in one world-grid chunk (including the existing .03u exporter allowance).
std::pair<int,int> terrainChunk(Vec3 a,Vec3 b,Vec3 c){
    constexpr double origin=17066.666666666666,size=100.0/3.0;
    const double x=std::floor((origin-(double(a.y)+b.y+c.y)/3)/size),y=std::floor((origin-(double(a.x)+b.x+c.x)/3)/size);
    if(!std::isfinite(x)||!std::isfinite(y)||x<0||y<0||x>=1024||y>=1024)return {-1,-1};
    const double lx=origin-(y+1)*size,hx=origin-y*size,ly=origin-(x+1)*size,hy=origin-x*size;
    for(auto p:{a,b,c})if(p.x<lx-.03||p.x>hx+.03||p.y<ly-.03||p.y>hy+.03)return {-1,-1};
    return {int(x),int(y)};
}
struct TerrainRun {int x=-1,y=-1;uint32_t first=0,count=0;uint64_t membership[2]={};bool complete=false;NorthlightMeshPageKey::Hasher hash;};
using CacheClock=std::chrono::steady_clock;
double milliseconds(CacheClock::time_point a){return std::chrono::duration<double,std::milli>(CacheClock::now()-a).count();}
#if defined(_M_X64)||defined(__x86_64__)
// Simplified materials per source model. Averaged once, then reused until the source changes.
struct SimplifiedModels {
    struct Model {uint64_t sourceIdentity=0;std::vector<WorldMaterial> values;std::vector<uint8_t> state;double convertMs=0;};
    enum : uint8_t {Unread,Simplified,Refused};
    std::map<std::string,Model> models;
    Model& model(const std::string& hash,uint64_t sourceIdentity,size_t count){
        auto& m=models[hash];
        if(!sourceIdentity||m.sourceIdentity!=sourceIdentity||m.values.size()!=count)
            m={sourceIdentity,std::vector<WorldMaterial>(count),std::vector<uint8_t>(count,Unread)};
        return m;
    }
    static const WorldMaterial& material(Model& m,uint32_t index,const WorldMaterial& source){
        if(m.state[index]==Unread){
            const auto start=CacheClock::now();
            m.state[index]=simplifyStaticMaterial(source,m.values[index])?Simplified:Refused;
            m.convertMs+=milliseconds(start);
        }
        return m.state[index]==Simplified?m.values[index]:source;
    }
};
#endif
// hintVertices/hintTriangles (0 = not hinted): result was pre-reserved to these counts; only the first overflow past that reserve grows +1/4, then x2.
bool appendInstance(const WorldScene& model,const Instance& instance,Vec3 low,Vec3 high,WorldScene& result,
                    std::vector<uint32_t>& materialRemap,uint64_t& textureBytes,std::string& error,const AllocationAdmission& admit,const std::function<bool(Vec3,Vec3)>& terrainChunkFilter = {},size_t hintVertices = 0,size_t hintTriangles = 0,bool copyTextures=true,uint64_t* membership=nullptr,std::vector<TerrainRun>* terrainRuns=nullptr,bool completeTerrainRuns=true,const std::string* modelKey=nullptr,
                    const MaterialProjection* project=nullptr
#if defined(_M_X64)||defined(__x86_64__)
                    ,SimplifiedModels::Model* simplified=nullptr
#endif
                    ){
    float normal[9];if(!normalMatrix(instance.matrix,normal)){error="FGS3 singular instance transform";return false;}
    AdaptiveGeometryArray<uint32_t> remap;
    if(model.vertices.chunked()||result.vertices.chunked()||(admit&&!admit(model.vertices.size()*sizeof(uint32_t))))remap.chunks(&admit);
    remap.assign(model.vertices.size(),UINT32_MAX);
    auto reserve=[&](auto& values,size_t count,size_t hint=0){
        if(!admit||values.capacity()>=count)return true;
        using Buffer=std::decay_t<decltype(values)>;using T=typename Buffer::value_type;
        if constexpr(std::is_same_v<Buffer,AdaptiveGeometryArray<WorldVertex>>||std::is_same_v<Buffer,AdaptiveGeometryArray<WorldTriangle>>)if(values.chunked())return true;
        const size_t capacity=std::max(count,std::max<size_t>(64,hint&&values.capacity()<=hint?values.capacity()+values.capacity()/4:values.capacity()*2));
        if(!admit(uint64_t(capacity)*sizeof(T))){
            if constexpr(std::is_same_v<Buffer,AdaptiveGeometryArray<WorldVertex>>||std::is_same_v<Buffer,AdaptiveGeometryArray<WorldTriangle>>){values.chunks(&admit);error.clear();return true;}
            error="Geometry allocation deferred";return false;
        }
        try{values.reserve(capacity);}catch(const std::bad_alloc&){
            if constexpr(std::is_same_v<Buffer,AdaptiveGeometryArray<WorldVertex>>||std::is_same_v<Buffer,AdaptiveGeometryArray<WorldTriangle>>){values.chunks(&admit);error.clear();return true;}
            throw;
        }return true;
    };
    NorthlightMeshPageKey::Hasher accepted;uint32_t ordinal=0,acceptedCount=0;std::map<std::pair<int,int>,uint32_t> chunkTotals;const auto triangleBase=result.triangles.size();
    const auto disableRuns=[&](){if(terrainRuns){std::vector<TerrainRun>().swap(*terrainRuns);terrainRuns=nullptr;}chunkTotals.clear();};
    for(const auto& t:model.triangles){
        const auto sourceOrdinal=ordinal++;
        const uint32_t source[3]={t.v0,t.v1,t.v2};Vec3 positions[3];
        // An accepted remap already owns this exact transformed position.
        for(unsigned j=0;j<3;++j){
            const auto mapped=remap[source[j]];
            positions[j]=mapped==UINT32_MAX?transform(instance.matrix,model.vertices[source[j]].position)+instance.translation:result.vertices[mapped].position;
        }
        auto chunk=terrainRuns&&completeTerrainRuns?terrainChunk(positions[0],positions[1],positions[2]):std::pair<int,int>{-1,-1};
        if(terrainRuns&&completeTerrainRuns&&chunk.first>=0){try{auto found=chunkTotals.find(chunk);if(found==chunkTotals.end()){if(chunkTotals.size()>=4096||(admit&&!admit(sizeof(std::pair<const std::pair<int,int>,uint32_t>)+64)))disableRuns();else chunkTotals.emplace(chunk,1);}else ++found->second;}catch(const std::bad_alloc&){disableRuns();}}
        Vec3 tl=minimum(positions[0],minimum(positions[1],positions[2])),th=maximum(positions[0],maximum(positions[1],positions[2]));
        if(!boundsOverlap(tl,th,low,high))continue;
        if(instance.terrain&&terrainChunkFilter&&!terrainChunkFilter(tl,th))continue;
        if(!finite(positions[0])||!finite(positions[1])||!finite(positions[2])){error="FGS3 transformed position overflow";return false;}
        if(terrainRuns&&!completeTerrainRuns){
            // Far preparation needs exact membership, not a complete-MCNK claim.
            // Classify accepted triangles only; most remain inside the last 4x4 cell.
            constexpr double origin=17066.666666666666,size=400.0/3.0,margin=.001;
            const auto previous=terrainRuns->empty()?std::pair<int,int>{-1,-1}:std::pair<int,int>{terrainRuns->back().x,terrainRuns->back().y};
            if(previous.first>=0&&tl.x>origin-(previous.second+1)*size+margin&&th.x<origin-previous.second*size-margin&&tl.y>origin-(previous.first+1)*size+margin&&th.y<origin-previous.first*size-margin)chunk=previous;
            else{const double x=std::floor((origin-(double(positions[0].y)+positions[1].y+positions[2].y)/3)/size),y=std::floor((origin-(double(positions[0].x)+positions[1].x+positions[2].x)/3)/size);if(x>=0&&y>=0&&x<256&&y<256)chunk={int(x),int(y)};}
        }
        if(result.vertices.size()>4000000-3||result.triangles.size()>=6000000){error=RegionGeometryLimit;return false;}
        if(!reserve(result.vertices,result.vertices.size()+3,hintVertices)||!reserve(result.triangles,result.triangles.size()+1,hintTriangles))return false;
        WorldTriangle out;uint32_t* target[3]={&out.v0,&out.v1,&out.v2};
        for(unsigned j=0;j<3;++j){
            if(remap[source[j]]==UINT32_MAX){
                WorldVertex v=model.vertices[source[j]];v.position=positions[j];v.normal=normalized(transform(normal,v.normal));
                remap[source[j]]=uint32_t(result.vertices.size());result.vertices.push_back(v);
            }
            *target[j]=remap[source[j]];
        }
        if(materialRemap[t.material]==UINT32_MAX){
#if defined(_M_X64)||defined(__x86_64__)
            const auto& m=simplified?SimplifiedModels::material(*simplified,t.material,model.materials[t.material]):model.materials[t.material];
#else
            const auto& m=model.materials[t.material];
#endif
            if(result.materials.size()>=65536||textureBytes+(copyTextures?m.texels().size():0)>256ull*1024*1024){error="FGS3 local region material limit exceeded";return false;}
            if(!reserve(result.materials,result.materials.size()+1)||(admit&&!admit(copyTextures?m.texels().size():0))){error="Geometry allocation deferred";return false;}
            materialRemap[t.material]=uint32_t(result.materials.size());
            if(project&&!(*project)(materialRemap[t.material],m,error))return false;
            if(copyTextures)result.materials.push_back(m);
            else{WorldMaterial metadata;metadata.albedo=m.albedo;metadata.roomDiffuse=m.roomDiffuse;metadata.alphaCutoff=m.alphaCutoff;metadata.addressU=m.addressU;metadata.addressV=m.addressV;result.materials.push_back(std::move(metadata));}
            result.materials.back().terrain=instance.terrain;result.materials.back().wmo=instance.wmo;textureBytes+=copyTextures?m.texels().size():0;
            auto& ownerMaterial=result.materials.back();ownerMaterial.pointOnly=m.pointOnly;ownerMaterial.lampLocalId=m.lampLocalId;ownerMaterial.lampSourceId=m.lampSourceId;
            if(modelKey&&m.lampLocalId)ownerMaterial.lampSourceId=lampIdentity(*modelKey,instance.uid,instance.category,m.lampLocalId);
        }
        if(terrainRuns){try{if(terrainRuns->empty()||terrainRuns->back().x!=chunk.first||terrainRuns->back().y!=chunk.second){if(terrainRuns->size()==terrainRuns->capacity()){const auto capacity=std::min<size_t>(4096,std::max<size_t>(16,terrainRuns->capacity()*2));if(terrainRuns->size()>=4096||(admit&&!admit(capacity*sizeof(TerrainRun))))disableRuns();else terrainRuns->reserve(capacity);}if(terrainRuns){TerrainRun run;run.x=chunk.first;run.y=chunk.second;run.first=uint32_t(result.triangles.size()-triangleBase);terrainRuns->push_back(std::move(run));}}if(terrainRuns){auto& run=terrainRuns->back();++run.count;run.hash.word(sourceOrdinal);}}catch(const std::bad_alloc&){disableRuns();}}
        out.material=materialRemap[t.material];result.triangles.push_back(out);
        if(membership){accepted.word(sourceOrdinal);++acceptedCount;}
    }
    if(!result.mirrorVertexLight.empty()||!model.mirrorVertexLight.empty()){
        auto& lighting=result.mirrorVertexLight;
        if(!reserve(lighting,result.vertices.size()))return false;
        lighting.resize(result.vertices.size(),0x00ffffffu);
        if(model.mirrorVertexLight.size()==model.vertices.size())
            for(size_t i=0;i<model.mirrorVertexLight.size();++i)
                if(remap[i]!=UINT32_MAX)lighting[remap[i]]=model.mirrorVertexLight[i];
    }
    if(terrainRuns)for(auto& run:*terrainRuns){const auto key=run.hash.finish(uint32_t(model.triangles.size()),run.count);run.membership[0]=key.lo;run.membership[1]=key.hi;run.complete=completeTerrainRuns&&run.x>=0&&chunkTotals[{run.x,run.y}]==run.count;}
    if(membership){const auto key=accepted.finish(uint32_t(model.triangles.size()),acceptedCount);membership[0]=key.lo;membership[1]=key.hi;}
    return true;
}
}

namespace {
using InstanceGroups=std::map<std::string,std::vector<Instance>>;
// FGS3 is packed little endian. Decode from bytes so no native Vec3 or
// uint64_t alignment, padding or host byte order reaches the file format.
struct TileRecord {
    struct Vector {
        LittleWord x,y,z;
        Vec3 value()const{return {x.number(),y.number(),z.number()};}
    };
    uint8_t hash[32];
    LittleWord uidLow,uidHigh,category;
    Vector low,high;
    LittleWord matrix[9];
    Vector translation;
};
static_assert(sizeof(TileRecord)==116&&std::is_trivially_copyable<TileRecord>::value);
bool checkRegion(const SceneBuildCheck& current,std::string& error){
    if(!current||current())return true;
    error="World region superseded";return false;
}
// One model can have thousands of placements, and some regions have
// hundreds of single-placement models. Bound both without locking per item.
struct RegionProgress {
    const SceneBuildCheck& current;
    std::string& error;
    unsigned work=0;
    bool step(){return (work++%16)!=0||checkRegion(current,error);}
};
bool selectInstances(const std::vector<std::string>& files,Vec3 low,Vec3 high,uint32_t categoryMask,InstanceGroups& groups,std::string& error,const std::function<bool(Vec3,Vec3)>& instanceFilter = {},PointTransmissionBudget* pointBudget=nullptr,const SceneBuildCheck& current={}){
    std::set<std::pair<uint32_t,uint64_t>> seen;size_t selected=0;
        for(const auto& path:files){
            if(!checkRegion(current,error))return false;
            Reader r;r.file=NorthlightFiles::open(path.c_str(),"rb");if(!r.file){error="Cannot open FGS3 tile: "+path;return false;}
            if(std::fseek(r.file,0,SEEK_END)!=0){error="Cannot seek FGS3 tile";return false;}
            long length=std::ftell(r.file);
            if(length<12||length>128L*1024L*1024L||std::fseek(r.file,0,SEEK_SET)!=0){error="Invalid FGS3 file size";return false;}
            r.remaining=uint64_t(length);char magic[4];uint32_t version=0,count=0;
            if(!r.bytes(magic,4)||std::memcmp(magic,"FGS3",4)||!r.u32(version)||version!=3||!r.u32(count)||count>1000000||uint64_t(count)*sizeof(TileRecord)!=r.remaining){
                error="Invalid FGS3 header/count";return false;
            }
            std::array<TileRecord,32> records;
            for(uint32_t i=0;i<count;++i){
                const auto slot=i%records.size();
                if(!slot){
                    if(i&&i%4096==0&&!checkRegion(current,error))return false;
                    const auto n=std::min<size_t>(records.size(),count-i);
                    if(!r.bytes(records.data(),n*sizeof(TileRecord))){error="Invalid FGS3 instance header";return false;}
                }
                const auto& record=records[slot];
                const auto& hash=record.hash;
                const auto uid=record.uidLow.value()|(uint64_t(record.uidHigh.value())<<32);
                const auto category=record.category.value();
                Instance instance;instance.low=record.low.value();instance.high=record.high.value();
                if(category>3||!finite(instance.low)||!finite(instance.high)){
                    error="Invalid FGS3 instance header";return false;
                }
                instance.uid=uid;instance.category=category;
                instance.terrain=category==0;
                instance.wmo=category==2;
                for(unsigned j=0;j<9;++j){
                    instance.matrix[j]=record.matrix[j].number();
                    if(!std::isfinite(instance.matrix[j])){error="Invalid FGS3 transform";return false;}
                }
                instance.translation=record.translation.value();
                if(!finite(instance.translation)||instance.low.x>instance.high.x||instance.low.y>instance.high.y||instance.low.z>instance.high.z){error="Invalid FGS3 instance bounds";return false;}
                if(!(categoryMask&(1u<<category))||!boundsOverlap(instance.low,instance.high,low,high))continue;
                if(instanceFilter&&!instanceFilter(instance.low,instance.high))continue;
                if(!seen.emplace(category,uid).second)continue;
                if(pointBudget&&!pointBudget->reserve(sizeof(decltype(seen)::value_type)+4*sizeof(void*))){error="Point transmission descriptor budget exceeded";return false;}
                if(++selected>100000){error="FGS3 local instance count limit exceeded";return false;}
                char key[65];const char hex[]="0123456789abcdef";
                for(unsigned j=0;j<32;++j){key[2*j]=hex[hash[j]>>4];key[2*j+1]=hex[hash[j]&15];}key[64]=0;
                auto& instances=groups[std::string(key)];
                if(pointBudget&&instances.size()==instances.capacity()){
                    const size_t old=instances.capacity(),next=std::max<size_t>(1,old*2);
                    if((!old&&!pointBudget->reserve(sizeof(InstanceGroups::value_type)+4*sizeof(void*)+65))||
                       !pointBudget->reserve(next*sizeof(Instance))){error="Point transmission descriptor budget exceeded";return false;}
                    instances.reserve(next);pointBudget->live-=old*sizeof(Instance);
                }
                instances.push_back(instance);
            }
        }
    return true;
}
}

static bool loadInstances(const std::vector<std::string>& files,const std::string& modelDirectory,
                         Vec3 low,Vec3 high,WorldScene& output,std::string& error,uint32_t categoryMask,const AllocationAdmission& admission,const std::function<bool(Vec3,Vec3)>& instanceFilter,const std::function<bool(Vec3,Vec3)>& terrainChunkFilter,SceneSizeHint* sizeHint,const SceneSourceProvider& sourceProvider,bool terrainChunkProvenance,bool chunkedTerrain,bool spooledTerrain,PointTransmissionBudget* pointBudget,const SceneBuildCheck& current,
                         const MaterialProjection* project=nullptr
#if defined(_M_X64)||defined(__x86_64__)
                         ,const InstanceGroups* selected=nullptr,StaticSelection* capture=nullptr,SimplifiedModels* simplified=nullptr
#endif
                         ){
    AllocationAdmission bounded;
    if(pointBudget){
        *pointBudget=PointTransmissionBudget{pointBudget->limit};
        bounded=[&](uint64_t bytes){
            if(!pointBudget->reserve(bytes))return false;
            if(!admission||admission(bytes))return true;
            pointBudget->live-=bytes;pointBudget->systemRefused=true;return false;
        };
    }
    const auto& admit=pointBudget?bounded:admission;
    error.clear();if(sizeHint)sizeHint->hinted=false;
    if(files.size()>((categoryMask==1&&instanceFilter)?256u:64u)||!finite(low)||!finite(high)||low.x>high.x||low.y>high.y||low.z>high.z){error="Invalid FGS3 region or tile count";return false;}
    InstanceGroups localGroups;
#if defined(_M_X64)||defined(__x86_64__)
    const auto& groups=selected?*selected:localGroups;
    size_t modelIndex=0;
#else
    const auto& groups=localGroups;
#endif
    WorldScene result;uint64_t textureBytes=0;bool hinted=false;size_t hintV=0,hintT=0;
    try{
        if(spooledTerrain){result.vertices.spool(&admit);result.triangles.spool(&admit);}else if(chunkedTerrain){result.vertices.chunks(&admit);result.triangles.chunks(&admit);}
#if defined(_M_X64)||defined(__x86_64__)
        if(!selected)
#endif
        if(!selectInstances(files,low,high,categoryMask,localGroups,error,instanceFilter,pointBudget,current))return false;
        uint64_t descriptors=0;
        if(pointBudget)for(const auto& group:groups)
            descriptors+=group.second.capacity()*sizeof(Instance)+group.first.capacity()+1+sizeof(group)+4*sizeof(void*);
        const auto checkpoint=[&](uint64_t scratch){
            if(!pointBudget)return true;
            // Point transmission consumes geometry and material pixels only.
            pointBudget->live=descriptors+sizeof(result)+textureBytes+result.materials.capacity()*sizeof(WorldMaterial)
                +result.vertices.capacity()*sizeof(WorldVertex)+result.vertices.overhead()
                +result.triangles.capacity()*sizeof(WorldTriangle)+result.triangles.overhead()+scratch;
            if(pointBudget->reserve(0))return true;
            error="Point transmission working set exceeds budget";return false;
        };
        if(!checkpoint(0))return false;
        if(sizeHint&&sizeHint->sized&&sizeHint->sizedKey==sizeHint->key&&regionsOverlapHalf(low,high,sizeHint->low,sizeHint->high)){
            const uint64_t v=std::min<uint64_t>(4000000,sizeHint->vertices+sizeHint->vertices/16),t=std::min<uint64_t>(6000000,sizeHint->triangles+sizeHint->triangles/16);
            if(v&&t&&(!admit||(admit(v*sizeof(WorldVertex))&&admit(t*sizeof(WorldTriangle))))){result.vertices.reserve(v);result.triangles.reserve(t);hinted=true;hintV=size_t(v);hintT=size_t(t);}
        }
        RegionProgress progress{current,error};
        for(const auto& group:groups){
            if(!progress.step()||!checkpoint(0))return false;
            std::string path=modelDirectory;
            if(!path.empty()&&path.back()!='/'&&path.back()!='\\')path+='/';
            path+=group.first+".fgs";WorldScene loaded;std::shared_ptr<const WorldScene> shared;
            if(sourceProvider){shared=sourceProvider(path,error,admit);if(!shared&&!error.empty())return false;}
            if(!shared&&!readScene(path.c_str(),loaded,error,admit,false,spooledTerrain&&!sourceProvider)){error="FGS3 model "+group.first+": "+error;return false;}
            const WorldScene& model=shared?*shared:loaded;
#if defined(_M_X64)||defined(__x86_64__)
            // A fallback reload may have a newer source revision.
            if(capture&&capture->reason==StaticSelection::Ready)
                capture->models[modelIndex++].sourceIdentity=model.sourceIdentity;
            auto* simplifiedModel=simplified?&simplified->model(group.first,model.sourceIdentity,model.materials.size()):nullptr;
#endif
            // A shared model hash can legally appear as terrain and as another
            // category. Keep terrain, WMO and other metadata distinct;
            // one descriptor must not relabel earlier materials.
            std::vector<uint32_t> materialRemap[3];
            const uint64_t modelBytes=pointBudget?model.retainedBytes():0;
            const uint64_t remapBytes=uint64_t(model.materials.size())*sizeof(uint32_t)*3;
            if(pointBudget&&(!checkpoint(modelBytes)||!admit(remapBytes))){error="Point transmission material remap deferred";return false;}
            for(auto& remap:materialRemap)remap.resize(model.materials.size(),UINT32_MAX);
            for(const auto& instance:group.second){
                if(!progress.step()||!checkpoint(modelBytes+remapBytes))return false;
                const size_t before=result.triangles.size(),vertexBefore=result.vertices.size();uint64_t membership[2]={};
                std::vector<TerrainRun> terrainRuns;
                // One preparation entry per contiguous 4x4-cell run avoids per-MCNK metadata dominating the existing 8 MiB memo.
                const bool chunks=terrainChunkProvenance&&instance.terrain&&model.sourceIdentity;
                auto& materials=materialRemap[instance.terrain?1:instance.wmo?2:0];
                for(size_t m=0;m<model.materials.size();++m)if(model.materials[m].lampLocalId)materials[m]=UINT32_MAX;
                if(!appendInstance(model,instance,low,high,result,materialRemap[instance.terrain?1:instance.wmo?2:0],textureBytes,error,admit,terrainChunkFilter,hintV,hintT,
                                   !project,model.sourceIdentity?membership:nullptr,chunks?&terrainRuns:nullptr,false,&group.first,project
#if defined(_M_X64)||defined(__x86_64__)
                                   ,simplifiedModel
#endif
                                   ))return false;
                if(model.sourceIdentity&&result.triangles.size()>before){
                    // Provenance is optional: refusal must retain every accepted triangle.
                    const auto publish=[&](bool chunkRanges){
                        const auto count=chunkRanges?terrainRuns.size():size_t(1);
                        if(admit&&!admit(count*sizeof(SourcePieceRange)))return false;
                        std::vector<SourcePieceRange> ranges;ranges.reserve(count);
                        std::vector<uint8_t> used;
                        if(chunkRanges){if(admit&&!admit(result.materials.size()))return false;used.resize(result.materials.size());}
                        for(size_t i=0;i<count;++i){
                            SourcePieceRange range;range.sourceIdentity=model.sourceIdentity;
                            range.triangleBase=uint32_t(before)+(chunkRanges?terrainRuns[i].first:0);
                            range.triangleCount=chunkRanges?terrainRuns[i].count:uint32_t(result.triangles.size()-before);
                            range.complete=chunkRanges?terrainRuns[i].complete:range.triangleCount==model.triangles.size();
                            range.membership[0]=chunkRanges?terrainRuns[i].membership[0]:membership[0];range.membership[1]=chunkRanges?terrainRuns[i].membership[1]:membership[1];
                            if(chunkRanges){
                                uint32_t first=UINT32_MAX,last=0,materialCount=0;
                                for(size_t t=range.triangleBase;t<uint64_t(range.triangleBase)+range.triangleCount;++t){const auto& triangle=result.triangles[t];first=std::min({first,triangle.v0,triangle.v1,triangle.v2});last=std::max({last,triangle.v0,triangle.v1,triangle.v2});if(!used[triangle.material]){used[triangle.material]=1;++materialCount;}}
                                range.vertexBase=first;range.vertexCount=last-first+1;
                                if(admit&&!admit(uint64_t(materialCount)*sizeof(uint32_t)))return false;
                                range.materialMap.reserve(materialCount);
                                for(auto m:materials)if(m!=UINT32_MAX&&used[m]){range.materialMap.push_back(m);used[m]=0;}
                            }else{
                                range.vertexBase=uint32_t(vertexBefore);range.vertexCount=uint32_t(result.vertices.size()-vertexBefore);
                                if(admit&&!admit(uint64_t(materials.size())*sizeof(uint32_t)))return false;range.materialMap=materials;
                            }
                            if(admit&&!admit(group.first.size()+1))return false;
                            auto& owner=range.placement;owner.uid=instance.uid;owner.category=instance.category;owner.modelKey=group.first;std::copy(instance.matrix,instance.matrix+9,owner.matrix);owner.translation=instance.translation;owner.low=instance.low;owner.high=instance.high;
                            ranges.push_back(std::move(range));
                        }
                        if(result.sourcePieces.capacity()<result.sourcePieces.size()+count){const auto capacity=std::max(result.sourcePieces.size()+count,result.sourcePieces.capacity()*2);if(admit&&!admit(capacity*sizeof(SourcePieceRange)))return false;result.sourcePieces.reserve(capacity);}
                        for(auto& range:ranges)result.sourcePieces.push_back(std::move(range));
                        return true;
                    };
                    bool published=false;
                    if(chunks&&!terrainRuns.empty())try{published=publish(true);}catch(const std::bad_alloc&){}
                    if(!published)try{publish(false);}catch(const std::bad_alloc&){}
                }
                // Count accepted triangles rather than trust descriptor bounds:
                // partial crops must never suppress the complete shadow model.
                if(!pointBudget&&!instance.terrain&&!model.triangles.empty()&&result.triangles.size()-before==model.triangles.size()){
                    WorldPlacementCoverage owner;owner.uid=instance.uid;owner.category=instance.category;owner.modelKey=group.first;
                    std::copy(instance.matrix,instance.matrix+9,owner.matrix);owner.translation=instance.translation;owner.low=instance.low;owner.high=instance.high;
                    result.completePlacements.push_back(std::move(owner));
                }
            }
        }
    }catch(const TemporaryGeometryError& failure){error=failure.what();return false;}catch(...){error="Cannot allocate FGS3 local world region";return false;}
    if(!checkRegion(current,error))return false;
    // Cold terrain assembly can leave both geometry vectors oversized while
    // later page preparation holds them. Compaction is optional under pressure.
    const uint64_t slack=uint64_t(result.vertices.capacity()-result.vertices.size())*sizeof(WorldVertex)+uint64_t(result.triangles.capacity()-result.triangles.size())*sizeof(WorldTriangle);
    if(!pointBudget&&slack>=4u*1024u*1024u){
        auto compact=[&](auto& values){using Buffer=std::decay_t<decltype(values)>;using T=typename Buffer::value_type;const uint64_t bytes=uint64_t(values.size())*sizeof(T);try{if(values.chunked()||values.capacity()==values.size()||(admit&&!admit(bytes)))return;Buffer exact(values.begin(),values.end());values.swap(exact);}catch(...) {}};
        compact(result.triangles);compact(result.vertices);
    }
    if(sizeHint){sizeHint->hinted=hinted;sizeHint->sized=true;sizeHint->sizedKey=sizeHint->key;sizeHint->vertices=result.vertices.size();sizeHint->triangles=result.triangles.size();sizeHint->low=low;sizeHint->high=high;}
    result.vertices.detachAdmission();result.triangles.detachAdmission();output=std::move(result);return true;
}

bool loadInstancedScenes(const std::vector<std::string>& files,const std::string& modelDirectory,
                         Vec3 low,Vec3 high,WorldScene& output,std::string& error,uint32_t categoryMask,const AllocationAdmission& admission,const std::function<bool(Vec3,Vec3)>& instanceFilter,const std::function<bool(Vec3,Vec3)>& terrainChunkFilter,SceneSizeHint* sizeHint,const SceneSourceProvider& sourceProvider,bool terrainChunkProvenance,bool chunkedTerrain,bool spooledTerrain,const SceneBuildCheck& current){
    return loadInstances(files,modelDirectory,low,high,output,error,categoryMask,admission,instanceFilter,terrainChunkFilter,sizeHint,sourceProvider,terrainChunkProvenance,chunkedTerrain,spooledTerrain,nullptr,current);
}

bool loadDepthCasters(const std::vector<std::string>& tiles,const std::string& models,
                      Vec3 low,Vec3 high,WorldScene& output,std::string& error,
                      uint32_t mask,const AllocationAdmission& admit,const MaterialProjection& project,
                      const std::function<bool(Vec3,Vec3)>& instanceFilter,
                      const std::function<bool(Vec3,Vec3)>& terrainChunkFilter){
    if(!project){error="Missing depth material projection";return false;}
    const auto source=[](const std::string& path,std::string& failure,const AllocationAdmission& allow){
        auto model=std::make_shared<WorldScene>();
        return loadSceneWithCutoutTexels(path.c_str(),*model,failure,allow)?model:nullptr;
    };
    return loadInstances(tiles,models,low,high,output,error,mask,admit,instanceFilter,terrainChunkFilter,
                         nullptr,source,mask==1,false,false,nullptr,{},&project);
}

bool loadPointTransmission(const std::vector<std::string>& tiles,const std::string& models,Vec3 low,Vec3 high,
                           WorldScene& output,std::string& error,const AllocationAdmission& admission,PointTransmissionBudget& budget,const SceneBuildCheck& current){
    return loadInstances(tiles,models,low,high,output,error,10,admission,{},{},nullptr,{},false,false,false,&budget,current);
}

// Bilinear alpha is sum(texel/255*weight) over four texels whose float weights
// sum to 1 within a few ulps, so it is >= minTexel/255*(1-8*2^-24). The 1e-5
// margin keeps the skip strictly inside that bound; NaN alpha never culls.
static bool alphaNeverCut(const WorldMaterial& m){
    if(m.alphaCutoff==0.f)return true; // Every texel alpha is nonnegative.
    if(m.probeCombiner)return false;
    if(!m.texelBytes())return true; /* materialSample returns alpha 1 >= cutoff (validated <= 1) */
    const auto texels=m.texels();const uint8_t low=NorthlightMaterialBytes::minimumAlpha(texels.data(),texels.size());
    return double(low)/255.0*(1.0-1e-5)>=double(m.alphaCutoff);
}
static bool validateBVHScene(WorldScene& s,std::string& error){
    error.clear();
    if(s.vertices.spooled()||s.triangles.spooled()){error="Temporary geometry cannot be published in a BVH";return false;}
    if(s.triangles.size()>=(1u<<28)||s.vertices.size()>UINT32_MAX){error="Scene exceeds 32-bit index capacity";return false;}
    for(const auto& v:s.vertices)if(!finite(v.position)||!finite(v.normal)||!std::isfinite(v.u)||!std::isfinite(v.v)){
        error="Scene contains nonfinite vertex data";return false;
    }
    if(!s.secondUv.empty()&&s.secondUv.size()!=s.vertices.size()){error="Scene contains incomplete secondary UVs";return false;}
    for(const auto& uv:s.secondUv)if(!std::isfinite(uv[0])||!std::isfinite(uv[1])){error="Scene contains nonfinite secondary UVs";return false;}
    for(auto& m:s.materials){
        if(m.probeCombiner){
            const auto& second=m.probeCombiner->second;
            if(second.pixels&&(s.secondUv.empty()||!second.width||!second.height||second.width>512||second.height>512||
                second.addressU<1||second.addressU>3||second.addressV<1||second.addressV>3)){
                error="Scene contains invalid secondary probe texture";return false;
            }
        }
        if(!finite(m.albedo)||!std::isfinite(m.alphaCutoff)||m.alphaCutoff<0||m.alphaCutoff>1||m.width>4096||m.height>4096||m.addressU<1||m.addressU>3||m.addressV<1||m.addressV>3||
           uint64_t(m.width)*m.height*4!=m.texelBytes()||((m.width==0)!=(m.height==0))){error="Scene contains invalid material";return false;}
        m.albedo=reflectance(m.albedo);
    }
    for(const auto& t:s.triangles)if(t.v0>=s.vertices.size()||t.v1>=s.vertices.size()||t.v2>=s.vertices.size()||t.material>=s.materials.size()){
        error="Scene contains invalid triangle index";return false;
    }
    return true;
}
bool BVH::build(WorldScene&& s,std::string& error,bool fast,const AllocationAdmission& admit) {return buildImpl(std::move(s),error,fast,{},{},admit);}
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
bool BVH::buildActor(WorldScene&& s,std::string& error,bool fast,SolvePool* pool){
    return buildImpl(std::move(s),error,fast,{},{},{},pool);
}
#endif
bool BVH::buildImpl(WorldScene&& s,std::string& error,bool fast,std::shared_ptr<const MaterialBank> bank,std::vector<uint32_t> sources,const AllocationAdmission& admit
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
        ,SolvePool* actorPool
#endif
    ) {
    if(!validateBVHScene(s,error))return false;
    // Build into a temporary so even allocation failure preserves the old scene.
    if(bank){
        if(sources.size()!=s.materials.size()){error="Invalid shared material map";return false;}
        for(auto i:sources)if(i>=bank->values.size()){error="Shared material index out of range";return false;}
    }
    BVH next;next.scene_=std::move(s);next.sah_=TraceSah&&fast;next.materialBank_=std::move(bank);next.materialSources_=std::move(sources);
    try {
        if(next.scene_.vertices.chunked()||next.scene_.triangles.chunked()){next.order_.chunks(&admit);next.pairs_.chunks(&admit);next.nodes_.chunks(&admit);next.centers_.chunks(&admit);}
        next.order_.reserve(next.scene_.triangles.size());
        for(uint32_t i=0;i<next.scene_.triangles.size();++i){
            const auto& t=next.scene_.triangles[i];
            Vec3 a=next.scene_.vertices[t.v0].position,b=next.scene_.vertices[t.v1].position,c=next.scene_.vertices[t.v2].position;
            Vec3 n=cross(b-a,c-a);
            if(dot(n,n)>1e-16f) next.order_.push_back(i);
        }
        if constexpr(TracePairNodes){
            if(next.sah_){
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS) && defined(NORTHLIGHT_PARALLEL_SAH)
                if(!actorPool||!next.actorSah(*actorPool))
#endif
                next.buildSahTree(admit);
            }else{
                // Exact interior count of the median tree, so the array never regrows.
                struct Count {static size_t interior(uint32_t n){return n<=6?0:1+interior(n/2)+interior(n-n/2);}};
                next.pairs_.reserve(Count::interior(uint32_t(next.order_.size())));
                if(!next.order_.empty())next.root_=next.makePair(0,uint32_t(next.order_.size()),next.rootLow_,next.rootHigh_);
            }
        }else{
            next.nodes_.reserve(next.order_.size()/2+1);
            if(!next.order_.empty())next.makeNode(0,uint32_t(next.order_.size()));
        }
        next.opaque_.resize(next.scene_.materials.size());
        for(size_t i=0;i<next.opaque_.size();++i)next.opaque_[i]=alphaNeverCut(next.material(i));
    } catch(...) {error="Cannot allocate geometry BVH";return false;}
    next.scene_.vertices.detachAdmission();next.scene_.triangles.detachAdmission();next.order_.detachAdmission();next.pairs_.detachAdmission();next.nodes_.detachAdmission();next.centers_.detachAdmission();*this=std::move(next);return true;
}

void BVH::buildSahTree(const AllocationAdmission& admit){
    if(order_.empty())return;
    const bool paged=centers_.chunked();
    // A paged build reserves address space for the published tree. Use the
    // same bounds and centroid math on demand without overlapping scratch.
    if(!paged)centers_.resize(scene_.triangles.size());
    pairs_.reserve(size_t(double(order_.size())*TraceSahPairsPerTriangle));
    // Large fallback trees revisit each triangle at many SAH levels. Cache its
    // exact bounds only for this build, when the existing admission allows it.
    std::vector<TriangleBox> boxes;
    if(!paged&&order_.size()>=4096&&(!admit||admit(uint64_t(scene_.triangles.size())*sizeof(TriangleBox)))){
        try{boxes.resize(scene_.triangles.size());}catch(const std::bad_alloc&){/* optional scratch: retain the original builder */}
    }
    const auto cached=boxes.empty()?nullptr:boxes.data();
    BuildBox box;
#if defined(NORTHLIGHT_PARALLEL_SAH)
    if(!parallelSah(box,cached,admit))
#endif
    {
        if(!paged)for(uint32_t i:order_){const auto&t=scene_.triangles[i];const auto a=scene_.vertices[t.v0].position,b=scene_.vertices[t.v1].position,c=scene_.vertices[t.v2].position;
            centers_[i]=(a+b+c)/3.f;if(cached)cached[i]={minimum(a,minimum(b,c)),maximum(a,maximum(b,c))};}
        box=bounds(0,uint32_t(order_.size()),cached);
        root_=makeSah(0,uint32_t(order_.size()),box,cached,0,pairs_);
    }
    rootLow_=box.low;rootHigh_=box.high;inflate(rootLow_,rootHigh_);
    centers_.free();std::vector<TriangleBox>().swap(boxes);
    if(pairs_.capacity()>pairs_.size()+pairs_.size()/8)pairs_.shrink_to_fit();
}

// Bounds, then the median split (0 for a leaf). Shared by both node layouts
// so they produce the identical tree and triangle order.
uint32_t BVH::partition(uint32_t start,uint32_t count,Vec3& low,Vec3& high) {
    const float inf=std::numeric_limits<float>::infinity();
    low={inf,inf,inf};high={-inf,-inf,-inf};
    Vec3 cl=low,ch=high;
    auto center=[this](uint32_t index){const auto&t=scene_.triangles[index];return (scene_.vertices[t.v0].position+scene_.vertices[t.v1].position+scene_.vertices[t.v2].position)/3.f;};
    for(uint32_t i=start;i<start+count;++i){
        const auto&t=scene_.triangles[order_[i]];
        Vec3 a=scene_.vertices[t.v0].position,b=scene_.vertices[t.v1].position,c=scene_.vertices[t.v2].position;
        low=minimum(low,minimum(a,minimum(b,c)));high=maximum(high,maximum(a,maximum(b,c)));
        if(count>6){Vec3 q=(a+b+c)/3.f;cl=minimum(cl,q);ch=maximum(ch,q);}
    }
    if(count<=6)return 0;
    Vec3 extent=ch-cl;unsigned axis=extent.y>extent.x?1:0;if(extent.z>component(extent,axis))axis=2;
    uint32_t mid=start+count/2;
    std::nth_element(order_.begin()+start,order_.begin()+mid,order_.begin()+start+count,[&](uint32_t a,uint32_t b){return component(center(a),axis)<component(center(b),axis);});
    return mid;
}
// Triangle and centroid bounds of order_[start,start+count).
#ifdef _MSC_VER
__forceinline
#else
__attribute__((always_inline)) inline
#endif
BVH::TriangleBox BVH::triangleBox(uint32_t index,const TriangleBox* cached)const{
    if(cached)return cached[index];const auto& t=scene_.triangles[index];
    const Vec3 a=scene_.vertices[t.v0].position,b=scene_.vertices[t.v1].position,c=scene_.vertices[t.v2].position;
    return {minimum(a,minimum(b,c)),maximum(a,maximum(b,c))};
}
BVH::BuildBox BVH::bounds(uint32_t start,uint32_t count,const TriangleBox* cached) const {
    const float inf=std::numeric_limits<float>::infinity();
    BuildBox box{{inf,inf,inf},{-inf,-inf,-inf},{inf,inf,inf},{-inf,-inf,-inf}};
    for(uint32_t i=start;i<start+count;++i){
        const auto triangle=triangleBox(order_[i],cached);
        box.low=minimum(box.low,triangle.low);box.high=maximum(box.high,triangle.high);
        const Vec3 center=triangleCenter(order_[i]);box.cl=minimum(box.cl,center);box.ch=maximum(box.ch,center);
    }
    return box;
}
struct BVH::WideBins {
    static constexpr unsigned Count=16;
    struct Bin {Vec3 low,high;unsigned count;};
    struct Centers {Vec3 lo,hi;};
    Bin bins[Count];
    Centers range[Count];
};
// Binned SAH split (0 for a leaf) over triangle centroids. Child bounds come
// from the bins, so each level makes one binning and one partition pass. Depth
// is capped; below the cap a median split guarantees progress (depth < 80).
uint32_t BVH::sahSplit(uint32_t start,uint32_t count,const BuildBox& box,BuildBox (&child)[2],const TriangleBox* cached,uint32_t depth,uint8_t* labels
#if defined(NORTHLIGHT_PARALLEL_SAH)
        ,const WideBins* prepared
#endif
    ) {
    if(count<=2)return 0;
    const float inf=std::numeric_limits<float>::infinity();
    constexpr unsigned B=WideBins::Count;
    const Vec3 extent=box.ch-box.cl;float scale[3];
    for(unsigned ax=0;ax<3;++ax)scale[ax]=component(extent,ax)>0?float(B)/component(extent,ax):0.f;
    auto bin=[&](Vec3 center,unsigned ax){return std::min(B-1,unsigned((component(center,ax)-component(box.cl,ax))*scale[ax]));};
    auto area=[](Vec3 lo,Vec3 hi){Vec3 e=hi-lo;return e.x*e.y+e.y*e.z+e.z*e.x;};
    const BuildBox empty{{inf,inf,inf},{-inf,-inf,-inf},{inf,inf,inf},{-inf,-inf,-inf}};
    // Large nodes bin only their widest centroid axis (3x cheaper build, ~same tree quality).
    unsigned widest=extent.y>extent.x?1:0;if(extent.z>component(extent,widest))widest=2;
    const bool allAxes=count<=TraceSahAllAxesBelow;
    unsigned activeAxes[3],axisCount=0;for(unsigned ax=0;ax<3;++ax)if(scale[ax]>0&&(allAxes||ax==widest))activeAxes[axisCount++]=ax;
    float bestCost=inf;unsigned bestAxis=0,bestSplit=0;
    using Bin=WideBins::Bin;
    using Centers=WideBins::Centers;
    Bin bins[3][B];
    Centers range[B];
    if(allAxes)labels=nullptr;
    if(depth<48&&(scale[0]>0||scale[1]>0||scale[2]>0)){
        // Only axes considered below can be read by binning or cost evaluation.
        for(unsigned ax=0;ax<3;++ax)if(scale[ax]>0&&(allAxes||ax==widest))for(unsigned k=0;k<B;++k)bins[ax][k]={{inf,inf,inf},{-inf,-inf,-inf},0};
#if defined(NORTHLIGHT_PARALLEL_SAH)
        if(prepared){
            std::copy_n(prepared->bins,B,bins[widest]);
            if(labels)std::copy_n(prepared->range,B,range);
        }else
#endif
        if(labels){
            // The upper levels only consider one axis. Cache a byte per
            // order slot and the center range of each bin. A second random
            // traversal of the triangle and vertex pages is unnecessary.
            for(auto& c:range)c={empty.cl,empty.ch};
            for(uint32_t i=start;i<start+count;++i){
                const auto index=order_[i];
                const auto triangle=triangleBox(index,cached);
                const auto center=triangleCenter(index);
                const auto k=bin(center,widest);
                labels[i]=uint8_t(k);
                auto& b=bins[widest][k];
                b.low=minimum(b.low,triangle.low);b.high=maximum(b.high,triangle.high);++b.count;
                auto& c=range[k];c.lo=minimum(c.lo,center);c.hi=maximum(c.hi,center);
            }
        }else for(uint32_t i=start;i<start+count;++i){
            const uint32_t index=order_[i];const auto triangle=triangleBox(index,cached);const Vec3 lo=triangle.low,hi=triangle.high;
            const Vec3 center=triangleCenter(index);
            const auto add=[&](unsigned ax){
                Bin& e=bins[ax][bin(center,ax)];
                e.low=minimum(e.low,lo);e.high=maximum(e.high,hi);++e.count;
            };
            if(axisCount==3){add(0);add(1);add(2);}
            else for(unsigned i=0;i<axisCount;++i)add(activeAxes[i]);
        }
        // Cost in triangle tests: one two-box pair test plus area-weighted children.
        const float parent=std::max(area(box.low,box.high),1e-20f);
        for(unsigned ax=0;ax<3;++ax)if(scale[ax]>0&&(allAxes||ax==widest)){
            // Empty bins repeat the same split. Preserve the first boundary
            // after each occupied bin and the original order of equal costs.
            unsigned live[B],used=0;
            for(unsigned k=0;k<B;++k){live[used]=k;used+=unsigned(bins[ax][k].count!=0);}
            float rightArea[B];unsigned rightCount[B];Vec3 lo={inf,inf,inf},hi={-inf,-inf,-inf};unsigned n=0;
            for(unsigned j=used;j>1;--j){
                const auto& e=bins[ax][live[j-1]];
                lo=minimum(lo,e.low);hi=maximum(hi,e.high);n+=e.count;
                rightCount[j-1]=n;rightArea[j-1]=area(lo,hi);
            }
            lo={inf,inf,inf};hi={-inf,-inf,-inf};n=0;
            for(unsigned j=1;j<used;++j){
                const auto& e=bins[ax][live[j-1]];
                lo=minimum(lo,e.low);hi=maximum(hi,e.high);n+=e.count;
                float cost=TraceSahPairCost+(area(lo,hi)*float(n)+rightArea[j]*float(rightCount[j]))/parent;
                if(cost<bestCost){bestCost=cost;bestAxis=ax;bestSplit=live[j-1]+1;}
            }
        }
    }
    if(count<=6&&!(bestCost<float(count)))return 0;
    if(bestSplit){
        // Partition in place; child triangle bounds come from the bins and
        // centroid bounds are gathered while moving.
        child[0]=child[1]=empty;for(unsigned k=0;k<B;++k)if(bins[bestAxis][k].count){auto& c=child[k<bestSplit?0:1];c.low=minimum(c.low,bins[bestAxis][k].low);c.high=maximum(c.high,bins[bestAxis][k].high);}
        uint32_t first=start,last=start+count;
        if(labels){
            for(unsigned k=0;k<B;++k)if(bins[bestAxis][k].count){
                auto& c=child[k<bestSplit?0:1];
                c.cl=minimum(c.cl,range[k].lo);c.ch=maximum(c.ch,range[k].hi);
            }
            // Mirror each swap in the live part of the labels array. The
            // discarded suffix is never visited again on this level.
            while(first<last){
                if(labels[first]<bestSplit)++first;
                else{--last;std::swap(order_[first],order_[last]);labels[first]=labels[last];}
            }
            return first;
        }
        while(first<last){
            const Vec3 center=triangleCenter(order_[first]);
            if(bin(center,bestAxis)<bestSplit){child[0].cl=minimum(child[0].cl,center);child[0].ch=maximum(child[0].ch,center);++first;}
            else{--last;std::swap(order_[first],order_[last]);child[1].cl=minimum(child[1].cl,center);child[1].ch=maximum(child[1].ch,center);}
        }
        return first;
    }
    if(count<=6)return 0;
    unsigned axis=extent.y>extent.x?1:0;if(extent.z>component(extent,axis))axis=2;
    const uint32_t mid=start+count/2;
    std::nth_element(order_.begin()+start,order_.begin()+mid,order_.begin()+start+count,[&](uint32_t a,uint32_t b){return component(triangleCenter(a),axis)<component(triangleCenter(b),axis);});
    child[0]=bounds(start,mid-start,cached);child[1]=bounds(mid,start+count-mid,cached);
    return mid;
}
BVH::Pair BVH::branch(const BuildBox (&child)[2],uint32_t left,uint32_t right){
    Pair p;
    for(unsigned side=0;side<2;++side){
        Vec3 l=child[side].low,h=child[side].high;inflate(l,h);p.child[side]=side?right:left;
        for(unsigned i=0;i<3;++i){p.axis[i][side]=component(l,i);p.axis[i][2+side]=component(h,i);}
    }
    p.pad[0]=p.pad[1]=0;return p;
}
template<class Output>
uint32_t BVH::makeSah(uint32_t start,uint32_t count,const BuildBox& box,const TriangleBox* cached,uint32_t depth,Output& out){
    BuildBox child[2];const uint32_t mid=sahSplit(start,count,box,child,cached,depth);
    if(!mid)return LeafBit|start<<3|count;
    const uint32_t result=uint32_t(out.size());out.emplace_back();
    const auto left=makeSah(start,mid-start,child[0],cached,depth+1,out);
    const auto right=makeSah(mid,start+count-mid,child[1],cached,depth+1,out);
    out[result]=branch(child,left,right);return result;
}
#if defined(NORTHLIGHT_PARALLEL_SAH)
// Plan each upper level before splitting its children. Workers partition disjoint index
// ranges and emit small private trees. Only the builder allocates geometry
// pages or calls the address-space admission callback.
struct BVH::SahBatch {
    static constexpr unsigned Limit=4096,Width=8,Levels=11;
    struct Part {
        uint32_t start,count,depth,parent,side,ref;
        BuildBox box;
        Pair node;
        unsigned left;
    };
    struct Slice {
        // A binary tree on n triangles has at most n-1 interior nodes.
        Pair* pairs;
        Part* part;
        uint32_t used;
        uint32_t size()const{return used;}
        void emplace_back(){++used;}
        Pair& operator[](uint32_t i){return pairs[i];}
    };
    static constexpr unsigned Capacity=(1u<<(Levels+1))-1;
    Part parts[Capacity];
    // Internal parts only, visited breadth first. A level contains disjoint
    // ranges of order_ and writes distinct children in the plan.
    unsigned queue[(1u<<Levels)-1],head=0,jobs=0;
    enum class Phase : uint8_t { Root, Bin, Split, Solve };
    Phase phase=Phase::Root;
    uint8_t pieces=1,fan=1;
    std::unique_ptr<uint8_t[]> labels;
    // No terminal tree is live during the breadth-first plan. Reuse its
    // storage and explicitly begin the terminal array lifetime after joining.
    static constexpr unsigned MaxLanes=16,MaxGroups=4;
    struct Scratch { BuildBox bounds[MaxLanes];WideBins bins[MaxGroups][MaxLanes]; };
    struct Trees {
        // Each nonempty slice needs at most n-1 interior pairs. The
        // metadata of the extra eight slices fits in two saved pairs.
        Pair arena[Width*Limit-2];
        Slice slices[2*Width];
    };
    static_assert(sizeof(void*)!=4||sizeof(Trees)==Width*(sizeof(Pair)*Limit+sizeof(Part*)+sizeof(uint32_t)));
    static_assert(sizeof(Scratch)<=sizeof(Trees));
    union { Scratch scratch; Trees trees; };
    // A paged tree deliberately has no scene-sized center or bounds array.
    // Reindex one terminal job in worker-local order so every recursive
    // level can reuse the same 3-vertex gather. The scratch never escapes
    // this builder. Refusing it must leave the original algorithm usable.
    struct Local {
        BVH tree;
        TriangleBox boxes[Limit];
        uint32_t source[Limit];
        void prepare(){
            tree.order_.resize(Limit);
            tree.centers_.resize(Limit);
        }
        void build(BVH& owner,Part& p,Slice& out,uint32_t offset){
            // Two smaller jobs can share this fully sized local tree. Their
            // centers, source IDs, boxes, order and output never overlap.
            for(uint32_t j=0;j<p.count;++j){
                const auto i=j+offset;
                const auto index=owner.order_[p.start+j];
                const auto& t=owner.scene_.triangles[index];
                const Vec3 a=owner.scene_.vertices[t.v0].position,b=owner.scene_.vertices[t.v1].position,c=owner.scene_.vertices[t.v2].position;
                tree.order_[i]=i;source[i]=index;
                tree.centers_[i]=(a+b+c)/3.f;
                boxes[i]={minimum(a,minimum(b,c)),maximum(a,maximum(b,c))};
            }
            p.ref=tree.makeSah(offset,p.count,p.box,boxes,p.depth,out);
            for(uint32_t i=0;i<p.count;++i)owner.order_[p.start+i]=source[tree.order_[offset+i]];
            // Convert local leaf offsets to positions in the global order.
            // The serial merge will handle all interior references.
            if(p.ref&LeafBit)p.ref=p.ref-(offset<<3)+(p.start<<3);
            for(unsigned k=0;k<out.used;++k)
                for(auto& child:out[k].child)if(child&LeafBit)child=child-(offset<<3)+(p.start<<3);
        }
    };
    std::unique_ptr<Local[]> local;
    void prepare(const AllocationAdmission& admit){
        constexpr uint64_t bytes=Width*(sizeof(Local)+Limit*(sizeof(Vec3)+sizeof(uint32_t)));
        if(admit&&!admit(bytes))return;
        try{
            std::unique_ptr<Local[]> nextLocal(new Local[Width]);
            for(unsigned i=0;i<Width;++i)nextLocal[i].prepare();
            local=std::move(nextLocal);
        }catch(const std::bad_alloc&){}
    }
    std::atomic<unsigned> next{0};
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
    NorthlightJobs::FloatMode precision=NorthlightJobs::FloatMode::current();
#else
    unsigned precision=_mm_getcsr();
#endif
    BVH& tree;
    TriangleBox* cached;
    SahBatch(BVH& b,TriangleBox* c):scratch{},tree(b),cached(c){}
    void set(unsigned id,uint32_t start,uint32_t count,const BuildBox& box,uint32_t depth,unsigned parent,unsigned side){
        auto& p=parts[id];p.start=start;p.count=count;p.box=box;p.depth=depth;p.parent=parent;p.side=side;
        p.left=0;
    }
    // Allocate sibling pairs in breadth-first order. A skewed tree can
    // reuse slots that a fixed-depth complete tree would leave empty.
    // Once the plan fills, a large leaf still uses the serial fallback.
    void enqueue(unsigned id,unsigned& tail){
        auto& p=parts[id];
        if(p.count>Limit/fan&&tail<Capacity/2){
            p.left=2*tail+1;
            queue[tail++]=id;
        }
    }
    unsigned following(unsigned id)const{
        if(parts[id].left)return parts[id].left;
        while(id&&parts[id].side)id=parts[id].parent;
        return id?id+1:Capacity;
    }
    static uint32_t offset(uint32_t n,unsigned i,unsigned k){return uint32_t(uint64_t(n)*i/k);}
    void initialize(unsigned i){
        const auto n=uint32_t(tree.order_.size()),begin=offset(n,i,jobs),end=offset(n,i+1,jobs);
        gather(tree,cached,begin,end,scratch.bounds[i]);
    }
    static void gather(BVH& tree,TriangleBox* cached,uint32_t begin,uint32_t end,BuildBox& b){
        // Both normal and hybrid builders append strictly increasing IDs.
        // Each live center and optional triangle box therefore has one writer.
        const float inf=std::numeric_limits<float>::infinity();
        b={{inf,inf,inf},{-inf,-inf,-inf},{inf,inf,inf},{-inf,-inf,-inf}};
        const bool store=!tree.centers_.empty();
        for(uint32_t k=begin;k<end;++k){
            const auto idx=tree.order_[k];const auto& t=tree.scene_.triangles[idx];
            const Vec3 x=tree.scene_.vertices[t.v0].position,y=tree.scene_.vertices[t.v1].position,z=tree.scene_.vertices[t.v2].position;
            const Vec3 c=(x+y+z)/3.f,lo=minimum(x,minimum(y,z)),hi=maximum(x,maximum(y,z));
            if(store)tree.centers_[idx]=c;
            if(cached)cached[idx]={lo,hi};
            b.low=minimum(b.low,lo);b.high=maximum(b.high,hi);
            b.cl=minimum(b.cl,c);b.ch=maximum(b.ch,c);
        }
    }
    void summarize(unsigned job){
        static_assert(Limit/2>TraceSahAllAxesBelow);
        const auto group=job/pieces,part=job%pieces;
        const auto& p=parts[queue[head+group]];
        auto& out=scratch.bins[group][part];
        const float inf=std::numeric_limits<float>::infinity();
        const Vec3 lo={inf,inf,inf},hi={-inf,-inf,-inf};
        for(auto& bin:out.bins)bin={lo,hi,0};
        if(labels)for(auto& c:out.range)c={lo,hi};
        const auto e=p.box.ch-p.box.cl;
        unsigned ax=e.y>e.x?1:0;if(e.z>component(e,ax))ax=2;
        if(!(component(e,ax)>0))return;
        constexpr unsigned B=WideBins::Count;
        const float scale=float(B)/component(e,ax);
        if(!(scale>0))return;
        const auto start=p.start+offset(p.count,part,pieces),end=p.start+offset(p.count,part+1,pieces);
        for(auto i=start;i<end;++i){
            const auto index=tree.order_[i];const auto t=tree.triangleBox(index,cached);
            const auto c=tree.triangleCenter(index);
            const auto k=std::min(B-1,unsigned((component(c,ax)-component(p.box.cl,ax))*scale));
            auto& bin=out.bins[k];++bin.count;
            bin.low=minimum(bin.low,t.low);bin.high=maximum(bin.high,t.high);
            if(labels){
                labels[i]=uint8_t(k);
                auto& r=out.range[k];r.lo=minimum(r.lo,c);r.hi=maximum(r.hi,c);
            }
        }
    }
    void split(unsigned group){
        auto id=queue[head+group];auto& p=parts[id];
        WideBins* pre=nullptr;
        if(pieces>1){
            // Preserve first-equal extrema (including signed zero) by folding
            // consecutive ranges in order before the original scalar partition.
            pre=&scratch.bins[group][0];
            for(unsigned i=1;i<pieces;++i){
                const auto& src=scratch.bins[group][i];
                for(unsigned k=0;k<WideBins::Count;++k){
                    auto& b=pre->bins[k];const auto& s=src.bins[k];
                    b.low=minimum(b.low,s.low);b.high=maximum(b.high,s.high);b.count+=s.count;
                    if(labels){
                        auto& r=pre->range[k];const auto& t=src.range[k];
                        r.lo=minimum(r.lo,t.lo);r.hi=maximum(r.hi,t.hi);
                    }
                }
            }
        }
        BuildBox child[2];
        const auto mid=tree.sahSplit(p.start,p.count,p.box,child,cached,p.depth,p.depth<Levels&&p.count>Limit?labels.get():nullptr,pre);
        p.node=branch(child,0,0);
        set(p.left,p.start,mid-p.start,child[0],p.depth+1,id,0);
        set(p.left+1,mid,p.start+p.count-mid,child[1],p.depth+1,id,1);
    }
    void drain(){
        for(;;){
            const auto i=next.fetch_add(1,std::memory_order_relaxed);
            if(i>=jobs)return;
            if(phase==Phase::Root){initialize(i);continue;}
            if(phase==Phase::Bin){summarize(i);continue;}
            if(phase==Phase::Split){split(i);continue;}
            auto& out=trees.slices[i];auto& p=*out.part;
            if(local)local[i/fan].build(tree,p,out,(i%fan)*(Limit/2));
            else p.ref=tree.makeSah(p.start,p.count,p.box,cached,p.depth,out);
        }
    }
    static void CALLBACK worker(PTP_CALLBACK_INSTANCE,void* context,PTP_WORK){
        auto& batch=*static_cast<SahBatch*>(context);
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
        NorthlightJobs::ScopedFloatMode restore(batch.precision);
        batch.drain();
#else
        const auto saved=_mm_getcsr();_mm_setcsr(batch.precision);
        batch.drain();_mm_setcsr(saved);
#endif
    }
    void dispatch(PTP_WORK work,unsigned lanes){
        next.store(0,std::memory_order_relaxed);
        for(unsigned i=1;i<std::min(lanes,jobs);++i)SubmitThreadpoolWork(work);
        drain();
        if(jobs>1)WaitForThreadpoolWorkCallbacks(work,TRUE);
    }
    void build(PTP_WORK work,unsigned lanes,BuildBox& box){
        fan=lanes>Width?2:1;
        jobs=lanes;dispatch(work,lanes);
        box=scratch.bounds[0];
        for(unsigned i=1;i<jobs;++i){
            const auto& b=scratch.bounds[i];
            box.low=minimum(box.low,b.low);box.high=maximum(box.high,b.high);
            box.cl=minimum(box.cl,b.cl);box.ch=maximum(box.ch,b.ch);
        }
        set(0,0,uint32_t(tree.order_.size()),box,0,0,0);
        unsigned tail=0;
        enqueue(0,tail);
        while(head<tail){
            const auto end=tail;
            const auto groups=end-head;
            pieces=1;
            // Below the original depth cutoff makeSah never used labels.
            if(groups<=MaxGroups&&groups<lanes&&parts[queue[head]].depth<Levels){
                // Maintain at least 8K triangles per binning job on average.
                unsigned total=0;
                for(auto i=head;i<end;++i)total+=parts[queue[i]].count;
                pieces=uint8_t(std::max(1u,std::min(lanes,total/8192)/groups));
                if(pieces>1){
                    phase=Phase::Bin;jobs=groups*pieces;dispatch(work,lanes);
                }
            }
            phase=Phase::Split;jobs=groups;dispatch(work,lanes);
            while(head<end){
                const auto id=queue[head++];
                enqueue(parts[id].left,tail);
                enqueue(parts[id].left+1,tail);
            }
        }
        phase=Phase::Solve;
        ::new (static_cast<void*>(&trees)) Trees;
        auto& slices=trees.slices;
        auto& output=tree.pairs_;
        unsigned cursor=0;
        while(cursor<Capacity){
            unsigned end=cursor;jobs=0;
            while(end<Capacity&&jobs<Width*fan){
                auto& p=parts[end];end=following(end);
                if(!p.left&&p.count<=Limit/fan){
                    auto& out=slices[jobs];out.part=&p;out.used=0;
                    out.pairs=trees.arena+jobs*(Limit/fan-1);
                    ++jobs;
                }
            }
            dispatch(work,lanes);
            // Merge in serial preorder. Leaf offsets already refer to the
            // global triangle order. Only interior references need rebasing.
            unsigned job=0;
            for(;cursor!=end;cursor=following(cursor)){
                auto& p=parts[cursor];
                const auto base=uint32_t(output.size());
                if(p.left){p.ref=base;output.push_back(p.node);}
                else if(p.count>Limit/fan){
                    // Large leaves beyond the plan capacity need unbounded output.
                    p.ref=tree.makeSah(p.start,p.count,p.box,cached,p.depth,output);
                }else{
                    auto& out=slices[job++];
                    if(!(p.ref&LeafBit))p.ref+=base;
                    for(unsigned k=0;k<out.used;++k)
                        for(auto& child:out[k].child)if(!(child&LeafBit))child+=base;
                    if(output.chunked())output.insert(output.end(),out.pairs,out.pairs+out.used);
                    else for(unsigned k=0;k<out.used;++k)output.push_back(out[k]);
                }
                if(cursor)output[parts[p.parent].ref].child[p.side]=p.ref;
                else tree.root_=p.ref;
            }
        }
    }
};
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
// The actor solver owns a small, flat tree. Keep the existing split and
// preorder traversal, with independent terminal trees on its idle helpers.
bool BVH::actorSah(SolvePool& pool){
    const auto n=uint32_t(order_.size());
    if(!pool.helpers()||n<4096||scene_.triangles.size()>=65536||order_.chunked())return false;
    try{
        const unsigned lanes=std::min(4u,pool.helpers()+1);
        auto run=[&](unsigned count,const auto& fn){
            if(count==1){fn(0);return;}
            pool.run(count,[&](size_t i){
                fn(unsigned(i));
            });
        };
        centers_.resize(scene_.triangles.size());
        std::vector<TriangleBox> boxes(scene_.triangles.size());
        BuildBox ranges[4];
        run(lanes,[&](unsigned i){
            SahBatch::gather(*this,boxes.data(),n*i/lanes,n*(i+1)/lanes,ranges[i]);
        });
        auto& root=ranges[0];
        for(unsigned i=1;i<lanes;++i){
            const auto& b=ranges[i];
            root.low=minimum(root.low,b.low);root.high=maximum(root.high,b.high);
            root.cl=minimum(root.cl,b.cl);root.ch=maximum(root.ch,b.ch);
        }
        struct Part {
            BuildBox box;
            unsigned first=0,count=0,depth=0,ref=0;
            bool split=false;
            std::vector<Pair> nodes;
        };
        Part part[15];
        part[0].box=root;part[0].count=n;
        const unsigned width=lanes==2?4:8;
        for(unsigned level=1;level<width;level*=2)run(level,[&](unsigned i){
            const unsigned id=level-1+i;
            auto& p=part[id];if(p.count<=TraceSahAllAxesBelow)return;
            BuildBox child[2];
            const unsigned mid=sahSplit(p.first,p.count,p.box,child,boxes.data(),p.depth);
            p.split=true;
            auto& a=part[2*id+1];auto& b=part[2*id+2];
            a.box=child[0];a.first=p.first;a.count=mid-p.first;
            b.box=child[1];b.first=mid;b.count=p.first+p.count-mid;
            a.depth=b.depth=p.depth+1;
        });
        unsigned ready[8],jobs=0;
        for(unsigned i=0;i<2*width-1;++i){
            auto& p=part[i];if(!p.count||p.split)continue;
            p.nodes.reserve(size_t(double(p.count)*TraceSahPairsPerTriangle));
            ready[jobs++]=i;
        }
        std::sort(ready,ready+jobs,[&](unsigned a,unsigned b){return part[a].count>part[b].count;});
        run(jobs,[&](unsigned i){
            auto& p=part[ready[i]];
            p.ref=makeSah(p.first,p.count,p.box,boxes.data(),p.depth,p.nodes);
        });
        // Release all triangle scratch before allocating the published nodes.
        centers_.free();std::vector<TriangleBox>().swap(boxes);
        size_t total=jobs-1;
        for(unsigned i=0;i<jobs;++i)total+=part[ready[i]].nodes.size();
        auto& out=*pairs_.flat();out.reserve(total);
        auto merge=[&](auto& self,unsigned id)->uint32_t{
            const auto base=uint32_t(out.size());
            auto& p=part[id];
            if(p.split){
                out.emplace_back();
                const unsigned a=2*id+1,b=a+1;
                const auto left=self(self,a),right=self(self,b);
                BuildBox child[2]={part[a].box,part[b].box};
                out[base]=branch(child,left,right);return base;
            }
            // Only interior references are local. Leaves already address order_.
            for(auto& node:p.nodes)for(auto& child:node.child)if(!(child&LeafBit))child+=base;
            out.insert(out.end(),p.nodes.begin(),p.nodes.end());
            return p.ref&LeafBit?p.ref:p.ref+base;
        };
        root_=merge(merge,0);
        rootLow_=root.low;rootHigh_=root.high;inflate(rootLow_,rootHigh_);
        return true;
    }catch(const std::bad_alloc&){
        // SolvePool joins first. The original filter emitted ascending unique
        // IDs and partitioning only permutes them, even on a failed branch.
        centers_.free();pairs_.free();
        std::sort(order_.flat()->begin(),order_.flat()->end());
        return false;
    }
}
#endif
bool BVH::parallelSah(BuildBox& box,TriangleBox* cached,const AllocationAdmission& admit){
    if(order_.size()<65536||order_.spooled()||scene_.vertices.spooled()||scene_.triangles.spooled())return false;
#if defined(_WIN64)
    // On x64 a build outside the dedicated geometry worker stays serial.
    // No paged scratch or x86 client engine mode is needed for flat trees.
    constexpr bool accelerate=false;
    const unsigned lanes=std::min(NorthlightJobs::geometrySahLanes,order_.size()>=131072?12u:4u);
#else
    SYSTEM_INFO system{};GetSystemInfo(&system);
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
    const bool accelerate=order_.chunked()&&!cached&&NorthlightEngine::accelerated();
#else
    constexpr bool accelerate=false;
#endif
    auto lanes=std::min(accelerate?6u:4u,unsigned(system.dwNumberOfProcessors)/2);
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
    // Below 128K the fixed dispatch cost leaves little useful work per
    // helper. The scene owner chooses a process-aware cap at startup.
    if(order_.size()>=131072&&NorthlightJobs::geometrySahLanes>lanes&&NorthlightEngine::accelerated())
        lanes=std::min(NorthlightJobs::geometrySahLanes,12u);
#endif
#endif
    if(lanes<2||(admit&&!admit(sizeof(SahBatch))))return false;
    std::unique_ptr<SahBatch> batch(new(std::nothrow) SahBatch(*this,cached));
    if(!batch)return false;
    auto work=CreateThreadpoolWork(SahBatch::worker,batch.get(),nullptr);
    if(!work)return false;
    struct Close {PTP_WORK work;~Close(){CloseThreadpoolWork(work);}} close{work};
    if(accelerate){
        batch->prepare(admit);
        // Disjoint jobs share a bounded temporary range. Keep the existing
        // partitioner when the process has no room for labels.
        const auto bytes=order_.size();
        if(bytes<=4u*1024*1024&&(!admit||admit(bytes)))
            batch->labels.reset(new(std::nothrow) uint8_t[bytes]);
    }
    batch->build(work,lanes,box);
    return true;
}
#endif
uint32_t BVH::makeNode(uint32_t start,uint32_t count) {
    Node node;uint32_t mid=partition(start,count,node.low,node.high);
    uint32_t result=uint32_t(nodes_.size());nodes_.push_back(node);
    if(!mid){nodes_[result].start=start;nodes_[result].count=count;return result;}
    uint32_t left=makeNode(start,mid-start),right=makeNode(mid,start+count-mid);
    nodes_[result].left=left;nodes_[result].right=right;return result;
}
uint32_t BVH::makePair(uint32_t start,uint32_t count,Vec3& low,Vec3& high) {
    uint32_t mid=partition(start,count,low,high);
    if(!mid)return LeafBit|start<<3|count;
    uint32_t result=uint32_t(pairs_.size());pairs_.emplace_back();
    Vec3 l[2],h[2];++depth_;uint32_t child[2]={makePair(start,mid-start,l[0],h[0]),makePair(mid,start+count-mid,l[1],h[1])};--depth_;
    Pair& p=pairs_[result];
    for(unsigned side=0;side<2;++side){p.child[side]=child[side];for(unsigned i=0;i<3;++i){p.axis[i][side]=component(l[side],i);p.axis[i][2+side]=component(h[side],i);}}
    p.pad[0]=p.pad[1]=0;return result;
}

namespace {
bool intersectsBox(Vec3 origin,Vec3 direction,Vec3 low,Vec3 high,float minT,float maxT,float& entry){
    for(unsigned i=0;i<3;++i){
        float o=component(origin,i),d=component(direction,i),a=component(low,i),b=component(high,i);
        if(std::fabs(d)<1e-12f){if(o<a||o>b)return false;continue;}
        float p=(a-o)/d,q=(b-o)/d;if(p>q)std::swap(p,q);
        minT=std::max(minT,p);maxT=std::min(maxT,q);if(minT>maxT)return false;
    }
    entry=minT;return true;
}
// Two-box slab test. Without Sah it has intersectsBox's exact accept/
// reject and entry comparisons: per lane p=(bound-o)/d is the same IEEE
// division, near/far are min/max of p,q (never NaN for |d|>=1e-12 and finite
// bounds), and the original per-axis early-out equals the final entry<=exit
// (monotone bounds). Only the sign of a zero entry can differ, which no
// comparison observes. Sah multiplies by 1/d; its inflated boxes absorb that.
// Slab division/reciprocal rounding can put a box entry a few ulps past
// an equal-distance triangle hit. Widen traversal only; primitive distances
// retain the caller's exact bounds and the SAH lowest-triangle tie policy.
static float traversalUpper(float distance){return std::nextafter(distance+std::fabs(distance)*(8*std::numeric_limits<float>::epsilon()),std::numeric_limits<float>::infinity());}
} // namespace
namespace detail {
template<bool Sah> struct PairRay {
    bool skip[3];float o[3];
#if defined(__SSE2__)
    __m128 vo[3],vd[3];
    PairRay(Vec3 origin,Vec3 direction){for(unsigned i=0;i<3;++i){o[i]=component(origin,i);float d=component(direction,i);skip[i]=std::fabs(d)<1e-12f;vo[i]=_mm_set1_ps(o[i]);vd[i]=_mm_set1_ps(Sah&&!skip[i]?1.f/d:d);}}
    unsigned test(const float (&axis)[3][4],float minT,float maxT,float& le,float& re)const{
        __m128 entry=_mm_set1_ps(minT),exit=_mm_set1_ps(maxT);unsigned valid=3;
        for(unsigned i=0;i<3;++i){
            const __m128 bound=_mm_loadu_ps(axis[i]);
            if(skip[i]){valid&=~unsigned((_mm_movemask_ps(_mm_cmplt_ps(vo[i],bound))&3)|((_mm_movemask_ps(_mm_cmpgt_ps(vo[i],bound))>>2)&3));continue;}
            const __m128 delta=_mm_sub_ps(bound,vo[i]),t=Sah?_mm_mul_ps(delta,vd[i]):_mm_div_ps(delta,vd[i]),swapped=_mm_shuffle_ps(t,t,_MM_SHUFFLE(1,0,3,2));
            entry=_mm_max_ps(entry,_mm_min_ps(t,swapped));exit=_mm_min_ps(exit,_mm_max_ps(t,swapped));
        }
        float e[4];_mm_storeu_ps(e,entry);le=e[0];re=e[1];
        return unsigned(_mm_movemask_ps(_mm_cmple_ps(entry,exit)))&valid;
    }
#else
    float d[3];
    PairRay(Vec3 origin,Vec3 direction){for(unsigned i=0;i<3;++i){o[i]=component(origin,i);d[i]=component(direction,i);skip[i]=std::fabs(d[i])<1e-12f;if(Sah&&!skip[i])d[i]=1.f/d[i];}}
    unsigned test(const float (&axis)[3][4],float minT,float maxT,float& le,float& re)const{
        unsigned mask=0;
        for(unsigned side=0;side<2;++side){
            float entry=minT,exit=maxT;bool ok=true;
            for(unsigned i=0;i<3&&ok;++i){
                float a=axis[i][side],b=axis[i][2+side];
                if(skip[i]){ok=!(o[i]<a||o[i]>b);continue;}
                float p=Sah?(a-o[i])*d[i]:(a-o[i])/d[i],q=Sah?(b-o[i])*d[i]:(b-o[i])/d[i];if(p>q)std::swap(p,q);
                entry=std::max(entry,p);exit=std::min(exit,q);ok=entry<=exit;
            }
            (side?re:le)=entry;if(ok)mask|=1u<<side;
        }
        return mask;
    }
#endif
};
} // namespace detail
namespace {
using detail::PairRay;
struct Sample {Vec3 color;float alpha;};
float srgb(uint8_t v){float x=float(v)/255.f;return NorthlightColor::decode(x);}
const std::array<float,256>& srgbTable(){static const std::array<float,256> table=[](){std::array<float,256> a{};for(unsigned i=0;i<256;++i)a[i]=srgb(uint8_t(i));return a;}();return table;}
float addressCoordinate(float value,uint32_t mode){
    if(mode==3)return std::max(0.f,std::min(1.f,value));
    if(mode==2){float phase=value-2.f*std::floor(value*.5f);return phase<=1.f?phase:2.f-phase;}
    return value-std::floor(value);
}
unsigned addressTexel(int index,uint32_t size,uint32_t mode){
    if(mode==1){const unsigned shifted=unsigned(index+int(size));return (size&(size-1))==0?shifted&(size-1):shifted%size;}
    return unsigned(std::max(0,std::min(int(size)-1,index)));
}
template<bool Color,typename Texture> Sample sampleTexture(const Texture& m,float u,float v){
    // Address normalized coordinates before integer conversion. Mirror/clamp
    // repeat the edge texel at bilinear footprints; wrap crosses the seam.
    float x=addressCoordinate(u,m.addressU)*m.width-.5f,y=addressCoordinate(v,m.addressV)*m.height-.5f;
    int ix=int(std::floor(x)),iy=int(std::floor(y));float fx=x-std::floor(x),fy=y-std::floor(y);
    Sample result{{0,0,0},0};
    const std::array<float,256>* lut=nullptr;if constexpr(Color)lut=&srgbTable();
#if defined(_WIN32) && !defined(_WIN64)
    TexelWindow::Pin pin;
    const TexelWindow::Slice* slice=nullptr;
    if constexpr(std::is_same_v<Texture,WorldMaterial>)slice=m.window.get();
    const auto pixels=slice?TexelView{}:m.texels();
#else
    const auto pixels=m.texels();
#endif
    for(int j=0;j<2;++j)for(int i=0;i<2;++i){
        unsigned tx=addressTexel(ix+i,m.width,m.addressU),ty=addressTexel(iy+j,m.height,m.addressV);
        const auto offset=(size_t(ty)*m.width+tx)*4;
#if defined(_WIN32) && !defined(_WIN64)
        const uint8_t* p=slice?slice->sample(offset,pin):pixels.data()+offset;
#else
        const uint8_t* p=pixels.data()+offset;
#endif
        float w=(i?fx:1-fx)*(j?fy:1-fy);
        if constexpr(Color)result.color=result.color+Vec3((*lut)[p[0]],(*lut)[p[1]],(*lut)[p[2]])*w;
        result.alpha+=float(p[3])/255.f*w;
    }
    return result;
}

template<bool Color> Sample materialSample(const WorldMaterial& material,float u,float v,
                                           const WorldScene& scene,const WorldTriangle& tri,float b,float c){
    const auto first=!material.texelBytes()?Sample{{1,1,1},1.f}:sampleTexture<Color>(material,u,v);
    const auto* combiner=material.probeCombiner.get();
    if(!combiner)return {first.color*material.albedo,first.alpha};

    Sample second{{1,1,1},1.f};
    const auto& texture=combiner->second;
    if(texture.pixels&&(Color||combiner->alpha!=ProbeAlpha::First)){
        const float a=1-b-c;
        const auto& ua=scene.secondUv[tri.v0];
        const auto& ub=scene.secondUv[tri.v1];
        const auto& uc=scene.secondUv[tri.v2];
        second=sampleTexture<Color>(texture,a*ua[0]+b*ub[0]+c*uc[0],a*ua[1]+b*ub[1]+c*uc[1]);
    }
    Sample result=first;
    switch(combiner->alpha){
        case ProbeAlpha::First: break;
        case ProbeAlpha::Second: result.alpha=second.alpha;break;
        case ProbeAlpha::Product: result.alpha=first.alpha*second.alpha;break;
        case ProbeAlpha::Sum: result.alpha=first.alpha+second.alpha;break;
        case ProbeAlpha::AddThenMultiply: result.alpha=(first.alpha+1.f)*second.alpha;break;
    }
    result.alpha*=combiner->alphaScale;
    if constexpr(Color){
        switch(combiner->color){
            case ProbeColor::First: break;
            case ProbeColor::Multiply: result.color=first.color*second.color;break;
            case ProbeColor::Add: result.color=first.color+second.color;break;
            case ProbeColor::AddThenMultiply: result.color=(first.color+Vec3(1,1,1))*second.color;break;
            case ProbeColor::Vertex: result.color={1,1,1};break;
            case ProbeColor::MaskedDiffuse: result.color=first.color*first.alpha;break;
        }
        result.color=reflectance(result.color*float(combiner->colorScale)*material.albedo);
    }
    return result;
}
}

#if defined(_M_X64)||defined(__x86_64__)
bool summarizeStaticMaterial(const WorldMaterial& m,StaticMaterialSummary& output){
    if(m.probeCombiner||!finite(m.albedo)||!finite(m.roomDiffuse)||
       !std::isfinite(m.alphaCutoff)||m.alphaCutoff<0||m.alphaCutoff>1||
       m.width>4096||m.height>4096||(!m.width)!=(!m.height)||
       uint64_t(m.width)*m.height*4!=m.texelBytes())return false;
    StaticMaterialSummary result{reflectance(m.albedo),m.roomDiffuse,false,m.pointOnly};
    if(m.width){
        const auto pixels=m.texels();
        const auto& linear=srgbTable();
        double r=0,g=0,b=0;
        uint32_t passing=0;
        for(size_t i=0;i<pixels.size();i+=4){
            if(float(pixels[i+3])/255.f<m.alphaCutoff)continue;
            r+=linear[pixels[i]];g+=linear[pixels[i+1]];b+=linear[pixels[i+2]];
            ++passing;
        }
        result.reflectance=passing?reflectance(m.albedo*Vec3(float(r/passing),float(g/passing),float(b/passing))):Vec3{};
        result.cutout=!passing||(m.alphaCutoff>0&&!alphaNeverCut(m));
    }
    output=result;
    return true;
}
bool simplifyStaticMaterial(const WorldMaterial& m,WorldMaterial& output){
    StaticMaterialSummary summary;
    if(!summarizeStaticMaterial(m,summary))return false;
    WorldMaterial result;
    result.albedo=summary.reflectance;result.roomDiffuse=m.roomDiffuse;result.alphaCutoff=m.alphaCutoff;
    result.addressU=m.addressU;result.addressV=m.addressV;result.pointOnly=m.pointOnly;
    result.terrain=m.terrain;result.wmo=m.wmo;result.lampLocalId=m.lampLocalId;result.lampSourceId=m.lampSourceId;
    if(summary.cutout){
        // no texture means alpha 1, which always passes, so this needs a transparent texel
        static const uint8_t transparent[4]={};
        result.sharedTexels=std::shared_ptr<const uint8_t>(std::shared_ptr<const uint8_t>{},transparent);
        result.sharedTexelBytes=sizeof(transparent);result.width=result.height=1;result.alphaCutoff=1;
    }
    output=std::move(result);
    return true;
}
#endif

template<bool PlaneOnly> void BVH::shadeHit(RayHit& hit,Vec3 origin,Vec3 direction,uint32_t ti,float u,float v,float distance)const{
        const auto&t=scene_.triangles[ti];
        const auto&a=scene_.vertices[t.v0];const auto&b=scene_.vertices[t.v1];const auto&c=scene_.vertices[t.v2];
        Vec3 ab=b.position-a.position,ac=c.position-a.position;
        Vec3 gn=normalized(cross(ab,ac));
        hit.position=origin+direction*distance;hit.triangle=ti;
        if constexpr(!PlaneOnly){
        float w=1-u-v;const auto&m=material(t.material);
        Sample sample=materialSample<true>(m,w*a.u+u*b.u+v*c.u,w*a.v+u*b.v+v*c.v,scene_,t,u,v);
        Vec3 normal=normalized(a.normal*w+b.normal*u+c.normal*v);
        Vec3 outward=dot(normal,normal)>.5f?normal:gn;
        bool backFace=dot(outward,direction)>0;
        if(dot(gn,direction)>0)gn=-gn;
        if(dot(normal,normal)<.5f)normal=gn;
        if(dot(normal,gn)<0)normal=-normal;
        // Smooth normals that face the incoming ray can produce negative
        // hemispheres. Use the valid geometric normal at such silhouettes.
        if(dot(normal,direction)>-.001f)normal=gn;
        hit.backFace=backFace;hit.normal=normal;hit.albedo=sample.color;
        hit.roomDiffuse=backFace?Vec3():m.roomDiffuse;
        }else if(dot(gn,direction)>0)gn=-gn;
        hit.geometricNormal=gn;
    }

template<bool AnyHit,bool Sah,bool PlaneOnly>
RayHit BVH::traceImpl(Vec3 origin,Vec3 direction,float minT,float maxT,bool normalizedRay,float checkedEntry,float* barycentricOut,const detail::PairRay<Sah>* preparedRay) const {
    RayHit hit;hit.distance=maxT;
    // An empty tree cannot hit, so it needs no ray normalization.
    if(TracePairNodes?order_.empty():nodes_.empty())return hit;
    if(!normalizedRay)direction=normalized(direction);
    if((TracePairNodes?order_.empty():nodes_.empty())||!finite(origin)||dot(direction,direction)<.5f||!std::isfinite(minT)||!std::isfinite(maxT)||minT<0||maxT<=minT)return hit;
    float boxUpper=0;if constexpr(Sah)boxUpper=traversalUpper(maxT);
    uint32_t best=UINT32_MAX;float bestU=0,bestV=0;

    // Returns true when an any-hit query is resolved.
    auto leaf=[&](uint32_t start,uint32_t count){
        for(uint32_t i=start;i<start+count;++i){
            uint32_t ti=order_[i];const auto&t=scene_.triangles[ti];
            const auto&a=scene_.vertices[t.v0];const auto&b=scene_.vertices[t.v1];const auto&c=scene_.vertices[t.v2];
            Vec3 ab=b.position-a.position,ac=c.position-a.position,h=cross(direction,ac);
            float determinant=dot(ab,h);if(std::fabs(determinant)<1e-10f)continue;
            float inv=1.f/determinant;Vec3 s=origin-a.position;float u=dot(s,h)*inv;if(u<0||u>1)continue;
            Vec3 q=cross(s,ab);float v=dot(direction,q)*inv;if(v<0||u+v>1)continue;
            float distance=dot(ac,q)*inv;if(distance<minT||distance>hit.distance)continue;
            if(distance==hit.distance&&(!Sah||AnyHit||!hit.hit||ti>=best))continue;
            // Bilinear alpha is a convex texel blend; opaque_ marks materials
            // whose sample can never fall below the cutoff (see build()).
            if(!TraceOpaqueSkip||!opaque_[t.material]){
                float w=1-u-v;const auto&m=material(t.material);
                if(materialSample<false>(m,w*a.u+u*b.u+v*c.u,w*a.v+u*b.v+v*c.v,scene_,t,u,v).alpha<m.alphaCutoff)continue;
            }
            hit.hit=true;if constexpr(AnyHit)return true;
            // Shading depends only on the accepted triangle and barycentrics;
            // evaluate it once for the final closest candidate below.
            if constexpr(Sah)if(distance!=hit.distance)boxUpper=traversalUpper(distance);hit.distance=distance;
            best=ti;if constexpr(TraceDeferShading){bestU=u;bestV=v;}else shadeHit<PlaneOnly>(hit,origin,direction,ti,u,v,distance);
        }
        return false;
    };
    // Median partition bounds tree depth below 33 for the allowed index range,
    // the SAH build below 80 (depth cap 48, then median). Stack <= depth+1.
    // A child's slab entry is final when it is pushed; only the closest-hit
    // bound shrinks afterwards, so entry<=distance repeats the original re-test.
    struct Item {uint32_t node;float entry;};
    Item stack[Sah?128:64];unsigned size=0;
    if constexpr(TracePairNodes){
        float entry=checkedEntry;if(entry<0&&!intersectsBox(origin,direction,rootLow_,rootHigh_,minT,Sah?boxUpper:maxT,entry))return hit;
        if(root_&LeafBit){if(leaf((root_&~LeafBit)>>3,root_&7))return hit;}
        else{stack[size++]={root_,entry};const auto traverse=[&](const PairRay<Sah>& ray){
        while(size){
            const Item item=stack[--size];
            if(item.entry>(Sah?boxUpper:hit.distance))continue;
            if(item.node&LeafBit){if(leaf((item.node&~LeafBit)>>3,item.node&7))return true;continue;}
            const Pair& p=pairs_[item.node];float le,re;
            const unsigned mask=ray.test(p.axis,minT,Sah?boxUpper:hit.distance,le,re);
            if(mask==3){if(le<re){stack[size++]={p.child[1],re};stack[size++]={p.child[0],le};}else{stack[size++]={p.child[0],le};stack[size++]={p.child[1],re};}}
            else if(mask==1)stack[size++]={p.child[0],le};else if(mask==2)stack[size++]={p.child[1],re};
        }
            return false;};
            if(preparedRay){if(traverse(*preparedRay))return hit;}
            else{const PairRay<Sah> ray(origin,direction);if(traverse(ray))return hit;}
        }
    }else{
        {float entry;if(!intersectsBox(origin,direction,nodes_[0].low,nodes_[0].high,minT,maxT,entry))return hit;stack[size++]={0,entry};}
        while(size){
            const Item item=stack[--size];
            if constexpr(TraceCarryEntry){if(item.entry>hit.distance)continue;}
            const Node& node=nodes_[item.node];
            if constexpr(!TraceCarryEntry){float entry;if(!intersectsBox(origin,direction,node.low,node.high,minT,hit.distance,entry))continue;}
            if(!node.count){
                float le=0,re=0;const Node& l=nodes_[node.left];const Node& r=nodes_[node.right];
                bool lh=intersectsBox(origin,direction,l.low,l.high,minT,hit.distance,le),rh=intersectsBox(origin,direction,r.low,r.high,minT,hit.distance,re);
                if(lh&&rh){if(le<re){stack[size++]={node.right,re};stack[size++]={node.left,le};}else{stack[size++]={node.left,le};stack[size++]={node.right,re};}}
                else if(lh)stack[size++]={node.left,le};else if(rh)stack[size++]={node.right,re};
                continue;
            }
            if(leaf(node.start,node.count))return hit;
        }
    }
    if constexpr(!AnyHit)if(TraceDeferShading&&best!=UINT32_MAX){if(barycentricOut){barycentricOut[0]=bestU;barycentricOut[1]=bestV;hit.triangle=best;}else shadeHit<PlaneOnly>(hit,origin,direction,best,bestU,bestV,hit.distance);}
    return hit;
}
const WorldMaterial& BVH::material(size_t index)const{return materialBank_?materialBank_->values[materialSources_[index]]:scene_.materials[index];}
void BVH::exportRayTree(std::vector<RayNode>& boxes,std::vector<uint32_t>& triangles)const{
    boxes.clear();
    triangles.clear();
    triangles.reserve(triangleCount());
    const auto visit=[&](auto&& self,const BVH& tree,bool region,uint32_t ref,Vec3 lo,Vec3 hi,uint32_t base)->void{
        const auto index=boxes.size();
        boxes.push_back({lo,0,hi,0,0});
        if(ref&LeafBit){
            const auto first=(ref&~LeafBit)>>3,count=ref&7;
            if(region){
                for(uint32_t i=0;i<count;++i){
                    const auto& piece=tree.pieces_[tree.regionOrder_[first+i]];
                    const BVH& part=*piece.geometry;
                    self(self,part,false,part.root_,part.rootLow_,part.rootHigh_,piece.triangleBase);
                }
            }else{
                boxes[index].first=uint32_t(triangles.size());
                boxes[index].count=count;
                for(uint32_t i=0;i<count;++i)triangles.push_back(base+tree.order_[first+i]);
            }
        }else{
            const Pair& pair=region?tree.regionPairs_[ref]:tree.pairs_[ref];
            for(unsigned s=0;s<2;++s){
                const Vec3 low(pair.axis[0][s],pair.axis[1][s],pair.axis[2][s]);
                const Vec3 high(pair.axis[0][2+s],pair.axis[1][2+s],pair.axis[2][2+s]);
                self(self,tree,region,pair.child[s],low,high,base);
            }
        }
        boxes[index].end=uint32_t(boxes.size());
    };
    if(!regionOrder_.empty())visit(visit,*this,true,regionRoot_,regionLow_,regionHigh_,0);
    if(order_.empty())return;
    if constexpr(TracePairNodes){
        visit(visit,*this,false,root_,rootLow_,rootHigh_,0);
    }else{
        const auto append=[&](auto&& self,uint32_t ref)->void{
            const auto& n=nodes_[ref];
            const auto i=boxes.size();
            boxes.push_back({n.low,0,n.high,uint32_t(triangles.size()),n.count});
            if(n.count)for(uint32_t j=0;j<n.count;++j)triangles.push_back(order_[n.start+j]);
            else{self(self,n.left);self(self,n.right);}
            boxes[i].end=uint32_t(boxes.size());
        };
        append(append,0);
    }
}
uint64_t BVH::buildScratchBytes(size_t triangles){return uint64_t(triangles)*sizeof(Vec3);}
size_t BVH::ownBytes()const{
    size_t bytes=sizeof(*this)+scene_.retainedBytes()+nodes_.capacity()*sizeof(Node)+pairs_.capacity()*sizeof(Pair)+order_.capacity()*sizeof(uint32_t)+opaque_.capacity()+
        materialSources_.capacity()*sizeof(uint32_t)+regionOrder_.capacity()*sizeof(uint32_t)+regionPairs_.capacity()*sizeof(Pair)+pieces_.capacity()*sizeof(PieceReference)+nodes_.overhead()+pairs_.overhead()+order_.overhead()+regionPairs_.overhead();
    for(const auto& p:pieces_)bytes+=p.materialMap.capacity()*sizeof(uint32_t)+p.placement.modelKey.capacity();
    if(retainedCharge_)bytes+=sizeof(SceneMemoryCharge)+32;
    return bytes;
}
void BVH::shareMaterialTexels(){
    if(materialBank_||region_)return;
#if defined(_WIN32) && !defined(_WIN64)
    // The local builder has already interned every image before writing it.
    // Do not fault the whole section back in just to repeat that pass.
    for(const auto& m:scene_.materials)if(m.windowed())return;
#endif
    // ponytail: local material counts are small; compare hashes then exact bytes
    // instead of maintaining another retained texture cache.
    try{
        std::vector<NorthlightMeshPageKey::Key> keys;keys.reserve(scene_.materials.size());
        for(size_t i=0;i<scene_.materials.size();++i){auto& m=scene_.materials[i];const auto& bytes=m.texels();
            keys.push_back(NorthlightMeshPageKey::keyOf(bytes.data(),bytes.size(),nullptr,0));
            if(bytes.empty())continue;
            for(size_t j=0;j<i;++j){auto& previous=scene_.materials[j];
                if(keys[i]!=keys[j]||bytes!=previous.texels())continue;
                if(!previous.texelIdentity()){auto pixels=geometryBlock<uint8_t>(previous.rgba.size());std::memcpy(pixels.get(),previous.rgba.data(),previous.rgba.size());
                    previous.sharedTexels=std::shared_ptr<const uint8_t>(pixels.release(),GeometryBlockDelete<uint8_t>{});previous.sharedTexelBytes=previous.rgba.size();std::vector<uint8_t>().swap(previous.rgba);}
                m.shareTexelsFrom(previous);std::vector<uint8_t>().swap(m.rgba);break;
            }
        }
    }catch(const std::bad_alloc&){/* Optional compaction: every texel remains readable. */}
}
void BVH::accountMemory(NorthlightMemoryFootprint::Counter& memory)const{
    using namespace NorthlightMemoryFootprint;
    if(!memory.visit(this))return;
    memory.add(Metadata,sizeof(*this));scene_.accountMemory(memory);
    nodes_.accountMemory(memory,Acceleration);pairs_.accountMemory(memory,Acceleration);order_.accountMemory(memory,Acceleration);
    memory.vector(Acceleration,regionOrder_);regionPairs_.accountMemory(memory,Acceleration);centers_.accountMemory(memory,Acceleration);
    memory.vector(Metadata,opaque_);memory.vector(Metadata,materialSources_);memory.vector(Metadata,pieces_);
    if(materialBank_&&memory.visit(materialBank_.get())){
        memory.add(Metadata,sizeof(MaterialBank));memory.vector(Metadata,materialBank_->values);
        for(const auto& material:materialBank_->values)material.accountTexels(memory);
    }
    for(const auto& piece:pieces_){memory.vector(Metadata,piece.materialMap);memory.string(piece.placement.modelKey);piece.geometry->accountMemory(memory);}
}
size_t BVH::retainedBytes()const{
    std::unordered_set<const BVH*> geometry;std::unordered_set<const MaterialBank*> materials;
    const auto bankBytes=[](const MaterialBank& bank){size_t bytes=sizeof(bank)+sizeof(SceneMemoryCharge)+64+bank.values.capacity()*sizeof(WorldMaterial);for(const auto& m:bank.values)bytes+=m.texelCapacity();return bytes;};
    try{
        const auto visit=[&](auto&& self,const BVH& b)->size_t{
            if(!geometry.insert(&b).second)return 0;size_t bytes=b.ownBytes();
            if(b.materialBank_&&materials.insert(b.materialBank_.get()).second)bytes+=bankBytes(*b.materialBank_);
            for(const auto& p:b.pieces_)bytes+=self(self,*p.geometry);return bytes;
        };return visit(visit,*this);
    }catch(...){
        // Diagnostic/retirement accounting must never fail or undercount when
        // optional dedup bookkeeping cannot allocate. Overcount shared owners.
        size_t bytes=ownBytes();if(materialBank_)bytes+=bankBytes(*materialBank_);
        for(const auto& p:pieces_)bytes+=p.geometry->retainedBytes();return bytes;
    }
}
uint32_t BVH::makeRegionNode(uint32_t start,uint32_t count,uint32_t depth){
    const float inf=std::numeric_limits<float>::infinity();Node node;node.low={inf,inf,inf};node.high={-inf,-inf,-inf};Vec3 cl=node.low,ch=node.high;
    for(uint32_t i=start;i<start+count;++i){const auto& p=*pieces_[regionOrder_[i]].geometry;node.low=minimum(node.low,p.rootLow_);node.high=maximum(node.high,p.rootHigh_);const Vec3 center=(p.rootLow_+p.rootHigh_)*.5f;cl=minimum(cl,center);ch=maximum(ch,center);}
    const uint32_t index=uint32_t(nodes_.size());nodes_.push_back(node);
    if(count<=1){nodes_[index].start=start;nodes_[index].count=count;return index;}
    const Vec3 extent=ch-cl;unsigned axis=extent.y>extent.x?1:0;if(extent.z>component(extent,axis))axis=2;
    constexpr unsigned B=16;unsigned bestAxis=0,bestSplit=0;float cost=std::numeric_limits<float>::infinity();
    const auto area=[](Vec3 lo,Vec3 hi){const auto e=hi-lo;return e.x*e.y+e.x*e.z+e.y*e.z;};
    const auto bin=[&](uint32_t index,unsigned ax){const auto& p=*pieces_[index].geometry;return std::min(B-1,unsigned((component((p.rootLow_+p.rootHigh_)*.5f,ax)-component(cl,ax))*(float(B)/component(extent,ax))));};
    if(depth<48&&count>2)for(unsigned ax=0;ax<3;++ax){if(component(extent,ax)<=1e-10f)continue;
        struct Bin{Vec3 lo,hi;unsigned count=0;};std::array<Bin,B> bins;for(auto& b:bins){b.lo={inf,inf,inf};b.hi={-inf,-inf,-inf};}
        for(uint32_t i=start;i<start+count;++i){const auto index=regionOrder_[i];const auto& p=*pieces_[index].geometry;auto& b=bins[bin(index,ax)];++b.count;b.lo=minimum(b.lo,p.rootLow_);b.hi=maximum(b.hi,p.rootHigh_);}
        std::array<float,B> right;Vec3 lo={inf,inf,inf},hi={-inf,-inf,-inf};unsigned n=0;for(unsigned i=B;i-->0;){n+=bins[i].count;lo=minimum(lo,bins[i].lo);hi=maximum(hi,bins[i].hi);right[i]=n?area(lo,hi)*n:0;}
        lo={inf,inf,inf};hi={-inf,-inf,-inf};n=0;for(unsigned i=0;i<B-1;++i){n+=bins[i].count;lo=minimum(lo,bins[i].lo);hi=maximum(hi,bins[i].hi);if(!n||n==count)continue;const float candidate=area(lo,hi)*n+right[i+1];if(candidate<cost){cost=candidate;bestAxis=ax;bestSplit=i+1;}}
    }
    uint32_t mid=start;
    if(std::isfinite(cost)){auto split=std::partition(regionOrder_.begin()+start,regionOrder_.begin()+start+count,[&](uint32_t i){return bin(i,bestAxis)<bestSplit;});mid=uint32_t(split-regionOrder_.begin());}
    if(mid==start||mid==start+count){mid=start+count/2;std::nth_element(regionOrder_.begin()+start,regionOrder_.begin()+mid,regionOrder_.begin()+start+count,[&](uint32_t a,uint32_t b){const auto& x=*pieces_[a].geometry;const auto& y=*pieces_[b].geometry;return component((x.rootLow_+x.rootHigh_)*.5f,axis)<component((y.rootLow_+y.rootHigh_)*.5f,axis);});}
    const auto left=makeRegionNode(start,mid-start,depth+1),right=makeRegionNode(mid,start+count-mid,depth+1);nodes_[index].left=left;nodes_[index].right=right;return index;
}
bool BVH::buildRegion(WorldScene&& scene,std::vector<PieceReference>&& pieces,std::string& error,const AllocationAdmission& admit,const std::shared_ptr<SceneMemoryBudget>&){
    if(!validateBVHScene(scene,error))return false;
    const uint64_t metadata=uint64_t(pieces.size())*(2*sizeof(Node)+sizeof(Pair)+sizeof(uint32_t));
    if(admit&&!admit(metadata)){error="Shared region allocation deferred";return false;}
    BVH next;next.scene_=std::move(scene);next.pieces_=std::move(pieces);next.region_=next.sah_=true;
    try{
        if(next.scene_.vertices.chunked()||next.scene_.triangles.chunked()){next.order_.chunks(&admit);next.pairs_.chunks(&admit);next.nodes_.chunks(&admit);next.regionPairs_.chunks(&admit);next.centers_.chunks(&admit);}
        next.regionOrder_.reserve(next.pieces_.size());next.nodes_.reserve(next.pieces_.size()*2);
        for(uint32_t i=0;i<next.pieces_.size();++i){const auto& p=next.pieces_[i];
            if(!p.geometry||!p.geometry->sah_||p.geometry->region_||uint64_t(p.triangleBase)+p.geometry->scene().triangles.size()>next.scene_.triangles.size()){
                error="Invalid shared region piece";return false;
            }
            next.regionTriangles_+=p.geometry->triangleCount();if(p.geometry->triangleCount())next.regionOrder_.push_back(i);
        }
        if(!next.regionOrder_.empty()){
            next.makeRegionNode(0,uint32_t(next.regionOrder_.size()));next.regionLow_=next.nodes_[0].low;next.regionHigh_=next.nodes_[0].high;
            next.regionPairs_.reserve(next.nodes_.size()/2);
            const auto pack=[&](auto&& self,uint32_t index)->uint32_t{const auto& n=next.nodes_[index];if(n.count)return LeafBit|(n.start<<3)|n.count;
                const auto pair=uint32_t(next.regionPairs_.size());next.regionPairs_.push_back(Pair{});const auto l=self(self,n.left),r=self(self,n.right);auto& p=next.regionPairs_[pair];p.child[0]=l;p.child[1]=r;
                const auto& a=next.nodes_[n.left];const auto& b=next.nodes_[n.right];for(unsigned axis=0;axis<3;++axis){p.axis[axis][0]=component(a.low,axis);p.axis[axis][1]=component(b.low,axis);p.axis[axis][2]=component(a.high,axis);p.axis[axis][3]=component(b.high,axis);}return pair;};
            next.regionRoot_=pack(pack,0);next.nodes_.free();
        }
        // The compatibility scene already owns every triangle. Unadmitted
        // ranges use its original global IDs and one mandatory pair tree;
        // neither geometry nor textures are copied into another fallback scene.
        uint64_t fallbackCount=next.scene_.triangles.size();for(const auto& p:next.pieces_)fallbackCount-=p.geometry->scene().triangles.size();uint32_t first=0;if(!next.order_.chunked()&&admit&&!admit(fallbackCount*sizeof(uint32_t))){error="Hybrid index allocation deferred";return false;}next.order_.reserve(fallbackCount);
        const auto append=[&](uint32_t end){for(;first<end;++first){const auto& t=next.scene_.triangles[first];const Vec3 n=cross(next.scene_.vertices[t.v1].position-next.scene_.vertices[t.v0].position,next.scene_.vertices[t.v2].position-next.scene_.vertices[t.v0].position);if(dot(n,n)>1e-16f)next.order_.push_back(first);}};
        for(const auto& p:next.pieces_){if(p.triangleBase<first){error="Unordered shared region pieces";return false;}append(p.triangleBase);first=p.triangleBase+uint32_t(p.geometry->scene().triangles.size());}
        append(uint32_t(next.scene_.triangles.size()));next.regionTriangles_+=next.order_.size();
        if(!next.order_.empty()){
            const uint64_t tree=next.order_.capacity()*sizeof(uint32_t)+uint64_t(double(next.order_.size())*TraceSahPairsPerTriangle)*sizeof(Pair);
            if(!next.order_.chunked()&&admit&&(!admit(tree)||!admit(buildScratchBytes(next.scene_.triangles.size())))){error="Hybrid fallback allocation deferred";return false;}
            next.buildSahTree(admit);next.opaque_.resize(next.scene_.materials.size());for(size_t i=0;i<next.opaque_.size();++i)next.opaque_[i]=alphaNeverCut(next.material(i));
        }else next.order_.free();
        // Region acceleration replaces the mandatory full-scene tree. Its
        // actual storage is admitted and retirement-accounted, not retained in
        // the optional piece cache; a full cache cannot force a region restart.
    }catch(...){error="Cannot allocate shared region TLAS";return false;}
    next.scene_.vertices.detachAdmission();next.scene_.triangles.detachAdmission();next.order_.detachAdmission();next.pairs_.detachAdmission();next.nodes_.detachAdmission();next.regionPairs_.detachAdmission();next.centers_.detachAdmission();*this=std::move(next);return true;
}
template<bool AnyHit,bool PlaneOnly> RayHit BVH::traceRegion(Vec3 origin,Vec3 direction,float minT,float maxT)const{
    RayHit best;best.distance=maxT;direction=normalized(direction);
    if((regionOrder_.empty()&&order_.empty())||!finite(origin)||dot(direction,direction)<.5f||!std::isfinite(minT)||!std::isfinite(maxT)||minT<0||maxT<=minT)return best;
    if(regionOrder_.empty())return traceImpl<AnyHit,true,PlaneOnly>(origin,direction,minT,maxT,true);
    const PairRay<true> ray(origin,direction);
    float bestBarycentric[2]={};const auto finish=[&](){if constexpr(!AnyHit)if(best.hit)shadeHit<PlaneOnly>(best,origin,direction,best.triangle,bestBarycentric[0],bestBarycentric[1],best.distance);return best;};
    if(!order_.empty())best=traceImpl<AnyHit,true,PlaneOnly>(origin,direction,minT,maxT,true,-1,bestBarycentric,&ray);
    if constexpr(AnyHit){if(best.hit)return best;}
    float boxUpper=traversalUpper(best.distance);
    struct Item{uint32_t node;float entry;};Item stack[128];unsigned size=0;float entry;
    if(!intersectsBox(origin,direction,regionLow_,regionHigh_,minT,boxUpper,entry))return finish();stack[size++]={regionRoot_,entry};
    while(size){const auto item=stack[--size];if(item.entry>boxUpper)continue;
        if(item.node&LeafBit){const auto start=(item.node&~LeafBit)>>3,count=item.node&7;
            for(uint32_t i=start;i<start+count;++i){const auto& p=pieces_[regionOrder_[i]];
                // Normalize once; one ulp keeps exact-distance global-ID ties.
                const float bound=best.hit?std::min(maxT,std::nextafter(best.distance,std::numeric_limits<float>::infinity())):maxT;
                float barycentric[2];auto hit=p.geometry->traceImpl<AnyHit,true,PlaneOnly>(origin,direction,minT,bound,true,item.entry,barycentric,&ray);if(!hit.hit)continue;hit.triangle+=p.triangleBase;
                if constexpr(AnyHit)return hit;
                if(!best.hit||hit.distance<best.distance||(hit.distance==best.distance&&hit.triangle<best.triangle)){if(hit.distance!=best.distance)boxUpper=traversalUpper(hit.distance);best=hit;bestBarycentric[0]=barycentric[0];bestBarycentric[1]=barycentric[1];}
            }
        }else{const auto& p=regionPairs_[item.node];float left,right;const auto mask=ray.test(p.axis,minT,boxUpper,left,right);
            if(mask==3){if(left<right){stack[size++]={p.child[1],right};stack[size++]={p.child[0],left};}else{stack[size++]={p.child[0],left};stack[size++]={p.child[1],right};}}
            else if(mask==1)stack[size++]={p.child[0],left};else if(mask==2)stack[size++]={p.child[1],right};
        }
    }return finish();
}
// Both queries share one kernel per tree, so occluded(o,d,t,m)==trace(o,d,m,t).hit.
RayHit BVH::trace(Vec3 origin,Vec3 direction,float minT,float maxT)const {if(region_)return traceRegion<false>(origin,direction,minT,maxT);return sah_?traceImpl<false,true>(origin,direction,minT,maxT):traceImpl<false,false>(origin,direction,minT,maxT);}
RayHit BVH::tracePlane(Vec3 origin,Vec3 direction,float minT,float maxT)const {if(region_)return traceRegion<false,true>(origin,direction,minT,maxT);return sah_?traceImpl<false,true,true>(origin,direction,minT,maxT):traceImpl<false,false,true>(origin,direction,minT,maxT);}
bool BVH::occluded(Vec3 origin,Vec3 direction,float maxT,float minT) const {if(region_)return traceRegion<true>(origin,direction,minT,maxT).hit;return (sah_?traceImpl<true,true>(origin,direction,minT,maxT):traceImpl<true,false>(origin,direction,minT,maxT)).hit;}

namespace {

bool containsBounds(Vec3 lo,Vec3 hi,Vec3 a,Vec3 b){return lo.x<=a.x&&lo.y<=a.y&&lo.z<=a.z&&hi.x>=b.x&&hi.y>=b.y&&hi.z>=b.z;}
bool sameVector(Vec3 a,Vec3 b){return a.x==b.x&&a.y==b.y&&a.z==b.z;}
std::string pieceKey(const std::string& model,const Instance& instance){
    std::string key=model;key.append(reinterpret_cast<const char*>(&instance.category),sizeof(instance.category));key.append(reinterpret_cast<const char*>(&instance.uid),sizeof(instance.uid));key.append(reinterpret_cast<const char*>(instance.matrix),sizeof(instance.matrix));key.append(reinterpret_cast<const char*>(&instance.translation),sizeof(instance.translation));return key;
}
uint64_t sceneBytes(const WorldScene& s){return s.retainedBytes()-sizeof(s); }
}

struct LocalSceneCache::Impl {
    struct Piece {
        WorldScene scene;
        std::shared_ptr<const BVH> geometry;uint64_t sourceIdentity=0,membership[2]={};
        const WorldScene& transport()const{return geometry?geometry->scene():scene;}
        std::vector<uint32_t> materialSources;
        std::vector<TerrainRun> terrainRuns;std::string parentKey;
        Vec3 cropLow,cropHigh,low,high;
        bool complete=false;
    };
    Limits limits;Stats stats;std::string map,directory;bool accelerated=false;
    std::shared_ptr<SceneMemoryBudget> budget;
    std::map<std::string,std::shared_ptr<Piece>> pieces,chunks;
#if defined(_M_X64)||defined(__x86_64__)
    bool simplified=false;
    SimplifiedModels simplifiedModels;
#endif
    // Size of the last assembled flat scene and its region: consecutive regions overlap heavily, so it
    // sizes the next vertex/triangle block once instead of a doubling chain (old+new coexisting).
    bool sized=false;uint64_t sizedVertices=0,sizedTriangles=0;Vec3 sizedLow,sizedHigh;
    explicit Impl(Limits l,std::shared_ptr<SceneMemoryBudget> shared={}):limits(l),budget(shared?std::move(shared):std::make_shared<SceneMemoryBudget>(l.retainedBytes)){}
};
LocalSceneCache::LocalSceneCache():LocalSceneCache(Limits{}){}
LocalSceneCache::LocalSceneCache(Limits limits):impl_(new Impl(limits)){}
LocalSceneCache::~LocalSceneCache()=default;
void LocalSceneCache::reset(){auto limits=impl_->limits;auto budget=impl_->budget;impl_.reset(new Impl(limits,std::move(budget)));}
const LocalSceneCache::Stats& LocalSceneCache::stats()const{return impl_->stats;}
void LocalSceneCache::accountMemory(NorthlightMemoryFootprint::Counter& memory)const{
    using namespace NorthlightMemoryFootprint;
    if(!memory.visit(impl_.get()))return;
    const auto& cache=*impl_;memory.add(Metadata,sizeof(Impl));memory.string(cache.map);memory.string(cache.directory);
    const auto account=[&](const auto& entries){for(const auto& entry:entries){
        memory.allocation(Metadata,&entry,sizeof(entry));memory.string(entry.first);
        if(!memory.visit(entry.second.get()))continue;
        const auto& piece=*entry.second;memory.add(Metadata,sizeof(piece));piece.scene.accountMemory(memory);
        memory.vector(Metadata,piece.materialSources);memory.vector(Metadata,piece.terrainRuns);memory.string(piece.parentKey);
        if(piece.geometry)piece.geometry->accountMemory(memory);
    }};
    account(cache.pieces);account(cache.chunks);
#if defined(_M_X64)||defined(__x86_64__)
    for(const auto& entry:cache.simplifiedModels.models){
        memory.allocation(Metadata,&entry,sizeof(entry));memory.string(entry.first);
        memory.vector(Metadata,entry.second.values);memory.vector(Metadata,entry.second.state);
    }
#endif
}

// A sample only selects candidates. Verify every byte before sharing storage.
// Bound the number of linear comparisons for images with identical samples
// (for example transparent borders) by indexing the overflow on all bytes.
template<class Owner>
class TexelCandidates {
    using Key=NorthlightMeshPageKey::Key;
    using Table=std::unordered_map<Key,std::vector<Owner>,NorthlightMeshPageKey::KeyHash>;
    Table samples,overflow;
    static constexpr size_t Limit=4;
    static Key sample(const TexelView& pixels){
        if(pixels.size()<=256)return full(pixels);
        NorthlightMeshPageKey::Hasher h;
        const size_t last=pixels.size()-8,step=last/31;
        for(unsigned i=0;i<31;++i)h.bytes(pixels.data()+step*i,8);
        h.bytes(pixels.data()+last,8);
        return h.finish(uint32_t(pixels.size()),0);
    }
    static Key full(const TexelView& pixels){
        return NorthlightMeshPageKey::keyOf(pixels.data(),pixels.size(),nullptr,0);
    }
public:
    bool empty()const{return samples.empty();}
    void add(const TexelView& pixels,Owner owner){
        auto& candidates=samples[sample(pixels)];
        if(candidates.size()<Limit)candidates.push_back(owner);
        else overflow[full(pixels)].push_back(owner);
    }
    template<class Read>
    const Owner* find(const TexelView& pixels,Read read)const{
        auto it=samples.find(sample(pixels));
        if(it==samples.end())return nullptr;
        for(const auto& owner:it->second)if(read(owner)==pixels)return &owner;
        if(it->second.size()==Limit&&!overflow.empty()){
            it=overflow.find(full(pixels));
            if(it!=overflow.end())for(const auto& owner:it->second)if(read(owner)==pixels)return &owner;
        }
        return nullptr;
    }
};

// One Windows allocation-granularity unit holds many small immutable images.
// Alias only committed live texels into a region slab. The temporary source
// decoder remains free to release an entire model as soon as it is copied.
class SmallMaterialTexels {
    std::shared_ptr<uint8_t> slab;
    size_t used=MaterialTexelSlab::Capacity;
public:
    bool copy(TexelView pixels,WorldMaterial& material,const AllocationAdmission& admit){
        constexpr size_t capacity=MaterialTexelSlab::Capacity;
        if(pixels.size()>capacity-used){
            if(admit&&!admit(capacity))return false;
            auto next=geometryBlock<uint8_t>(capacity);
            slab=std::shared_ptr<uint8_t>(next.release(),GeometryBlockDelete<uint8_t>{});
            used=0;
        }
        auto* destination=slab.get()+used;
        std::memcpy(destination,pixels.data(),pixels.size());used+=pixels.size();
        material.sharedTexels={slab,destination};material.texelSlab=slab.get();return true;
    }
};

bool LocalSceneCache::build(const std::vector<std::string>& files,const std::string& directory,const std::string& map,Vec3 low,Vec3 high,BVH& output,std::string& error,const AllocationAdmission& admit,bool fast,const SceneSourceProvider& sourceProvider,const SceneSourceRevision& sourceRevision,bool chunked,const BVH* reuseTexels,const SceneInstanceFilter& keep,const SceneBuildCheck& current
#if defined(_M_X64)||defined(__x86_64__)
                            ,StaticSelection* selection,bool simplified
#endif
                            ){
#if defined(_M_X64)||defined(__x86_64__)
    StaticSelection pending;
    if(selection)*selection={};
#endif
    const auto begin=CacheClock::now();error.clear();
    if(files.size()>64||!finite(low)||!finite(high)||low.x>high.x||low.y>high.y||low.z>high.z){error="Invalid incremental FGS3 region or tile count";return false;}
    try{
    const bool accelerate=TraceSah&&fast&&bool(sourceProvider)&&!keep;   // the legacy fallback loads every instance
#if defined(_M_X64)||defined(__x86_64__)
    const bool sameSurfaces=impl_->simplified==simplified;
#else
    constexpr bool sameSurfaces=true;
#endif
    if(!sameSurfaces||impl_->map!=map||impl_->directory!=directory||impl_->accelerated!=accelerate){reset();impl_->map=map;impl_->directory=directory;impl_->accelerated=accelerate;
#if defined(_M_X64)||defined(__x86_64__)
        impl_->simplified=simplified;
#endif
    }
    auto& cache=*impl_;cache.stats=Stats{};auto& stats=cache.stats;
    auto allowed=[&](uint64_t bytes){if(!admit||admit(bytes))return true;error="Geometry allocation deferred";return false;};
    auto pieceBytes=[](const Impl::Piece& p){return uint64_t(sizeof(Impl::Piece)+(p.geometry?0:sceneBytes(p.scene))+p.materialSources.capacity()*4+p.terrainRuns.capacity()*sizeof(TerrainRun)+p.parentKey.capacity());};
    auto cacheBytes=[&](){uint64_t bytes=cache.budget->used.load(std::memory_order_relaxed);if(accelerate)return bytes;for(const auto& entry:cache.pieces)bytes+=pieceBytes(*entry.second)+entry.first.capacity()+96;return bytes;};
    auto trimCache=[&](){if(accelerate)return;for(auto it=cache.pieces.begin();it!=cache.pieces.end()&&stats.retainedBytes>cache.limits.retainedBytes;){stats.retainedBytes-=pieceBytes(*it->second)+it->first.capacity()+96;it=cache.pieces.erase(it);}};

    struct AccelerationUnavailable {};
#if defined(_M_X64)||defined(__x86_64__)
    InstanceGroups retainedGroups;
#endif
    try {
#if defined(_M_X64)||defined(__x86_64__)
        InstanceGroups localGroups;
        auto& groups=selection?retainedGroups:localGroups;
#else
        InstanceGroups groups;
#endif
        if(!selectInstances(files,low,high,15,groups,error,{},nullptr,current))return false;
        if(keep)for(auto group=groups.begin();group!=groups.end();){
            auto& placed=group->second;
            placed.erase(std::remove_if(placed.begin(),placed.end(),[&](const Instance& i){return !keep(i.category,i.low,i.high);}),placed.end());
            group=placed.empty()?groups.erase(group):std::next(group);
        }
#if defined(_M_X64)||defined(__x86_64__)
        if(selection){
            const auto captureStart=CacheClock::now();
            pending.reason=StaticSelection::FastDisabled;
            if(fast)try{
                if(admit&&!admit(groups.size()*sizeof(StaticSelection::Model)))throw std::bad_alloc{};
                pending.models.reserve(groups.size());
                pending.map=map;pending.low=low;pending.high=high;
                pending.reason=StaticSelection::Ready;
            }catch(...){pending.reason=StaticSelection::CaptureFailed;}
            stats.captureMs+=milliseconds(captureStart);
        }
#endif
        std::set<std::string> wanted;for(const auto& group:groups)for(const auto& instance:group.second)wanted.insert(pieceKey(group.first,instance));
        // Keep only useful pieces. Published flat snapshots independently own
        // their geometry; cache eviction cannot invalidate a GI solve.
        for(auto it=cache.pieces.begin();it!=cache.pieces.end();)if(!wanted.count(it->first))it=cache.pieces.erase(it);else++it;
        for(auto it=cache.chunks.begin();it!=cache.chunks.end();)if(!wanted.count(it->second->parentKey))it=cache.chunks.erase(it);else++it;
#if defined(_M_X64)||defined(__x86_64__)
        for(auto it=cache.simplifiedModels.models.begin();it!=cache.simplifiedModels.models.end();)if(!groups.count(it->first))it=cache.simplifiedModels.models.erase(it);else++it;
#endif
        stats.retainedBytes=cacheBytes();trimCache();
        WorldScene next;if(chunked){next.vertices.chunks(&admit);next.triangles.chunks(&admit);}std::vector<BVH::PieceReference> references;if(sourceProvider){if(!allowed(uint64_t(wanted.size())*sizeof(SourcePieceRange)))return false;next.sourcePieces.reserve(wanted.size());}if(accelerate){if(!allowed(uint64_t(wanted.size())*sizeof(BVH::PieceReference)))return false;references.reserve(wanted.size());}
        uint64_t textureBytes=0;
        WorldScene::AppendFootprint footprint;
        constexpr bool packSmallTexels=sizeof(void*)==4;
        SmallMaterialTexels smallTexels;
#if defined(_WIN32) && !defined(_WIN64)
        TexelWindow::Writer window;
        const bool boundedTexels=chunked&&!cache.limits.retainedBytes&&!sourceProvider;
#endif
        // Neighbouring regions retain their own geometry and material metadata,
        // but can share immutable pixels with the still-drawable generation.
        TexelCandidates<const WorldMaterial*> retainedTexels;
        if(reuseTexels){std::unordered_set<const void*> seen;
            for(size_t i=0;i<reuseTexels->scene().materials.size();++i){const auto& m=reuseTexels->material(i);
                if(m.texelIdentity()&&seen.insert(m.texelIdentity()).second){const auto pixels=m.texels();
                    retainedTexels.add(pixels,&m);}
            }
        }
        auto retainedMaterial=[&](const WorldMaterial& m)->const WorldMaterial*{
            if(retainedTexels.empty()||!m.texelBytes())return nullptr;const auto pixels=m.texels();
            auto found=retainedTexels.find(pixels,[](const WorldMaterial* previous){return previous->texels();});
            return found?*found:nullptr;
        };
        // Repeated WMO groups and fixtures retain distinct material/owner metadata,
        // but byte-identical immutable texels consume the region budget once.
        TexelCandidates<uint32_t> texelOwners;
        // Previous build's counts (+1/16) as the one up-front block when the regions overlap (IoU >= 1/2);
        // beyond that, growth is +1/4 rather than +1/2. A denied hint falls back to normal growth, error unset.
        bool hinted=false;
        if(!chunked&&cache.sized){
            if(regionsOverlapHalf(low,high,cache.sizedLow,cache.sizedHigh)){
                const uint64_t v=std::min<uint64_t>(4000000,cache.sizedVertices+cache.sizedVertices/16),t=std::min<uint64_t>(6000000,cache.sizedTriangles+cache.sizedTriangles/16);
                if(v&&t&&(!admit||(admit(v*sizeof(WorldVertex))&&admit(t*sizeof(WorldTriangle))))){next.vertices.reserve(v);next.triangles.reserve(t);hinted=true;++stats.hintedBuilds;}
            }
        }
        auto reserve=[&](auto& values,size_t count){if(values.capacity()>=count)return true;using Buffer=std::decay_t<decltype(values)>;using T=typename Buffer::value_type;if constexpr(std::is_same_v<Buffer,AdaptiveGeometryArray<WorldVertex>>||std::is_same_v<Buffer,AdaptiveGeometryArray<WorldTriangle>>)if(values.chunked())return true;size_t capacity=std::max(count,std::max<size_t>(64,hinted?values.capacity()+values.capacity()/4:values.capacity()+values.capacity()/2));if(!allowed(uint64_t(capacity)*sizeof(T)))return false;values.reserve(capacity);return true;};
        RegionProgress progress{current,error};
        for(const auto& group:groups){
            if(!progress.step())return false;
            WorldScene loaded;std::shared_ptr<const WorldScene> sharedSource;auto stamp=CacheClock::now();std::string path=directory;if(!path.empty()&&path.back()!='/'&&path.back()!='\\')path+='/';path+=group.first+".fgs";
            bool geometryNeeded=false;
            for(const auto& instance:group.second){auto old=cache.pieces.find(pieceKey(group.first,instance));if(old==cache.pieces.end()){geometryNeeded=true;break;}const auto& p=*old->second;if(!((sameVector(p.cropLow,low)&&sameVector(p.cropHigh,high))||(p.complete&&containsBounds(low,high,p.low,p.high)))){geometryNeeded=true;break;}}
            // Reuse a proven source revision and immutable material bank even
            // after the decoded source LRU evicts its raw model geometry.
            std::shared_ptr<const BVH::MaterialBank> warmBank;uint64_t sourceIdentity=0;
            if(!geometryNeeded&&accelerate&&sourceRevision){sourceIdentity=sourceRevision(path);if(sourceIdentity){for(const auto& instance:group.second){const auto& p=*cache.pieces.find(pieceKey(group.first,instance))->second;if(p.sourceIdentity!=sourceIdentity||!p.geometry){warmBank.reset();break;}warmBank=p.geometry->materialBank_;}}}
            if(!warmBank){
                if(sourceProvider){sharedSource=sourceProvider(path,error,admit);if(!sharedSource&&!error.empty())return false;}
                if(!sharedSource&&!readScene(path.c_str(),loaded,error,admit,!geometryNeeded&&!sourceProvider,chunked&&!cache.limits.retainedBytes&&!sourceProvider,SceneTexels::All,packSmallTexels)){error="Incremental FGS3 model "+group.first+": "+error;return false;}
                sourceIdentity=(sharedSource?*sharedSource:loaded).sourceIdentity;++stats.modelReads;
            }
#if defined(_M_X64)||defined(__x86_64__)
            const auto captureStart=CacheClock::now();
            if(pending.reason==StaticSelection::Ready)try{
                if(admit&&!admit(group.second.size()*sizeof(StaticPlacement)))throw std::bad_alloc{};
                auto& model=pending.models.emplace_back();
                model.hash=group.first;model.path=path;model.sourceIdentity=sourceIdentity;
                model.placements.reserve(group.second.size());
                for(const auto& i:group.second){
                    auto& p=model.placements.emplace_back();
                    p.uid=i.uid;p.category=i.category;p.low=i.low;p.high=i.high;p.translation=i.translation;
                    std::copy_n(i.matrix,p.matrix.size(),p.matrix.begin());
                }
            }catch(...){pending={};pending.reason=StaticSelection::CaptureFailed;}
            if(selection)stats.captureMs+=milliseconds(captureStart);
#endif
            // Pressure candidates have no retained piece/source cache. Share
            // decoded texels before copying placement materials, so duplicates
            // never raise the allocator's address-space high-water mark.
            if(chunked&&!cache.limits.retainedBytes&&!sharedSource){
                for(size_t i=0;i<loaded.materials.size();++i){auto& m=loaded.materials[i];if(!m.texelBytes())continue;
                    // Windowed input is interned below, only for the material
                    // slots actually referenced in the cropped region.
#if defined(_WIN32) && !defined(_WIN64)
                    if(boundedTexels&&m.texelBytes()<=TexelWindow::MaxImage)continue;
#endif
                    const WorldMaterial* identical=retainedMaterial(m);
                    if(!identical)for(const auto& previous:next.materials)if(previous.sharedTexels&&m.texels()==previous.texels()){identical=&previous;break;}
                    if(!identical)for(size_t j=0;j<i;++j)if(loaded.materials[j].sharedTexels&&m.texels()==loaded.materials[j].texels()){identical=&loaded.materials[j];break;}
                    if(identical&&!identical->windowed()){m.shareTexelsFrom(*identical);std::vector<uint8_t>().swap(m.rgba);}
                }
            }
            const WorldScene& source=sharedSource?*sharedSource:loaded;const auto& materials=warmBank?warmBank->values:source.materials;
#if defined(_M_X64)||defined(__x86_64__)
            auto* simplifiedModel=simplified&&!warmBank?&cache.simplifiedModels.model(group.first,sourceIdentity,materials.size()):nullptr;
#endif
            stats.loadMs+=milliseconds(stamp);
            // Drop obsolete cache-only generations before reserving their
            // replacements. Published immutable owners keep their own leases.
            if(accelerate)for(const auto& instance:group.second){auto old=cache.pieces.find(pieceKey(group.first,instance));if(old==cache.pieces.end())continue;const auto& p=*old->second;if(p.sourceIdentity!=sourceIdentity||!((sameVector(p.cropLow,low)&&sameVector(p.cropHigh,high))||(p.complete&&containsBounds(low,high,p.low,p.high))))cache.pieces.erase(old);}
            std::shared_ptr<const BVH::MaterialBank> bank=warmBank;
            if(accelerate&&sourceIdentity&&!bank){
                for(auto it=cache.chunks.begin();it!=cache.chunks.end();){const auto& p=*it->second;if(p.parentKey.compare(0,group.first.size(),group.first)==0){if(p.sourceIdentity!=sourceIdentity){it=cache.chunks.erase(it);continue;}if(!bank)bank=p.geometry->materialBank_;}++it;}
                for(const auto& instance:group.second){auto old=cache.pieces.find(pieceKey(group.first,instance));if(old!=cache.pieces.end()&&old->second->sourceIdentity==sourceIdentity&&old->second->geometry){bank=old->second->geometry->materialBank_;break;}}
                if(!bank){
                    uint64_t required=uint64_t(materials.size())*sizeof(WorldMaterial);
#if defined(_M_X64)||defined(__x86_64__)
                    if(!simplified)
#endif
                    for(const auto& material:materials)required+=material.texels().size();
                    // A bank is shared by this model's placements. In dense regions
                    // reserve space for groups covering more triangles per byte.
                    const uint64_t perPlacement=cache.budget->limit/wanted.size();
                    const uint64_t triangleBytes=uint64_t(source.triangles.size())*sizeof(WorldTriangle);
                    const uint64_t allowance=std::max(perPlacement,triangleBytes)*group.second.size();
                    if(required<=allowance&&required<=cache.budget->limit-cache.budget->used.load(std::memory_order_relaxed)&&allowed(required)){
                    auto nextBank=std::make_shared<BVH::MaterialBank>();
#if defined(_M_X64)||defined(__x86_64__)
                    if(simplifiedModel){nextBank->values.reserve(materials.size());for(uint32_t i=0;i<materials.size();++i)nextBank->values.push_back(SimplifiedModels::material(*simplifiedModel,i,materials[i]));}
                    else
#endif
                    nextBank->values=materials;
                    uint64_t bytes=sizeof(BVH::MaterialBank)+sizeof(SceneMemoryCharge)+64+nextBank->values.capacity()*sizeof(WorldMaterial);
                    for(auto& material:nextBank->values){material.albedo=reflectance(material.albedo);bytes+=material.texelCapacity();}
                    nextBank->charge=SceneMemoryCharge::acquire(cache.budget,bytes);if(nextBank->charge)bank=std::move(nextBank);
                    }else error.clear();
                }
            }
            std::vector<uint32_t> materialRemap[3];for(auto& remap:materialRemap)remap.assign(materials.size(),UINT32_MAX);
            std::vector<uint32_t> texelRemap(materials.size(),UINT32_MAX);
            uint64_t decodedBytes=sceneBytes(source),largestPiece=0;for(const auto& material:materials)decodedBytes+=sizeof(WorldMaterial)+material.texelCapacity();
            for(const auto& instance:group.second){
                if(!progress.step())return false;
                auto key=pieceKey(group.first,instance);auto old=cache.pieces.find(key);std::shared_ptr<Impl::Piece> piece;
                if(old!=cache.pieces.end()){
                    const auto& p=*old->second;
                    if((!sourceProvider||p.sourceIdentity==sourceIdentity)&&((sameVector(p.cropLow,low)&&sameVector(p.cropHigh,high))||(p.complete&&containsBounds(low,high,p.low,p.high)))){piece=old->second;++stats.pieceReuses;stats.reusedTriangles+=piece->transport().triangles.size();if(accelerate){++stats.blasReuses;stats.blasTrianglesReused+=piece->geometry->triangleCount();}}
                }
                if(!piece){
                    stamp=CacheClock::now();piece=std::make_shared<Impl::Piece>();piece->cropLow=low;piece->cropHigh=high;piece->sourceIdentity=sourceIdentity;
                    WorldScene cropped;if(chunked&&source.vertices.size()*sizeof(WorldVertex)>4u*1024u*1024u)cropped.vertices.chunks(&admit);if(chunked&&source.triangles.size()*sizeof(WorldTriangle)>4u*1024u*1024u)cropped.triangles.chunks(&admit);std::vector<uint32_t> remap(source.materials.size(),UINT32_MAX);uint64_t bytes=0;
                    if(!appendInstance(source,instance,low,high,cropped,remap,bytes,error,admit,{},0,0,false,piece->membership,accelerate&&instance.terrain?&piece->terrainRuns:nullptr,true,&group.first))return false;
                    piece->complete=!source.triangles.empty()&&cropped.triangles.size()==source.triangles.size();
                    piece->materialSources.resize(cropped.materials.size());for(uint32_t i=0;i<remap.size();++i)if(remap[i]!=UINT32_MAX)piece->materialSources[remap[i]]=i;
                    const float inf=std::numeric_limits<float>::infinity();piece->low={inf,inf,inf};piece->high={-inf,-inf,-inf};
                    for(const auto& vertex:cropped.vertices){piece->low=minimum(piece->low,vertex.position);piece->high=maximum(piece->high,vertex.position);}
                    if(accelerate&&bank&&!instance.terrain){
                        const uint64_t triangles=cropped.triangles.size();
                        const uint64_t tree=triangles*sizeof(uint32_t)+uint64_t(double(triangles)*TraceSahPairsPerTriangle)*sizeof(BVH::Pair);
                        const uint64_t estimate=cropped.retainedBytes()+sizeof(BVH)+tree+sizeof(Impl::Piece)+piece->materialSources.capacity()*4+key.capacity()+192;
                        if(estimate<=cache.budget->limit-cache.budget->used.load(std::memory_order_relaxed)&&allowed(tree)&&allowed(BVH::buildScratchBytes(triangles))){
                            auto geometry=std::make_shared<BVH>();if(!geometry->buildImpl(std::move(cropped),error,true,bank,piece->materialSources,admit))return false;
                            const auto charge=geometry->ownBytes()+sizeof(SceneMemoryCharge)+32+sizeof(Impl::Piece)+piece->materialSources.capacity()*4+key.capacity()+96;
                            geometry->retainedCharge_=SceneMemoryCharge::acquire(cache.budget,charge);
                            if(geometry->retainedCharge_){piece->geometry=std::move(geometry);piece->sourceIdentity=sourceIdentity;++stats.blasBuilds;stats.blasTrianglesBuilt+=piece->geometry->triangleCount();}
                            else cropped=std::move(geometry->scene_);
                        }else error.clear();
                    }
                    if(!piece->geometry){cropped.vertices.detachAdmission();cropped.triangles.detachAdmission();piece->scene=std::move(cropped);}
                    ++stats.pieceBuilds;stats.builtTriangles+=piece->transport().triangles.size();stats.pieceMs+=milliseconds(stamp);
                    // Cropped boundary pieces change on the next movement; keep
                    // the complete interior pieces that can actually be reused.
                    if((piece->complete||accelerate)&&(!accelerate||piece->geometry)&&pieceBytes(*piece)<=cache.limits.retainedBytes){if(old!=cache.pieces.end())stats.retainedBytes-=pieceBytes(*old->second)+old->first.capacity()+96;cache.pieces[key]=piece;const auto& inserted=*cache.pieces.find(key);stats.retainedBytes+=pieceBytes(*piece)+inserted.first.capacity()+96;trimCache();}
                }
                stamp=CacheClock::now();const auto& p=*piece;const auto& scene=p.transport();
                auto& remap=materialRemap[instance.terrain?1:instance.wmo?2:0];uint32_t vertexBase=uint32_t(next.vertices.size()),triangleBase=uint32_t(next.triangles.size());
                for(size_t i=0;i<materials.size();++i)if(materials[i].lampLocalId)remap[i]=UINT32_MAX;
                if(uint64_t(vertexBase)+scene.vertices.size()>4000000||uint64_t(triangleBase)+scene.triangles.size()>6000000){error=RegionGeometryLimit;return false;}
                if(!reserve(next.vertices,vertexBase+scene.vertices.size())||!reserve(next.triangles,triangleBase+scene.triangles.size()))return false;
                next.vertices.insert(next.vertices.end(),scene.vertices.begin(),scene.vertices.end());
                for(const auto& triangle:scene.triangles){auto t=triangle;uint32_t original=p.materialSources[t.material];
                    if(remap[original]==UINT32_MAX){
#if defined(_M_X64)||defined(__x86_64__)
                        const auto& m=simplifiedModel?SimplifiedModels::material(*simplifiedModel,original,materials[original]):materials[original];
#else
                        const auto& m=materials[original];
#endif
                        const auto pixels=m.texels();
                        uint32_t identical=texelRemap[original];
                        if(identical==UINT32_MAX&&!pixels.empty()){
                            auto owner=texelOwners.find(pixels,[&](uint32_t index){return next.materials[index].texels();});
                            if(owner)identical=*owner;
                            else texelOwners.add(pixels,uint32_t(next.materials.size()));
                        }
                        const uint64_t bytes=identical==UINT32_MAX?pixels.size():0;
                        if(next.materials.size()>=65536||textureBytes+bytes>256ull*1024*1024){error="FGS3 local region material limit exceeded: materials="+std::to_string(next.materials.size())+" uniqueTexelBytes="+std::to_string(textureBytes)+" nextBytes="+std::to_string(bytes);return false;}
                        const auto* retained=identical==UINT32_MAX?retainedMaterial(m):nullptr;
                        if(!reserve(next.materials,next.materials.size()+1)||!allowed(retained||m.windowed()?0:bytes))return false;
                        WorldMaterial dest;
                        dest.albedo=m.albedo;dest.roomDiffuse=m.roomDiffuse;dest.width=m.width;dest.height=m.height;dest.alphaCutoff=m.alphaCutoff;
                        dest.addressU=m.addressU;dest.addressV=m.addressV;dest.pointOnly=m.pointOnly;dest.lampLocalId=m.lampLocalId;
                        if(identical!=UINT32_MAX)dest.shareTexelsFrom(next.materials[identical]);
                        else if(!pixels.empty()){
                            if(retained)dest.shareTexelsFrom(*retained);
#if defined(_WIN32) && !defined(_WIN64)
                            else if(m.window)dest.shareTexelsFrom(m);
                            else if(boundedTexels&&pixels.size()<=TexelWindow::MaxImage)
                                dest.window=window.put(pixels.data(),unsigned(pixels.size()));
#endif
                            else if(m.sharedTexels)dest.shareTexelsFrom(m);
                            else if(packSmallTexels&&pixels.size()<=MaterialTexelSlab::MaxSlice){
                                if(!smallTexels.copy(pixels,dest,admit)){error="Geometry allocation deferred";return false;}
                            }else{auto storage=geometryBlock<uint8_t>(pixels.size());std::memcpy(storage.get(),pixels.data(),pixels.size());dest.sharedTexels=std::shared_ptr<const uint8_t>(storage.release(),GeometryBlockDelete<uint8_t>{});}
                            dest.sharedTexelBytes=pixels.size();
                        }
                        dest.terrain=instance.terrain;dest.wmo=instance.wmo;
                        dest.lampSourceId=m.lampLocalId?lampIdentity(group.first,instance.uid,instance.category,m.lampLocalId):scene.materials[t.material].lampSourceId;
                        remap[original]=uint32_t(next.materials.size());texelRemap[original]=identical==UINT32_MAX?remap[original]:identical;
                        next.materials.push_back(std::move(dest));textureBytes+=bytes;
                    }
                    t.v0+=vertexBase;t.v1+=vertexBase;t.v2+=vertexBase;t.material=remap[original];next.triangles.push_back(t);
                }
                if(p.sourceIdentity&&!scene.triangles.empty()){
                    SourcePieceRange range;range.sourceIdentity=p.sourceIdentity;range.membership[0]=p.membership[0];range.membership[1]=p.membership[1];range.vertexBase=vertexBase;range.vertexCount=uint32_t(scene.vertices.size());range.triangleBase=triangleBase;range.triangleCount=uint32_t(scene.triangles.size());range.complete=p.complete;
                    if(!allowed(uint64_t(remap.size())*sizeof(uint32_t)))return false;range.materialMap=remap;
                    auto& owner=range.placement;owner.uid=instance.uid;owner.category=instance.category;owner.modelKey=group.first;std::copy(instance.matrix,instance.matrix+9,owner.matrix);owner.translation=instance.translation;owner.low=instance.low;owner.high=instance.high;next.sourcePieces.push_back(std::move(range));
                }
                if(accelerate&&p.geometry&&!scene.triangles.empty()){
                    BVH::PieceReference reference;reference.geometry=p.geometry;reference.vertexBase=vertexBase;reference.triangleBase=triangleBase;reference.complete=p.complete;reference.materialMap.reserve(p.materialSources.size());for(auto original:p.materialSources)reference.materialMap.push_back(remap[original]);
                    auto& owner=reference.placement;owner.uid=instance.uid;owner.category=instance.category;owner.modelKey=group.first;std::copy(instance.matrix,instance.matrix+9,owner.matrix);owner.translation=instance.translation;owner.low=instance.low;owner.high=instance.high;references.push_back(std::move(reference));
                }
                if(accelerate&&instance.terrain&&bank&&!p.terrainRuns.empty())try{
                    const auto chunkKey=[&](const TerrainRun& run){std::string id=key;id.append(reinterpret_cast<const char*>(&sourceIdentity),sizeof(sourceIdentity));id.append(reinterpret_cast<const char*>(&run.x),sizeof(run.x));id.append(reinterpret_cast<const char*>(&run.y),sizeof(run.y));id.append(reinterpret_cast<const char*>(run.membership),sizeof(run.membership));return id;};
                    std::set<std::string> current;for(const auto& run:p.terrainRuns)if(run.complete)current.insert(chunkKey(run));
                    for(auto it=cache.chunks.begin();it!=cache.chunks.end();)if(it->second->parentKey==key&&!current.count(it->first))it=cache.chunks.erase(it);else++it;
                    size_t maxVertices=0;for(const auto& run:p.terrainRuns)if(run.complete)maxVertices=std::max(maxVertices,std::min<size_t>(scene.vertices.size(),size_t(run.count)*3));
                    if(!allowed(uint64_t(scene.vertices.size()+maxVertices)*sizeof(uint32_t)))throw std::bad_alloc();std::vector<uint32_t> vertexRemap(scene.vertices.size(),UINT32_MAX),touched;touched.reserve(maxVertices);
                    for(const auto& run:p.terrainRuns){if(!run.complete)continue;try{const auto id=chunkKey(run);std::shared_ptr<Impl::Piece> chunk;
                        auto found=cache.chunks.find(id);if(found!=cache.chunks.end()){chunk=found->second;++stats.chunkReuses;stats.chunkTrianglesReused+=chunk->geometry->triangleCount();}
                        if(!chunk){
                            const uint64_t temporary=uint64_t(run.count)*(3*sizeof(WorldVertex)+sizeof(WorldTriangle))+uint64_t(scene.materials.size())*sizeof(uint32_t)+uint64_t(std::min<size_t>(scene.materials.size(),run.count))*(sizeof(WorldMaterial)+sizeof(uint32_t));if(!allowed(temporary)){error.clear();continue;}
                            auto candidate=std::make_shared<Impl::Piece>();candidate->parentKey=key;candidate->sourceIdentity=sourceIdentity;candidate->complete=true;WorldScene transport;if(chunked&&uint64_t(run.count)*3*sizeof(WorldVertex)>4u*1024u*1024u)transport.vertices.chunks(&admit);if(chunked&&uint64_t(run.count)*sizeof(WorldTriangle)>4u*1024u*1024u)transport.triangles.chunks(&admit);transport.vertices.reserve(std::min<size_t>(scene.vertices.size(),size_t(run.count)*3));transport.triangles.reserve(run.count);std::vector<uint32_t> materialRemap(scene.materials.size(),UINT32_MAX);
                            for(uint32_t i=run.first;i<run.first+run.count;++i){auto t=scene.triangles[i];uint32_t* ids[]={&t.v0,&t.v1,&t.v2};for(auto index:ids){const auto original=*index;if(vertexRemap[original]==UINT32_MAX){vertexRemap[original]=uint32_t(transport.vertices.size());transport.vertices.push_back(scene.vertices[original]);touched.push_back(original);}*index=vertexRemap[original];}
                                if(materialRemap[t.material]==UINT32_MAX){materialRemap[t.material]=uint32_t(transport.materials.size());candidate->materialSources.push_back(p.materialSources[t.material]);transport.materials.push_back(scene.materials[t.material]);}t.material=materialRemap[t.material];transport.triangles.push_back(t);
                            }
                            for(auto index:touched)vertexRemap[index]=UINT32_MAX;touched.clear();
                            const auto tree=uint64_t(run.count)*sizeof(uint32_t)+uint64_t(double(run.count)*TraceSahPairsPerTriangle)*sizeof(BVH::Pair);
                            const auto estimate=transport.retainedBytes()+sizeof(BVH)+tree+pieceBytes(*candidate)+id.capacity()+192;
                            if(estimate>cache.budget->limit-cache.budget->used.load(std::memory_order_relaxed)||!allowed(tree)||!allowed(BVH::buildScratchBytes(run.count))){error.clear();continue;}
                            auto geometry=std::make_shared<BVH>();if(!geometry->buildImpl(std::move(transport),error,true,bank,candidate->materialSources,admit)){error.clear();continue;}
                            const auto charge=geometry->ownBytes()+sizeof(SceneMemoryCharge)+32+pieceBytes(*candidate)+id.capacity()+96;
                            geometry->retainedCharge_=SceneMemoryCharge::acquire(cache.budget,charge);if(!geometry->retainedCharge_)continue;candidate->geometry=std::move(geometry);chunk=std::move(candidate);cache.chunks[id]=chunk;++stats.chunkBuilds;stats.chunkTrianglesBuilt+=chunk->geometry->triangleCount();
                        }
                        const uint64_t referenceBytes=uint64_t(chunk->materialSources.size())*sizeof(uint32_t);
                        if(!allowed(referenceBytes)||!reserve(references,references.size()+1)){error.clear();continue;}
                        BVH::PieceReference reference;reference.geometry=chunk->geometry;reference.triangleBase=triangleBase+run.first;reference.vertexBase=vertexBase;reference.materialMap.reserve(chunk->materialSources.size());for(auto original:chunk->materialSources)reference.materialMap.push_back(remap[original]);
                        auto& owner=reference.placement;owner.uid=instance.uid;owner.category=instance.category;owner.modelKey=group.first;std::copy(instance.matrix,instance.matrix+9,owner.matrix);owner.translation=instance.translation;owner.low=instance.low;owner.high=instance.high;references.push_back(std::move(reference));
                    }catch(const std::bad_alloc&){for(auto index:touched)vertexRemap[index]=UINT32_MAX;touched.clear();error.clear();}}
                }catch(const std::bad_alloc&){error.clear();}
                if(p.complete&&!instance.terrain){WorldPlacementCoverage owner;owner.uid=instance.uid;owner.category=instance.category;owner.modelKey=group.first;std::copy(instance.matrix,instance.matrix+9,owner.matrix);owner.translation=instance.translation;owner.low=instance.low;owner.high=instance.high;next.completePlacements.push_back(std::move(owner));}
                stats.assembleMs+=milliseconds(stamp);
                largestPiece=std::max(largestPiece,pieceBytes(p));
            }
            // Working-set estimate excludes old published generations and
            // allocator/transient vector-growth overhead. Admission observes
            // actual process memory independently before every large reserve.
            const uint64_t assembled=next.measureAppendOnly(footprint)-sizeof(next);
            stats.peakBytes=std::max(stats.peakBytes,stats.retainedBytes+assembled+decodedBytes+largestPiece);
        }
        cache.sized=true;cache.sizedVertices=next.vertices.size();cache.sizedTriangles=next.triangles.size();cache.sizedLow=low;cache.sizedHigh=high;
        // Cold city builds can leave ~38 MiB of vector growth slack in the
        // published GI scene. Compact only large waste, before tree/terrain
        // allocations overlap it. A denied optional copy keeps the old data.
        auto compact=[&](auto& values){
            using Buffer=std::decay_t<decltype(values)>;using T=typename Buffer::value_type;
            const uint64_t bytes=values.size()*sizeof(T),slack=(values.capacity()-values.size())*sizeof(T);
            if(values.chunked()||slack<4u*1024u*1024u||values.capacity()<=values.size()+values.size()/4||(admit&&!admit(bytes)))return;
            try{Buffer exact(values.begin(),values.end());values.swap(exact);}
            catch(const std::bad_alloc&){/* optional compaction: keep the complete scene */}
        };
        compact(next.vertices);compact(next.triangles);
        stats.flatBytes=sceneBytes(next);auto stamp=CacheClock::now();
        // Preflight the tree allocations: triangle order, nodes (the median
        // Node reserve can grow once) and SAH build-time centroids.
        if(!checkRegion(current,error))return false;
        const bool sah=TraceSah&&fast;
        const uint64_t triangles=next.triangles.size(),nodeBytes=!TracePairNodes?2*(triangles/2+1)*sizeof(BVH::Node):
            sah?uint64_t(double(triangles)*TraceSahPairsPerTriangle)*sizeof(BVH::Pair):(triangles/2+1)*sizeof(BVH::Pair);
        stats.bvhBytes=triangles*sizeof(uint32_t)+nodeBytes;
        if(!chunked&&!accelerate&&(!allowed(triangles*sizeof(uint32_t))||!allowed(nodeBytes)||(sah&&!allowed(triangles*sizeof(Vec3)))))return false;
        if(accelerate){stats.tlasPieces=references.size();
            if(!output.buildRegion(std::move(next),std::move(references),error,admit,cache.budget)){if(chunked)return false;throw AccelerationUnavailable{};}
            stats.fallbackTriangles=output.fallbackTriangleCount();stats.mandatoryTreeBytes=output.ownBytes()-sizeof(BVH)-output.scene().retainedBytes();stats.tlasBytes=stats.mandatoryTreeBytes-output.order_.capacity()*sizeof(uint32_t)-output.pairs_.capacity()*sizeof(BVH::Pair)-output.opaque_.capacity();stats.compatibilityBytes=output.scene().retainedBytes();stats.sharedLiveBytes=cache.budget->used.load(std::memory_order_relaxed);
        }else if(!output.build(std::move(next),error,fast,admit))return false;
        stats.retainedBytes=cache.budget->used.load(std::memory_order_relaxed);if(!accelerate)stats.retainedBytes=cacheBytes();
        stats.bvhMs=milliseconds(stamp);stats.peakBytes=std::max(stats.peakBytes,stats.retainedBytes+stats.flatBytes+stats.bvhBytes);stats.totalMs=milliseconds(begin);
    }catch(const AccelerationUnavailable&){
        cache.pieces.clear();cache.chunks.clear();stats.retainedBytes=cache.budget->used.load(std::memory_order_relaxed);stats.sharedLiveBytes=stats.retainedBytes;++stats.legacyFallbacks;
        WorldScene legacy;error.clear();
#if defined(_M_X64)||defined(__x86_64__)
        if(!loadInstances(files,directory,low,high,legacy,error,15,admit,{},{},nullptr,sourceProvider,false,false,false,nullptr,current,nullptr,
                          selection?&retainedGroups:nullptr,&pending,simplified?&cache.simplifiedModels:nullptr))return false;
#else
        if(!loadInstancedScenes(files,directory,low,high,legacy,error,15,admit,{},{},nullptr,sourceProvider,false,false,false,current))return false;
#endif
        const uint64_t triangles=legacy.triangles.size();const uint64_t tree=triangles*sizeof(uint32_t)+(fast?uint64_t(double(triangles)*TraceSahPairsPerTriangle)*sizeof(BVH::Pair):2*(triangles/2+1)*sizeof(BVH::Node));
        if(!allowed(tree)||(fast&&!allowed(BVH::buildScratchBytes(triangles))))return false;
        if(!output.build(std::move(legacy),error,fast))return false;stats.retainedBytes=stats.sharedLiveBytes=cache.budget->used.load(std::memory_order_relaxed);stats.compatibilityBytes=output.scene().retainedBytes();stats.totalMs=milliseconds(begin);
    }catch(...){error="Cannot allocate incremental local world region";return false;}
#if defined(_M_X64)||defined(__x86_64__)
    for(auto& model:cache.simplifiedModels.models)stats.convertMs+=std::exchange(model.second.convertMs,0.);
    if(selection)*selection=std::move(pending);
#endif
    return true;
    }catch(...){error="Cannot allocate incremental local world metadata";return false;}
}

namespace {
struct RNG {
    uint32_t state;
    explicit RNG(uint32_t seed):state(seed?seed:0x9e3779b9u){}
    uint32_t next(){state^=state<<13;state^=state>>17;state^=state<<5;return state;}
    float uniform(){return float(next()>>8)*(1.f/16777216.f);}
};
Vec3 cosineDirection(Vec3 n,RNG& rng){
    float u=rng.uniform(),phi=2*PI*rng.uniform(),r=std::sqrt(u);
    Vec3 helper=std::fabs(n.z)<.999f?Vec3(0,0,1):Vec3(0,1,0);
    Vec3 tangent=normalized(cross(helper,n)),bitangent=cross(n,tangent);
    float sine,cosine;sincosAngle(phi,sine,cosine);
    return normalized(tangent*(r*cosine)+bitangent*(r*sine)+n*std::sqrt(std::max(0.f,1-u)));
}
struct SkyEscape { int sector=-1; Vec3 weight; };
// Record: static-only transport (movingGeometry null) that logs every moving
// query a moving solve would issue along this unchanged path, in order.
struct CloudTransmission {float sun,moon;};
CloudTransmission cloudTransmission(const Lighting& light,Vec3 position){
    const float point[]={position.x,position.y,position.z};
    return {light.moonClouds.transmission(point,0),
            light.additionalDirections.empty()?1.f:light.moonClouds.transmission(point,1)};
}

template<bool Record=false,bool Response=false>
Vec3 transport(const BVH& bvh,Vec3 origin,Vec3 direction,const Lighting& l,const BVH* movingGeometry,RNG& rng,float& firstDistance,bool& firstBackFace,
               CloudTransmission clouds,std::vector<StaticPathRecord::Query>* record=nullptr,Vec3* response=nullptr,SkyEscape* escape=nullptr,const RayHit* firstHit=nullptr){
    Vec3 throughput(1,1,1),radiance;const Vec3 sun=l.sunDirection,up=l.worldUp;
    firstDistance=l.maxDistance;firstBackFace=false;
    for(unsigned bounce=0;bounce<=l.maxBounces;++bounce){
        RayHit h=bounce==0&&firstHit?*firstHit:bvh.trace(origin,direction,.0005f,l.maxDistance);
        if constexpr(Record)record->push_back({origin,direction,h.hit?h.distance:l.maxDistance});
        if(movingGeometry){auto actor=movingGeometry->trace(origin,direction,.0005f,h.hit?h.distance:l.maxDistance);if(actor.hit)h=actor;}
        if(bounce==0){firstDistance=h.hit?h.distance:l.maxDistance;firstBackFace=h.hit&&h.backFace;}
        if(!h.hit){
            if(dot(direction,up)>0){radiance=radiance+throughput*l.skyRadiance;if constexpr(Response)response[1]=response[1]+throughput;}
            if(l.aurora||escape){
                const int sector=NorthlightAuroraSource::sector(direction.x,direction.y,direction.z);
                if(sector>=0){
                    Vec3 emitted;
                    if(l.aurora){const auto& rgb=l.aurora->radiance[unsigned(sector)];emitted=throughput*Vec3(rgb[0],rgb[1],rgb[2]);radiance=radiance+emitted;}
                    if constexpr(Response){
                        if(escape){escape->sector=sector;escape->weight=throughput;}
                        else response[3]=response[3]+emitted;
                    }
                }
            }
            break;
        }
        const Vec3 room=throughput*h.albedo*h.roomDiffuse;
        radiance=radiance+room;
        if constexpr(Response)response[3]=response[3]+room;
        if(bounce==l.maxBounces)break;
        Vec3 offset=h.position+h.geometricNormal*l.rayBias;
        auto illuminate=[&](Vec3 direction,Vec3 irradiance,float distance,unsigned source,float scale=1.f){
            float cosine=std::max(0.f,dot(h.normal,direction));
            if(cosine<=0||dot(h.geometricNormal,direction)<=0||dot(irradiance,irradiance)<1e-16f)return;
            if(bvh.occluded(offset,direction,distance,.0005f))return;
            if constexpr(Record)record->push_back({offset,direction,distance});
            if(movingGeometry&&movingGeometry->occluded(offset,direction,distance,.0005f))return;
            radiance=radiance+throughput*h.albedo*(irradiance*scale)*(cosine/PI);
            if constexpr(Response){
                const Vec3 contribution=throughput*h.albedo*(cosine/PI);
                response[source]=response[source]+(source==3?throughput*h.albedo*irradiance*(cosine/PI):contribution);
            }
        };
        illuminate(sun,l.sunIrradiance,l.maxDistance,0,clouds.sun);
        for(size_t i=0;i<l.additionalDirections.size();++i){
            const auto& light=l.additionalDirections[i];
            illuminate(light.direction,light.irradiance,l.maxDistance,2,i==0?clouds.moon:1.f);
        }
        for(const auto& light:l.points){
            Vec3 delta=light.position-offset;float squared=dot(delta,delta);
            if(squared<1e-8f||squared>=light.attenuationEnd*light.attenuationEnd)continue;
            float distance=std::sqrt(squared);
            float attenuation=clamp01((light.attenuationEnd-distance)/std::max(light.attenuationEnd-light.attenuationStart,.0001f));
            illuminate(delta/distance,light.irradiance*attenuation,std::max(.0006f,distance-l.rayBias),3);
        }
        throughput=throughput*h.albedo;
        if(std::max(throughput.x,std::max(throughput.y,throughput.z))<1e-6f)break;
        direction=cosineDirection(h.normal,rng);
        // Reject transport through the geometric back face due to an extreme
        // interpolated shading normal. This loses energy rather than leaking.
        if(dot(direction,h.geometricNormal)<=0)break;
        origin=offset;
    }
    return nonnegative(radiance);
}
}

PreparedLighting prepareLighting(const Lighting& input){
    PreparedLighting prepared;
    if(input.aurora&&!NorthlightAuroraSource::valid(*input.aurora))return prepared;
    if(!finite(input.sunDirection)||!finite(input.sunIrradiance)||!finite(input.skyRadiance)||
       !finite(input.worldUp)||!std::isfinite(input.maxDistance)||!std::isfinite(input.rayBias)||input.maxDistance<=0||
       input.rayBias<=0||input.maxDistance>1000000.f||dot(input.worldUp,input.worldUp)<.1f)return prepared;
    for(const auto& p:input.points)if(!finite(p.position)||!finite(p.irradiance)||!std::isfinite(p.attenuationStart)||!std::isfinite(p.attenuationEnd)||p.attenuationStart<0||p.attenuationEnd<=p.attenuationStart)return prepared;
    for(const auto& d:input.additionalDirections)if(!finite(d.direction)||!finite(d.irradiance)||dot(d.direction,d.direction)<.1f)return prepared;
    for(float value:input.moonClouds.layer)if(!std::isfinite(value))return prepared;
    for(float value:input.moonClouds.moon)if(!std::isfinite(value))return prepared;
    for(float value:input.moonClouds.sun)if(!std::isfinite(value))return prepared;
    auto& l=prepared.lighting_;l=input;l.movingGeometry=nullptr;
    l.sunIrradiance=nonnegative(l.sunIrradiance);l.skyRadiance=nonnegative(l.skyRadiance);
    l.sunDirection=normalized(l.sunDirection);l.worldUp=normalized(l.worldUp);
    l.maxBounces=std::min(l.maxBounces,16u);
    for(auto& d:l.additionalDirections){d.direction=normalized(d.direction);d.irradiance=nonnegative(d.irradiance);}
    for(auto& p:l.points)p.irradiance=nonnegative(p.irradiance);
    prepared.valid_=true;return prepared;
}
Probe solveProbe(const BVH& bvh,Vec3 position,const Lighting& input,unsigned rays,uint32_t seed){
    // Preserve early rejection without allocating/copying lighting vectors.
    if(!finite(position)||rays<6||rays>1048576){Probe out;out.position=position;return out;}
    return solveProbePrepared(bvh,position,prepareLighting(input),rays,seed,input.movingGeometry);
}
namespace {
// Quality presets use at most 64 rays. Reuse their latitude and azimuth lattice
// on each solver thread; a probe only rotates it by its seeded global azimuth.
struct ProbeSphere {
    unsigned count=0;std::array<Vec3,64> directions;
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
    NorthlightJobs::FloatMode mode;
#endif
    void prepare(unsigned rays){
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
        // A reused helper may have populated the direction table under
        // another submitter's rounding or denormal mode.
        const auto current=NorthlightJobs::FloatMode::current();
        if(count==rays&&mode==current)return;
        mode=current;
#else
        if(count==rays)return;
#endif
        for(unsigned i=0;i<rays;++i){
            const float z=1.f-2.f*(float(i)+.5f)/float(rays),radius=std::sqrt(std::max(0.f,1-z*z));
            const float phi=float(i)*2.39996322972865332f;
            float sine,cosine;sincosAngle(phi,sine,cosine);directions[i]={radius*cosine,radius*sine,z};
        }
        count=rays;
    }
};
// Shared by the direct and replayed moving solves so ray directions, RNG
// streams and accumulation order are the same code. Ray(i,direction,rng,
// distance,backFace) returns the path radiance of ray i.
template<class Ray>
Probe accumulateProbe(Vec3 position,const Lighting& l,unsigned rays,uint32_t seed,Ray&& ray){
    Probe out;out.position=position;out.maxDistance=l.maxDistance;
    double weights[6]={},sums[6]={},squares[6]={};float closest=l.maxDistance;
    RNG orientation(seed^0xa511e9b3u);float azimuth=orientation.uniform()*2*PI;
    thread_local ProbeSphere sphere;
    const bool cached=rays<=sphere.directions.size();
    if(cached)sphere.prepare(rays);
    float rotateCos=0,rotateSin=0;if(cached)sincosAngle(azimuth,rotateSin,rotateCos);
    const float golden=2.39996322972865332f;
    for(unsigned i=0;i<rays;++i){
        // Equal-area Fibonacci sphere, randomized global azimuth. Path random
        // numbers are independent per ray, stable across scheduling order.
        Vec3 direction;
        if(cached){const auto p=sphere.directions[i];direction={p.x*rotateCos-p.y*rotateSin,p.x*rotateSin+p.y*rotateCos,p.z};}
        else{const float z=1.f-2.f*(float(i)+.5f)/float(rays),radius=std::sqrt(std::max(0.f,1-z*z));
            const float phi=azimuth+float(i)*golden;float sine,cosine;sincosAngle(phi,sine,cosine);direction={radius*cosine,radius*sine,z};}
        RNG rng(seed^((i+1u)*0x9e3779b9u));float distance;bool backFace;
        Vec3 color=ray(i,direction,rng,distance,backFace);
        if(backFace)++out.backFaceSamples;closest=std::min(closest,distance);
        const float sh[4]={.2820947918f,.4886025119f*direction.x,.4886025119f*direction.y,.4886025119f*direction.z};
        for(unsigned j=0;j<4;++j)out.sh[j]=out.sh[j]+color*(sh[j]*(4*PI/float(rays)));
        const float components[3]={direction.x,direction.y,direction.z};
        for(unsigned axis=0;axis<3;++axis){const unsigned j=2*axis+(components[axis]<0);float w=std::abs(components[axis]);w*=w;w*=w;w*=w;
            weights[j]+=w;sums[j]+=double(w)*distance;squares[j]+=double(w)*distance*distance;}
    }
    for(unsigned j=0;j<6;++j){
        if(weights[j]>1e-10)packDistanceMoment(out.moments[j],sums[j],squares[j],weights[j]);
        else{out.moments[j].mean=l.maxDistance;out.moments[j].meanSquare=l.maxDistance*l.maxDistance;}
    }
    out.samples=rays;out.valid=out.backFaceSamples<=rays/4&&closest>=.02f;
    if(!out.valid)for(auto& coefficient:out.sh)coefficient={};
    return out;
}
}
Probe solveProbePrepared(const BVH& bvh,Vec3 position,const PreparedLighting& prepared,unsigned rays,uint32_t seed,const BVH* movingGeometry){
    if(!prepared.valid()||!finite(position)||rays<6||rays>1048576){Probe out;out.position=position;return out;}
    const Lighting& l=prepared.values();
    const auto clouds=cloudTransmission(l,position);
    std::array<RayHit,64> firstHits;
    const bool preflight=ProbeRejectBeforeTransport&&!movingGeometry&&rays<=firstHits.size();
#ifdef NORTHLIGHT_PROBE_MEASURE
    if(!movingGeometry&&probeSolveSample)probeSolveSample->traced=true;
#endif
    if(preflight){
        const auto geometry=accumulateProbe(position,l,rays,seed,[&](unsigned i,Vec3 direction,RNG&,float& distance,bool& backFace){
            auto& h=firstHits[i];
            h=bvh.trace(position,direction,.0005f,l.maxDistance);
            distance=h.hit?h.distance:l.maxDistance;backFace=h.hit&&h.backFace;return Vec3{};});
        if(!geometry.valid)return geometry;
    }
    return accumulateProbe(position,l,rays,seed,[&](unsigned i,Vec3 direction,RNG& rng,float& distance,bool& backFace){
        return transport(bvh,position,direction,l,movingGeometry,rng,distance,backFace,clouds,nullptr,nullptr,nullptr,preflight?&firstHits[i]:nullptr);});
}
Probe solveProbeResponse(const BVH& bvh,Vec3 position,const PreparedLighting& prepared,unsigned rays,uint32_t seed,ProbeResponse& response,AngularSkyResponse* angular){
    response={};
    if(angular)*angular={};
    if(!prepared.valid()||prepared.values().additionalDirections.size()>1||!finite(position)||rays<6||rays>1048576)
        return solveProbePrepared(bvh,position,prepared,rays,seed,nullptr);
    Vec3 fixed[4];const auto& l=prepared.values();
    const auto clouds=cloudTransmission(l,position);
    std::array<RayHit,64> firstHits;
    const bool preflight=ProbeRejectBeforeTransport&&rays<=firstHits.size();
#ifdef NORTHLIGHT_PROBE_MEASURE
    if(probeSolveSample)probeSolveSample->traced=true;
#endif
    if(preflight){
        const auto geometry=accumulateProbe(position,l,rays,seed,[&](unsigned i,Vec3 direction,RNG&,float& distance,bool& backFace){
            auto& h=firstHits[i];
            h=bvh.trace(position,direction,.0005f,l.maxDistance);
            distance=h.hit?h.distance:l.maxDistance;backFace=h.hit&&h.backFace;return Vec3{};});
        if(!geometry.valid){response.fixed=geometry;return geometry;}
    }
    Probe out=accumulateProbe(position,l,rays,seed,[&](unsigned i,Vec3 direction,RNG& rng,float& distance,bool& backFace){
        Vec3 terms[4];SkyEscape escape;
        const Vec3 color=transport<false,true>(bvh,position,direction,l,nullptr,rng,distance,backFace,clouds,nullptr,terms,angular?&escape:nullptr,preflight?&firstHits[i]:nullptr);
        const float sh[4]={.2820947918f,.4886025119f*direction.x,.4886025119f*direction.y,.4886025119f*direction.z};
        for(unsigned j=0;j<4;++j){
            const float weight=sh[j]*(4*PI/float(rays));
            for(unsigned source=0;source<3;++source)response.sources[source][j]=response.sources[source][j]+terms[source]*weight;
            fixed[j]=fixed[j]+terms[3]*weight;
            if(angular&&escape.sector>=0){auto& coefficient=angular->sectors[unsigned(escape.sector)][j];coefficient=coefficient+escape.weight*weight;}
        }
        return color;
    });
    response.fixed=out;
    for(unsigned j=0;j<4;++j)response.fixed.sh[j]=out.valid?fixed[j]:Vec3{};
    if(!out.valid)for(auto& source:response.sources)for(auto& sh:source)sh={};
    if(!out.valid&&angular)*angular={};
    return out;
}
Probe relightProbe(const ProbeResponse& response,const PreparedLighting& prepared,const AngularSkyResponse* angular){
    Probe out=response.fixed;const auto& l=prepared.values();
    const auto clouds=cloudTransmission(l,out.position);
    const Vec3 secondary=l.additionalDirections.empty()?Vec3{}:l.additionalDirections[0].irradiance*clouds.moon;
    for(unsigned j=0;j<4;++j)out.sh[j]=out.sh[j]+response.sources[0][j]*(l.sunIrradiance*clouds.sun)+
        response.sources[1][j]*l.skyRadiance+response.sources[2][j]*secondary;
    if(angular&&l.aurora)for(unsigned sector=0;sector<NorthlightAuroraSource::SectorCount;++sector){
        const auto& rgb=l.aurora->radiance[sector];const Vec3 color(rgb[0],rgb[1],rgb[2]);
        for(unsigned j=0;j<4;++j)out.sh[j]=out.sh[j]+angular->sectors[sector][j]*color;
    }
    return out;
}
Probe solveProbeMoving(const BVH& bvh,Vec3 position,const PreparedLighting& prepared,unsigned rays,uint32_t seed,
                       const BVH& moving,StaticPathRecord& record,uint64_t generation,MovingSolveStats* stats){
    if(!prepared.valid()||!finite(position)||rays<6||rays>1048576){Probe out;out.position=position;return out;}
    const Lighting& l=prepared.values();
    const auto clouds=cloudTransmission(l,position);
    if(!record.matches(bvh,position,rays,seed,generation)){
        // Record the static-only paths once per probe and static generation.
        // They depend on neither the moving BVH nor its signature.
        record.rays.clear();record.queries.clear();record.generation=0;
        try{
            record.rays.reserve(rays);
            accumulateProbe(position,l,rays,seed,[&](unsigned,Vec3 direction,RNG& rng,float& distance,bool& backFace){
                Vec3 color=transport<true>(bvh,position,direction,l,nullptr,rng,distance,backFace,clouds,&record.queries);
                record.rays.push_back({color,distance,uint32_t(record.queries.size()),backFace});return color;});
        }catch(...){record=StaticPathRecord{};return solveProbePrepared(bvh,position,prepared,rays,seed,&moving);}
        record.rays.shrink_to_fit();record.queries.shrink_to_fit();
        record.generation=generation;record.bvh=&bvh;record.rayCount=rays;record.seed=seed;record.position=position;
        if(stats)++stats->recorded;
    }
    return accumulateProbe(position,l,rays,seed,[&](unsigned i,Vec3 direction,RNG& rng,float& distance,bool& backFace){
        // A static path is the moving path iff every moving query it would
        // issue misses. occluded() tests the same [.0005,max) hit existence
        // as trace(), so the stored result is exact; otherwise retrace.
        const auto& r=record.rays[i];
        for(uint32_t q=i?record.rays[i-1].queryEnd:0;q<r.queryEnd;++q){
            const auto& query=record.queries[q];
            if(moving.occluded(query.origin,query.direction,query.maxDistance,.0005f)){
                if(stats)++stats->retraced;
                return transport(bvh,position,direction,l,&moving,rng,distance,backFace,clouds);
            }
        }
        if(stats)++stats->replayed;
        distance=r.firstDistance;backFace=r.backFace;return r.color;});
}
Vec3 evaluateIrradiance(const Probe& p,Vec3 n){
    if(!p.valid)return {};
    n=normalized(n);Vec3 e=p.sh[0]*(PI*.2820947918f);
    e=e+(p.sh[1]*n.x+p.sh[2]*n.y+p.sh[3]*n.z)*((2*PI/3)*.4886025119f);
    return nonnegative(e);
}
float probeVisibility(const Probe& p,Vec3 direction,float distance,float bias){
    if(!p.valid||!std::isfinite(distance)||distance<0||!finite(direction)||!std::isfinite(bias))return 0;
    if(distance<=std::max(0.f,bias))return 1;
    direction=normalized(direction);if(dot(direction,direction)<.5f)return 0;
    float sum=0,mean=0,second=0;
    const float components[3]={direction.x,direction.y,direction.z};
    for(unsigned i=0;i<3;++i){float w=components[i]*components[i];const auto&m=p.moments[i*2+(components[i]<0?1:0)];
        mean+=m.mean*w;second+=m.meanSquare*w;sum+=w;}
    mean/=sum;second/=sum;
    float delta=distance-mean-std::max(0.f,bias);if(delta<=0)return 1;
    float variance=std::max(0.f,second-mean*mean);
    float probability=variance/(variance+delta*delta+1e-8f);
    // Cubic suppression reduces distant leaks; moment visibility remains an
    // approximation and cannot establish visibility of a thin nearby wall.
    return clamp01(probability*probability*probability);
}
} // namespace NorthlightGI
