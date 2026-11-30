// Checks src/core/effect_registers.h, the screen camera rows every backend fills for Northlight's
// fullscreen effects, against the code each backend had before it moved there: the source-linked build's
// Projection and WorldCamera (wowdecomp patch, VulkanEffects.cpp) and the D3D9 proxy's setScreenCamera
// (src/world/world_frame_constants.inl). Built and run by tests/test_effect_registers.py.
#include "effect_registers.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

static int failures=0;
#define CHECK(cond) do{if(!(cond)){std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);++failures;}}while(0)
namespace R=NorthlightEffectRegisters;

// The source-linked build before the move (row-vector D3D projection p, its viewport depth range).
static bool oldProjection(const float p[16],unsigned width,unsigned height,float minZ,float maxZ,float strength,float radius,float (*c)[4]){
    if(!(p[0]>0&&p[5]>0&&p[10]>1&&p[14]<0&&maxZ>minZ)||std::fabs(p[11]-1.0f)>0.001f||std::fabs(p[15])>0.001f||
       std::fabs(p[8])>0.001f||std::fabs(p[9])>0.001f)return false;
    c[0][0]=1.0f/width;c[0][1]=1.0f/height;c[0][2]=-p[14]/p[10];c[0][3]=-p[14]/(p[10]-1.0f);
    c[1][0]=p[0];c[1][1]=p[5];c[1][2]=0.006f*strength;c[1][3]=0.12f;
    c[2][1]=0.01f*radius;
    c[3][0]=minZ;c[3][1]=1.0f/(maxZ-minZ);c[3][2]=maxZ;
    return true;
}
static bool oldWorldCamera(const float p[16],unsigned width,unsigned height,float minZ,float maxZ,float strength,float radius,
                           const float inverse[16],float (*c)[4]){
    if(!oldProjection(p,width,height,minZ,maxZ,strength,radius,c))return false;
    c[1][2]=1.0f;c[1][3]=c[3][0];c[2][0]=c[3][1];
    std::memcpy(&c[3],inverse,64);
    c[33][0]=float(width);c[33][1]=float(height);c[33][2]=float(std::max(1u,width/2));c[33][3]=float(std::max(1u,height/2));
    return true;
}
// The new code as the patch calls it now.
static bool newProjection(const float p[16],unsigned width,unsigned height,float minZ,float maxZ,float strength,float radius,float (*c)[4]){
    R::Screen s;
    if(!R::screenFromProjection(p,width,height,minZ,maxZ,s))return false;
    R::contactRows(s,0.006f*strength,0.12f,0.01f*radius,c);
    return true;
}
static bool newWorldCamera(const float p[16],unsigned width,unsigned height,float minZ,float maxZ,float strength,float radius,
                           const float inverse[16],float (*c)[4]){
    R::Screen s;
    if(!R::screenFromProjection(p,width,height,minZ,maxZ,s))return false;
    R::contactRows(s,0.006f*strength,0.12f,0.01f*radius,c);
    R::cameraRows(s,inverse,c);
    return true;
}

static void projection(float px,float py,float n,float f,float out[16]){
    const float m[16]={px,0,0,0, 0,py,0,0, 0,0,f/(f-n),1, 0,0,-n*f/(f-n),0};
    std::memcpy(out,m,sizeof m);
}

static void patchRows(){
    float p[16];projection(1.10397f,1.96261f,.2f,2500.f,p);
    const float inverse[16]={0,-1,0,0, 0,0,1,0, 1,0,0,0, 100,200,30,1};
    for(unsigned size:{1920u,1u,3u}){
        float a[64][4],b[64][4];
        std::memset(a,0x3c,sizeof a);std::memset(b,0x3c,sizeof b);   // untouched rows must stay as they were
        CHECK(oldProjection(p,size,size*9/16+1,.0f,.94f,100,200,a)==newProjection(p,size,size*9/16+1,.0f,.94f,100,200,b));
        CHECK(!std::memcmp(a,b,sizeof a));
        std::memset(a,0x3c,sizeof a);std::memset(b,0x3c,sizeof b);
        CHECK(oldWorldCamera(p,size,size*9/16+1,.05f,.94f,80,150,inverse,a)&&newWorldCamera(p,size,size*9/16+1,.05f,.94f,80,150,inverse,b));
        CHECK(!std::memcmp(a,b,sizeof a));
    }
    // The same refusals: off-centre, orthographic, an empty depth range.
    float bad[16];float a[64][4];
    std::memcpy(bad,p,sizeof p);bad[8]=.1f;CHECK(!oldProjection(bad,8,8,0,1,1,1,a)&&!newProjection(bad,8,8,0,1,1,1,a));
    std::memcpy(bad,p,sizeof p);bad[11]=0;bad[15]=1;CHECK(!oldProjection(bad,8,8,0,1,1,1,a)&&!newProjection(bad,8,8,0,1,1,1,a));
    CHECK(!oldProjection(p,8,8,.5f,.5f,1,1,a)&&!newProjection(p,8,8,.5f,.5f,1,1,a));
    // near and far come back from A and B.
    R::Screen s;
    CHECK(R::screenFromProjection(p,1920,1080,0,.94f,s)&&std::fabs(s.nearZ-.2f)<1e-5f&&std::fabs(s.farZ-2500.f)<1.f&&s.wFromZ==1.f);
}

// The proxy's setScreenCamera before the move.
static void proxyRows(){
    const float inverse[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, -5,7,9,1};
    const float projection[3]={1.2f,2.1f,.999f};
    float a[68][4],b[68][4];
    std::memset(a,0x3c,sizeof a);std::memset(b,0x3c,sizeof b);
    const unsigned w=1280,h=721;const float nearZ=.3f,farZ=1800.f,minZ=.02f,maxZ=.94f;
    a[0][0]=1.f/w;a[0][1]=1.f/h;a[0][2]=nearZ;a[0][3]=farZ;
    a[1][0]=projection[0];a[1][1]=projection[1];a[1][2]=projection[2];a[1][3]=minZ;
    a[2][0]=1.f/(maxZ-minZ);
    std::memcpy(a[3],inverse,64);
    a[33][0]=float(w);a[33][1]=float(h);a[33][2]=float(w/2);a[33][3]=float(h/2);
    R::cameraRows({w,h,projection[0],projection[1],nearZ,farZ,minZ,maxZ,projection[2]},inverse,b);
    CHECK(!std::memcmp(a,b,sizeof a));
}

int main(){
    patchRows();
    proxyRows();
    if(failures){std::printf("%d check(s) failed\n",failures);return 1;}
    std::printf("effect registers: all checks passed\n");
    return 0;
}
