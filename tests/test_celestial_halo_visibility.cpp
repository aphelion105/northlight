#include "celestial_halo_visibility.h"
#include "celestial_glow.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace NorthlightCelestialHalo;
int main(){
    float sx=0,sy=0;std::vector<float> xs;
    for(unsigned i=0;i<Samples;++i){float x,y;offset(i,x,y);assert(x*x+y*y<1&&x*x+y*y>0);sx+=x;sy+=y;xs.push_back(x);}
    assert(std::fabs(sx/Samples)<.03&&std::fabs(sy/Samples)<.03);
    // Sweep a trunk edge across a large projected disc. Bilinear filtering
    // of binary sky masks bounds subpixel changes, unlike raw depth filtering.
    auto coverage=[&](float edge){float sum=0;for(float x:xs)sum+=std::clamp((x-edge)*80+.5f,0.f,1.f);return sum/Samples;};
    float last=coverage(-1.1f);assert(last==1);
    for(int i=1;i<=22000;++i){float now=coverage(-1.1f+i*.0001f);assert(now<=last+.000001f);assert(last-now<.001f);last=now;}
    assert(last==0);
    {float rx=0,ry=0;for(unsigned i=0;i<Samples;++i){float x,y;NorthlightCelestialGlow::ringOffset(i,x,y);const float r2=x*x+y*y;
        assert(r2>NorthlightCelestialGlow::RingInner*NorthlightCelestialGlow::RingInner&&r2<NorthlightCelestialGlow::RingOuter*NorthlightCelestialGlow::RingOuter);
        const float u=.5f+.5f*x/NorthlightCelestialGlow::SunMaskRadius,v=.5f-.5f*y/NorthlightCelestialGlow::SunMaskRadius;assert(u>.29f&&u<.71f&&v>.29f&&v<.71f);rx+=x;ry+=y;}
     assert(std::fabs(rx/Samples)<.12f&&std::fabs(ry/Samples)<.12f&&NorthlightCelestialGlow::RingOuter<=NorthlightCelestialGlow::SunMaskRadius);}
    std::puts("PASS cloud transmission: fixed disc and annulus samples");
}
