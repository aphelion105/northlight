// Checks src/vklayer/vklayer_logic.h: the camera projection decode, the fallback projection, mapped
// sizes, ao.ini lines and the contact AO push constants. Built and run by tests/test_vklayer_logic.py.
#include "vklayer_logic.h"
#include <cstdio>
#include <cstring>

static int failures=0;
#define CHECK(cond) do{if(!(cond)){std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);++failures;}}while(0)
static bool near(float a,float b,float tolerance){return std::fabs(a-b)<=tolerance;}

// The projection the stock client wrote at 16:9 (captured 2026-11-29, docs/x64-vulkan-layer.md).
static const float Client[16]={1.10397f,0,0,0, 0,1.96261f,0,0, 0,0,1.00008f,-.200016f, 0,0,1,0};

static void build(float px,float py,float n,float f,float out[16]){
    const float m[16]={px,0,0,0, 0,py,0,0, 0,0,f/(f-n),-n*f/(f-n), 0,0,1,0};
    std::memcpy(out,m,sizeof m);
}

static void projection(){
    nlvk::Projection p;
    CHECK(nlvk::projectionAt(Client,p));
    CHECK(near(p.px,1.10397f,1e-6f)&&near(p.py,1.96261f,1e-6f));
    CHECK(near(p.nearZ,.2f,1e-4f));
    CHECK(p.farZ>2400.f&&p.farZ<2600.f);   // B/(1-A): these 6-digit values give ~2497, the exact bits 2478

    float m[16];
    build(1.5f,2.f,.5f,5000.f,m);
    CHECK(nlvk::projectionAt(m,p)&&near(p.nearZ,.5f,1e-4f)&&near(p.farZ,5000.f,25.f));

    // Every rejection leaves the output untouched.
    const nlvk::Projection keep{9,9,9,9};
    auto rejects=[&](const float* q){nlvk::Projection o=keep;return !nlvk::projectionAt(q,o)&&o.px==9.f&&o.farZ==9.f;};
    float t[16];
    for(int r=0;r<4;++r)for(int c=0;c<4;++c)t[c*4+r]=Client[r*4+c];
    CHECK(rejects(t));                                   // column-major copy
    std::memcpy(m,Client,sizeof m);m[10]=-m[10];m[14]=-1;
    CHECK(rejects(m));                                   // OpenGL-style w row
    std::memcpy(m,Client,sizeof m);m[10]=.99f;
    CHECK(rejects(m));                                   // reversed Z (A < 1)
    std::memcpy(m,Client,sizeof m);m[11]=.2f;
    CHECK(rejects(m));                                   // B >= 0
    std::memcpy(m,Client,sizeof m);m[2]=.01f;
    CHECK(rejects(m));                                   // skewed / off-centre
    std::memcpy(m,Client,sizeof m);m[0]=0;
    CHECK(rejects(m));                                   // no x scale
    std::memcpy(m,Client,sizeof m);m[10]=NAN;
    CHECK(rejects(m));
    build(1.1f,1.9f,1.f,5.f,m);
    CHECK(rejects(m));                                   // far < 10 near: not a camera
    const float identity[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    CHECK(rejects(identity));
    const float zero[16]={};
    CHECK(rejects(zero));
}

static void fallback(){
    // The default 92.2 degree diagonal matches the client's matrix at 16:9.
    const nlvk::Projection p=nlvk::fallbackProjection(92.2f,16.f/9.f,.2f,2500.f);
    CHECK(near(p.px,1.10397f,2e-3f)&&near(p.py,1.96261f,3e-3f));
    CHECK(p.nearZ==.2f&&p.farZ==2500.f);
    CHECK(near(p.py/p.px,16.f/9.f,1e-4f));               // square pixels
    const nlvk::Projection wide=nlvk::fallbackProjection(120.f,16.f/9.f,.2f,2500.f);
    CHECK(wide.px<p.px&&wide.py<p.py);                   // wider view, smaller scales
}

static void mapped(){
    const uint64_t whole=~uint64_t(0);
    CHECK(nlvk::mappedBytes(0,4096,8192)==4096);         // an explicit size wins
    CHECK(nlvk::mappedBytes(0,whole,8192)==8192);        // VK_WHOLE_SIZE: rest of the allocation
    CHECK(nlvk::mappedBytes(1024,whole,8192)==7168);
    CHECK(nlvk::mappedBytes(8192,whole,8192)==0);
    CHECK(nlvk::mappedBytes(9000,whole,8192)==0);        // never wraps
    CHECK(nlvk::mappedBytes(0,whole,0)==0);              // allocation unknown: nothing readable
}

static void aoLines(){
    nlvk::AoSettings s;
    CHECK(s.nearZ==.2f&&s.farZ==2500.f&&s.fov==92.2f&&s.depthMax==.94f&&s.radius==2.f&&s.strength==.6f&&s.debug==0&&s.live);
    CHECK(nlvk::applyAoLine(s,"near=0.5\n")&&s.nearZ==.5f);
    CHECK(nlvk::applyAoLine(s,"  far = 3000  \n")&&s.farZ==3000.f);
    CHECK(nlvk::applyAoLine(s,"fov=70")&&s.fov==70.f);
    CHECK(nlvk::applyAoLine(s,"depthmax=0.9")&&s.depthMax==.9f);
    CHECK(nlvk::applyAoLine(s,"radius=3")&&s.radius==3.f);
    CHECK(nlvk::applyAoLine(s,"strength=50")&&near(s.strength,.3f,1e-6f));   // percent of 0.6
    CHECK(nlvk::applyAoLine(s,"debug=4")&&s.debug==4);
    CHECK(nlvk::applyAoLine(s,"live=0")&&!s.live);
    CHECK(nlvk::applyAoLine(s,"live=1")&&s.live);
    // Clamped to the same ranges as the environment variables (near allows .001).
    CHECK(nlvk::applyAoLine(s,"near=0")&&s.nearZ==.001f);
    CHECK(nlvk::applyAoLine(s,"far=1")&&s.farZ==50.f);
    CHECK(nlvk::applyAoLine(s,"fov=500")&&s.fov==160.f);
    CHECK(nlvk::applyAoLine(s,"depthmax=2")&&s.depthMax==1.f);
    CHECK(nlvk::applyAoLine(s,"radius=-1")&&s.radius==.1f);
    CHECK(nlvk::applyAoLine(s,"strength=1000")&&near(s.strength,1.2f,1e-6f));
    CHECK(nlvk::applyAoLine(s,"debug=9")&&s.debug==5);
    CHECK(nlvk::applyAoLine(s,"debug=-3")&&s.debug==0);
    // Ignored lines change nothing.
    const nlvk::AoSettings before=s;
    for(const char* line:{"","# comment","radius","radius=","radius=abc","RADIUS=4","unknown=1","radius=nan","=3"})
        CHECK(!nlvk::applyAoLine(s,line));
    CHECK(std::memcmp(&before,&s,sizeof s)==0);
}

static void push(){
    nlvk::AoSettings s;s.radius=3.f;s.debug=2;s.depthMax=.8f;s.strength=.45f;
    const nlvk::Projection p{1.25f,2.5f,.3f,4000.f};
    float c[16];
    nlvk::aoPushConstants(s,p,1920.f,1080.f,c);
    // vec4 imageAndClip, lighting, options, depthRange (contact_ao_common.glsl)
    CHECK(c[0]==1.f/1920.f&&c[1]==1.f/1080.f&&c[2]==.3f&&c[3]==4000.f);
    CHECK(c[4]==1.25f&&c[5]==2.5f&&c[6]==.45f&&c[7]==0.f);
    CHECK(c[8]==0.f&&c[9]==3.f&&c[10]==2.f&&c[11]==0.f);
    CHECK(c[12]==0.f&&c[13]==1.f/.8f&&c[14]==0.f&&c[15]==0.f);
}

int main(){
    projection();fallback();mapped();aoLines();push();
    std::printf(failures?"vklayer logic: %d failure(s)\n":"vklayer logic: all checks passed\n",failures);
    return failures?1:0;
}
