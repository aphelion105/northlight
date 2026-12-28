#pragma once
#include "actor_deformation.h"
#include "../../shaders/wmo_subdivision.hlsli"
#include "wmo_vertex_color.h"
#include <unordered_map>
#include <type_traits>
#include <memory_resource>
#include "windows_worker_policy.h"
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET) && defined(__SSE2__)
#include <emmintrin.h>
#include "parallel_ranges.h"
#endif

namespace NorthlightJobs {class System;}
namespace NorthlightDisplacementGeometry {
using Mesh=NorthlightDrawSnapshot::Mesh;
using Four=NorthlightActorDeformation::Four;
inline unsigned indexElementBytes(const Mesh& mesh){return mesh.vertexCount<=65536?sizeof(uint16_t):sizeof(uint32_t);}
inline void copyIndices(const Mesh& mesh,void* destination){
    if(indexElementBytes(mesh)==sizeof(uint16_t))std::copy(mesh.indices.begin(),mesh.indices.end(),static_cast<uint16_t*>(destination));
    else std::memcpy(destination,mesh.indices.data(),mesh.indices.size()*sizeof(uint32_t));
}
struct Height {
    unsigned width=0,height=0;std::vector<float> values;
    float gpuPeak=-1; // Only set after the complete height field reaches its GPU owner.
    bool gpuOnly()const{return values.empty()&&gpuPeak>=0;}
    float peak()const{
        if(gpuOnly())return gpuPeak;
        float result=0;for(float h:values){if(!std::isfinite(h))return NAN;result=std::max(result,std::fabs(h-.5f));}return result;
    }
    void discardCPU(float peak){gpuPeak=peak;std::vector<float>().swap(values);}
    void discardCPU(){discardCPU(peak());}
    float sample(float u,float v,bool clampU=false,bool clampV=false)const{
        if(!width||!height||values.size()!=size_t(width)*height||!std::isfinite(u)||!std::isfinite(v))return .5f;
        const float x=(clampU?std::clamp(u,0.f,1.f):u-std::floor(u))*width-.5f;
        const float y=(clampV?std::clamp(v,0.f,1.f):v-std::floor(v))*height-.5f;
        const int ix=int(std::floor(x)),iy=int(std::floor(y));
        auto at=[&](int a,int b){a=clampU?std::clamp(a,0,int(width)-1):(a%int(width)+int(width))%int(width);b=clampV?std::clamp(b,0,int(height)-1):(b%int(height)+int(height))%int(height);return values[size_t(b)*width+a];};
        return (at(ix,iy)*(1-(x-ix))+at(ix+1,iy)*(x-ix))*(1-(y-iy))+(at(ix,iy+1)*(1-(x-ix))+at(ix+1,iy+1)*(x-ix))*(y-iy);
    }
};
inline bool encode(unsigned char* p,unsigned type,const Four& v){
    if(type<=3){std::memcpy(p,v.data(),(type+1)*4);return true;}
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET) && defined(__SSE2__)
    if(type==4||type==5||type==8){
        // Round nonnegative channels to the nearest byte, taking half ties
        // upward. Adding 0.5 before truncation would misround nextafter(0.5,0).
        auto channels=_mm_loadu_ps(v.data());
        if(type!=5)channels=_mm_mul_ps(channels,_mm_set1_ps(255.f));
        if(type==4)channels=_mm_shuffle_ps(channels,channels,_MM_SHUFFLE(3,0,1,2));
        if(_mm_movemask_ps(_mm_cmpord_ps(channels,channels))==15){
            const auto x=_mm_min_ps(_mm_max_ps(channels,_mm_setzero_ps()),_mm_set1_ps(255.f));
            const auto base=_mm_cvttps_epi32(x);
            const auto up=_mm_cmpge_ps(x,_mm_add_ps(_mm_cvtepi32_ps(base),_mm_set1_ps(.5f)));
            const auto bytes=_mm_sub_epi32(base,_mm_castps_si128(up));
            const auto words=_mm_packs_epi32(bytes,bytes);
            const auto value=_mm_cvtsi128_si32(_mm_packus_epi16(words,words));
            std::memcpy(p,&value,4);return true;
        }
    }
#endif
    auto rounded=[](float x,float low,float high){return std::lround(std::clamp(x,low,high));};
    if(type==4){for(unsigned i=0;i<4;++i)p[i]=uint8_t(rounded(v[i==0?2:i==2?0:i]*255,0,255));return true;}
    if(type==5||type==8){for(unsigned i=0;i<4;++i)p[i]=uint8_t(rounded(v[i]*(type==8?255:1),0,255));return true;}
    if(type==6||type==7||type==9||type==10){for(unsigned i=0;i<((type==6||type==9)?2u:4u);++i){int16_t x=int16_t(rounded(v[i]*(type>=9?32767:1),-32767,32767));std::memcpy(p+i*2,&x,2);}return true;}
    if(type==11||type==12){for(unsigned i=0;i<(type==11?2u:4u);++i){uint16_t x=uint16_t(rounded(v[i]*65535,0,65535));std::memcpy(p+i*2,&x,2);}return true;}
    return false;
}
struct Key {std::array<uint32_t,6> v;bool operator==(const Key& b)const{return v==b.v;}};
struct Hash {size_t operator()(const Key& k)const{size_t h=2166136261u;for(auto x:k.v)h=(h^x)*16777619u;return h;}};
inline uint64_t edge(unsigned a,unsigned b){return (uint64_t(std::min(a,b))<<32)|std::max(a,b);}
// Determine the requested factor before applying the draw budget. Measure
// the longest UV span within a face, excluding gaps between tiles and islands.
inline unsigned textureFactor(const Mesh& mesh,const std::vector<std::array<float,2>>& uv,const Height& height,unsigned detail,unsigned limit=128){
    if(detail<=1)return 2;
    const bool list=mesh.topology==D3DPT_TRIANGLELIST;
    if(!list&&mesh.topology!=D3DPT_TRIANGLESTRIP)return 0;
    const size_t count=mesh.indexed?mesh.indices.size():mesh.vertexCount;
    if(mesh.primitiveCount>(list?count/3:count>=2?count-2:0)||uv.size()!=mesh.vertexCount)return 0;
    const unsigned texels=1u<<(6-std::min(detail,5u));
    unsigned factor=2;
    for(unsigned face=0;face<mesh.primitiveCount&&factor<limit;++face){
        const unsigned at=list?3*face:face;
        const unsigned a=mesh.indexed?mesh.indices[at]:at,b=mesh.indexed?mesh.indices[at+1]:at+1,c=mesh.indexed?mesh.indices[at+2]:at+2;
        if(a>=uv.size()||b>=uv.size()||c>=uv.size())return 0;
        if(a==b||b==c||c==a)continue;
        for(unsigned axis=0;axis<2;++axis){
            const float x=uv[a][axis],y=uv[b][axis],z=uv[c][axis];
            const float span=(std::max({x,y,z})-std::min({x,y,z}))*(axis?height.height:height.width);
            // Translated float UVs can straddle an exact power-of-two boundary by a few ulps.
            while(factor<limit&&span>float(factor*texels)*1.00001f)factor*=2;
        }
    }
    return factor;
}
// Static WMO batches can cover an entire block. Keep a local camera anchor
// only for meshes that actually split their subdivision budget. Turning the
// camera does not invalidate them. Moving a few yards can change the priority.
struct WmoFocus {
    std::array<float,3> eye{};
    float scale=0;
    bool locate(const float (*view)[4]){
        // Invert the affine position rows, including rotated WMO instances.
        double inverse[3][3];
        for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j){
            const auto& a=view[(j+1)%3];const auto& b=view[(j+2)%3];
            inverse[i][j]=double(a[(i+1)%3])*b[(i+2)%3]-double(a[(i+2)%3])*b[(i+1)%3];
        }
        double det=0;
        for(unsigned i=0;i<3;++i)det+=view[0][i]*inverse[i][0];
        if(!std::isfinite(det)||std::abs(det)<1e-8)return false;
        for(unsigned i=0;i<3;++i){
            double v=0;
            for(unsigned j=0;j<3;++j)v-=inverse[i][j]*view[j][3];
            eye[i]=float(v/det);
            if(!std::isfinite(eye[i]))return false;
        }
        scale=float(std::cbrt(std::abs(det)));
        return std::isfinite(scale);
    }
    bool matches(const float (*view)[4])const{
        if(!scale)return true;
        float squared=0;
        for(unsigned i=0;i<3;++i){
            float v=view[i][3];
            for(unsigned j=0;j<3;++j)v+=view[i][j]*eye[j];
            squared+=v*v;
        }
        return squared<=2.5f*2.5f;
    }
};

