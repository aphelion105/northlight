#pragma once
#include <algorithm>
#include <cmath>

// Bounds are in view space, projection rows are the client's c2..c5 dot
// products. A history rectangle only proposes a query. Its result has no
// relevance unless it encloses the *current* rectangle including depth.
namespace NorthlightCrowdCamera {
// A query has its own raster and submission cost. Only look ahead after a
// dense frame. Back off when queries arrive late or the camera keeps moving.
struct Demand {
    static constexpr unsigned Window=384, MinDraws=2*Window, MaxQueries=128, Refresh=96, Cooldown=96;
    unsigned seen=0,idle=0,age=0,misses=0,first=0,issueAt=0,rotation=0;
    bool active=false;
    // Learn one bounded slice. Later draws benefit from earlier occluders.
    // Probe far enough ahead that GetData never needs a flush or a spin.
    bool visit(){
        const auto i=seen++;
        return active&&((age&&i==issueAt)||(i>=first&&i-first<Window));
    }
    void finish(unsigned queries,unsigned saved,unsigned errors){
        if(idle)--idle;
        if(seen<MinDraws){active=false;age=misses=0;}
        else if(active&&age){
            // Count the query draws against savings. A lost surface or a
            // device with no timely answers should not pay every frame.
            misses=errors||!queries||saved<=queries*2?misses+1:0;
            if(misses>=3){idle=Cooldown;active=false;age=misses=0;}
            // A productive slice already tracks its current poses. Keep
            // testing it instead of paying to rediscover the same boxes.
            else if(age+1==Refresh&&saved>=24&&!misses)age=3;
            else age=(age+1)%Refresh;
        }else if(active)age=1;
        else if(!idle)active=true;
        if(active&&!age){
            const unsigned last=seen-Window;
            first=last-((last/8)*(rotation++%4));
            issueAt=first>2*Window?first-2*Window:0;
        }
        seen=0;
    }
};
struct Box {
    float left=0,top=0,right=0,bottom=0,z=0;
    bool valid()const{return left<right&&top<bottom&&z>0&&z<1;}
    bool contains(const Box& current)const{
        return valid()&&current.valid()&&left<=current.left&&top<=current.top&&
               right>=current.right&&bottom>=current.bottom&&z<=current.z;
    }
    Box predict()const{
        if(!valid())return {};
        return {left-3,top-3,right+3,bottom+3,z-.00004f};
    }
    // At the viewport edge no samples exist beyond the clip rectangle.
    // Keep the entire padding everywhere else, including on the inner edge.
    template<class Viewport> Box clipped(const Viewport& vp)const{
        if(!valid())return {};
        const Box b{std::max(left,float(vp.X)),std::max(top,float(vp.Y)),
                    std::min(right,float(vp.X)+vp.Width),std::min(bottom,float(vp.Y)+vp.Height),z};
        return b.valid()?b:Box{};
    }
};
template<class Bounds,class Viewport> Box project(const Bounds& b,const float* c,const Viewport& vp,bool clip=false){
    if(!b.valid||!c||!vp.Width||!vp.Height||vp.Width>16384||vp.Height>16384||
       vp.X>16384||vp.Y>16384||!(0<=vp.MinZ&&vp.MinZ<vp.MaxZ&&vp.MaxZ<=1))return {};
    for(unsigned i=0;i<3;++i)
        if(!(b.low[i]<=b.high[i]&&b.low[i]>=-65536&&b.high[i]<=65536))return {};
    for(unsigned i=0;i<16;++i)
        if(i!=0&&i!=5&&i!=10&&i!=11&&i!=14&&c[i]!=0)return {};
    if(!(c[0]>0&&c[0]<10&&c[5]>0&&c[5]<10&&std::abs(c[14])==1&&
         c[10]*c[14]>=1&&c[10]*c[14]<2&&c[11]<0&&c[11]>-20))return {};
    const double nearW=c[14]>0?b.low[2]:-b.high[2],farW=c[14]>0?b.high[2]:-b.low[2];
    if(nearW<=.01)return {};
    const double depth=c[10]*c[14]+c[11]/nearW;
    if(!(depth>.0001&&depth<1))return {};
    const auto x=[&](double v){return vp.X+.5*vp.Width*(1+c[0]*v);};
    const auto y=[&](double v){return vp.Y+.5*vp.Height*(1-c[5]*v);};
    // Perspective division over a positive W interval. Round away from
    // the model, with guards for projection and rasterization precision.
    const double l=x(std::min(b.low[0]/nearW,b.low[0]/farW));
    const double r=x(std::max(b.high[0]/nearW,b.high[0]/farW));
    const double t=y(std::max(b.high[1]/nearW,b.high[1]/farW));
    const double d=y(std::min(b.low[1]/nearW,b.low[1]/farW));
    if(!clip&&(l<vp.X||r>vp.X+vp.Width||t<vp.Y||d>vp.Y+vp.Height))return {};
    const Box padded{float(std::floor(l)-2),float(std::floor(t)-2),float(std::ceil(r)+2),float(std::ceil(d)+2),
                     float(vp.MinZ+depth*(double(vp.MaxZ)-vp.MinZ)-.00002)};
    return clip?padded.clipped(vp):padded;
}
}
