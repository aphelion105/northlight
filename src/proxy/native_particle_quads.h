#pragma once
#include "blp_mip_guard.h"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <emmintrin.h>
#include "particle_head_mode.h"

#if defined(__i386__) || defined(_M_IX86)
// 12340, CParticleEmitter2::RenderParticles. Only replace expansion of
// supported unsorted particle lists into the caller's stream. The client
// owns the live list, depth queue, simulation and draw submission.
namespace NorthlightParticleQuads {
using Ptr=unsigned char*;
struct Vertex {
    Ptr position,normal,color,uv;
    unsigned stride,normalStride,colorStride,uvStride,count;
};
static_assert(sizeof(Vertex)==36);
struct Vec {float x,y,z;};
struct Bounds {Vec lo,hi;};
struct UV {float u,v;};
struct Quad {Vec p[4];UV uv[4];};
struct Geometry {Quad quads[2];unsigned count,color;};
using Build=int(__thiscall*)(Ptr,Ptr,Vertex*);
using Spin=void(__thiscall*)(Ptr,Ptr,float*,float*);
inline void (*report)(const char*)=nullptr;

template<class T> inline T get(const void* p,unsigned offset){
    T v;std::memcpy(&v,static_cast<const unsigned char*>(p)+offset,sizeof v);return v;
}
inline double f(Ptr p,unsigned offset){return get<float>(p,offset);}
inline unsigned u(Ptr p,unsigned offset){return get<unsigned>(p,offset);}
inline int integer(double x){return _mm_cvtss_si32(_mm_set_ss(float(x)));}
inline unsigned short control(){
    unsigned short cw;__asm__ volatile("fnstcw %0":"=m"(cw));return cw;
}

// The client rounds each x87 arithmetic operation to 53 significand bits.
// Retain the single precision stores before integer conversion, before
// sampling RGB/size/cells and before expanding rotated corners.
struct Track {unsigned color;float size;int head,tail;};
inline Track sample(Ptr e,double t,Ptr key,bool fixedRGB,bool fixedUV=false,bool needTail=true){
    const double a=(t*get<int>(key,16)+key[3])*f(e,0x130);
    const double s=float(t);
    const auto channel=[&](unsigned offset,unsigned index){
        return unsigned(integer(s*get<int>(key,offset)+key[index]))&255u;
    };
    unsigned rgb=u(key,0)&0xffffff;
    if(!fixedRGB)rgb=(channel(4,2)<<16)|(channel(8,1)<<8)|channel(12,0);
    const auto cell=[&](unsigned at){
        const int base=get<int>(key,at),delta=get<int>(key,at+4);
        return (base|delta)?integer(s*delta+base):0;
    };
    return {(unsigned(integer(a))<<24)|rgb,float(f(key,24)*s+f(key,20)),fixedUV?0:cell(28),needTail?cell(36):0};
}

// The client's periodic cubic uses a different integer split for negative
// phases, including exact negative integers. It rounds both fractions.
inline __m128d waves(double phase){
    // Evaluate the sine and cosine phases together. Keep the two float
    // rounding points around the double-precision cubic and its exact sign.
    const auto phases=_mm_cvtpd_ps(_mm_set_pd(phase,phase-.5));
    const auto whole=_mm_add_epi32(_mm_cvttps_epi32(phases),
        _mm_castps_si128(_mm_cmple_ps(phases,_mm_setzero_ps())));
    const auto fraction=_mm_sub_pd(_mm_cvtps_pd(phases),_mm_cvtepi32_pd(whole));
    const auto x=_mm_cvtps_pd(_mm_cvtpd_ps(fraction));
    const auto factor=_mm_sub_pd(_mm_set1_pd(6.),_mm_mul_pd(_mm_set1_pd(4.),x));
    const auto y=_mm_sub_pd(_mm_set1_pd(1.),_mm_mul_pd(_mm_mul_pd(factor,x),x));
    return _mm_cvtps_pd(_mm_xor_ps(_mm_cvtpd_ps(y),_mm_castsi128_ps(_mm_slli_epi32(whole,31))));
}
inline void corners(Quad& q,Ptr e,int cell,bool rotated,bool tail){
    const unsigned col=unsigned(cell)&(u(e,0x124)-1);
    const int row=cell>>(u(e,12)&31);
    const double w=f(e,16),h=f(e,20);
    // Plain heads keep both origins in registers through the UV add.
    // Rotated heads and trails reload the rounded values.
    const double x=(rotated||tail)?float(col*w):col*w,y=(rotated||tail)?float(row*h):row*h;
    const float l=float(rotated?x:x+0.*w),t=float(rotated?y:y+0.*h);
    const float r=float(x+w),b=float(y+h);
    q.uv[0]={l,t};q.uv[1]={l,b};q.uv[2]={r,t};q.uv[3]={r,b};
}
inline void square(Quad& q,Vec c,double sx,double sy){
    const float l=float(c.x-sx),r=float(c.x+sx),b=float(c.y-sy),t=float(c.y+sy);
    q.p[0]={l,t,c.z};q.p[1]={l,b,c.z};q.p[2]={r,t,c.z};q.p[3]={r,b,c.z};
}
inline void rotate(Quad& q,Vec c,double sx,double sy,float angle){
    const double phase=angle*double(0.31830987334251404f);
    const auto unit=waves(phase);
    const auto x=_mm_mul_pd(unit,_mm_set1_pd(sx)),y=_mm_mul_pd(unit,_mm_set1_pd(sy));
    const double snX=_mm_cvtsd_f64(x),csX=_mm_cvtsd_f64(_mm_unpackhi_pd(x,x));
    const double snY=_mm_cvtsd_f64(y),csY=_mm_cvtsd_f64(_mm_unpackhi_pd(y,y));
    q.p[0]={float(c.x-csX-snY),float(c.y-snX+csY),c.z};
    q.p[1]={float(c.x-csX+snY),float(c.y-snX-csY),c.z};
    q.p[2]={float(csX+c.x-snY),float(csY+snX+c.y),c.z};
    q.p[3]={float(csX+snY+c.x),float(snX+c.y-csY),c.z};
}
inline Vec transform(Ptr m,Vec p){
    const auto xy=[&](unsigned offset){
        return _mm_cvtps_pd(_mm_loadl_pi(_mm_setzero_ps(),reinterpret_cast<const __m64*>(m+offset)));
    };
    const auto zy=_mm_add_pd(_mm_mul_pd(xy(32),_mm_set1_pd(p.z)),_mm_mul_pd(xy(16),_mm_set1_pd(p.y)));
    const auto pos=_mm_add_pd(_mm_add_pd(zy,_mm_mul_pd(xy(0),_mm_set1_pd(p.x))),xy(48));
    const auto pair=_mm_cvtpd_ps(pos);
    return {_mm_cvtss_f32(pair),_mm_cvtss_f32(_mm_shuffle_ps(pair,pair,1)),
        float(((f(m,40)*p.z+f(m,24)*p.y)+f(m,8)*p.x)+f(m,56))};
}
inline void trail(Quad& q,Ptr m,Vec v,double length,Vec c,double s){
    const auto axis=[&](unsigned i){
        return float(((-v.y*f(m,i+16)-v.z*f(m,i+32))-v.x*f(m,i))*length);
    };
    const Vec d{axis(0),axis(4),axis(8)};
    const double mag=double(d.y)*d.y+double(d.x)*d.x;
    if(mag<0.0007716049440205097f){square(q,c,s,s);return;}
    const double factor=s*(1./std::sqrt(mag));
    const double x=factor*d.x,y=factor*d.y;
    const Vec end{c.x+d.x,c.y+d.y,c.z+d.z};
    q.p[0]={float(c.x-y),float(c.y+x),c.z};
    q.p[1]={float(c.x+float(y)),float(c.y-float(x)),c.z};
    q.p[2]={float(end.x-float(y)),float(end.y+float(x)),end.z};
    q.p[3]={float(end.x+float(y)),float(end.y-float(x)),end.z};
}
inline bool layout(const Vertex& v){
    const bool lit=v.stride==36;
    const unsigned address=reinterpret_cast<unsigned>(v.position);
    return (v.stride==24||lit)&&v.stride==v.colorStride&&v.stride==v.uvStride&&
        v.normalStride==(lit?36u:0u)&&(!lit||reinterpret_cast<unsigned>(v.normal)==address+12)&&
        reinterpret_cast<unsigned>(v.color)==address+v.stride-12&&reinterpret_cast<unsigned>(v.uv)==address+v.stride-8;
}

inline unsigned packColor(unsigned color,bool swap){
    return swap?(color&0xff00ff00u)|((color>>16)&255u)|((color&255u)<<16):color;
}
inline double scaledSize(Ptr e,float size,double rnd,unsigned flags){
    double scaled=size*(rnd*f(e,0x148)+f(e,0x144));
    if(flags&0x400)scaled*=f(e,0x1ec);
    return float(scaled);
}
// All address-dependent inputs for a particle whose bytes will be moved
// to an immutable worker snapshot. Spin and twinkle belong to the game.
struct Appearance {float random,spin,rate;bool reversed,visible;};
inline bool billboard(Quad& q,Ptr e,Ptr p,double age,Vec c,double sx,double sy,unsigned flags,bool rotated,bool spinTable,
                      const Appearance* frozen=nullptr){
    if(rotated){
        float spin,rate;
        if(frozen){spin=frozen->spin;rate=frozen->rate;}
        else if(spinTable)reinterpret_cast<Spin>(0x97a130)(e,p,&spin,&rate);
        else{spin=get<float>(e,0xc0);rate=get<float>(e,0xc8);}
        float angle=float(age*rate+spin);
        if(!(std::fabs(angle)<1.e8f))return false;
        if((flags&0x10000)&&(frozen?frozen->reversed:bool(reinterpret_cast<unsigned>(p)&32)))angle=-angle;
        rotate(q,c,sx,sy,angle);
    }else square(q,c,sx,sy);
    return true;
}

inline bool visible(Ptr e,Ptr p,double age,double& rnd){
    unsigned twinkle=0;
    if(f(e,0x140)<1.||f(e,0x148)!=0.)
        twinkle=(unsigned(integer(f(e,0x13c)*age))+(reinterpret_cast<unsigned>(p)>>5))&127;
    rnd=f(reinterpret_cast<Ptr>(0xdce690),twinkle*4);
    return !(f(e,0x140)<1.&&f(e,0x140)<rnd);
}

// Full tracks use the client's own life, key search, random seed, variation
// and atlas calculations. Only expand the resulting billboard on the caller
// thread. The two axes can vary independently even within an emitter.
inline bool fullTracks=false;
using Interpolate=void(__thiscall*)(Ptr,Ptr,unsigned*,float*,int*,int*);
inline int expandTrackedHead(Ptr e,Ptr p,Geometry& out){
    const auto flags=u(e,0x134);
    const double age=f(p,0);
    if(!(age>=0.&&std::isfinite(age)))return -1;
    double rnd;
    if(!visible(e,p,age,rnd))return 0;
    float size[2]{};unsigned color=0;int cell=0,tail=0;
    reinterpret_cast<Interpolate>(0x979e90)(e,p,&color,size,&cell,&tail);
    const auto sx=scaledSize(e,size[0],rnd,flags),sy=scaledSize(e,size[1],rnd,flags);
    const auto c=transform(reinterpret_cast<Ptr>(0xb2d550),get<Vec>(p,4));
    const bool rotated=f(e,0xc8)!=0.||f(e,0xcc)!=0.;
    auto& q=out.quads[0];
    if(!billboard(q,e,p,age,c,sx,sy,flags,rotated,f(e,0xc4)!=0.||f(e,0xcc)!=0.))return -1;
    corners(q,e,cell,rotated,false);
    out.color=packColor(color,u(*reinterpret_cast<Ptr*>(0xc5df88),0x228)==1);
    out.count=1;
    return 1;
}

// Negative returns leave both the stream and the emitter untouched.
inline int expand(Ptr e,Ptr p,Geometry& out,Ptr matrix,bool swap,const Appearance* frozen=nullptr){
    const unsigned flags=u(e,0x134);
    if(!(flags&0x1000000)||!(flags&12)||(flags&4&&(flags&0x204000)))return -1;
    const double age=f(p,0),life=f(e,0xa4),mid=f(e,0x118);
    if(!(age>=0.&&age<=life&&life>=0.001f&&mid>=0.&&mid<=1.))return -1;
    double rnd;
    if(frozen){
        if(!frozen->visible)return 0;
        rnd=frozen->random;
    }else if(!visible(e,p,age,rnd))return 0;
    const double time=age/life;
    const bool late=time>=mid;
    if(late&&mid==1.)return -1;
    const auto key=get<Ptr>(e,0x11c)+(late?44:0);
    const auto track=sample(e,late?(time-mid)/(1.-mid):time/mid,key,!(u(key,4)|u(key,8)|u(key,12)));
    out.color=packColor(track.color,swap);out.count=0;
    const double s=scaledSize(e,track.size,rnd,flags);
    const auto c=transform(matrix,get<Vec>(p,4));
    if(flags&4){
        auto& q=out.quads[out.count++];
        const bool rotated=f(e,0xc8)!=0.||f(e,0xcc)!=0.;
        if(!billboard(q,e,p,age,c,s,s,flags,rotated,f(e,0xc4)!=0.||f(e,0xcc)!=0.,frozen))return -1;
        corners(q,e,track.head,rotated,false);
    }
    if(flags&8){
        auto& q=out.quads[out.count++];
        const double length=f(e,0xac);
        trail(q,matrix,get<Vec>(p,16),(flags&0x20000)&&length>age?age:length,c,s);
        corners(q,e,track.tail,false,true);
    }
    return 1;
}

inline int expand(Ptr e,Ptr p,Geometry& out){
    return expand(e,p,out,reinterpret_cast<Ptr>(0xb2d550),u(*reinterpret_cast<Ptr*>(0xc5df88),0x228)==1);
}

inline __m128 xyz(Vec v){return _mm_setr_ps(v.x,v.y,v.z,0.f);}
inline Vec vec(__m128 v){
    alignas(16) float a[4];_mm_store_ps(a,v);return {a[0],a[1],a[2]};
}
template<bool Lit>
inline void emit(const Geometry& g,Vertex& v,Bounds& box,const Vec& normal){
    constexpr unsigned stride=Lit?36:24;
    auto lo=xyz(box.lo),hi=xyz(box.hi);
    auto* out=v.position;
    if constexpr(!Lit)std::memcpy(v.normal,&normal,12);
    for(unsigned n=0;n<g.count;++n){
        const auto& q=g.quads[n];
        for(unsigned j=0;j<4;++j){
            const auto pos=xyz(q.p[j]);
            lo=_mm_min_ps(pos,lo);
            hi=_mm_max_ps(pos,hi);
            std::memcpy(out,&q.p[j],12);
            if constexpr(Lit)std::memcpy(out+12,&normal,12);
            std::memcpy(out+stride-12,&g.color,4);
            std::memcpy(out+stride-8,&q.uv[j],8);
            out+=stride;
        }
    }
    box={vec(lo),vec(hi)};
    const unsigned added=g.count*4;
    v.position=out;
    if constexpr(Lit)v.normal+=added*stride;
    v.color+=added*stride;v.uv+=added*stride;v.count+=added;
}
template<bool Lit>
inline void emit(const Geometry& g,Vertex& v,Bounds& box){
    emit<Lit>(g,v,box,get<Vec>(reinterpret_cast<Ptr>(0xb2d540),0));
}
inline void emit(const Geometry& g,Vertex& v,Bounds& box){
    if(v.stride==36)emit<true>(g,v,box);
    else emit<false>(g,v,box);
}

using BuildList=void(__thiscall*)(Ptr,Vertex*,unsigned,Ptr);
using TransformBounds=Bounds*(__cdecl*)(Bounds*,const Bounds*,Ptr);
inline LONGLONG ticks(){LARGE_INTEGER t;QueryPerformanceCounter(&t);return t.QuadPart;}
inline bool compatible(){
    return (control()&0xf3f)==0x23f&&(_mm_getcsr()&0x7f80)==0x1f80;
}
inline bool supported(Ptr e,const Vertex& v,unsigned count){
    const unsigned flags=u(e,0x134);
    const unsigned per=((flags&4)?4u:0u)+((flags&8)?4u:0u);
    // Leave depth-queue traversals, model particles, special projections,
    // small lists and any other vertex layout entirely in the original loop.
    return ((flags&0x1000000)||(fullTracks&&(flags&12)==4))&&!(flags&0x20)&&per&&(!(flags&4)||!(flags&0x204000))&&
        count>=2&&count<=u(e,0x50)&&u(e,0x8c)==per&&count*uint64_t(per)<=0x4000&&
        !u(e,0x98)&&!v.count&&layout(v)&&compatible();
}
// A head-only list has one projection, atlas and pair of key segments.
// Compute two normalized ages at once. Keep both divisions in binary64
// and the explicit float round before sampling color and size.
struct HeadSegment {
    Ptr key;
    bool fixedRGB,fixedUV;
    UV uv[4];
    void prepare(Ptr e,Ptr data,bool rotated){
        key=data;
        fixedRGB=!(u(key,4)|u(key,8)|u(key,12));
        fixedUV=!u(key,32);
        if(fixedUV){
            Quad q;
            corners(q,e,integer(get<int>(key,28)),rotated,false);
            std::memcpy(uv,q.uv,sizeof uv);
        }
    }
};
struct HeadList {
    HeadSegment segment[2];
    unsigned flags;
    bool rotated,spinTable,swap,random;
    double life,mid;
    bool prepare(Ptr e,unsigned count){
        flags=u(e,0x134);
        if(count<4||(flags&12)!=4)return false;
        life=f(e,0xa4);mid=f(e,0x118);
        if(!(life>=.001f&&mid>=0.&&mid<1.))return false;
        rotated=f(e,0xc8)!=0.||f(e,0xcc)!=0.;
        spinTable=f(e,0xc4)!=0.||f(e,0xcc)!=0.;
        swap=u(*reinterpret_cast<Ptr*>(0xc5df88),0x228)==1;
        random=f(e,0x140)<1.||f(e,0x148)!=0.;
        auto keys=get<Ptr>(e,0x11c);
        if(!keys)return false;
        for(unsigned j=0;j<2;++j)segment[j].prepare(e,keys+44*j,rotated);
        return true;
    }
    int head(Ptr e,Ptr p,Geometry& out,double age,double t,bool late)const{
        unsigned twinkle=0;
        if(random)twinkle=(unsigned(integer(f(e,0x13c)*age))+(reinterpret_cast<unsigned>(p)>>5))&127;
        const double rnd=f(reinterpret_cast<Ptr>(0xdce690),twinkle*4);
        if(f(e,0x140)<1.&&f(e,0x140)<rnd)return 0;
        const auto& segmentData=segment[late];
        const auto track=sample(e,t,segmentData.key,segmentData.fixedRGB,segmentData.fixedUV,false);
        out.color=packColor(track.color,swap);out.count=1;
        auto& q=out.quads[0];
        const auto c=transform(reinterpret_cast<Ptr>(0xb2d550),get<Vec>(p,4));
        const auto size=scaledSize(e,track.size,rnd,flags);
        if(!billboard(q,e,p,age,c,size,size,flags,rotated,spinTable))return -1;
        if(segmentData.fixedUV)std::memcpy(q.uv,segmentData.uv,sizeof q.uv);
        else corners(q,e,track.head,rotated,false);
        return 1;
    }
};

inline void nativeVertex(Ptr e,Ptr p,Vertex& v,Bounds& bounds){
    std::memcpy(e+0x218,&bounds,sizeof bounds);
    reinterpret_cast<Build>(0x97be80)(e,p,&v);
    bounds=get<Bounds>(e,0x218);
}
template<bool Lit>
inline unsigned headPairs(const HeadList& list,Ptr e,Vertex& v,Bounds& bounds,Ptr particles,Ptr ids,unsigned count){
    const auto at=[&](unsigned i){return particles+32*u(ids,i*4);};
    const auto life=_mm_set1_pd(list.life),mid=_mm_set1_pd(list.mid);
    const auto span=_mm_sub_pd(_mm_set1_pd(1.),mid);
    unsigned i=0;
    for(;i+1<count;i+=2){
        if(i+7<count){__builtin_prefetch(at(i+6),0,3);__builtin_prefetch(at(i+7),0,3);}
        auto a=at(i),b=at(i+1);
        const auto ages=_mm_set_pd(f(b,0),f(a,0));
        if(_mm_movemask_pd(_mm_and_pd(_mm_cmpge_pd(ages,_mm_setzero_pd()),_mm_cmple_pd(ages,life)))!=3)break;
        const auto time=_mm_div_pd(ages,life);
        const auto late=_mm_cmpge_pd(time,mid);
        const auto start=_mm_and_pd(late,mid);
        const auto duration=_mm_or_pd(_mm_and_pd(late,span),_mm_andnot_pd(late,mid));
        const auto t=_mm_div_pd(_mm_sub_pd(time,start),duration);
        const unsigned mask=_mm_movemask_pd(late);
        const auto one=[&](Ptr p,double age,double phase,bool second){
            Geometry g;
            const auto code=list.head(e,p,g,age,phase,second);
            if(code>0)emit<Lit>(g,v,bounds);
            else if(code<0)nativeVertex(e,p,v,bounds);
        };
        one(a,_mm_cvtsd_f64(ages),_mm_cvtsd_f64(t),mask&1);
        one(b,_mm_cvtsd_f64(_mm_unpackhi_pd(ages,ages)),_mm_cvtsd_f64(_mm_unpackhi_pd(t,t)),mask&2);
    }
    return i;
}

inline Bounds worldBounds(Ptr e,Bounds bounds,Ptr view){
    Bounds world;
    reinterpret_cast<TransformBounds>(0x984860)(&world,&bounds,view);
    const auto eye=get<Vec>(e,0x1c4);
    world.lo.x+=eye.x;world.lo.y+=eye.y;world.lo.z+=eye.z;
    world.hi.x+=eye.x;world.hi.y+=eye.y;world.hi.z+=eye.z;
    return world;
}
template<bool Pairs>
inline unsigned generate(Ptr e,Vertex& v,unsigned count,Ptr view){
    const auto particles=get<Ptr>(e,0x34),ids=get<Ptr>(e,0x54);
    const auto at=[&](unsigned i){return particles+32*u(ids,i*4);};
    constexpr unsigned Ahead=6;
    for(unsigned i=0;i<Ahead&&i<count;++i)__builtin_prefetch(at(i),0,3);
    const unsigned mode=_mm_getcsr();
    if(mode&0x8040)_mm_setcsr(mode&~0x8040u);
    auto bounds=get<Bounds>(e,0x218);
    unsigned done=0;
    const bool complex=!(u(e,0x134)&0x1000000);
    if constexpr(Pairs)if(!complex){
        HeadList list;
        if(list.prepare(e,count)){
            done=v.stride==36?headPairs<true>(list,e,v,bounds,particles,ids,count)
                             :headPairs<false>(list,e,v,bounds,particles,ids,count);
        }
    }
    for(unsigned i=done;i<count;++i){
        if(i+Ahead<count)__builtin_prefetch(at(i+Ahead),0,3);
        Geometry g;
        auto p=at(i);
        const int r=complex?expandTrackedHead(e,p,g):expand(e,p,g);
        if(r>0)emit(g,v,bounds);
        else if(r<0){
            // Exceptional track. Preserve the running bounds and cursor
            // across the one native call, then resume at the next live ID.
            nativeVertex(e,p,v,bounds);
        }
    }
    const auto world=worldBounds(e,bounds,view);
    std::memcpy(e+0x218,&world,sizeof world);
    const unsigned rendered=v.count/u(e,0x8c);
    std::memcpy(e+0x1c,&rendered,4);
    if(mode&0x8040)_mm_setcsr(mode);
    return done;
}

struct Stats {
    unsigned long long batches=0,calls=0,supported=0,vertices=0,bad=0;
    unsigned long long fastTicks=0,originalTicks=0;
    unsigned long long heads=0,scalarTicks=0,pairedTicks=0,headCalls=0,comparisons=0;
};
inline Stats stats;
inline std::atomic_flag auditing=ATOMIC_FLAG_INIT;
inline void audit(Ptr e,Vertex* v,unsigned count,Ptr view){
    const auto native=reinterpret_cast<BuildList>(0x97e580);
    if(auditing.test_and_set(std::memory_order_acquire))return native(e,v,count,view);
    auto& a=stats;
    const auto prior=a.calls,bad=a.bad;
    a.calls+=count;
    if(supported(e,*v,count)){
        // Scratch emitter and streams. Keep actual particle addresses since
        // the original uses their low bits to select twinkle and spin.
        alignas(16) static unsigned char bytes[36*0x4000];
        alignas(16) unsigned char emitter[0x230];std::memcpy(emitter,e,sizeof emitter);
        Vec dummy{};
        Vertex local=*v;
        const Vertex before=*v;
        const auto stride=local.stride;
        local.position=bytes;local.normal=stride==36?bytes+12:reinterpret_cast<Ptr>(&dummy);
        local.color=bytes+stride-12;local.uv=bytes+stride-8;
        // Measure the old list implementation on the same live IDs, in
        // alternating order. Only the native stream reaches the game.
        const bool compare=count>=4&&(u(e,0x134)&0x100000c)==0x1000004;
        auto scalar=[&]{
            alignas(16) static unsigned char previous[36*0x4000];
            alignas(16) unsigned char copy[sizeof emitter];std::memcpy(copy,e,sizeof copy);
            Vec dummyNormal{};
            Vertex other=before;
            other.position=previous;other.normal=stride==36?previous+12:reinterpret_cast<Ptr>(&dummyNormal);
            other.color=previous+stride-12;other.uv=previous+stride-8;
            const auto begin=ticks();
            generate<false>(copy,other,count,view);
            a.scalarTicks+=ticks()-begin;
        };
        const bool first=compare&&(a.comparisons++&1)!=0;
        if(first)scalar();
        const auto start=ticks();
        const auto done=generate<true>(emitter,local,count,view);
        const auto split=ticks();
        if(compare&&!first)scalar();
        if(compare){a.headCalls+=count;a.heads+=done;a.pairedTicks+=split-start;}
        const auto nativeStart=ticks();
        native(e,v,count,view);
        a.fastTicks+=split-start;a.originalTicks+=ticks()-nativeStart;
        ++a.batches;a.supported+=count;a.vertices+=local.count;
        if(v->count!=local.count||std::memcmp(e+0x218,emitter+0x218,sizeof(Bounds))||
           u(e,0x1c)!=u(emitter,0x1c)||std::memcmp(before.position,bytes,local.count*stride)||
           (local.count&&stride==24&&std::memcmp(before.normal,&dummy,12)))++a.bad;
    }else native(e,v,count,view);
    if(report&&(a.calls/1000000!=prior/1000000||(a.bad!=bad&&a.bad<=4))){
        LARGE_INTEGER hz;QueryPerformanceFrequency(&hz);
        const double ns=a.supported?1.e9/hz.QuadPart/a.supported:0;
        const double headNs=a.headCalls?1.e9/hz.QuadPart/a.headCalls:0;
        char line[400];
        std::snprintf(line,sizeof line,"M2 particles calls=%llu supported=%llu vertices=%llu mismatches=%llu batches=%llu fastNs=%.2f nativeNs=%.2f headCalls=%llu paired=%llu scalarNs=%.2f pairedNs=%.2f",
            a.calls,a.supported,a.vertices,a.bad,a.batches,a.fastTicks*ns,a.originalTicks*ns,a.headCalls,a.heads,
            a.scalarTicks*headNs,a.pairedTicks*headNs);
        report(line);
    }
    auditing.clear(std::memory_order_release);
}
} // namespace NorthlightParticleQuads
#include "particle_emitter_groups.h"
namespace NorthlightParticleQuads {
template<bool Audit>
__attribute__((force_align_arg_pointer)) inline void __fastcall dispatch(Ptr e,unsigned,Vertex* v,unsigned count,Ptr view){
    if constexpr(Audit)return audit(e,v,count,view);
    if(!supported(e,*v,count))return reinterpret_cast<BuildList>(0x97e580)(e,v,count,view);
    namespace Groups=NorthlightParticleGroups;
    const bool timed=Groups::measuring();
    const auto start=timed?ticks():0;
    if(timed)Groups::block.eligible+=count;
    if(Groups::pass&&(u(e,0x134)&0x1000000)&&Groups::pass->consume(e,*v,count,view)){
        if(timed)Groups::block.geometry+=ticks()-start;
        return;
    }
    using namespace NorthlightParticleHeads;
    const bool usePairs=paired.load(std::memory_order_relaxed);
    const auto n=usePairs?generate<true>(e,*v,count,view):generate<false>(e,*v,count,view);
    if(timed)Groups::block.geometry+=ticks()-start;
    if(mode==Mode::Rotate){
        block.eligible+=count;
        block.particles+=n;
    }
}

inline bool verifiedTracks(){
    unsigned char bytes[0x410];
    return NorthlightBlpMipGuard::read(0x979e90,bytes,0x2a0)&&
        NorthlightBlpMipGuard::digest(bytes,0x2a0,"51732d326f6427523a991166e967833023b9a6e41aa92c25d0ad8a26a6586dfc")&&
        NorthlightBlpMipGuard::read(0x979330,bytes,sizeof bytes)&&
        NorthlightBlpMipGuard::digest(bytes,sizeof bytes,"b6c3ccfa29703a4f8469ddafb4eb1efc63dd6802246381deea54d7e8a168f2c8")&&
        NorthlightBlpMipGuard::read(0x97a130,bytes,0x130)&&
        NorthlightBlpMipGuard::digest(bytes,0x130,"d032ad48e508f135c74056ae5f457c5da4725c2628cb75e71668edeb4cc5c264");
}

inline const char* install(HMODULE image=GetModuleHandleW(nullptr),NorthlightBlpMipGuard::MemoryOps ops={}){
    using namespace NorthlightBlpMipGuard;
    if(reinterpret_cast<uintptr_t>(image)!=0x400000)return "unsupported-image-base";
    const auto* mode=std::getenv("NORTHLIGHT_PARTICLE_QUADS");
    if(mode&&!std::strcmp(mode,"0"))return "disabled";
    const auto callback=reinterpret_cast<unsigned>(mode&&!std::strcmp(mode,"audit")?&dispatch<true>:&dispatch<false>);
    struct Proof {unsigned address,size;const char* sha;};
    constexpr Proof proof[]={
        {0x97e580,0x1a1,"52c74b63fb20e2d667ad264d9ea06f0aba92b23ca5e46266c49f95f4c689dab7"},
        {0x984860,0xc6,"e6f4088f577bbf67476406ba45cd6712972318fa5bbf0dfd6571baf8bb7c2b13"},
        {0x97be80,0x14ea,"9321478b82b3e9dca1df536c98f2ae4540e5348e265f8771e16c4c80691a0bff"},
        {0x97a2e0,0xaf,"d7ac1af87659ceef7f7e02b76245b0c07ea94e84f5d88d25a58eda732eace1b1"},
        {0x979d60,0x127,"bcff639fb260051e1081e26db2e1bdf3ce95412698ca907941798870a14c892e"},
        {0x4c21b0,0x5d,"fc97a4239f20c1e40267016dd46d38db24f2687ef78755be0a1f832404457460"},
        {0x532af0,7,"f349e3a228291f39c593a367b08f3f75ed29d3780d8aee4b76de375d30744157"},
        {0x6f7a60,0x9c,"266db95afda7bb3fd83a18ae2b4a0cdf2c7625ebc9cbf0050a620ce6f24188f2"},
        {0x5fe800,0x71,"6c0b3f781cd1485a45b2f2df4d2f6fc08afd0fd89e9303178bcfdd827b2d593f"},
        {0x4c4df0,0x16,"ff070be99fc33f653832f332b6ea2ad271cfe4c25e47dbe677c8188606c24c92"},
        {0xb2d5b4,0x40,"f4634d68eedb122330dd7a0ed75eb2603382f525c1d4f54a61600ccc6a82d930"}
    };
    unsigned char bytes[0x14ea];
    for(const auto& item:proof)
        if(!read(item.address,bytes,item.size)||!digest(bytes,item.size,item.sha))return "particle-layout-mismatch";
    if(*reinterpret_cast<float*>(0x9e8d2c)!=4.f||*reinterpret_cast<float*>(0x9e8cf8)!=6.f||
       *reinterpret_cast<float*>(0xa1e8d4)!=0.31830987334251404f||*reinterpret_cast<float*>(0x9e2ec4)!=0.5f||
       *reinterpret_cast<float*>(0xaa2cec)!=0.0007716049440205097f||*reinterpret_cast<float*>(0x9e1134)!=0.001f)
        return "particle-constant-mismatch";
    constexpr unsigned entry=0x97e730,off=0x97e86f-entry,next=0x97e874;
    unsigned char code[0x19a];
    if(!read(entry,code,sizeof code))return "unsupported-client";
    const bool active=next+u(code,off+1)==callback;
    const unsigned before=0x97e580-next,after=callback-next;
    if(active)std::memcpy(code+off+1,&before,4);
    if(!digest(code,sizeof code,"7fcd40bfaaccaada4d5fb9e3bc8b7805bdb40f52a68d6346ebd608af87d621e5"))return "particle-caller-mismatch";
    if(active)return "already-active";
    HMODULE owner=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(callback),&owner))return "module-pin-failed";
    PausedThreads threads;
    if(const auto* error=threads.pause(entry,sizeof code))return error;
    auto* target=reinterpret_cast<Ptr>(entry);
    if(std::memcmp(target,code,sizeof code))return "particle-changed-concurrently";
    DWORD old=0,ignored=0;
    if(!ops.protect(target,sizeof code,PAGE_EXECUTE_READWRITE,&old))return "code-protection-failed";
    using NorthlightParticleHeads::Mode;
    NorthlightParticleHeads::mode=mode&&!std::strcmp(mode,"rotate")?Mode::Rotate:
        mode&&!std::strcmp(mode,"scalar")?Mode::Scalar:Mode::Paired;
    NorthlightParticleHeads::paired.store(NorthlightParticleHeads::mode==Mode::Paired,std::memory_order_relaxed);
    std::memcpy(target+off+1,&after,4);
    if(ops.flush(GetCurrentProcess(),target,sizeof code)&&ops.protect(target,sizeof code,old,&ignored))return "active";
    std::memcpy(target+off+1,&before,4);
    const bool flushed=ops.flush(GetCurrentProcess(),target,sizeof code)!=FALSE;
    return !ops.protect(target,sizeof code,old,&ignored)?"rollback-protection-failed":!flushed?"rollback-cache-failed":"particle-publication-failed";
}
} // namespace NorthlightParticleQuads
#endif