// One factor per edge-connected island. Never separate the two sides of an
// edge, even if a panel extends beyond the displacement fade.
inline std::vector<unsigned> wmoFactors(const Mesh& mesh,const D3DVERTEXELEMENT9& pos,
    const std::vector<std::array<unsigned,3>>& triangles,unsigned requested,unsigned uniform,
    WmoFocus& focus,const std::vector<std::array<float,2>>& uv,const Height& height,unsigned detail){
    struct Island {
        unsigned parent=0,count=0,factor=2;
        float distance=INFINITY,span=0;
    };
    std::vector<Island> islands(triangles.size());
    std::unordered_map<uint64_t,unsigned> owner;
    owner.reserve(3*triangles.size());
    auto root=[&](unsigned i){
        while(islands[i].parent!=i){
            islands[i].parent=islands[islands[i].parent].parent;
            i=islands[i].parent;
        }
        return i;
    };
    for(unsigned i=0;i<triangles.size();++i){
        islands[i].parent=i;
        const auto& t=triangles[i];
        for(unsigned k=0;k<3;++k){
            const auto [it,inserted]=owner.emplace(edge(t[k],t[(k+1)%3]),i);
            if(!inserted)islands[root(it->second)].parent=i;
        }
    }
    std::vector<unsigned> order;
    const auto& stream=mesh.streams[0];
    for(unsigned i=0;i<triangles.size();++i){
        const unsigned id=root(i);
        auto& island=islands[id];
        if(!island.count++)order.push_back(id);
        const auto& t=triangles[i];
        float p[3][3];
        for(unsigned k=0;k<3;++k)std::memcpy(p[k],stream.bytes.data()+size_t(t[k])*stream.stride+pos.Offset,12);
        float squared=0;
        for(unsigned k=0;k<3;++k){
            const auto bounds=std::minmax({p[0][k],p[1][k],p[2][k]});
            const float d=focus.eye[k]-std::clamp(focus.eye[k],bounds.first,bounds.second);
            squared+=d*d;
        }
        island.distance=std::min(island.distance,squared*focus.scale*focus.scale);
        for(unsigned k=0;k<2;++k){
            const auto bounds=std::minmax({uv[t[0]][k],uv[t[1]][k],uv[t[2]][k]});
            island.span=std::max(island.span,(bounds.second-bounds.first)*(k?height.height:height.width));
        }
    }
    if(order.size()<2){focus={};return {};}
    std::stable_sort(order.begin(),order.end(),[&](unsigned a,unsigned b){return islands[a].distance<islands[b].distance;});
    // Respect the actual cost of the old uniform mesh, including any
    // headroom left when its power-of-two factor was rounded down.
    unsigned remaining=unsigned(triangles.size())*(uniform*uniform-4);
    const unsigned texels=1u<<(6-std::min(detail,5u));
    bool improved=false;
    // Reserve the closest panels first. Distant islands keep at least two
    // segments. Stop at the requested texel spacing or the distance cap.
    for(auto id:order){
        auto& island=islands[id];
        const auto limit=std::min(requested,unsigned(nlWallLimit(island.distance)));
        for(unsigned f=4;f<=limit;f*=2){
            if(island.span<=float(f/2*texels)*1.00001f)break;
            const unsigned cost=island.count*(f*f-f*f/4);
            if(cost>remaining)break;
            island.factor=f;remaining-=cost;
            improved|=f>uniform;
        }
    }
    // Even a uniform result must be reconsidered when the camera enters
    // a distant island. Otherwise the first view permanently fixes its LOD.
    if(!improved)return {};
    std::vector<unsigned> factors(triangles.size());
    for(unsigned i=0;i<triangles.size();++i)factors[i]=islands[root(i)].factor;
    return factors;
}

