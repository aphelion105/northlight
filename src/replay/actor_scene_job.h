#pragma once
#include "actor_deformation.h"
#include "actor_texture.h"
#include "world_gi.h"
#include "mesh_page_key.h"
#include <chrono>
#include <memory>
#include <type_traits>
#if defined(_WIN32) && defined(__i386__) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_NATIVE_GX)
#include "gi_solve_pool.h"
#include "parallel_ranges.h"
#endif
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

// Immutable, CPU-only packets. Texture readback and stream snapshots are complete
// before queueing. Texture decoding and resolve() run on the existing GI worker,
// never the render thread. No D3D interfaces or game pointers survive in this job.
namespace NorthlightActorGeometry {
// The worker consumes this scene into its BVH. Exclusive ownership avoids a
// second copy of every posed vertex and decoded texture at that handoff.
using TexelKeys=std::vector<NorthlightMeshPageKey::Key>;
struct Result {std::unique_ptr<NorthlightGI::WorldScene> scene;std::uint64_t hash=0;unsigned texturesDecoded=0;std::size_t textureEncodedBytes=0;double decodeMs=0,geometryMs=0,hashMs=0;TexelKeys texelKeys;};
inline std::array<std::uint32_t,3> poseCells(NorthlightGI::Vec3 p){
#if defined(__SSE2__)
    const __m128 scaled=_mm_mul_ps(_mm_set_ps(0,p.z,p.y,p.x),_mm_set1_ps(32));
    const __m128 sign=_mm_set1_ps(-0.f);
    if(_mm_movemask_ps(_mm_cmplt_ps(_mm_andnot_ps(sign,scaled),_mm_set1_ps(2147483648.f)))==15){
        const __m128i whole=_mm_cvttps_epi32(scaled);
        const __m128 fraction=_mm_sub_ps(scaled,_mm_cvtepi32_ps(whole));
        // Round ties away from zero exactly as llround. Adding 0.5 before
        // truncation would incorrectly round the float immediately below a tie.
        const __m128i adjust=_mm_castps_si128(_mm_cmpge_ps(_mm_andnot_ps(sign,fraction),_mm_set1_ps(.5f)));
        const __m128i direction=_mm_or_si128(_mm_srai_epi32(_mm_castps_si128(scaled),31),_mm_set1_epi32(1));
        std::uint32_t cells[4];_mm_storeu_si128(reinterpret_cast<__m128i*>(cells),_mm_add_epi32(whole,_mm_and_si128(adjust,direction)));
        return {cells[0],cells[1],cells[2]};
    }
#endif
    auto cell=[](float v){return std::uint32_t(std::int32_t(std::llround(v*32)));};
    return {cell(p.x),cell(p.y),cell(p.z)};
}
inline std::uint64_t sceneHash(const NorthlightGI::WorldScene& scene,const NorthlightGI::WorldScene* previous=nullptr,
                               const TexelKeys* previousKeys=nullptr,TexelKeys* keys=nullptr){
    NorthlightMeshPageKey::Hasher hash;
    auto bits=[](float value){std::uint32_t word;std::memcpy(&word,&value,sizeof word);return word;};
    auto pair=[&](std::uint32_t a,std::uint32_t b){hash.word((std::uint64_t(a)<<32)|b);};
    // Pose data stays full precision. Quantization affects only generation keys
    // so inverse-camera roundoff does not continuously invalidate probe lighting.
    for(const auto& v:scene.vertices){
        const auto cells=poseCells(v.position);
        pair(cells[0],cells[1]);hash.word(cells[2]);pair(bits(v.u),bits(v.v));
    }
    for(const auto& t:scene.triangles){pair(t.v0,t.v1);pair(t.v2,t.material);}
    hash.word(scene.materials.size());
    if(keys)keys->resize(scene.materials.size());
    for(size_t i=0;i<scene.materials.size();++i){
        const auto& m=scene.materials[i];
        pair(bits(m.albedo.x),bits(m.albedo.y));pair(bits(m.albedo.z),bits(m.alphaCutoff));
        pair(m.width,m.height);pair(m.addressU,m.addressV);
        const auto texels=m.texels();hash.word(texels.size());
        if(texels.empty())continue;
        // The previous BVH owns its pixels. A material slot is only a lookup hint:
        // even a reordered draw can reuse a digest only after exact byte equality.
        NorthlightMeshPageKey::Key key;
        if(previous&&previousKeys&&i<previous->materials.size()&&i<previousKeys->size()){
            const auto old=previous->materials[i].texels();
            if(old.size()==texels.size()&&!std::memcmp(old.data(),texels.data(),texels.size()))key=(*previousKeys)[i];
        }
        if(key.vertexBytes!=texels.size())key=NorthlightMeshPageKey::keyOf(texels.data(),texels.size(),nullptr,0);
        hash.word(key.lo);hash.word(key.hi);if(keys)(*keys)[i]=key;
    }
    return hash.finish(std::uint32_t(scene.vertices.size()),std::uint32_t(scene.triangles.size())).lo;
}
struct Packet {
    NorthlightDrawSnapshot::Mesh mesh; // owned fallback for transient UP/dynamic captures
    std::shared_ptr<const NorthlightDrawSnapshot::Mesh> sharedMesh;
    const NorthlightDrawSnapshot::Mesh& meshView()const{return sharedMesh?*sharedMesh:mesh;}
    NorthlightActorDeformation::Program position,uv;
    std::shared_ptr<const NorthlightActorDeformation::Program> sharedPosition,sharedUV;
    const NorthlightActorDeformation::Program& positionView()const{return sharedPosition?*sharedPosition:position;}
    const NorthlightActorDeformation::Program& uvView()const{return sharedUV?*sharedUV:uv;}
    std::vector<D3DVERTEXELEMENT9> elements;
    std::array<float,1024> constants{};
    std::array<float,16> inverseView{};
    NorthlightGI::WorldMaterial material;
    NorthlightActorTexture::Snapshot texture;
    bool hasUV=false,alphaTest=false;
};
struct ActorJob {
    NorthlightGI::Vec3 center;
    std::vector<Packet> packets;
    bool menu=false;
    Result resolve(const NorthlightGI::WorldScene* previous=nullptr,const TexelKeys* previousKeys=nullptr
#if defined(_WIN32) && defined(__i386__) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_NATIVE_GX)
                   ,NorthlightGI::SolvePool* pool=nullptr
#endif
                   )const{
        using namespace NorthlightGI;
        const auto resolveStart=std::chrono::steady_clock::now();double decodeMs=0;
        auto scene=std::make_unique<WorldScene>();
        const unsigned vertexLimit=menu?262144u:16384u;const float radius=menu?1024.f:48.f;
        unsigned texturesDecoded=0;std::size_t textureEncodedBytes=0;
        auto admit=[&](const Packet& packet,unsigned& evaluated){
            const auto& mesh=packet.meshView();if(mesh.primitiveCount==0||mesh.primitiveCount>87380||mesh.vertexCount>vertexLimit-evaluated)return false;
            if(mesh.topology!=D3DPT_TRIANGLELIST&&mesh.topology!=D3DPT_TRIANGLESTRIP)return false;
            unsigned required=mesh.topology==D3DPT_TRIANGLELIST?mesh.primitiveCount*3:mesh.primitiveCount+2;
            if(mesh.indexed?mesh.indices.size()<required:mesh.vertexCount<required)return false;
            evaluated+=mesh.vertexCount;return true;
        };
        auto decode=[](const NorthlightActorTexture::Snapshot& texture,WorldMaterial& m){
            const bool decoded=NorthlightActorTexture::decode(texture.bytes.data(),texture.bytes.size(),texture.width,texture.height,texture.pitch,texture.format,m.rgba);
            if(decoded){m.width=texture.width;m.height=texture.height;m.albedo=Vec3(1,1,1);}
            else{m.rgba.clear();m.width=m.height=0;m.albedo=Vec3(.35f,.35f,.35f);}
            return decoded;
        };
        struct Scratch {
            std::vector<NorthlightActorDeformation::Position> positions;
            std::vector<std::array<float,2>> uvs;
            std::vector<WorldTriangle> triangles;
        };
        struct Slot {
            const Packet* packet;
            unsigned offset,first,count;
            bool pending,decoded;
        };
        auto pose=[&](const Packet& packet,Scratch& scratch,Slot* slot){
            // A bounded metadata cache per solver. Evaluated poses stay local.
            thread_local NorthlightActorDeformation::PreparedBindingCache bindingCache;
            auto& [positions,uvs,triangles]=scratch;
            const auto& mesh=packet.meshView();
            const auto& position=packet.positionView();const auto& uv=packet.uvView();
            auto positionBindings=bindingCache.acquire(position,mesh,packet.elements.data(),packet.elements.size());
            if(!positionBindings||!NorthlightActorDeformation::worldPositionsPrepared(position,mesh,*positionBindings,packet.constants.data(),packet.inverseView.data(),positions))return;
            triangles.clear();triangles.reserve(mesh.primitiveCount);
            auto index=[&](UINT i){return mesh.indexed?mesh.indices[i]:i;};
            for(UINT triangle=0;triangle<mesh.primitiveCount;++triangle){UINT a,b,c;
                if(mesh.topology==D3DPT_TRIANGLELIST){a=index(triangle*3);b=index(triangle*3+1);c=index(triangle*3+2);}
                else if(mesh.topology==D3DPT_TRIANGLESTRIP){a=index(triangle);b=index(triangle+1);c=index(triangle+2);if(triangle&1)std::swap(a,b);}else continue;
                if(a>=positions.size()||b>=positions.size()||c>=positions.size()||a==b||b==c||c==a)continue;
                auto& pa=positions[a];auto& pb=positions[b];auto& pc=positions[c];
                if(std::max({pa.x,pb.x,pc.x})<center.x-radius||std::min({pa.x,pb.x,pc.x})>center.x+radius||std::max({pa.y,pb.y,pc.y})<center.y-radius||std::min({pa.y,pb.y,pc.y})>center.y+radius||std::max({pa.z,pb.z,pc.z})<center.z-radius||std::min({pa.z,pb.z,pc.z})>center.z+radius)continue;
                triangles.push_back({a,b,c,0});}
            if(triangles.empty())return;
            auto uvBindings=packet.hasUV?bindingCache.acquire(uv,mesh,packet.elements.data(),packet.elements.size()):nullptr;
            bool exactUV=uvBindings&&NorthlightActorDeformation::textureUVsPrepared(uv,mesh,*uvBindings,packet.constants.data(),uvs);
            if(packet.alphaTest&&!exactUV)return;
            WorldMaterial m=packet.material;
            const bool pending=exactUV&&!packet.texture.bytes.empty();
            if(slot&&pending&&packet.alphaTest&&!packet.texture.valid())return;
            if(pending&&!slot){
                const auto decodeStart=std::chrono::steady_clock::now();
                const bool decoded=decode(packet.texture,m);
                decodeMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-decodeStart).count();
                if(decoded){++texturesDecoded;textureEncodedBytes+=packet.texture.bytes.size();}
            }
            if(packet.alphaTest&&m.rgba.empty()&&!(slot&&pending))return;
            if(!exactUV){m.rgba.clear();m.width=m.height=0;m.albedo=Vec3(.35f,.35f,.35f);}
            const unsigned offset=slot?slot->offset:unsigned(scene->vertices.size());
            const unsigned material=slot?unsigned(&packet-packets.data()):unsigned(scene->materials.size());
            if(slot){
                scene->materials[material]=std::move(m);
                slot->count=unsigned(triangles.size());slot->pending=pending;
            }else{
                scene->materials.push_back(std::move(m));
                const size_t vertexCount=offset+positions.size();
                if(vertexCount>scene->vertices.capacity())scene->vertices.reserve(std::min<size_t>(vertexLimit,std::max(vertexCount,scene->vertices.capacity()*2)));
                scene->vertices.resize(vertexCount);
                const size_t triangleCount=scene->triangles.size()+triangles.size();
                if(triangleCount>scene->triangles.capacity())scene->triangles.reserve(std::max(triangleCount,scene->triangles.capacity()*2));
            }
            auto* vertices=scene->vertices.data()+offset;
            for(unsigned j=0;j<positions.size();++j){auto& p=positions[j];auto& v=vertices[j];v.position=Vec3(p.x,p.y,p.z);if(exactUV){v.u=uvs[j][0];v.v=uvs[j][1];}}
            auto* output=slot?scene->triangles.data()+slot->first:nullptr;
            for(auto t:triangles){
                auto& a=vertices[t.v0];auto& b=vertices[t.v1];auto& c=vertices[t.v2];Vec3 normal=cross(b.position-a.position,c.position-a.position);
                a.normal=a.normal+normal;b.normal=b.normal+normal;c.normal=c.normal+normal;
                t.v0+=offset;t.v1+=offset;t.v2+=offset;t.material=material;
                if(output)*output++=t;else scene->triangles.push_back(t);
            }
            for(unsigned i=0;i<positions.size();++i)vertices[i].normal=normalized(vertices[i].normal);
        };
#if defined(_WIN32) && defined(__i386__) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_NATIVE_GX)
        auto parallel=[&](){
            if(!pool||!pool->helpers()||menu||packets.size()<8||packets.size()>64)return false;
            // Spend the vertex budget in capture order, before pose/alpha rejection.
            // Reserve disjoint slices in the final flat scene, not a second scene.
            std::array<Slot,64> slots;
            unsigned vertices=0,triangles=0,count=0;
            for(const auto& p:packets){
                const unsigned base=vertices;
                if(!admit(p,vertices))continue;
                const auto& mesh=p.meshView();
                if(mesh.primitiveCount>32768-triangles)return false;
                slots[count++]={&p,base,triangles,0,false,false};
                triangles+=mesh.primitiveCount;
            }
            if(vertices<8192||count<8)return false;
            scene->vertices.resize(vertices);scene->triangles.resize(triangles);scene->materials.resize(packets.size());
            const auto mode=NorthlightJobs::FloatMode::current();
            std::atomic<unsigned> next{0};
            auto lane=[&](size_t){
                NorthlightJobs::ScopedFloatMode restore(mode);
                Scratch scratch;
                for(unsigned i;(i=next.fetch_add(1,std::memory_order_relaxed))<count;)
                    pose(*slots[i].packet,scratch,&slots[i]);
            };
            pool->run(std::min(4u,pool->helpers()+1),lane);
            std::array<unsigned,64> pending;
            unsigned ready=0;
            for(unsigned i=0;i<count;++i)if(slots[i].pending)pending[ready++]=i;
            if(ready){
                const auto start=std::chrono::steady_clock::now();
                auto work=[&](size_t i){
                    auto& slot=slots[pending[i]];
                    slot.decoded=decode(slot.packet->texture,scene->materials[slot.packet-packets.data()]);
                };
                if(ready>1)pool->run(ready,work);else work(0);
                decodeMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            }
            // Only invalid packets and culled triangles leave holes. Compact
            // forwards in capture order before hashing or publishing anything.
            static_assert(std::is_trivially_copyable_v<WorldVertex>);
            unsigned v=0,t=0,m=0;
            for(unsigned i=0;i<count;++i){
                const auto& slot=slots[i];if(!slot.count)continue;
                const auto& p=*slot.packet;const unsigned index=unsigned(&p-packets.data());
                if(slot.decoded){++texturesDecoded;textureEncodedBytes+=p.texture.bytes.size();}
                if(p.alphaTest&&scene->materials[index].rgba.empty())continue;
                if(m!=index)scene->materials[m]=std::move(scene->materials[index]);
                const auto n=p.meshView().vertexCount;
                if(v!=slot.offset)std::memmove(scene->vertices.data()+v,scene->vertices.data()+slot.offset,n*sizeof(WorldVertex));
                if(v!=slot.offset||t!=slot.first||m!=index)for(unsigned j=0;j<slot.count;++j){
                    auto tri=scene->triangles[slot.first+j];const unsigned gap=slot.offset-v;
                    tri.v0-=gap;tri.v1-=gap;tri.v2-=gap;tri.material=m;scene->triangles[t+j]=tri;
                }
                v+=n;t+=slot.count;++m;
            }
            scene->vertices.resize(v);scene->triangles.resize(t);scene->materials.resize(m);
            return true;
        };
        bool done=false;
        try{done=parallel();}catch(const std::bad_alloc&){
            // SolvePool joins before rethrow. Drop speculative allocations and
            // retry the ordinary growing scene on a fragmented Win32 heap.
            *scene={};decodeMs=0;texturesDecoded=0;textureEncodedBytes=0;
        }
        if(!done)
#endif
        {
            unsigned evaluated=0;Scratch scratch;
            for(const auto& packet:packets)if(admit(packet,evaluated))pose(packet,scratch,nullptr);
        }
        const auto hashStart=std::chrono::steady_clock::now();const double geometryMs=std::chrono::duration<double,std::milli>(hashStart-resolveStart).count()-decodeMs;
        TexelKeys keys;
        std::uint64_t hash=sceneHash(*scene,previous,previousKeys,previousKeys?&keys:nullptr);const double hashMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-hashStart).count();
        return {std::move(scene),hash,texturesDecoded,textureEncodedBytes,decodeMs,geometryMs,hashMs,std::move(keys)};
    }
};
} // namespace NorthlightActorGeometry
