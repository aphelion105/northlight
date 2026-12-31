#pragma once
#include "point_shadow_clip.h"
#include "replay_bounds.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace NorthlightPointShadow {
// A large indoor mesh can enclose a lamp without any of its triangles
// reaching the lamp. Partition the immutable source once, then transform
// the occupied boxes once per capture. Draws remain whole and in order.
class RigidClusters {
    using Mesh=NorthlightDrawSnapshot::Mesh;
    using Program=NorthlightActorDeformation::Program;
    static constexpr size_t SourceLimit=128,BoxLimit=4096,VertexLimit=16384;
    struct Local {
        float limits[8];
        void add(const float (&p)[3][3],bool first){
            if(first){
                for(unsigned k=0;k<3;++k)limits[k]=limits[k+4]=p[0][k];
                limits[3]=limits[7]=1.f;
            }
            for(const auto& v:p)for(unsigned k=0;k<3;++k){
                limits[k]=std::min(limits[k],v[k]);limits[k+4]=std::max(limits[k+4],v[k]);
            }
        }
        void include(const Local& other){
            for(unsigned k=0;k<3;++k){
                limits[k]=std::min(limits[k],other.limits[k]);
                limits[k+4]=std::max(limits[k+4],other.limits[k+4]);
            }
        }
    };
    struct Source {
        std::weak_ptr<const Mesh> owner;
        const Mesh* key=nullptr;
        std::array<Local,64> boxes;
        unsigned count=0,grid=0;
        uint64_t lastUsed=0;

        bool build(const Mesh& mesh){
            const auto& stream=mesh.streams[0];
            float low[3],high[3],scale[3];
            if(!NorthlightPositionBounds::scanPositions(stream.bytes.data(),mesh.vertexCount,stream.stride,low,high))return false;
            for(unsigned k=0;k<3;++k){
                if(!(low[k]>=-1.e6f&&high[k]<=1.e6f))return false;
                scale[k]=4.f/std::max(.001f,high[k]-low[k]);
            }
            // Only the centroid chooses the cell. All three vertices extend
            // its bounds, even if an edge crosses every cell of the grid.
            unsigned char cells[64]={};
            // A single cell of an extensive structure can enclose an entire
            // room. Use the spare cells for a second, independent cover in
            // index order. Build both during the same bounded source scan.
            std::array<Local,64> ordered;
            const size_t step=3*std::max<size_t>(16,(mesh.primitiveCount+63)/64);
            unsigned runs=0;
            for(size_t t=0;t<mesh.indices.size();t+=3){
                float p[3][3];
                for(unsigned j=0;j<3;++j){
                    const auto v=mesh.indices[t+j];
                    if(v>=mesh.vertexCount)return false;
                    std::memcpy(p[j],stream.bytes.data()+size_t(v)*stream.stride,12);
                }
                unsigned cell=0;
                for(unsigned k=0;k<3;++k){
                    const float mid=(p[0][k]+p[1][k]+p[2][k])/3.f;
                    cell=4*cell+unsigned(std::clamp((mid-low[k])*scale[k],0.f,3.f));
                }
                const bool first=!cells[cell];
                if(first)cells[cell]=static_cast<unsigned char>(++count);
                boxes[cells[cell]-1].add(p,first);
                const bool start=t==runs*step;
                if(start)++runs;
                ordered[runs-1].add(p,start);
            }
            grid=count;
            const size_t spare=boxes.size()-count;
            if(spare>1&&runs>1){
                const size_t merge=(runs+spare-1)/spare;
                for(size_t j=0;j<runs;j+=merge){
                    auto& b=boxes[count++];b=ordered[j];
                    for(size_t k=j+1;k<std::min<size_t>(runs,j+merge);++k)b.include(ordered[k]);
                }
            }
            return count>1;
        }
    };
    struct Range {unsigned first=~0u,grid=0,count=0;};
    std::vector<Source> sources_;
    std::vector<Range> ranges_;
    std::vector<FaceClip::PreparedBounds> world_;
    size_t vertices_=0,indices_=0,packets_=0;
    uint64_t capture_=0;
    bool ready_=false;