// Keep authored UV, material and hard-normal boundaries on the source surface.
inline bool build(const Mesh& in,const D3DVERTEXELEMENT9* elements,UINT elementCount,
    const std::vector<std::array<float,2>>& uv,const Height& first,unsigned factor,bool terrain,
    bool clampU,bool clampV,Mesh& out,const Height* second=nullptr,
    const std::vector<std::array<float,2>>* uv1=nullptr,const std::vector<float>* blend=nullptr,unsigned influences=4,bool gpuHeight=false,
    const NorthlightWmoVertexColor::Layout* color=nullptr,bool preferMidpoints=false,
    [[maybe_unused]] NorthlightJobs::System* jobs=nullptr,WmoFocus* focus=nullptr,unsigned detail=4){
    out={};if(influences>4)return false;const auto stride=in.streams[0].stride;
    if(!gpuHeight&&(first.gpuOnly()||(second&&second->gpuOnly())))return false;
    if(gpuHeight&&(second||stride>232||elementCount+2>MAXD3DDECLLENGTH))return false;
    if(!in.vertexCount||in.vertexCount>32768||stride>240||uv.size()!=in.vertexCount||factor<2||factor>128||!elements||elementCount>MAXD3DDECLLENGTH)return false;
    if(in.streams[0].bytes.size()<size_t(in.vertexCount)*stride)return false;
    if((second&&(!uv1||!blend||uv1->size()!=in.vertexCount||blend->size()!=in.vertexCount)))return false;
    for(auto value:uv)if(!std::isfinite(value[0])||!std::isfinite(value[1]))return false;
    const D3DVERTEXELEMENT9 *pos=nullptr,*normal=nullptr,*weights=nullptr,*bones=nullptr;
    for(UINT i=0;i<elementCount;++i){const auto& e=elements[i];if(e.Stream==0xff)break;
        if(e.Stream||e.Method!=D3DDECLMETHOD_DEFAULT||e.Type>12||e.Offset+NorthlightDrawSnapshot::declarationBytes(e.Type)>stride)return false;
        if(e.Usage==D3DDECLUSAGE_POSITION&&e.UsageIndex==0)pos=&e;
        if(e.Usage==D3DDECLUSAGE_NORMAL&&e.UsageIndex==0)normal=&e;
        if(e.Usage==D3DDECLUSAGE_BLENDWEIGHT)weights=&e;
        if(e.Usage==D3DDECLUSAGE_BLENDINDICES)bones=&e;
        if(e.Usage==D3DDECLUSAGE_TEXCOORD&&(e.UsageIndex==7||(gpuHeight&&e.UsageIndex==6)))return false;
    }
    if(!pos||(pos->Type!=D3DDECLTYPE_FLOAT3&&pos->Type!=D3DDECLTYPE_FLOAT4))return false;
    if(weights&&!bones)return false;
    std::vector<std::array<unsigned,3>> triangles;triangles.reserve(std::min(in.primitiveCount,8192u));
    auto index=[&](unsigned i){return in.indexed?(i<in.indices.size()?in.indices[i]:UINT_MAX):i;};
    if(in.topology!=D3DPT_TRIANGLELIST&&in.topology!=D3DPT_TRIANGLESTRIP)return false;
    for(unsigned i=0;i<in.primitiveCount;++i){unsigned at=in.topology==D3DPT_TRIANGLELIST?i*3:i;std::array<unsigned,3> t={index(at),index(at+1),index(at+2)};if(in.topology==D3DPT_TRIANGLESTRIP&&(i&1))std::swap(t[0],t[1]);for(auto a:t)if(a>=in.vertexCount)return false;if(t[0]!=t[1]&&t[1]!=t[2]&&t[2]!=t[0])triangles.push_back(t);}
    if(triangles.empty())return false;
    std::vector<Four> faceNormals;if(!normal&&!terrain){faceNormals.resize(in.vertexCount);
        for(auto t:triangles){Four p[3];for(unsigned k=0;k<3;++k)if(!NorthlightActorDeformation::decodeElement(in.streams[0].bytes.data()+size_t(t[k])*stride+pos->Offset,pos->Type,p[k]))return false;
            float a[3],b[3];for(unsigned k=0;k<3;++k){a[k]=p[1][k]-p[0][k];b[k]=p[2][k]-p[0][k];}Four n={a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0],0};for(auto i:t)for(unsigned k=0;k<3;++k)faceNormals[i][k]+=n[k];}}

    const unsigned requested=factor;
    while(factor>2&&triangles.size()*factor*factor>32768)factor/=2;
    if(triangles.size()*factor*factor>32768)return false;
    std::vector<unsigned> levels;
    if(focus&&focus->scale&&!terrain&&!bones&&!second&&requested>factor&&factor>2&&factor<64)
        levels=wmoFactors(in,*pos,triangles,requested,factor,*focus,uv,first,detail);
    else if(focus)*focus={};
    // Both maps are scratch data for this build. Free their nodes together.
    std::pmr::monotonic_buffer_resource scratch;
    std::pmr::unordered_map<uint64_t,unsigned> edges(&scratch);edges.reserve(triangles.size()*3);
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
    // Node addresses survive unordered_map rehashes. Each index is the edge opposite that corner.
    std::vector<std::array<unsigned*,3>> edgeRefs(triangles.size());
    for(size_t i=0;i<triangles.size();++i){const auto& t=triangles[i];
        for(unsigned k=0;k<3;++k){
            auto& count=edges[edge(t[(k+1)%3],t[(k+2)%3])];
            ++count;edgeRefs[i][k]=&count;
        }
    }
