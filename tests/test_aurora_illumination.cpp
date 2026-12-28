#include "aurora_illumination.h"
#include "aurora_emission.h"
#include "aurora_asset_data.h"
#include "aurora_material_candidates.h"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace NorthlightAurora;
static void checkYellowGreen(std::uint64_t light,std::uint64_t mask){
    using namespace NorthlightAuroraNative;
    for(const auto& family:AssetFamilies){
        if(family.count!=21)continue;
        bool matches=true,first=false;
        for(unsigned j=0;j<family.count;++j){
            const auto index=AssetFamilyBatches[family.offset+j];
            const auto& batch=AssetBatches[index];
            matches&=batch.firstTexture==light&&batch.secondTexture==mask;
            first|=batch.first==0&&batch.minimum==0&&batch.vertices==60&&batch.primitives==56;
            matches&=AssetPaletteOffsets[index]!=~0u;
        }
        if(matches&&first)return;
    }
    assert(false&&"Missing complete AuroraYellowGreen draw family");
}
int main(){
    // Both retail BC1 and replacement BC3 artwork use the same SKIN. The
    // light and mask identities must come from the same archive view.
    using NorthlightAuroraNative::candidate;
    assert(candidate(0xb305625e67eec755ull,0x31545844,128,64));
    assert(candidate(0x93559ac73d26da1cull,0x31545844,32,16));
    assert(!candidate(0xb305625e67eec755ull,0x35545844,128,64));
    assert(candidate(0x33e3fff538efedfbull,0x35545844,128,64));
    checkYellowGreen(0x93559ac73d26da1cull,0xef49a7fc4797edccull);
    checkYellowGreen(0xd6ed76479860b6a7ull,0x5f9b4767929f6573ull);
    assert(weight("Northrend",true,.88,-.1f,-.1f)==1);
    for(const char* map:{static_cast<const char*>(nullptr),"","Azeroth","Kalimdor","Expansion01","northrend"})
        assert(weight(map,true,.88,-.1f,-.1f)==0);
    for(double day:{-.1,.2,.49,1.,std::numeric_limits<double>::quiet_NaN()})assert(weight("Northrend",true,day,-.1f,-.1f)==0);
    assert(weight("Northrend",false,.88,-.1f,-.1f)==0);
    for(float z:{0.f,.01f,1.1f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}){
        assert(weight("Northrend",true,.88,z,-.1f)==0);assert(weight("Northrend",true,.88,-.1f,z)==0);
    }
    float previous=0,maxStep=0,peak=0;unsigned active=0;double peakDay=0;bool green=false,purple=false;
    for(unsigned second=0;second<86400;++second){
        const double day=double(second)/86400;const auto orbit=NorthlightCelestialOrbit::evaluateNative(day);
        const auto out=style("Northrend",100,true,day);
        const float w=weight("Northrend",orbit.valid,day,orbit.sun.direction[2],orbit.moon.direction[2]);
        assert(out.enabled&&out.intensity==1&&out.revision);assert((out.gain>0)==(w>0));active+=out.gain>0;
        if(out.gain>0){assert(day>.5&&orbit.sun.direction[2]<0&&orbit.moon.direction[2]<0&&out.revision);
            green|=out.phase<.2f;purple|=out.phase>.6f;assert(out.phase>=0&&out.phase<=1);}
        if(w>peak){peak=w;peakDay=day;}
        assert(out.gain>=0&&out.gain<=4);if(second)maxStep=std::max(maxStep,std::fabs(out.gain-previous));previous=out.gain;
    }
    assert(active>3600&&active<3*3600&&green&&purple&&maxStep<.02f&&peak==1);
    assert(!style("Northrend",0,true,peakDay).enabled);
    assert(!style("Northrend",100,false,peakDay).enabled);
    auto normal=style("Northrend",100,true,peakDay),twice=style("Northrend",200,true,peakDay),clamped=style("Northrend",999,true,peakDay);
    assert(normal.enabled&&twice.enabled&&normal.gain*2==twice.gain&&twice.gain==clamped.gain);
    assert(normal.phase==twice.phase&&normal.revision!=twice.revision&&twice.revision==clamped.revision);
    assert(style("Northrend",0,true,peakDay).intensity==0);
    assert(normal.intensity==1&&twice.intensity==2);
    using NorthlightAuroraSource::display;
    const auto visible=display(normal),boosted=display(twice);
    assert(visible.changed()&&visible.intensity==1&&boosted.intensity==2);
    for(unsigned c=0;c<3;c++)assert(visible.emission[c]*2==boosted.emission[c]);
    const auto off=display(style("Northrend",0,true,peakDay));
    assert(off.changed()&&off.intensity==0&&off.emission==NorthlightAuroraSource::RGB{});
    assert(!display(style("Azeroth",100,true,peakDay)).changed());
    assert(!display(style("Northrend",100,true,.979,true)).changed());
    std::printf("PASS aurora shared style fullDay twilightSeconds=%u maxGainStep=%.9f palettes=2 nativeAllDay=1 nativeOffAtZero=1\n",active,maxStep);
}
