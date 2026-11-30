// Checks src/vklayer/vklayer_logic.h: the camera projection decode, the fallback projection, mapped
// sizes, ao.ini lines and the contact AO push constants. Built and run by tests/test_vklayer_logic.py.
#include "vklayer_logic.h"
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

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

static bool same(const nlvk::AoSettings& a,const nlvk::AoSettings& b){
    return a.nearZ==b.nearZ&&a.farZ==b.farZ&&a.fov==b.fov&&a.depthMax==b.depthMax&&a.radius==b.radius&&
           a.strength==b.strength&&a.debug==b.debug&&a.live==b.live&&a.hideClasses==b.hideClasses;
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
    CHECK(same(before,s));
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

using nlvk::DrawClass;
static DrawClass record(std::initializer_list<const char*> names){
    std::vector<std::string> v(names.begin(),names.end());
    return nlvk::shaderRecordClass(v);
}

static void classes(){
    // Every family in the 26 November client's VulkanShaders/manifest.txt.
    struct Case {const char* name;DrawClass c;};
    const Case cases[]={
        {"Terrain:13",DrawClass::Terrain},{"Terrain3_pcf:40",DrawClass::Terrain},{"Terrain0_env:1",DrawClass::Terrain},{"TerrainSM:0",DrawClass::Terrain},
        {"MapObjDiffuse_T1:5",DrawClass::Wmo},{"MapObjUDiffuse_T1_Refl:2",DrawClass::Wmo},{"MapObjEnvMetal:3",DrawClass::Wmo},
        {"Diffuse_T1:7",DrawClass::Model},{"Diffuse_Env_Env:7",DrawClass::Model},{"Combiners_Mod_Mod2x:3",DrawClass::Model},
        {"CDiffuse_T1:4",DrawClass::Particle},{"Color_T1:4",DrawClass::ParticleUnlit},
        {"Diffuse_Proj_Proj:1",DrawClass::Projected},{"Color_Proj_Proj:1",DrawClass::Projected},
        {"vsLiquidWater:2",DrawClass::Liquid},{"psLiquidMagma:0",DrawClass::Liquid},{"vsLiquidProcWater_Editor:1",DrawClass::Liquid},
        {"WaterRipples:0",DrawClass::Ripples},{"DetailDoodad:3",DrawClass::Detail},
        {"rain",DrawClass::Weather},{"rain@ff",DrawClass::Weather},{"snowpoint@ff",DrawClass::Weather},{"sand:1",DrawClass::Weather},{"patter",DrawClass::Weather},
        {"ShadowMap:10",DrawClass::Shadow},{"ShadowMapSL:0",DrawClass::Shadow},
        {"FFXGauss4:0",DrawClass::PostFx},{"FFXNetherCombine:1",DrawClass::PostFx},{"Desaturate:0",DrawClass::PostFx},
        {"UI:0",DrawClass::UI},
        {"Unheard:0",DrawClass::Unknown},{"",DrawClass::Unknown},{"rainbow",DrawClass::Unknown},{"Diffuse",DrawClass::Unknown},
    };
    for(const auto& c:cases)
        if(nlvk::shaderNameClass(c.name)!=c.c){std::printf("FAIL class of %s: %s\n",c.name,nlvk::drawClassName(nlvk::shaderNameClass(c.name)));++failures;}
    // Shared records: particles win over unlit particles, as in the proxy; any other mix is unknown.
    CHECK(record({"CDiffuse_T1:2","Color_T1:2"})==DrawClass::Particle);
    CHECK(record({"Color_T1:2","CDiffuse_T1:2","Color_T1:3"})==DrawClass::Particle);
    CHECK(record({"Diffuse_T1:1","Diffuse_T2:1"})==DrawClass::Model);
    CHECK(record({"Diffuse_T1:1","MapObjDiffuse_T1:1"})==DrawClass::Unknown);
    CHECK(record({"Color_T1:1","Diffuse_T1:1"})==DrawClass::Unknown);
    CHECK(record({})==DrawClass::Unknown);
    // Pipelines: the vertex shader decides, then the pixel shader; unlisted shaders are fixed-function.
    CHECK(nlvk::pipelineClass(DrawClass::Particle,true,DrawClass::Model,true)==DrawClass::Particle);
    CHECK(nlvk::pipelineClass(DrawClass::Unknown,false,DrawClass::PostFx,true)==DrawClass::PostFx);
    CHECK(nlvk::pipelineClass(DrawClass::Unknown,false,DrawClass::Unknown,false)==DrawClass::FixedFunction);
    CHECK(nlvk::pipelineClass(DrawClass::Unknown,true,DrawClass::Unknown,false)==DrawClass::Unknown);
    // Names round-trip and are distinct.
    for(unsigned i=0;i<nlvk::DrawClassCount;++i){
        uint32_t m=0;
        CHECK(nlvk::parseDrawClasses(nlvk::drawClassName(DrawClass(i)),m)&&m==(1u<<i));
    }
}

static void hide(){
    uint32_t m=7;
    CHECK(nlvk::parseDrawClasses("",m)&&m==0);
    CHECK(nlvk::parseDrawClasses("none",m)&&m==0);
    CHECK(nlvk::parseDrawClasses("liquid, particle,Ripples",m)&&
          m==(nlvk::drawClassBit(DrawClass::Liquid)|nlvk::drawClassBit(DrawClass::Particle)|nlvk::drawClassBit(DrawClass::Ripples)));
    CHECK(nlvk::parseDrawClasses("terrain # comment\n",m)&&m==nlvk::drawClassBit(DrawClass::Terrain));
    m=5;
    CHECK(!nlvk::parseDrawClasses("liquid,lava",m)&&m==5);
    CHECK(!nlvk::parseDrawClasses("liquid;particle",m)&&m==5);
    nlvk::AoSettings s;
    CHECK(s.hideClasses==0);
    CHECK(nlvk::applyAoLine(s,"hide = wmo, model\n")&&s.hideClasses==(nlvk::drawClassBit(DrawClass::Wmo)|nlvk::drawClassBit(DrawClass::Model)));
    CHECK(!nlvk::applyAoLine(s,"hide = trees")&&s.hideClasses==(nlvk::drawClassBit(DrawClass::Wmo)|nlvk::drawClassBit(DrawClass::Model)));
    CHECK(nlvk::applyAoLine(s,"hide=")&&s.hideClasses==0);
    CHECK(nlvk::applyAoLine(s,"  hide =terrain")&&s.hideClasses==nlvk::drawClassBit(DrawClass::Terrain));
    CHECK(nlvk::applyAoLine(s,"radius=3")&&s.hideClasses==nlvk::drawClassBit(DrawClass::Terrain));   // other keys leave it
}

// With a manifest path: every record of the client's VulkanShaders/manifest.txt must get a class, so a
// client build with new shader families fails here instead of drawing as "unknown".
static void manifest(const char* path){
    FILE* f=std::fopen(path,"r");
    if(!f){std::printf("FAIL cannot open %s\n",path);++failures;return;}
    std::vector<std::string> names;std::string record;
    unsigned records=0,unknown=0;
    unsigned perClass[nlvk::DrawClassCount]={};
    auto flush=[&]{
        if(record.empty())return;
        const DrawClass c=nlvk::shaderRecordClass(names);
        ++records;++perClass[unsigned(c)];
        if(c==DrawClass::Unknown&&++unknown<=10)std::printf("FAIL unclassified record %s (%s)\n",record.c_str(),names.empty()?"no names":names[0].c_str());
        names.clear();record.clear();
    };
    char line[1024];
    while(std::fgets(line,sizeof line,f)){
        char a[512]={};
        if(std::sscanf(line,"record %511s",a)==1){flush();record=a;}
        else if(std::sscanf(line,"name %511s",a)==1)names.push_back(a);
    }
    flush();
    std::fclose(f);
    failures+=unknown;
    CHECK(records>1000);
    std::printf("manifest: %u records:",records);
    for(unsigned i=0;i<nlvk::DrawClassCount;++i)if(perClass[i])std::printf(" %s=%u",nlvk::drawClassName(DrawClass(i)),perClass[i]);
    std::printf("\n");
}

int main(int argc,char** argv){
    projection();fallback();mapped();aoLines();push();classes();hide();
    if(argc>1)manifest(argv[1]);
    std::printf(failures?"vklayer logic: %d failure(s)\n":"vklayer logic: all checks passed\n",failures);
    return failures?1:0;
}