#else
    for(auto t:triangles)for(unsigned i=0;i<3;++i)++edges[edge(t[i],t[(i+1)%3])];
#endif
    std::vector<bool> rigid(triangles.size(),true);
    if(influences&&bones)for(size_t i=0;i<triangles.size();++i){const auto& t=triangles[i];
        for(auto* e:{weights,bones})if(e)for(unsigned k=1;k<3;++k)if(std::memcmp(in.streams[0].bytes.data()+size_t(t[0])*stride+e->Offset,in.streams[0].bytes.data()+size_t(t[k])*stride+e->Offset,NorthlightDrawSnapshot::declarationBytes(e->Type)))rigid[i]=false;
        // Interpolating both position and varying skin weights is quadratic;
        // it changes the native animated triangle even with a zero height map.
        if(!rigid[i])for(unsigned k=0;k<3;++k)edges[edge(t[k],t[(k+1)%3])]=1;
    }
    std::vector<bool> boundary(in.vertexCount,false);for(auto e:edges)if(e.second!=2){boundary[unsigned(e.first>>32)]=true;boundary[unsigned(e.first)]=true;}
    // At two segments a regular grid preserves the sample positions of an
    // already tessellated surface. An isolated face has no movable midpoint.
    const bool centroid=levels.empty()&&factor==2&&(!preferMidpoints||std::any_of(triangles.begin(),triangles.end(),[&](const auto& t){
        return edges.at(edge(t[0],t[1]))!=2&&edges.at(edge(t[1],t[2]))!=2&&edges.at(edge(t[2],t[0]))!=2;}));
    if(centroid)factor=3;
    const unsigned colorOffset=stride+(gpuHeight?20:12),outputStride=colorOffset+(color?color->bytes():0);
    if(color&&(!color->count||color->count>3||color->cornerBytes()>28||outputStride>240||elementCount+color->attributes()+2>MAXD3DDECLLENGTH))return false;
    std::array<unsigned,3> colorElements{};
    if(color)for(unsigned i=0;i<color->count;++i){unsigned e=0;while(e<elementCount&&elements[e].Stream!=0xff&&
        (elements[e].Usage!=color->color.inputs[i].usage||elements[e].UsageIndex!=color->color.inputs[i].index))++e;
        if(e==elementCount||elements[e].Stream!=0||elements[e].Type!=color->type(i))return false;colorElements[i]=e;}
    if(color)for(unsigned i=0;i<color->attributes();++i)for(unsigned e=0;e<elementCount&&elements[e].Stream!=0xff;++e)
        if(elements[e].Usage==D3DDECLUSAGE_TEXCOORD&&elements[e].UsageIndex==color->semantic[i])return false;
    out.streams[0].stride=outputStride;out.topology=D3DPT_TRIANGLELIST;out.indexed=true;
    const auto refines=[&](size_t i){const auto& t=triangles[i];
        return rigid[i]&&!(influences&&bones&&boundary[t[0]]&&boundary[t[1]]&&boundary[t[2]]);};
    size_t refined=triangles.size();
    if(influences&&bones){refined=0;for(size_t i=0;i<triangles.size();++i)refined+=refines(i);}
    size_t extraVertices=refined*(centroid?1:(factor+1)*(factor+2)/2-3);
    size_t outputFaces=triangles.size()+refined*(centroid?2:factor*factor-1);
    if(!levels.empty()){
        extraVertices=outputFaces=0;
        for(auto f:levels){extraVertices+=(f+1)*(f+2)/2-3;outputFaces+=f*f;}
    }
    const size_t capacity=std::min(size_t(32768),std::min(size_t(in.vertexCount),3*triangles.size())+extraVertices);
    out.streams[0].bytes.reserve(capacity*outputStride);
    out.indices.reserve(3*outputFaces);
    std::vector<Four> decoded(size_t(elementCount)*in.vertexCount);
    for(UINT e=0;e<elementCount&&elements[e].Stream!=0xff;++e){if(&elements[e]==weights||&elements[e]==bones)continue;
        for(unsigned i=0;i<in.vertexCount;++i)if(!NorthlightActorDeformation::decodeElement(in.streams[0].bytes.data()+size_t(i)*stride+elements[e].Offset,elements[e].Type,decoded[size_t(e)*in.vertexCount+i]))return false;}
    // Skin inputs are immutable for this build. Decode and validate on first
    // use, preserving rejection of only the vertices the original path reads.
    std::vector<uint8_t> skinDecoded(influences&&weights&&bones?in.vertexCount:0);
    auto skin=[&](unsigned i){
        if(skinDecoded[i])return true;
        auto& ws=decoded[size_t(weights-elements)*in.vertexCount+i];auto& bs=decoded[size_t(bones-elements)*in.vertexCount+i];
        if(!NorthlightActorDeformation::decodeElement(in.streams[0].bytes.data()+size_t(i)*stride+weights->Offset,weights->Type,ws)||
           !NorthlightActorDeformation::decodeElement(in.streams[0].bytes.data()+size_t(i)*stride+bones->Offset,bones->Type,bs))return false;
        for(unsigned c=0;c<influences;++c){if(!std::isfinite(ws[c])||!std::isfinite(bs[c])||bs[c]<0||bs[c]>255||std::fabs(bs[c]-std::round(bs[c]))>.001f||ws[c]<0)return false;
            bs[c]=float(std::lround(bs[c]));}
        skinDecoded[i]=1;return true;
    };
    const bool byteCorners=influences&&weights&&bones&&normal&&weights->Type==D3DDECLTYPE_UBYTE4N&&bones->Type==D3DDECLTYPE_UBYTE4&&normal->Type==D3DDECLTYPE_FLOAT3;
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET) && defined(__SSE2__)
    const bool pinnedOnly=byteCorners&&!refined&&!color;
