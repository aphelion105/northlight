#include "aurora_source.h"
#include "aurora_angular_integrate.h"
#include "aurora_source_projector.h"
#include "aurora_emission.h"
#include <cstring>
#include "aurora_emission_patch.h"
#include <cassert>
#include <limits>
#include <cstdio>
#include <vector>

namespace Angular=NorthlightAuroraAngular;
struct FlashComparison {
    Angular::Accumulator combined;
    NorthlightParticleLights::Sample reference{};
    Angular::FlashPeak peak;
    void add(unsigned face,const std::uint16_t* pixels,unsigned n,unsigned pitch){
        combined.addFace(face,pixels,n,pitch,&reference);
        peak.addFace(face,pixels,n,pitch);
        static_assert(sizeof(reference)==8*sizeof(float));
        assert(!std::memcmp(&peak.sample,&reference,sizeof reference));
    }
};

static void flashPeakAcrossFaces(){
    // First texel of each 2x2 RGBA16F face. Both peaks exceed the flash output limit.
    const std::uint16_t red[16]={0x4e00,0x4000,0,0};   // (24, 2, 0)
    const std::uint16_t green[16]={0,0x4c80,0x3c00,0}; // (0, 18, 1)
    for(bool redFirst:{true,false}){
        FlashComparison check;
        check.add(0,redFirst?red:green,2,16);
        check.add(4,redFirst?green:red,2,16);
        const auto& flash=check.peak.sample;
        const auto d=NorthlightAuroraAngular::direction(redFirst?0:4,-.5f,.5f);
        assert(flash.brightest==16&&flash.rgb[0]==16&&flash.rgb[1]==2&&flash.rgb[2]==0);
        for(unsigned c=0;c<3;++c)assert(std::fabs(flash.position[c]-d[c])<1e-6f);
        NorthlightAuroraSource::Snapshot source;
        assert(check.combined.finalize(1,1,source));
        assert(NorthlightAuroraSource::evaluate(source,d[0],d[1],d[2])[0]==24);
    }
}

static void flashOnly(){
    // All upper texels tie. Bright lower, horizon, alpha and padding values must be ignored.
    for(unsigned face=0;face<6;++face){
        FlashComparison check;
        std::uint16_t rows[3][16];
        for(unsigned y=0;y<3;++y){
            std::fill_n(rows[y],16,0x7bff);
            for(unsigned x=0;x<3;++x){
                const int z[]={1-int(x),int(x)-1,int(y)-1,1-int(y),1,-1};
                if(z[face]<=0)continue;
                auto* pixel=rows[y]+4*x;
                pixel[0]=0x7e01;pixel[1]=0x7c00;pixel[2]=0x4200; // NaN, infinity, 3
            }
        }
        check.add(face,rows[0],3,sizeof rows[0]);
        assert(check.peak.sample.brightest==(face==5?0.f:3.f));
    }
    FlashComparison ties;
    const std::uint16_t dim[]={1,0xfc00,0x8000,0x7bff}; // subnormal, negative infinity, negative zero
    ties.add(4,dim,1,8);
    assert(ties.peak.sample.brightest==Angular::halfToFloat(1));
    const std::uint16_t first[]={0x4e00,0x4000,0,0},equal[]={0,0x4e00,0x4000,0};
    ties.add(4,first,1,8);ties.add(4,equal,1,8);
    assert(ties.peak.sample.rgb[0]==16.f&&ties.peak.sample.rgb[1]==2.f);
    const std::uint16_t invalid[]={0x7bff,0,0,0};
    ties.add(6,invalid,1,8);ties.add(4,nullptr,1,8);ties.add(4,invalid,0,8);ties.add(4,invalid,1,7);

    // Compare after each face, including odd grids whose centre rounds near the horizon.
    std::uint32_t seed=0x5ca112eb;
    for(unsigned n:{1u,2u,3u,7u,32u,41u,64u,65u})for(unsigned start=0;start<6;++start){
        FlashComparison check;
        const unsigned stride=n*4+start;
        std::vector<std::uint16_t> pixels(stride*n);
        for(unsigned f=0;f<6;++f){
            for(auto& h:pixels){seed=1664525u*seed+1013904223u;h=std::uint16_t(seed>>16);}
            check.add((start+f)%6,pixels.data(),n,stride*2);
        }
    }
}

