#pragma once
#include "world_local_lights.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace NorthlightPointShadow {
// Exclude tagged glass only from the cube of its owning emitter. The same
// triangle still blocks sunlight and other lamps. Zero never proves ownership.
inline bool ownEmitter(uint64_t source,uint64_t materialSource){
    return source!=0&&source==materialSource;
}
// True only when an entire world AABB is outside one homogeneous D3D clip
// plane. Perspective w is retained; no corner division or positive-w guess.
// Unknown/invalid inputs fail open. Double CPU arithmetic plus a conservative
// float dot-product cancellation bound covers the GPU's float clip transform.
namespace detail {
#ifdef _MSC_VER
__forceinline
#else
inline __attribute__((always_inline))
#endif
bool clipRejectBounds(const float* lo,const float* hi,const double* extent,const float* matrix) {
    if(!matrix)return false;
    for(int i=0;i<16;++i)if(!std::isfinite(matrix[i]))return false;
    // Check every clip component before an early rejection, so a different
    // plane cannot hide an overflowing GPU transform component.
    for(int column=0;column<4;++column){
        double bound=std::fabs(double(matrix[12+column]));
        for(int row=0;row<3;++row)bound+=std::fabs(double(matrix[row*4+column]))*
            extent[row];
        if(bound>std::numeric_limits<float>::max()/32.)return false;
    }
    for(int plane=0;plane<6;++plane){
        // x+w,w-x,y+w,w-y,z,w-z all have inside >= 0.
        const int column=plane<4?plane/2:2;
        const double sign=(plane==1||plane==3||plane==5)?-1.:1.;
        const bool addW=plane!=4;
        double maximum=0,magnitude=0;
        for(int row=0;row<4;++row){
            const double a=matrix[row*4+column],w=addW?matrix[row*4+3]:0.;
            const double coefficient=sign*a+w;
            const double coord=row==3?1.:coefficient>=0?hi[row]:lo[row];
            const double maxCoord=row==3?1.:extent[row];
            maximum+=coefficient*coord;magnitude+=(std::fabs(a)+std::fabs(w))*maxCoord;
        }
        // Extreme finite inputs that could overflow GPU intermediates remain
        // uncullable, even if their ideal double expression would cancel.
        if(magnitude>std::numeric_limits<float>::max()/16.)return false;
        const double margin=32.*std::numeric_limits<float>::epsilon()*(magnitude+1.);
        if(maximum < -margin)return true;
    }
    return false;
}
inline bool bounds(const float* lo,const float* hi,double (&extent)[3]){
    if(!lo||!hi)return false;
    // Ordered endpoints rule out NaNs. The larger of -low and high is
    // the absolute extent and carries either infinity into the final test.
    for(unsigned i=0;i<3;++i){
        if(!(lo[i]<=hi[i]))return false;
        extent[i]=std::max(-double(lo[i]),double(hi[i]));
    }
    return std::isfinite(std::max({extent[0],extent[1],extent[2]}));
}
}
inline bool clipReject(const float* lo,const float* hi,const float* matrix){
    double extent[3];return detail::bounds(lo,hi,extent)&&detail::clipRejectBounds(lo,hi,extent,matrix);
}
// Perspective cubes consumed by LocalShadowPS. Keep the receiver and caster
// on the same near plane, including replays from a moving view.
inline constexpr float CubeNear=.1f;
inline float cubeDepthScale(float range){return range/(range-CubeNear);}
inline bool faceMatrix(const float* p,float nearZ,float farZ,unsigned face,float* out,unsigned resolution=256) {
    if(!p||!out||face>=6||resolution<2||!std::isfinite(nearZ)||!std::isfinite(farZ)||nearZ<=0||farZ<=nearZ)return false;
    for(int i=0;i<3;++i)if(!std::isfinite(p[i]))return false;
    // D3DCUBEMAP_FACE_POSITIVE_X,...,NEGATIVE_Z. World can be Z up;
    // the cube convention is independent of the world's up direction.
    // Two signed lateral axes and a single perspective row. Only the
    // forward coordinate contributes to the depth and half-texel shift.
    struct Basis {unsigned right,up;float rightSign,upSign;};
    static constexpr Basis axes[6]={{2,1,-1,1},{2,1,1,1},{0,2,1,-1},{0,2,1,1},{0,1,1,1},{0,1,-1,1}};
    const auto& basis=axes[face];
    const unsigned axis=face/2;
    const float sign=(face&1)?-1.f:1.f;
    const float a=farZ/(farZ-nearZ),b=-nearZ*a,h=1.f/resolution;
    std::fill_n(out,16,0.f);
    out[4*basis.right]=basis.rightSign;
    out[4*basis.up+1]=basis.upSign;
    out[4*axis]=-h*sign;
    out[4*axis+1]=h*sign;
    out[4*axis+2]=a*sign;
    out[4*axis+3]=sign;
    // Subtract from +0 as in the dense translation, including signed zeros.
    const float t=p[axis]*sign;
    out[12]=(0.f-p[basis.right]*basis.rightSign)+t*h;
    out[13]=(0.f-p[basis.up]*basis.upSign)-t*h;
    out[14]=0.f-t*a;
    out[15]=0.f-t;
    out[14]+=b;return true;
}
// Centred cube renderers share the face bases. Undo the D3D9 texel
// correction in the same float order used by the D3D11 depth shader.
// The linked Vulkan pass flips Y and maps near to one and far to zero.
enum class CenteredProjection { Forward, InvertedYReverseZ };
inline bool centeredCube(const float* position,float nearZ,float farZ,unsigned resolution,
                         CenteredProjection projection,float (&matrices)[6][16]){
    for(unsigned face=0;face<6;++face){
        float* m=matrices[face];
        if(!faceMatrix(position,nearZ,farZ,face,m,resolution))return false;
        for(unsigned row=0;row<4;++row){
            const auto offset=row*4;
            m[offset]+=m[offset+3]/resolution;
            m[offset+1]-=m[offset+3]/resolution;
            if(projection==CenteredProjection::InvertedYReverseZ){
                m[offset+1]=-m[offset+1];
                m[offset+2]=(row==3?farZ-m[offset+3]:-m[offset+3])*(nearZ/(farZ-nearZ));
            }
        }
    }
    return true;
}
// The sphere broad phase is evaluated once by the caller. Invalid/unknown
// bounds retain all six faces; projection uses the same conservative predicate
// as the previous per-face draw loop.
inline unsigned faceMask(const float* lo,const float* hi,bool valid,const float (&matrices)[6][16]){
    double extent[3];if(!valid||!detail::bounds(lo,hi,extent))return 63;
    unsigned mask=0;
    for(unsigned face=0;face<6;++face)if(!detail::clipRejectBounds(lo,hi,extent,matrices[face]))mask|=1u<<face;
    return mask;
}
// The cube matrices do not change between AABBs in one update. Prepare their
// double planes and conservative float-cancellation bounds once, without a heap allocation.
class FaceClip {
    // Retain the original matrices for ambiguous boxes and general transforms.
    // Regular cube projections only need the paired supports below.
    struct SparseFace {
        // A cube side has one unit lateral coefficient and one axial
        // coefficient. Both sides of a pair use the same axial corner.
        struct Pair {
            unsigned axis=0;
            double positive=0,negative=0,plusOffset=0,minusOffset=0;
            double support(double forward,const float* corners)const{
                return std::min((positive*forward+corners[axis+3])+plusOffset,
                                (negative*forward-corners[axis])+minusOffset);
            }
        } sides[2];
        unsigned forward=0;
        struct Depth {unsigned corner=0;double weight=0,offset=0;} depth[2];
        bool ready=false;
        double marginSlope=0,marginOffset=0;
    } hot[6];
    struct Face {
        bool finite=false;
        float projection[16]={};
        void prepare(const float* matrix,double& maximum,SparseFace& fast){
            for(unsigned i=0;i<16;++i)if(!std::isfinite(matrix[i]))return;
            std::copy_n(matrix,16,projection);
            // Independent reductions keep matrix preparation vectorizable.
            float peaks[4]={};
            for(unsigned row=0;row<4;++row)for(unsigned column=0;column<4;++column)
                peaks[column]=std::max(peaks[column],std::fabs(matrix[row*4+column]));
            maximum=std::max(maximum,double(std::max({peaks[0],peaks[1],peaks[2],peaks[3]})));
            finite=true;
            unsigned axis=0;
            while(axis<3&&matrix[4*axis+3]==0)++axis;
            if(axis==3)return;
            for(unsigned k=0;k<3;++k)if(k!=axis&&(matrix[k*4+3]!=0||matrix[k*4+2]!=0))return;
            const double w=matrix[4*axis+3],translation=matrix[15];
            fast.forward=axis+(w>0?3u:0u);
            for(unsigned side=0;side<2;++side){
                unsigned lateral=3;
                for(unsigned k=0;k<3;++k)if(k!=axis&&matrix[4*k+side]!=0){
                    if(lateral!=3||std::fabs(matrix[4*k+side])!=1)return;
                    lateral=k;
                }
                if(lateral==3)return;
                const double sign=matrix[4*lateral+side]<0?-1.:1.;
                const double skew=sign*matrix[4*axis+side],offset=sign*matrix[12+side];
                const double a=w+skew,b=w-skew;
                if((a>0)!=(w>0)||(b>0)!=(w>0))return;
                fast.sides[side]={lateral,a,b,translation+offset,translation-offset};
                fast.marginSlope=std::max(fast.marginSlope,1.+std::fabs(skew));
                fast.marginOffset=std::max(fast.marginOffset,std::fabs(offset));
            }
            const double z=matrix[4*axis+2],zOffset=matrix[14];
            fast.depth[0]={axis+(z>0?3u:0u),z,zOffset};
            fast.depth[1]={axis+(w>z?3u:0u),w-z,translation-zOffset};
            // Each pair shares |w|. The w-z bound also covers the z plane,
            // regardless of which one is the near plane.
            fast.marginSlope=std::fabs(w)+std::max(fast.marginSlope,std::fabs(z));
            fast.marginOffset=std::fabs(translation)+std::max(fast.marginOffset,std::fabs(zOffset));
            fast.ready=true;
        }
        bool rejectSparse(const SparseFace& fast,const float* corners,double maxExtent,const double* extent)const{
            // Twice the largest possible per-plane rounding margin. Only the
            // narrow band around a boundary needs the original plane-specific test.
            const double margin=64.*std::numeric_limits<float>::epsilon()*(fast.marginSlope*maxExtent+fast.marginOffset+1.);
            const double forward=corners[fast.forward];
            const auto& a=fast.depth[0];
            const double zPlane=a.weight*corners[a.corner]+a.offset;
            if(zPlane < -margin)return true;
            const double x=fast.sides[0].support(forward,corners);
            if(x < -margin)return true;
            const double y=fast.sides[1].support(forward,corners);
            if(y < -margin)return true;
            const auto& b=fast.depth[1];
            const double z=std::min(zPlane,b.weight*corners[b.corner]+b.offset);
            if(z < -margin)return true;
            return std::min(x,std::min(y,z))<0&&reject(corners,corners+3,extent);
        }
        bool reject(const float* lo,const float* hi,const double* extent)const{
            return finite&&detail::clipRejectBounds(lo,hi,extent,projection);
        }
    };
    Face faces[6];
    double safetyScale=0;
    double sphere[4]={};bool sphereValid=false;
    bool outsideSphere(const float* lo,const float* hi)const{
        double distance=0;
        for(unsigned axis=0;axis<3;++axis){
            const double delta=std::max({double(lo[axis])-sphere[axis],sphere[axis]-hi[axis],0.});
            distance+=delta*delta;
        }
        return distance>sphere[3];
    }
    unsigned planeMask(const float* corners,const double* extent,double maxExtent,unsigned requested)const{
        // One upper bound proves every component/plane is below its overflow
        // guard. The factor-two slack covers rounding; extreme inputs keep the
        // original individual guards and their fail-open masks.
        const bool bounded=safetyScale*maxExtent<=std::numeric_limits<float>::max()/64.;
        unsigned mask=requested;
        for(unsigned remaining=requested;remaining;remaining&=remaining-1){
#ifdef _MSC_VER
            unsigned long index;
            _BitScanForward(&index,remaining);
#else
            const unsigned index=unsigned(__builtin_ctz(remaining));
#endif
            const auto& face=faces[index];
            const auto& fast=hot[index];
            const bool outside=bounded&&fast.ready
                ?face.rejectSparse(fast,corners,maxExtent,extent)
                :face.reject(corners,corners+3,extent);
            if(outside)mask&=~(1u<<index);
        }
        return mask;
    }
public:
    // A world-space box stays fixed across all light projections in a frame.
    class PreparedBounds {
        friend class FaceClip;
        float corners_[6]={}; // low xyz followed by high xyz, ready for every light
        double extent_[3]={},maxExtent_=1.;
        bool valid_=false;
    public:
        PreparedBounds(const float* lo,const float* hi,bool known){
            valid_=known&&detail::bounds(lo,hi,extent_);
            if(!valid_)return;
            std::copy_n(lo,3,corners_);
            std::copy_n(hi,3,corners_+3);
            maxExtent_=std::max({1.,extent_[0],extent_[1],extent_[2]});
        }
    };
    explicit FaceClip(const float (&matrices)[6][16],unsigned requested=63){
        for(unsigned face=0;face<6;++face)if(requested&(1u<<face))faces[face].prepare(matrices[face],safetyScale,hot[face]);
        safetyScale*=8; // Four coordinates; each clip-plane term combines at most two matrix coefficients.
    }
    FaceClip(const float (&matrices)[6][16],const NorthlightLocalLights::Light& light,unsigned requested=63):FaceClip(matrices,requested){
        sphereValid=std::isfinite(light.attenuationEnd)&&light.attenuationEnd>=0;
        sphere[3]=double(light.attenuationEnd)*light.attenuationEnd;
        for(unsigned axis=0;axis<3;++axis){sphere[axis]=light.position[axis];sphereValid=sphereValid&&std::isfinite(sphere[axis]);}
    }
    unsigned mask(const PreparedBounds& bounds,unsigned requested=63)const{
        requested&=63;
        if(!requested||!bounds.valid_)return requested;
        if(sphereValid&&outsideSphere(bounds.corners_,bounds.corners_+3))return 0;
        return planeMask(bounds.corners_,bounds.extent_,bounds.maxExtent_,requested);
    }
    unsigned mask(const float* lo,const float* hi,bool valid,unsigned requested=63)const{
        requested&=63;if(!requested)return 0;
        double extent[3];if(!valid)return requested;
        // For direct sphere queries, reject distant casters before computing extents.
        if(sphereValid){if(!lo||!hi)return requested;double distance=0;
            for(unsigned axis=0;axis<3;++axis){
                if(!std::isfinite(lo[axis])||!std::isfinite(hi[axis])||lo[axis]>hi[axis])return requested;
                const double delta=std::max({double(lo[axis])-sphere[axis],sphere[axis]-hi[axis],0.});distance+=delta*delta;}
            if(distance>sphere[3])return 0;
            for(unsigned axis=0;axis<3;++axis)extent[axis]=std::max(std::fabs(double(lo[axis])),std::fabs(double(hi[axis])));
        }else if(!detail::bounds(lo,hi,extent))return requested;
        const double maxExtent=std::max({1.,extent[0],extent[1],extent[2]});
        const float corners[]={lo[0],lo[1],lo[2],hi[0],hi[1],hi[2]};
        return planeMask(corners,extent,maxExtent,requested);
    }
};
}
