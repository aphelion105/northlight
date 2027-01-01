// Checks src/core/effect_registers.h, the screen camera rows every backend fills for Northlight's
// fullscreen effects, against the code each backend had before it moved there: the source-linked build's
// Projection and WorldCamera (wowdecomp patch, VulkanEffects.cpp) and the D3D9 proxy's setScreenCamera
// (src/world/world_frame_constants.inl). Built and run by tests/test_effect_registers.py.
#include "effect_registers.h"
#include "hdr_pipeline.h"
#include "atmosphere_parameters.h"
#include "color_transfer.h"
#include "directional_shadow_parameters.h"
#include "material_relief_parameters.h"
#include "moon_cloud_field.h"
#include "celestial_glow.h"
#include "spell_fog_march.h"
#include "../tideglass/src/render/underwater_lighting.h"
#include <limits>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

static int failures=0;
#define CHECK(cond) do{if(!(cond)){std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);++failures;}}while(0)
namespace R=NorthlightEffectRegisters;
static_assert(R::contactInput(false,0)==R::ContactInput::Neutral);
static_assert(R::contactInput(true,0)==R::ContactInput::Filtered);
static_assert(R::contactInput(true,1)==R::ContactInput::Filtered);
static_assert(R::contactInput(true,2)==R::ContactInput::Neutral);
static_assert(R::contactInput(true,3)==R::ContactInput::Neutral);
static_assert(R::contactInput(false,4)==R::ContactInput::Filtered);
static_assert(R::contactInput(false,5)==R::ContactInput::Raw);
static_assert(R::contactInput(true,6)==R::ContactInput::Neutral);
static_assert(R::contactInput(true,7)==R::ContactInput::Neutral);
static_assert(R::contactInput(true,8)==R::ContactInput::Filtered);
static_assert(R::contactInput(false,8)==R::ContactInput::Filtered);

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
    R::contactRows(s,R::contactStrength(unsigned(strength)),R::ContactBounce,R::contactRadius(unsigned(radius)),c);
    return true;
}
static bool newWorldCamera(const float p[16],unsigned width,unsigned height,float minZ,float maxZ,float strength,float radius,
                           const float inverse[16],float (*c)[4]){
    R::Screen s;
    if(!R::screenFromProjection(p,width,height,minZ,maxZ,s))return false;
    R::contactRows(s,R::contactStrength(unsigned(strength)),R::ContactBounce,R::contactRadius(unsigned(radius)),c);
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

static bool closeTo(float a,float b){return std::fabs(a-b)<1.e-6f;}

static void airAndClouds(){
    namespace A=NorthlightAtmosphere;
    float c[112][4]{};
    for(float night:{0.f,.5f,1.f})for(float density:{0.f,1.f,1.75f}){
        c[31][3]=night;
        c[29][3]=.6f;
        c[59][3]=A::air(night,density,.75f,c[32],c[22][3],.0012f);
        const auto direct=NorthlightSpellFog::worldMedium(c,c[59][3]);
        CHECK(closeTo(direct.forestAir,(.0035f+.0031f*night)*density));
        CHECK(closeTo(direct.airFloor,.0017f*density+.0012f));
        CHECK(closeTo(direct.volume[0],(.0055f+.0089f*night)*density));
        CHECK(closeTo(direct.volume[1],(.0037f+.00705f*night)*density));
        CHECK(direct.volume[2]==48 && direct.volume[3]==36 && direct.groundStrength==.6f);
        c[22][3]=-1; // Vulkan binds a shadow projection here.
        c[59][3]=A::air(night,density,.75f,c[32],c[111][0],.0012f);
        const auto vk=NorthlightSpellFog::mediumFromRows(c,c[111][0],c[59][3]);
        CHECK(vk.night==night && vk.groundStrength==1 && vk.forestAir==direct.forestAir && vk.airFloor==direct.airFloor);
        CHECK(!std::memcmp(vk.volume,direct.volume,sizeof vk.volume) && c[22][3]==-1);
    }
    A::lampRow(c[58],.8f,.5f);
    CHECK(c[58][0]==3.5f && c[58][1]==1.f/12 && closeTo(c[58][2],.2f) && closeTo(c[58][3],.072f));
    // The slider changes scattering while keeping the soft cap fixed.
    A::lampRow(c[58],1.f,1.f,0);
    CHECK(c[58][2]==0 && c[58][3]>0);
    A::lampRow(c[58],1.f,1.f,200);
    CHECK(closeTo(c[58][2],1.f) && closeTo(c[58][3],.18f));
    // Compare a dim halo and a bright lamp core with the previous defaults.
    A::lampRow(c[58],1.f);
    for(float light:{.02f,1.f}){
        const float peak=light*c[58][2],cap=c[58][3];
        const float glow=peak*cap/(cap+peak);
        const float previous=light*.25f*.12f/(.12f+light*.25f);
        CHECK(glow>=1.5f*previous && glow<.18f);
    }
    CHECK(closeTo(A::FirstSample+A::SecondSample,1) && closeTo(A::FirstSample*A::SecondSample,1.f/6));

    using namespace NorthlightRegionalFog;
    Field field;
    float eye[]={Spacing,2*Spacing,1.f};
    const auto empty=cloudZone(&field,eye,.4f);
    CHECK(!empty.valid && empty.dense==0 && empty.lush==.4f);
    field.texels[2*N+1].height=3.75f;
    field.lush[2*N+1]=1;
    const auto zone=cloudZone(&field,eye,0);
    CHECK(zone.valid && zone.dense==.5f && zone.lush==1);
    for(float x:{-1.f,(N-1)*Spacing,std::numeric_limits<float>::quiet_NaN()}){
        eye[0]=x;
        CHECK(!cloudZone(&field,eye,.5f).valid);
    }
    NorthlightMoonClouds::layer(c[0],.72f,"Northrend",1000.);
    CHECK(c[0][0]==.72f && c[0][1]==1050 && closeTo(c[0][2],.5f) && closeTo(c[0][3],.7f));
    NorthlightMoonClouds::layer(c[0],0,"Kalimdor",0);
    CHECK(c[0][1]==520 && c[0][2]==0 && c[0][3]==0);
}

static void lightAndMaterials(){
    namespace G=NorthlightCelestialGlow;
    namespace S=NorthlightDirectionalShadow;
    namespace M=NorthlightMaterialRelief;
    for(float value:{0.f,.02f,.04045f,.5f,1.f,1.5f,4.f})
        CHECK(closeTo(NorthlightColor::encode(NorthlightColor::decode(value)),value));
    CHECK(closeTo(NorthlightColor::decode(.5f),.21404114f) && NorthlightColor::decode(1.5f)>1.f);
    float rows[13][4]{};
    rows[7][3]=2;rows[8][3]=3;
    NorthlightCelestialDisc::Disc d{{1,0,0},{0,1,0},{0,0,1},{.2f,.4f,.6f},.02f,.7f};
    NorthlightCelestialDisc::discRows(rows,d);
    CHECK(rows[6][0]==1 && rows[6][3]==.02f && rows[9][2]==.6f && rows[9][3]==.7f);
    CHECK(rows[7][1]==1 && rows[8][2]==1 && rows[7][3]==2 && rows[8][3]==3);
    G::emissionRow(rows[12],false,true,0,true);
    CHECK(rows[12][0]==1.1f && rows[12][1]==20 && rows[12][2]==0 && rows[12][3]==1);
    G::emissionRow(rows[12],true,false,4,true);
    CHECK(rows[12][0]==4 && rows[12][1]==6 && rows[12][2]==1 && rows[12][3]==0);
    G::emissionRow(rows[12],false);
    CHECK(rows[12][2]==2.4f);
    S::Tuning(125,50,80).write(rows[7]);
    CHECK(rows[7][0]==1.25f && rows[7][1]==.5f && closeTo(rows[7][2],.8f) && rows[7][3]==2);
    CHECK(S::gain(0)==0 && S::receiverGain(0)==.01f && S::receiverGain(200)==1 && closeTo(S::gain(100),.85f));
    NorthlightQuality::Settings q;
    q.autoBumpStrength=80;q.autoParallaxDepth=150;q.autoParallaxShadows=0;q.autoCavity=1;q.autoCavityStrength=40;
    q.autoDisplacementStrength=100;q.autoModelDisplacementStrength=25;
    const M::Parameters p(q);
    CHECK(closeTo(p.strength,.8f) && closeTo(p.depth,.027f) && p.shadow==0 && closeTo(p.cavity,.4f));
    CHECK(closeTo(M::displacement(q,false).strength,.12f) && closeTo(M::displacement(q,true).strength,.03f));
    CHECK(M::heightOffset(0)==-.25f && M::heightOffset(50)==0 && M::heightOffset(100)==.25f);
    CHECK(closeTo(R::contactStrength(175),1.05f) && closeTo(R::contactRadius(125),1.25f));
}

static void underwater(){
    using namespace TideglassUnderwater;
    const auto shallow=lighting(true,0,2,.8f),deep=lighting(true,4,2,.8f),slime=lighting(false,0,2,.8f);
    CHECK(closeTo(shallow.daylight,.36f) && closeTo(shallow.distanceAsDepth,.15f));
    CHECK(deep.daylight==0 && deep.distanceAsDepth==.5f && slime.daylight==0 && slime.distanceAsDepth==.5f);
    CHECK(lighting(true,0,2,0).distanceAsDepth==shallow.distanceAsDepth);
    for(const bool foam:{false,true})for(const bool scenery:{false,true})for(const bool screen:{false,true}){
        const auto water=passes(false,foam,scenery,screen),below=passes(true,foam,scenery,screen);
        CHECK(water.scenery==(scenery&&screen) && below.scenery==water.scenery);
        CHECK(water.foam==(foam||water.scenery) && !below.foam);
    }
    CHECK(shader(false,true,true)==Shader::Scenery && shader(false,true,false)==Shader::Foam);
    CHECK(shader(false,false,true)==Shader::Basic && shader(false,false,false)==Shader::Basic);
    CHECK(shader(true,false,true)==Shader::SlimeScenery && shader(true,false,false)==Shader::Basic);
    CHECK(skyWeight(0,0,0,0)==1 && skyWeight(120,0,0,0)==0 && skyWeight(0,96,0,0)==0);
    CHECK(closeTo(skyWeight(90,0,0,0),.5f) && closeTo(skyWeight(0,0,.1f,0),.5f));
    CHECK(closeTo(skyWeight(0,0,0,-.2f),.5f) && skyWeight(0,0,0,.3f)==0);

    CHECK(overcast(0,800,.75f)==0 && overcast(0,2000,.75f)==0 && overcast(1,800,0)==0);
    CHECK(closeTo(overcast(0,500,.75f),.375f) && closeTo(overcast(0,50,.75f),.75f) && closeTo(overcast(1,2000,.75f),.75f));
    CHECK(closeTo(overcast(.5f,500,1),.75f));
    struct Style {float shallowColor[3],deepColor[3],abyssColor[3],waveSpeed;};
    const Style clear{{.1f,.5f,.4f},{0,.2f,.3f},{0,.1f,.1f},2};
    const float fog[4]={.5f,.5f,.5f,1};
    const auto same=weathered(clear,fog,0),dull=weathered(clear,fog,1);
    CHECK(same.shallowColor[1]==.5f && same.abyssColor[2]==.1f && dull.waveSpeed==2);
    // A grey fog leaves only the brightness of each colour, 15% darker.
    for(const auto* rgb:{dull.shallowColor,dull.deepColor,dull.abyssColor})CHECK(closeTo(rgb[0],rgb[1]) && closeTo(rgb[1],rgb[2]));
    CHECK(closeTo(dull.shallowColor[0],(.2126f*.1f+.7152f*.5f+.0722f*.4f)*.85f));
}

static void hdrTransport(){
    namespace H=NorthlightHdrSettingsContract;
    namespace P=NorthlightHdrPipeline;
    auto values=H::defaults();
    P::Controls controls(values);
    CHECK(controls.deband && controls.lightBoost==1.f && controls.legacyExpansion==0.f);
    values[H::Enabled]=1;values[H::LightBoost]=1.5f;values[H::LegacyExpansion]=.75f;values[H::BloomStrength]=.5f;
    controls.apply(values);
    CHECK(controls.requested && controls.lightBoost==1.5f && controls.legacyExpansion==.75f);
    const auto output=H::outputNits(values,1000);
    float rows[4][4]{};
    for(bool blur:{false,true}){
        P::presentation(controls,output,false,blur,{},3840,2160,rows);
        CHECK(rows[3][0]==1.f/3840 && rows[3][1]==1.f/2160);
        CHECK(rows[3][2]==1 && rows[3][3]==float(blur));
        CHECK(rows[1][3]==(blur?.5f:0.f));
    }
    values[H::Deband]=0;
    controls.apply(values);
    P::presentation(controls,output,false,true,{},3840,2160,rows);
    CHECK(rows[3][2]==0 && rows[3][3]==0);
    values[H::Deband]=1;controls.apply(values);
    P::presentation(controls,output,false,true,{},0,0,rows);
    CHECK(rows[3][0]==0 && rows[3][1]==0 && rows[3][2]==0 && rows[3][3]==0);

    namespace A=NorthlightAtmosphere;
    CHECK(A::scatterCeiling(false)==.38f);
    CHECK(A::scatterCeiling(true)>32.f);
    float sdr[4]{},hdr[4]{};
    A::lampRow(sdr,.75f,.5f,80,false);
    A::lampRow(hdr,.75f,.5f,80,true);
    CHECK(std::memcmp(sdr,hdr,sizeof(float)*3)==0);
    CHECK(std::fabs(hdr[2]-.15f)<1.e-6f);
    CHECK(sdr[3]==A::LampAbsorption*.375f && hdr[3]==A::scatterCeiling(true));
    for(bool high:{false,true}){
        A::lampRow(hdr,0.f,.5f,120,high);
        CHECK(hdr[2]==0 && hdr[3]>0 && std::isfinite(hdr[2]/hdr[3]));
        float rows[4][4]{};
        rows[2][1]=.5f;
        R::contactOutput(rows,high);
        CHECK(rows[2][3]==float(high) && rows[2][1]==.5f);
    }
}

int main(){
    hdrTransport();
    airAndClouds();
    lightAndMaterials();
    underwater();
    patchRows();
    proxyRows();
    if(failures){std::printf("%d check(s) failed\n",failures);return 1;}
    std::printf("effect registers: all checks passed\n");
    return 0;
}
