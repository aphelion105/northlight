#pragma once
#include "probe_activation.h"
#include "probe_texels.h"
#include "probe_blend.h"
#include "probe_local_visibility.h"
#include <cstddef>
#include <cstring>
#include <limits>

namespace NorthlightProbeUpload {
using NorthlightProbeTexels::Texel;

inline Texel moment(const NorthlightGI::ProbeAtlasEntry& entry,unsigned axis,float start){
    const auto& m=entry.probe.moments[axis];
    return {m.mean,m.meanSquare,entry.occupied&&entry.probe.valid?1.f:0.f,start};
}
inline Texel key(const NorthlightGI::ProbeAtlasEntry& entry,float activation){
    return {float(entry.key.x),float(entry.key.y),float(entry.key.z),activation};
}

struct DirtyRect {
    unsigned left=0,top=0,right=0,bottom=0;
    unsigned width()const{return right-left;}
    unsigned texels()const{return width()*(bottom-top);}
    void include(unsigned x,unsigned y,unsigned side=1){
        left=std::min(left,x);top=std::min(top,y);
        right=std::max(right,x+side);bottom=std::max(bottom,y+side);
    }
};

// Bound the number of transfers even for a scattered solver publication.
// Layer::patch interleaves up to six planes of one slot before the next.
struct PatchRows {
    static constexpr unsigned Limit=16;
    DirtyRect row[Limit]{};
    unsigned count=0,texels=0;

    bool overflow()const{return count>Limit;}
    void add(unsigned x,unsigned y,unsigned side=1,unsigned planes=1){
        if(overflow())return;
        texels+=side*side;
        for(unsigned i=count;i&&count-i<planes;--i){
            auto& r=row[i-1];
            if(r.top==y&&r.right==x){r.right+=side;return;}
        }
        if(++count<=Limit)row[count-1]={x,y,x+side,y+side};
    }
};

// Managed textures and persistent staging preserve the last uploaded texels.
class LocalVisibilityMirror {
    using Tile=NorthlightGI::ProbeLocalVisibility;
    using Atlas=std::vector<NorthlightGI::ProbeAtlasEntry>;
    static constexpr unsigned Side=Tile::Side;
    std::vector<uint64_t> identities_;
    bool ready_=false;