static void compareRadiance(){
    using namespace NorthlightAuroraSource;
    constexpr unsigned size=32;
    std::uint32_t seed=0x5391a143u;
    for(unsigned padding:{0u,3u,32u})for(unsigned scene=0;scene<6;++scene){
        const unsigned stride=size*4+padding;
        std::vector<std::uint16_t> cube(6*stride*size,0x5100); // Poison row padding.
        const std::uint16_t* faces[6];
        Angular::Accumulator direct,grid;
        for(unsigned f=0;f<6;++f){
            auto* start=cube.data()+f*stride*size;
            faces[f]=start;
            for(unsigned y=0;y<size;++y)for(unsigned x=0;x<size;++x){
                auto* pixel=start+y*stride+x*4;
                for(unsigned c=0;c<3;++c){
                    seed=1664525u*seed+1013904223u;
                    const std::uint16_t invalid[]={0x7c00,0x7e01,0xffff};
                    pixel[c]=scene==0?0:scene==1?0x3c00:scene==2?invalid[c]:
                        scene==3?(x==0&&y==31&&f==4?0x4600:0):
                        scene==4?(f==5?0x4c00:0):std::uint16_t(seed>>16);
                }
            }
            direct.addFaceDirect(f,start,size,stride*2);
            grid.addFace(f,start,size,stride*2);
            assert(!std::memcmp(direct.weights,grid.weights,sizeof direct.weights));
            assert(!std::memcmp(direct.sum,grid.sum,sizeof direct.sum));
        }
        Snapshot ref{},actual{};
        const bool active=direct.finalize(3,17,ref);
        assert(active==(scene==1||scene==3||scene==5));
        assert(Angular::integrateFaces(faces,size,stride*2,3,17,actual)==active);
        assert(actual.complete==ref.complete&&actual.selection==ref.selection&&actual.revision==ref.revision);
        assert(!std::memcmp(&actual.radiance,&ref.radiance,sizeof ref.radiance));
        assert(!Angular::integrateFaces(faces,size,size*8-1,3,17,actual)&&!actual.complete);
        faces[5]=nullptr;
        assert(!Angular::integrateFaces(faces,size,stride*2,3,17,actual)&&!actual.complete);
    }
}

int main(){
    compareRadiance();
    using namespace NorthlightAuroraSource;
    flashPeakAcrossFaces();
    flashOnly();
    assert(sector(0,0,0)==-1&&sector(0,1,-1)==-1);
    assert(sector(std::numeric_limits<float>::infinity(),0,1)==-1);
    // Every equal-solid-angle cell center must map to itself, independently
    // of radial distance. This also exercises the azimuth seam and zenith.
    for(unsigned z=0;z<HeightCount;++z)for(unsigned a=0;a<AzimuthCount;++a){
        const float height=(z+.5f)/HeightCount,angle=((a+.5f)/AzimuthCount-.5f)*2*Pi;
        const float r=std::sqrt(1-height*height),x=r*std::sin(angle),y=r*std::cos(angle);
        assert(sector(x,y,height)==int(z*AzimuthCount+a));
        assert(sector(x*120,y*120,height*120)==sector(x,y,height));
    }
    Snapshot s;s.selection=5;s.revision=1;s.complete=true;
    s.radiance.fill({.1f,.2f,.3f});assert(valid(s));
    assert(evaluate(s,0,0,1)[1]==.2f);assert(evaluate(s,0,0,-1)==RGB{});
    s.complete=false;assert(evaluate(s,0,0,1)==RGB{});s.complete=true;
    s.radiance[2][1]=-1;assert(!valid(s));s.radiance[2][1]=std::numeric_limits<float>::quiet_NaN();assert(!valid(s));
    const auto style=NorthlightAurora::Style{true,4,0,1};const auto scale=emissionScale(style);
    const auto light=additional({1,1,1,.5f},scale,true);assert(std::fabs(light[1]-2)<1e-6);
    assert(additional({1,1,1,0},scale,true)==RGB{});assert(additional({1,1,1,0},scale,false)[1]>3.99f);
    assert(emissionScale({})==RGB{});
    assert(hdrGain(0)==1&&hdrGain(1)==2&&hdrGain(3)==4&&hdrGain(-1)==1);
    assert(hdrGain(std::numeric_limits<float>::quiet_NaN())==1);
    for(unsigned major:{2u,3u}){
        // Minimal native COLOR material. The emitted transfer must preserve
        // the shader model, fit its budget and allocate runtime style away
        // from any native constant declaration.
        const std::uint32_t code[]={0xffff0000u|(major<<8),0x0200001fu,0x8000000au,0x900f0000u,0x02000001u,0x800f0800u,0x90e40000u,65535u};
        for(bool linear:{false,true}){std::vector<std::uint32_t> output;NorthlightAuroraNative::EmissionPatch info;
            assert(NorthlightAuroraNative::patchEmission(code,sizeof code/4,linear,output,info));
            std::vector<NorthlightHdrUi::Instruction> instructions;unsigned slots=0;
            assert(NorthlightHdrUi::parse(output.data(),output.size(),instructions,slots));
            assert(slots==info.originalSlots+info.addedSlots);assert(slots<=(major==2?64u:512u));
        }
    }
    NativeTriangle triangle{};triangle.vertices[0].position={-1,-1,1};triangle.vertices[1].position={2,-1,1};triangle.vertices[2].position={-1,2,1};
    float u=0,v=0;assert(intersect({0,0,1},triangle,u,v));assert(std::fabs(u-1.f/3)<1e-6&&std::fabs(v-1.f/3)<1e-6);
    assert(!intersect({0,0,-1},triangle,u,v));
    Snapshot projected;
    assert(project(std::vector<NativeTriangle>{triangle},5,9,[](unsigned,const NativeVertex&,RGB& out){out={.1f,.2f,.3f};return true;},projected,4));
    assert(valid(projected));float energy=0;for(const auto& cell:projected.radiance)energy+=cell[1];assert(energy>0);
    assert(!project(std::vector<NativeTriangle>{triangle},5,9,[](unsigned,const NativeVertex&,RGB& out){out={-1,0,0};return true;},projected,4));assert(!projected.complete);
    std::puts("PASS aurora source equal-solid-angle directions, scale invariance and incomplete/nonfinite rejection");
}