    static bool supported(const Program& p,const D3DVERTEXELEMENT9* layout,UINT count){
        const auto& k=p.kernel;
        if(!k.valid||!k.rigidMove||k.ops.size()!=p.operations.size()||p.skinned||k.inputMask!=1||
           p.inputs.size()!=1||p.inputs[0].reg||p.inputs[0].usage!=D3DDECLUSAGE_POSITION||p.inputs[0].index||!layout)return false;
        bool unit=false,found=false;
        for(const auto& d:p.definitions){
            if(!d.reg){if(unit||d.value[0]!=1.f)return false;unit=true;}
            if(d.reg>=31&&d.reg<=33)return false;
        }
        for(UINT i=0;i<count&&layout[i].Stream!=0xff;++i){
            const auto& e=layout[i];if(e.Usage!=D3DDECLUSAGE_POSITION||e.UsageIndex)continue;
            if(found||e.Stream||e.Offset||e.Type!=D3DDECLTYPE_FLOAT3||e.Method!=D3DDECLMETHOD_DEFAULT)return false;
            found=true;
        }
        return unit&&found;
    }
    const Source* source(const std::shared_ptr<const Mesh>& mesh){
        Source* free=nullptr;
        Source* idle=nullptr;
        for(auto& s:sources_){
            if(s.key==mesh.get()&&!s.owner.expired()){s.lastUsed=capture_;return &s;}
            if(!free&&s.owner.expired())free=&s;
            // The world cache can retain an entire previous room. Protect
            // this capture and the preceding one against churn.
            if(capture_-s.lastUsed>1&&(!idle||s.lastUsed<idle->lastUsed))idle=&s;
        }
        if(mesh->indices.size()>IndexLimit-indices_||mesh->vertexCount>VertexLimit-vertices_)return nullptr;
        if(!free&&sources_.size()>=SourceLimit)free=idle;
        if(!free){
            if(sources_.size()>=SourceLimit)return nullptr;
            sources_.emplace_back();free=&sources_.back();
        }
        indices_+=mesh->indices.size();vertices_+=mesh->vertexCount;
        free->key=mesh.get();free->owner=mesh;free->count=0;free->lastUsed=capture_;
        if(!free->build(*mesh))free->count=0;
        return free;
    }
public:
    static constexpr size_t IndexLimit=32768;
    size_t scannedIndices()const{return indices_;}
    void invalidate(){ready_=false;}
    void release(){*this=RigidClusters{};}
    bool begin(size_t packets){
        if(ready_)return false;
        ready_=true;indices_=vertices_=0;++capture_;
        ranges_.clear();world_.clear();
        packets_=packets<=4096?packets:0;
        try{ranges_.resize(packets_);}catch(const std::bad_alloc&){packets_=0;}
        return packets_!=0;
    }
    // Called on the submitting thread only after broad-phase rejection.
    // Remember failed and unsupported attempts as well as successful ones.
    bool firstVisit(size_t packet){
        if(!ready_||packet>=packets_||ranges_[packet].first!=~0u)return false;
        ranges_[packet].first=0;
        return true;
    }
    bool add(size_t packet,const std::shared_ptr<const Mesh>& mesh,const Program& p,
             const D3DVERTEXELEMENT9* layout,UINT count,const float* constants,const float* inverse){
        if(!ready_||packet>=packets_||!mesh||!constants||!inverse||!mesh->indexed||!mesh->vertexCount||
           mesh->topology!=D3DPT_TRIANGLELIST||mesh->primitiveCount<2||3ull*mesh->primitiveCount!=mesh->indices.size()||
           mesh->streams[0].stride<12||uint64_t(mesh->vertexCount)*mesh->streams[0].stride>mesh->streams[0].bytes.size()||
           !supported(p,layout,count))return false;
        if(sources_.empty())try{
            sources_.reserve(SourceLimit);world_.reserve(BoxLimit);
        }catch(const std::bad_alloc&){packets_=0;return false;}
        const auto* local=source(mesh);
        if(!local||!local->count||world_.size()+local->count>BoxLimit)return false;
        const auto first=unsigned(world_.size());
        for(unsigned j=0;j<local->count;++j){
            NorthlightReplayBounds::Bounds box;
            if(!NorthlightReplayBounds::EnvelopeCache::rigidWorldBox(local->boxes[j].limits,constants+31*4,inverse,box)){
                while(world_.size()>first)world_.pop_back();
                return false;
            }
            world_.emplace_back(box.low,box.high,true);
        }
        ranges_[packet]={first,local->grid,local->count};return true;
    }
    unsigned mask(size_t packet,const FaceClip& clip,unsigned requested)const{
        if(!ready_||packet>=ranges_.size()||!ranges_[packet].count)return requested;
        const auto range=ranges_[packet];
        unsigned found=0;
        for(unsigned j=0;j<range.grid&&found!=requested;++j)
            found|=clip.mask(world_[range.first+j],requested&~found);
        if(!found||range.grid==range.count)return found;
        // Every triangle belongs to both covers. Either can reject a face.
        unsigned kept=0;
        for(unsigned j=range.grid;j<range.count&&kept!=found;++j)
            kept|=clip.mask(world_[range.first+j],found&~kept);
        return kept;
    }
};
}