#else
    constexpr bool pinnedOnly=false;
#endif
    std::vector<float> skinRelief;
    if(influences&&bones){
        // Inferred colour detail cannot establish anatomical thickness. Bound
        // relief by the smallest incident edge, at the maximum model span
        // (100% = .12 yards), so tiny eyelids/lips cannot acquire cm-scale bumps.
        if(!pinnedOnly)skinRelief.assign(in.vertexCount,std::numeric_limits<float>::infinity());
        const auto* positions=decoded.data()+size_t(pos-elements)*in.vertexCount;
        for(const auto& e:edges){const unsigned a=unsigned(e.first>>32),b=unsigned(e.first);float squared=0;
            for(unsigned k=0;k<3;++k){const float x=positions[a][k]-positions[b][k];squared+=x*x;}
            if(!std::isfinite(squared))return false;
            if(pinnedOnly)continue;
            skinRelief[a]=std::min(skinRelief[a],squared);skinRelief[b]=std::min(skinRelief[b],squared);}
        const float peak=first.peak();if(!std::isfinite(peak))return false;
        for(auto& scale:skinRelief)scale=peak>0?std::min(1.f,.05f*std::sqrt(scale)/(.12f*peak)):1.f;
    }
    // Interior barycentric keys are private to a unique source face. Only
    // shared edges and duplicate faces need the per-sample hash lookup.
    bool uniqueFaces=false;
    if(refined){
        auto faces=triangles;for(auto& face:faces)std::sort(face.begin(),face.end());std::sort(faces.begin(),faces.end());
        uniqueFaces=std::adjacent_find(faces.begin(),faces.end())==faces.end();
    }
    std::pmr::unordered_map<Key,unsigned,Hash> vertices(&scratch);
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
    // Counts have served the seam and skin tests. Assign each edge its own
    // sample interval and keep the original boundary decision in bit zero.
    // The existing 32768-vertex cap leaves UINT16_MAX free as a sentinel.
    std::vector<uint16_t> edgeSamples;
    std::array<unsigned,3> edgeBase{};
    if(!centroid&&refined&&factor>1){
        unsigned base=0;
        if(levels.empty()){
            for(auto& e:edges){e.second=(base<<1)|unsigned(e.second!=2);base+=factor-1;}
        }else{
            // The high bit marks edges that already own a sample interval.
            for(size_t i=0;i<triangles.size();++i)for(auto* slot:edgeRefs[i]){
                if(*slot&0x80000000u)continue;
                *slot=0x80000000u|(base<<1)|unsigned(*slot!=2);
                base+=levels[i]-1;
            }
            for(auto& e:edges)e.second&=0x7fffffffu;
        }
        edgeSamples.assign(base,UINT16_MAX);
    }
    if(!uniqueFaces)vertices.reserve(std::min(capacity,extraVertices));
#else
    vertices.reserve(std::min(capacity,extraVertices));