    static const Tile* payload(const NorthlightGI::ProbeAtlasEntry& e){
        return e.occupied&&e.probe.valid?e.probe.localVisibility.get():nullptr;
    }
    static uint64_t identity(const Tile* p){return p?p->identity():0;}

public:
    using Dirty=DirtyRect;
    void reset(){identities_.clear();ready_=false;}
    bool prepare(size_t count){
        if(identities_.size()==count)return true;
        try{identities_.assign(count,0);ready_=false;return true;}catch(const std::bad_alloc&){return false;}
    }
    bool changed(const Atlas& primary,const Atlas& secondary={})const{
        if(!ready_||identities_.size()!=primary.size()+secondary.size())return true;
        size_t slot=0;
        for(const auto* bank:{&primary,&secondary})
            for(const auto& entry:*bank)if(identities_[slot++]!=identity(payload(entry)))return true;
        return false;
    }
    Dirty write(void* bits,size_t pitch,unsigned n,const Atlas& primary,unsigned layers=1,const Atlas& secondary={},
                const std::vector<unsigned>* changedSlots=nullptr,PatchRows* rows=nullptr){
        const auto layout=NorthlightGI::LocalProbeVisibility::atlas(n,layers);
        Dirty dirty{layout.width,layout.height,0,0};
        constexpr Tile::Texel missing={0,0,0,Tile::Missing};
        auto* pixels=static_cast<char*>(bits);
        if(!ready_){
            for(unsigned y=0;y<layout.height;++y)for(unsigned x=0;x<layout.width;++x)
                std::memcpy(pixels+y*pitch+x*sizeof(missing),missing.data(),sizeof(missing));
            dirty={0,0,layout.width,layout.height};
        }
        auto writeTile=[&](size_t i,const NorthlightGI::ProbeAtlasEntry& entry){
            const auto* p=payload(entry);
            const auto next=identity(p);
            if(ready_?next==identities_[i]:!p)return;
            const unsigned x=unsigned(i%layout.columns)*Side,y=unsigned(i/layout.columns)*Side;
            bool tileChanged=false;
            for(unsigned row=0;row<Side;++row){
                std::array<Tile::Texel,Side> texels;
                for(unsigned col=0;col<Side;++col)texels[col]=p?p->texel(row*Side+col):missing;
                auto* target=pixels+(y+row)*pitch+x*sizeof(missing);
                // A fresh object can still contain the same packed planes.
#if defined(__SSE2__) || defined(_M_X64)
                // Two overlapping 48-byte comparisons cover the complete
                // nine-texel row without reading into the following tile.
                static_assert(sizeof(texels)==72&&sizeof(Tile::Texel)==8);
                if(ready_&&NorthlightProbeBlend::sameCoefficients(target,texels.data())&&
                   NorthlightProbeBlend::sameCoefficients(target+24,texels.data()+3))continue;
#else
                if(ready_&&!std::memcmp(target,texels.data(),sizeof(texels)))continue;
#endif
                std::memcpy(target,texels.data(),sizeof(texels));
                tileChanged=true;
            }
            if(tileChanged){
                dirty.include(x,y,Side);
                if(rows&&ready_)rows->add(x,y,Side);
            }
            identities_[i]=next;
        };
        if(ready_&&changedSlots){
            for(unsigned i:*changedSlots)
                writeTile(i,i<primary.size()?primary[i]:secondary[i-primary.size()]);
        }else{
            size_t slot=0;
            for(const auto* bank:{&primary,&secondary})
                for(const auto& entry:*bank)writeTile(slot++,entry);
        }
        ready_=true;return dirty;
    }
    void accountMemory(NorthlightMemoryFootprint::Counter& memory)const{
        memory.vector(NorthlightMemoryFootprint::Probes,identities_);
    }
};
// Match the shader's x+z*n, y atlas layout. Specialize outside the texel loop
// so every texel writes just its own channel, with no runtime channel tests.
template<unsigned Channel,bool KnownValid=false,int PreviousMode=-1,bool BlendValid=false,bool Contiguous=false>
void write(void* bits,std::size_t pitch,unsigned n,
           const std::vector<NorthlightGI::ProbeAtlasEntry>& atlas,
           const NorthlightProbeBlend::Mirror& blend,NorthlightProbeActivation& activation,
           float now,bool hasPrevious){
    static_assert(Channel<5);
    // Independent SH targets and the validated activation path read atlas entries contiguously.
    // The checked fallback keeps its original order if it throws partway through.
    for(unsigned major=0;major<n;++major)for(unsigned minor=0;minor<n;++minor){
        const unsigned y=((Channel<3&&Contiguous)||(Channel==4&&KnownValid))?minor:major;
        const unsigned z=((Channel<3&&Contiguous)||(Channel==4&&KnownValid))?major:minor;
        auto* row=reinterpret_cast<float*>(static_cast<char*>(bits)+y*pitch)+z*n*4;
        const std::size_t base=(std::size_t(z)*n+y)*n;
        for(unsigned x=0;x<n;++x){
            const auto& entry=atlas[base+x];const auto& p=entry.probe;float* dst=row+x*4;
            if constexpr(Channel<3){
                if constexpr(Contiguous){
                    const auto texel=NorthlightProbeTexels::coefficients<Channel>(p);
                    std::memcpy(dst,texel.data(),sizeof texel);
                }else{
                    // The checked path permits an output overlapping the source.
                    for(unsigned k=0;k<4;++k)dst[k]=NorthlightProbeTexels::component<Channel>(p.sh[k]);
                }
            }else if constexpr(Channel==3){
                const float start=(PreviousMode<0?hasPrevious:PreviousMode!=0)?(BlendValid?blend.startKnownValid(base+x):blend.start(base+x)):NorthlightProbeBlend::None;
                for(unsigned axis=0;axis<6;++axis){
                    const auto texel=moment(entry,axis,start);
                    std::memcpy(reinterpret_cast<char*>(dst)+axis*n*pitch,texel.data(),sizeof texel);
                }
            }else{
                const auto texel=key(entry,KnownValid?activation.updateKnownValid(base+x,entry,now):activation.update(base+x,entry,now));
                std::memcpy(dst,texel.data(),sizeof texel);
            }
        }
    }
}
inline void write(unsigned channel,void* bits,std::size_t pitch,unsigned n,
                  const std::vector<NorthlightGI::ProbeAtlasEntry>& atlas,
                  const NorthlightProbeBlend::Mirror& blend,NorthlightProbeActivation& activation,
                  float now,bool hasPrevious,bool independentTarget=false){
    switch(channel){
    case 0:if(independentTarget)write<0,false,-1,false,true>(bits,pitch,n,atlas,blend,activation,now,hasPrevious);else write<0>(bits,pitch,n,atlas,blend,activation,now,hasPrevious);break;
    case 1:if(independentTarget)write<1,false,-1,false,true>(bits,pitch,n,atlas,blend,activation,now,hasPrevious);else write<1>(bits,pitch,n,atlas,blend,activation,now,hasPrevious);break;
    case 2:if(independentTarget)write<2,false,-1,false,true>(bits,pitch,n,atlas,blend,activation,now,hasPrevious);else write<2>(bits,pitch,n,atlas,blend,activation,now,hasPrevious);break;
    case 3:
        if(hasPrevious&&n&&std::size_t(n)<=std::numeric_limits<std::size_t>::max()/n/n&&blend.covers(std::size_t(n)*n*n)){
            if(independentTarget)write<3,false,1,true,true>(bits,pitch,n,atlas,blend,activation,now,hasPrevious);
            else write<3,false,1,true>(bits,pitch,n,atlas,blend,activation,now,hasPrevious);
        }else if(hasPrevious)write<3,false,1>(bits,pitch,n,atlas,blend,activation,now,hasPrevious);
        else if(independentTarget)write<3,false,0,false,true>(bits,pitch,n,atlas,blend,activation,now,hasPrevious);
        else write<3,false,0>(bits,pitch,n,atlas,blend,activation,now,hasPrevious);
        break;
    case 4:if(n&&std::size_t(n)<=std::numeric_limits<std::size_t>::max()/n/n&&activation.covers(std::size_t(n)*n*n))write<4,true>(bits,pitch,n,atlas,blend,activation,now,hasPrevious);else write<4,false>(bits,pitch,n,atlas,blend,activation,now,hasPrevious);break;
    }
}
template<bool KnownValid> void previousImpl(void* bits,std::size_t pitch,unsigned n,const NorthlightProbeBlend::Mirror& blend){
    for(unsigned y=0;y<n;++y)for(unsigned z=0;z<n;++z){
        auto* row=reinterpret_cast<float*>(static_cast<char*>(bits)+y*pitch)+z*n*4;
        const std::size_t base=(std::size_t(z)*n+y)*n;
        for(unsigned x=0;x<n;++x){
            const float* source=KnownValid?blend.previousKnownValid(base+x):blend.previous(base+x);
            for(unsigned c=0;c<3;++c)std::memcpy(row+x*4+c*n*n*4,source+c*4,4*sizeof(float));
        }
    }
}
inline void previous(void* bits,std::size_t pitch,unsigned n,const NorthlightProbeBlend::Mirror& blend){
    if(n&&std::size_t(n)<=std::numeric_limits<std::size_t>::max()/n/n&&blend.covers(std::size_t(n)*n*n))previousImpl<true>(bits,pitch,n,blend);
    else previousImpl<false>(bits,pitch,n,blend);
}
} // namespace NorthlightProbeUpload
