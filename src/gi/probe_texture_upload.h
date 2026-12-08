#pragma once
#include "probe_activation.h"
#include "probe_blend.h"
#include "probe_local_visibility.h"
#include <cstddef>
#include <cstring>
#include <limits>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace NorthlightProbeUpload {
// The managed texture already preserves the last uploaded texels.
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
    struct Dirty {unsigned left=0,top=0,right=0,bottom=0;};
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
    Dirty write(void* bits,size_t pitch,unsigned n,const Atlas& primary,unsigned layers=1,const Atlas& secondary={}){
        const auto layout=NorthlightGI::LocalProbeVisibility::atlas(n,layers);
        Dirty dirty{layout.width,layout.height,0,0};
        constexpr Tile::Texel missing={0,0,0,Tile::Missing};
        auto* pixels=static_cast<char*>(bits);
        if(!ready_){
            for(unsigned y=0;y<layout.height;++y)for(unsigned x=0;x<layout.width;++x)
                std::memcpy(pixels+y*pitch+x*sizeof(missing),missing.data(),sizeof(missing));
            dirty={0,0,layout.width,layout.height};
        }
        size_t slot=0;
        for(const auto* bank:{&primary,&secondary})for(const auto& entry:*bank){
            const size_t i=slot++;
            const auto* p=payload(entry);
            const auto next=identity(p);
            if(ready_?next==identities_[i]:!p)continue;
            const unsigned x=unsigned(i%layout.columns)*Side,y=unsigned(i/layout.columns)*Side;
            bool tileChanged=false;
            for(unsigned row=0;row<Side;++row){
                std::array<Tile::Texel,Side> texels;
                for(unsigned col=0;col<Side;++col)texels[col]=p?p->texel(row*Side+col):missing;
                auto* target=pixels+(y+row)*pitch+x*sizeof(missing);
                // A fresh object can still contain the same packed planes.
                if(ready_&&!std::memcmp(target,texels.data(),sizeof(texels)))continue;
                std::memcpy(target,texels.data(),sizeof(texels));
                tileChanged=true;
            }
            if(tileChanged){
                dirty.left=std::min(dirty.left,x);dirty.top=std::min(dirty.top,y);
                dirty.right=std::max(dirty.right,x+Side);dirty.bottom=std::max(dirty.bottom,y+Side);
            }
            identities_[i]=next;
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
#if defined(__SSE2__)
                // The independent target cannot alias the atlas: load the complete texel before one unaligned store.
                if constexpr(Contiguous){
                    if constexpr(Channel==0)_mm_storeu_ps(dst,_mm_set_ps(p.sh[3].x,p.sh[2].x,p.sh[1].x,p.sh[0].x));
                    else if constexpr(Channel==1)_mm_storeu_ps(dst,_mm_set_ps(p.sh[3].y,p.sh[2].y,p.sh[1].y,p.sh[0].y));
                    else _mm_storeu_ps(dst,_mm_set_ps(p.sh[3].z,p.sh[2].z,p.sh[1].z,p.sh[0].z));
                }else
#endif
                for(unsigned k=0;k<4;++k){
                    if constexpr(Channel==0)dst[k]=p.sh[k].x;
                    else if constexpr(Channel==1)dst[k]=p.sh[k].y;
                    else dst[k]=p.sh[k].z;
                }
            }else if constexpr(Channel==3){
                const float valid=entry.occupied&&p.valid?1.f:0.f;
                const float start=(PreviousMode<0?hasPrevious:PreviousMode!=0)?(BlendValid?blend.startKnownValid(base+x):blend.start(base+x)):NorthlightProbeBlend::None;
                for(unsigned axis=0;axis<6;++axis){
                    float* moment=reinterpret_cast<float*>(reinterpret_cast<char*>(dst)+axis*n*pitch);
#if defined(__SSE2__)
                    if constexpr(Contiguous)_mm_storeu_ps(moment,_mm_set_ps(start,valid,p.moments[axis].meanSquare,p.moments[axis].mean));else
#endif
                    {moment[0]=p.moments[axis].mean;moment[1]=p.moments[axis].meanSquare;moment[2]=valid;moment[3]=start;}
                }
            }else{
                dst[0]=float(entry.key.x);dst[1]=float(entry.key.y);dst[2]=float(entry.key.z);
                dst[3]=KnownValid?activation.updateKnownValid(base+x,entry,now):activation.update(base+x,entry,now);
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