#endif
    // An original corner has one barycentric key per source vertex.
    std::vector<unsigned> originalVertices(in.vertexCount,UINT_MAX);
    // Original skinned corners are pinned and retain the complete native
    // stride. Validate their consumed inputs once, then bypass interpolation,
    // quantization and skin merging that the native-byte copy would overwrite.
    std::vector<uint8_t> cornerChecked(byteCorners?in.vertexCount:0);
    auto validCorner=[&](unsigned vertex){
        if(cornerChecked[vertex])return true;
        for(unsigned e=0;e<elementCount&&elements[e].Stream!=0xff;++e){if(&elements[e]==weights||&elements[e]==bones)continue;
            if(!NorthlightFloatChecks::bounded<4>(decoded[size_t(e)*in.vertexCount+vertex].data()))return false;}
        const auto* p=in.streams[0].bytes.data()+size_t(vertex)*stride+weights->Offset;
        unsigned sum=0;for(unsigned k=0;k<influences;++k)sum+=p[k];if(!sum)return false;
        cornerChecked[vertex]=1;return true;
    };
    std::array<unsigned char,84> cornerPayload{};
    std::array<bool,3> triangleBoundary{};
    const unsigned cornerBytes=color?color->cornerBytes()*3:0;
    auto copyColor=[&](const std::array<unsigned,3>& t,std::array<unsigned char,84>& cornerPayload){
        for(unsigned corner=0;corner<3;++corner)for(unsigned input=0;input<color->count;++input)
            std::memcpy(cornerPayload.data()+color->offset(corner*color->count+input),in.streams[0].bytes.data()+size_t(t[corner])*stride+elements[colorElements[input]].Offset,color->inputBytes(input));
    };
    auto emit=[&](const std::array<unsigned,3>& t,const unsigned (&w)[3],unsigned original,unsigned n,
                  const std::array<unsigned char,84>& cornerPayload,const std::array<bool,3>& triangleBoundary,
                  bool singleByteSkin,auto frozen)->unsigned{
        const unsigned segments=w[0]+w[1]+w[2];
        const float bary[3]={float(w[0])/segments,float(w[1])/segments,float(w[2])/segments};
        auto* dst=out.streams[0].bytes.data()+size_t(n)*outputStride;
        if(color){
            std::memcpy(dst+colorOffset,cornerPayload.data(),cornerBytes);
            const float barycentric[]={bary[0],bary[1],bary[2]};
            std::memcpy(dst+colorOffset+cornerBytes,barycentric,sizeof barycentric);
        }
        if(byteCorners&&original!=UINT_MAX){
            if(!frozen)for(auto v:t)if(!validCorner(v))return UINT_MAX;
            const auto& normalValue=decoded[size_t(normal-elements)*in.vertexCount+original];
            const float length=terrain?1.f:std::sqrt(normalValue[0]*normalValue[0]+normalValue[1]*normalValue[1]+normalValue[2]*normalValue[2]);
            if(!std::isfinite(length)||length<1e-5f)return UINT_MAX;
            std::memcpy(dst,in.streams[0].bytes.data()+size_t(original)*stride,stride);
            const float zero[3]={};std::memcpy(dst+stride,zero,12);
            if(gpuHeight){float coordinates[2]={};for(unsigned k=0;k<3;++k)for(unsigned c=0;c<2;++c)coordinates[c]+=uv[t[k]][c]*(bary[k]);std::memcpy(dst+stride+12,coordinates,8);}
            return n;
        }
        Four direction={0,0,1,0};
        for(UINT e=0;e<elementCount&&elements[e].Stream!=0xff;++e){const auto& element=elements[e];if(&element==weights||&element==bones)continue;Four value={};
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET) && defined(__SSE2__)
            auto sum=_mm_setzero_ps();
            const auto* source=decoded.data()+size_t(e)*in.vertexCount;
            for(unsigned k=0;k<3;++k)
                sum=_mm_add_ps(sum,_mm_mul_ps(_mm_loadu_ps(source[t[k]].data()),_mm_set1_ps(bary[k])));
            const auto bits=_mm_and_si128(_mm_castps_si128(sum),_mm_set1_epi32(0x7fffffff));
            if(_mm_movemask_epi8(_mm_cmpgt_epi32(bits,_mm_set1_epi32(0x7f7fffff))))return UINT_MAX;
            _mm_storeu_ps(value.data(),sum);
            auto* p=dst+element.Offset;
            switch(element.Type){
                case D3DDECLTYPE_FLOAT1:std::memcpy(p,value.data(),4);break;
                case D3DDECLTYPE_FLOAT2:std::memcpy(p,value.data(),8);break;
                case D3DDECLTYPE_FLOAT3:std::memcpy(p,value.data(),12);break;
                case D3DDECLTYPE_FLOAT4:std::memcpy(p,value.data(),16);break;
                default:if(!encode(p,element.Type,value))return UINT_MAX;
            }
#else
            for(unsigned k=0;k<3;++k){const auto& a=decoded[size_t(e)*in.vertexCount+t[k]];for(unsigned c=0;c<4;++c)value[c]+=a[c]*(bary[k]);}
            for(float v:value)if(!std::isfinite(v))return UINT_MAX;
            if(!encode(dst+element.Offset,element.Type,value))return UINT_MAX;
#endif
            if(&element==normal&&!terrain)direction=value;
        }
        if(!normal&&!terrain){direction={};for(unsigned k=0;k<3;++k)for(unsigned c=0;c<3;++c)direction[c]+=faceNormals[t[k]][c]*(bary[k]);}
        if(bones&&!weights){unsigned k=w[1]>w[0]?1:0;if(w[2]>w[k])k=2;Four ids;if(!NorthlightActorDeformation::decodeElement(in.streams[0].bytes.data()+size_t(t[k])*stride+bones->Offset,bones->Type,ids)||!encode(dst+bones->Offset,bones->Type,ids))return UINT_MAX;}
        if(!influences){unsigned k=w[1]>w[0]?1:0;if(w[2]>w[k])k=2;for(auto* e:{weights,bones})if(e)std::memcpy(dst+e->Offset,in.streams[0].bytes.data()+size_t(t[k])*stride+e->Offset,NorthlightDrawSnapshot::declarationBytes(e->Type));}
        if(influences&&weights&&bones){
        if(singleByteSkin){
            // Identical one-bone corners normalize to unit weight for every
            // barycentric sample, including the factor-three centroid fan.
            const unsigned char unit[]={255,0,0,0};std::memcpy(dst+weights->Offset,unit,4);
            std::memcpy(dst+bones->Offset,in.streams[0].bytes.data()+size_t(t[0])*stride+bones->Offset,4);
        }else{unsigned ids[12]={},used=0;float merged[12]={};
            for(unsigned k=0;k<3;++k){if(!frozen&&!skin(t[k]))return UINT_MAX;
                const auto& ws=decoded[size_t(weights-elements)*in.vertexCount+t[k]];const auto& bs=decoded[size_t(bones-elements)*in.vertexCount+t[k]];
                for(unsigned c=0;c<influences;++c){const unsigned id=unsigned(bs[c]);unsigned j=0;while(j<used&&ids[j]!=id)++j;if(j==used)ids[used++]=id;merged[j]+=ws[c]*(bary[k]);}}
            for(unsigned a=0;a<std::min(used,influences);++a)for(unsigned b=a+1;b<used;++b)if(merged[b]>merged[a]){std::swap(merged[a],merged[b]);std::swap(ids[a],ids[b]);}
            Four ws={},bs={};float total=0;for(unsigned a=0;a<std::min(used,influences);++a)total+=merged[a];if(total<=1e-8f)return UINT_MAX;
            for(unsigned a=0;a<std::min(used,influences);++a){ws[a]=merged[a]/total;bs[a]=float(ids[a]);}if(!encode(dst+weights->Offset,weights->Type,ws)||!encode(dst+bones->Offset,bones->Type,bs))return UINT_MAX;
            if(weights->Type==D3DDECLTYPE_UBYTE4N){unsigned sum=0;float fraction[4];for(unsigned a=0;a<4;++a){unsigned n=unsigned(std::floor(ws[a]*255));dst[weights->Offset+a]=uint8_t(n);sum+=n;fraction[a]=ws[a]*255-n;}
                while(sum<255){unsigned a=unsigned(std::max_element(fraction,fraction+4)-fraction);++dst[weights->Offset+a];fraction[a]=-1;++sum;}}
        }
        }
        bool pinned=false;for(unsigned k=0;k<3;++k){if(w[k]==segments&&(boundary[t[k]]||influences))pinned=true;if(!w[k]&&triangleBoundary[k])pinned=true;
            if(w[k]==segments)std::memcpy(dst,in.streams[0].bytes.data()+size_t(t[k])*stride,stride);}
        float u=0,v=0,u1=0,v1=0,b=0;for(unsigned k=0;k<3;++k){float weight=bary[k];u+=uv[t[k]][0]*weight;v+=uv[t[k]][1]*weight;if(uv1){u1+=(*uv1)[t[k]][0]*weight;v1+=(*uv1)[t[k]][1]*weight;}if(blend)b+=(*blend)[t[k]]*weight;}
        float h=.5f;if(!gpuHeight&&!pinned){h=first.sample(u,v,clampU,clampV);if(second&&uv1&&blend)h=second->sample(u1,v1,clampU,clampV)*(1-std::clamp(b,0.f,1.f))+h*std::clamp(b,0.f,1.f);}
        const float length=std::sqrt(direction[0]*direction[0]+direction[1]*direction[1]+direction[2]*direction[2]);if(!std::isfinite(length)||length<1e-5f)return UINT_MAX;
        // Skinned eye shells and facial UV seams must keep their native shape.
        // Taper through the first triangle ring; an all-boundary triangle has
        // no safe interior to inflate. Normal-map detail remains independent.
        float relief=1;if(influences&&bones){relief=0;for(unsigned k=0;k<3;++k)if(!boundary[t[k]])relief+=bary[k]*skinRelief[t[k]];}
        // Original skinned vertices are pinned too. Approach every pin
        // continuously; an isolated zero otherwise makes sharper dimples as
        // subdivision increases. This mask agrees across shared edges and
        // reaches one at the triangle center, independently of subdivision.
        if(influences&&bones){const float a=bary[0],b=bary[1],c=bary[2];relief*=3*(a*b+b*c+c*a);}
        float delta[3];for(unsigned k=0;k<3;++k)delta[k]=pinned?0:relief*(gpuHeight?1.f:h-.5f)*direction[k]/length;std::memcpy(dst+stride,delta,12);
        if(gpuHeight){const float coordinates[]={u,v};std::memcpy(dst+stride+12,coordinates,8);}return n;
    };
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET) && defined(__SSE2__)
    // Assign shared vertices on the owner in native order. The first face
    // determines the seam mask and WMO colour, even across reversed edges.
    // 13 bits for the face, three for seams and one byte for each coordinate.
    constexpr size_t grain=768;
    const size_t interiors=centroid?triangles.size():triangles.size()*(factor-1)*(factor-2)/2;
    const size_t uniqueLimit=levels.empty()?in.vertexCount+edgeSamples.size()+interiors:capacity;
    std::vector<uint32_t> samples;
    const bool stageSkin=byteCorners&&extraVertices>=2*grain;
    if(jobs&&jobs->workers()&&((!bones&&!weights)||stageSkin)&&std::min(capacity,uniqueLimit)>=2*grain&&triangles.size()<=8192){
        try{samples.reserve(capacity);}catch(const std::bad_alloc&){}
    }
    const bool staged=samples.capacity()>=capacity;
    unsigned face=0;
    bool skinReady=false;
#endif
    bool singleByteSkin=false;
    auto vertex=[&](const std::array<unsigned,3>& t,unsigned i,unsigned j)->unsigned{
        const unsigned w[3]={factor-i-j,i,j};
        const unsigned original=w[0]==factor?t[0]:w[1]==factor?t[1]:w[2]==factor?t[2]:UINT_MAX;
        if(original!=UINT_MAX){
            auto& known=originalVertices[original];if(known!=UINT_MAX)return known;
            if(out.vertexCount>=32768)return UINT_MAX;known=out.vertexCount;
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
        }else if(!w[0]||!w[1]||!w[2]){
            // A non-corner edge sample has exactly two positive weights.
            // Index it by the higher numbered endpoint's weight, so opposite
            // windings share both the vertex and its first-written payload.
            const unsigned k=!w[0]?0:!w[1]?1:2,a=(k+1)%3,b=(k+2)%3;
            auto& known=edgeSamples[edgeBase[k]+w[t[a]>t[b]?a:b]-1];
            if(known!=UINT16_MAX)return known;
            if(out.vertexCount>=32768)return UINT_MAX;
            known=uint16_t(out.vertexCount);
        }else if(!uniqueFaces){
#else
        }else if(!uniqueFaces||!w[0]||!w[1]||!w[2]){
#endif
            std::array<std::pair<unsigned,unsigned>,3> sorted;
            for(unsigned k=0;k<3;++k)sorted[k]={w[k]?t[k]:UINT_MAX,w[k]};std::sort(sorted.begin(),sorted.end());
            Key key;for(unsigned k=0;k<3;++k){key.v[k*2]=sorted[k].first;key.v[k*2+1]=sorted[k].second;}
            if(out.vertexCount>=32768){auto found=vertices.find(key);return found!=vertices.end()?found->second:UINT_MAX;}
            const auto inserted=vertices.try_emplace(key,out.vertexCount);if(!inserted.second)return inserted.first->second;
        }
        if(out.vertexCount>=32768)return UINT_MAX;
        const unsigned n=out.vertexCount++;
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET) && defined(__SSE2__)
        if(staged){
            // Preserve first-use validation. Duplicate samples, unreferenced
            // vertices and pinned-only faces must not force a skin decode.
            if(byteCorners){
                if(original!=UINT_MAX){
                    for(auto v:t)if(!validCorner(v))return UINT_MAX;
                }else if(!singleByteSkin&&!skinReady){
                    for(auto v:t)if(!skin(v))return UINT_MAX;
                    skinReady=true;
                }
            }
            samples.push_back(face|(i<<8)|j);return n;
        }
#endif
        out.streams[0].bytes.resize(size_t(out.vertexCount)*outputStride);
        return emit(t,w,original,n,cornerPayload,triangleBoundary,singleByteSkin,std::false_type{});
    };
    auto singleBone=[&](size_t ti){
        if(byteCorners&&rigid[ti]&&(weights->Offset+4<=bones->Offset||bones->Offset+4<=weights->Offset)){
            const auto* p=in.streams[0].bytes.data()+size_t(triangles[ti][0])*stride;
            return p[weights->Offset]&&!p[weights->Offset+1]&&!p[weights->Offset+2]&&!p[weights->Offset+3]&&
                !p[bones->Offset+1]&&!p[bones->Offset+2]&&!p[bones->Offset+3];
        }
        return false;
    };
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET) && defined(__SSE2__)
    // All corners are pinned on meshes with no refinable face. The native
    // vertex bytes, the zero relief and the original triangle order suffice.
    // Keep the same first-use validation and barycentric texture coordinates.
    if(pinnedOnly){
        out.indices.resize(triangles.size()*3);
        auto* write=out.indices.data();
        for(const auto& t:triangles)for(unsigned k=0;k<3;++k){
            auto& index=originalVertices[t[k]];
            if(index==UINT_MAX){
                const unsigned w[]={k==0?factor:0,k==1?factor:0,k==2?factor:0};
                index=out.vertexCount++;
                out.streams[0].bytes.resize(size_t(out.vertexCount)*outputStride);
                if(emit(t,w,t[k],index,cornerPayload,triangleBoundary,false,std::false_type{})==UINT_MAX){
                    out={};return false;
                }
            }
            *write++=index;
        }
        out.primitiveCount=unsigned(triangles.size());return true;
    }
#endif
    std::array<std::array<unsigned,129>,129> rows;
    for(size_t ti=0;ti<triangles.size();++ti){auto t=triangles[ti];
        if(!levels.empty())factor=levels[ti];
        singleByteSkin=singleBone(ti);
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET) && defined(__SSE2__)
        skinReady=false;
#endif
        for(unsigned k=0;k<3;++k){
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
            const auto value=*edgeRefs[ti][k];
            edgeBase[k]=value>>1;
            triangleBoundary[k]=edgeSamples.empty()?value!=2:value&1;
#else
            triangleBoundary[k]=edges[edge(t[(k+1)%3],t[(k+2)%3])]!=2;
#endif
        }
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET) && defined(__SSE2__)
        if(staged)face=(unsigned(ti)<<19)|(unsigned(triangleBoundary[0])<<16)|
            (unsigned(triangleBoundary[1])<<17)|(unsigned(triangleBoundary[2])<<18);
        else
#endif
        if(color)copyColor(t,cornerPayload);
        const bool subdivide=refines(ti);
        if(centroid||!subdivide){unsigned a=vertex(t,0,0),b=vertex(t,factor,0),c=vertex(t,0,factor);if(a==UINT_MAX||b==UINT_MAX||c==UINT_MAX){out={};return false;}
            if(!subdivide)out.indices.insert(out.indices.end(),{a,b,c});
            else{unsigned center=vertex(t,1,1);if(center==UINT_MAX){out={};return false;}out.indices.insert(out.indices.end(),{a,b,center,b,c,center,c,a,center});}continue;}
        for(unsigned i=0;i<=factor;++i)for(unsigned j=0;j<=factor-i;++j){unsigned v=vertex(t,i,j);if(v==UINT_MAX){out={};return false;}rows[i][j]=v;}
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
        const auto start=out.indices.size();
        out.indices.resize(start+3*factor*factor);
        auto* write=out.indices.data()+start;
        for(unsigned i=0;i<factor;++i)for(unsigned j=0;j<factor-i;++j){
            *write++=rows[i][j];*write++=rows[i+1][j];*write++=rows[i][j+1];
            if(j+1<factor-i){*write++=rows[i+1][j];*write++=rows[i+1][j+1];*write++=rows[i][j+1];}
        }
#else
        for(unsigned i=0;i<factor;++i)for(unsigned j=0;j<factor-i;++j){out.indices.insert(out.indices.end(),{rows[i][j],rows[i+1][j],rows[i][j+1]});if(j+1<factor-i)out.indices.insert(out.indices.end(),{rows[i+1][j],rows[i+1][j+1],rows[i][j+1]});}
#endif
    }
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET) && defined(__SSE2__)
    if(staged){
        // No skin validation, allocation or topology mutations in a job.
        // Each range owns complete vertex records and is safe to retry.
        out.streams[0].bytes.resize(size_t(out.vertexCount)*outputStride);
        std::atomic<bool> failed{false};
        NorthlightJobs::parallelFloatRanges(*jobs,samples.size(),grain,[&](size_t first,size_t end){
            unsigned last=UINT_MAX;bool single=false;
            std::array<unsigned char,84> payload{};
            for(size_t n=first;n<end;++n){
                const auto key=samples[n];
                const unsigned ti=key>>19,i=(key>>8)&255u,j=key&255u;
                const auto& t=triangles[ti];
                if(ti!=last){if(color)copyColor(t,payload);single=singleBone(ti);last=ti;}
                const std::array<bool,3> seam{bool(key&65536),bool(key&131072),bool(key&262144)};
                const unsigned segments=levels.empty()?factor:levels[ti];
                const unsigned w[3]={segments-i-j,i,j};
                const unsigned original=w[0]==segments?t[0]:w[1]==segments?t[1]:w[2]==segments?t[2]:UINT_MAX;
                if(emit(t,w,original,unsigned(n),payload,seam,single,std::true_type{})==UINT_MAX){failed.store(true,std::memory_order_relaxed);break;}
            }
        });
        if(failed.load(std::memory_order_relaxed)){out={};return false;}
    }
#endif
    out.primitiveCount=unsigned(out.indices.size()/3);return true;
}
} // namespace NorthlightDisplacementGeometry
