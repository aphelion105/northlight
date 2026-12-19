// Scalar-reference equivalence for prepared point-shadow clip planes; optional ABBA microbenchmark.
#include "point_light_shadow.h"
#include "point_shadow_spans.h"
#include "point_shadow_tags.h"
#include "composite_distance.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>
#include <cstring>
using namespace NorthlightPointShadow;
struct Box{float lo[3],hi[3];bool valid=true;};
// Frozen replay_bounds.h broad phase, kept independent of the fused culler.
static bool outsideSphere(const Box& b,const float* center,float radius){
    if(!b.valid||!center||!std::isfinite(radius)||radius<0)return false;double distance=0;
    for(unsigned k=0;k<3;++k){if(!std::isfinite(center[k])||!std::isfinite(b.lo[k])||!std::isfinite(b.hi[k])||b.lo[k]>b.hi[k])return false;
        double delta=std::max({double(b.lo[k])-center[k],double(center[k])-b.hi[k],0.});distance+=delta*delta;}
    return distance>double(radius)*radius;
}
// Independent copy of the six bases in PointShadowFaces.glsl. Compare
// real float clip coordinates, including reversed Z at the face seams.
static bool shaderInside(const float* p,unsigned f,float range){
    const float z=(f%2?-1.f:1.f)*p[f/2];
    const float depth=.1f*(range-z)/(range-.1f);
    return depth>=0&&depth<=z&&std::abs(p[(f/2+1)%3])<=z&&std::abs(p[(f/2+2)%3])<=z;
}
// Independent dense reference for the cube bases, depth and texel offset.
static void denseProjection(const float* p,float nearZ,float farZ,unsigned face,float* out,unsigned resolution){
    static const float forward[6][3]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    static const float right[6][3]={{0,0,-1},{0,0,1},{1,0,0},{1,0,0},{1,0,0},{-1,0,0}};
    static const float up[6][3]={{0,1,0},{0,1,0},{0,0,-1},{0,0,1},{0,1,0},{0,1,0}};
    const float a=farZ/(farZ-nearZ),b=-nearZ*a,h=1.f/resolution;
    for(int i=0;i<16;++i)out[i]=0;
    for(int i=0;i<3;++i){
        out[i*4]=right[face][i]-h*forward[face][i];
        out[i*4+1]=up[face][i]+h*forward[face][i];
        out[i*4+2]=a*forward[face][i];out[i*4+3]=forward[face][i];
        for(int j=0;j<4;++j)out[12+j]-=p[i]*out[i*4+j];
    }
    out[14]+=b;
}
static void centeredProjections(){
    std::mt19937 rng(37503);
    std::uniform_real_distribution<float> unit(-1.f,1.f);
    float forward[6][16],reverse[6][16];
    assert(!centeredCube(nullptr,.1f,32,128,CenteredProjection::Forward,forward));
    for(unsigned n=0;n<128;++n){
        float p[3]={90.f*unit(rng),90.f*unit(rng),90.f*unit(rng)};
        if(n<8)for(unsigned k=0;k<3;++k)p[k]=(n&(1u<<k))?-0.f:0.f;
        const float range=.2f+56.f*std::abs(unit(rng));
        assert(centeredCube(p,.1f,range,256,CenteredProjection::Forward,forward));
        assert(centeredCube(p,.1f,range,128,CenteredProjection::InvertedYReverseZ,reverse));
        FaceClip prepared(forward),linked(reverse);
        for(unsigned f=0;f<6;++f){
            float old[16],actual[16];
            for(unsigned size:{127u,128u,256u}){
                denseProjection(p,.1f,range,f,old,size);
                assert(faceMatrix(p,.1f,range,f,actual,size));
                assert(!std::memcmp(old,actual,sizeof old));
            }
            for(unsigned r=0;r<4;++r){old[4*r]+=old[4*r+3]/256;old[4*r+1]-=old[4*r+3]/256;}
            assert(!std::memcmp(old,forward[f],sizeof old));
        }
        for(unsigned i=0;i<512;++i){
            float q[3],delta[3],lo[3],hi[3];
            for(unsigned k=0;k<3;++k){
                const float offset=i%7==0?range:i%7==1?.1f:i%7==2?.5f*range:unit(rng)*range*1.1f;
                q[k]=p[k]+(i&(1u<<k)?offset:-offset);
                delta[k]=q[k]-p[k];
                lo[k]=q[k]-std::abs(unit(rng));hi[k]=q[k]+std::abs(unit(rng));
            }
            assert(prepared.mask(lo,hi,true)==faceMask(lo,hi,true,forward));
            const unsigned mask=linked.mask(q,q,true);
            for(unsigned f=0;f<6;++f)if(shaderInside(delta,f,range))assert(mask&(1u<<f));
        }
    }
}
// Vary one assumption of the paired support test at a time. General
// projections still use the full scalar predicate, even at signed seams.
static void atypicalPlanes(){
    float origin[]={39.25f,-10.5f,207.5f};
    std::mt19937 rng(17011);
    std::uniform_real_distribution<float> delta(-24.f,24.f);
    for(unsigned change=0;change<8;++change){
        float m[6][16];
        for(unsigned f=0;f<6;++f){
            assert(faceMatrix(origin,.1f,32,f,m[f],128));
            const unsigned forward=f/2,other=(forward+1)%3;
            switch(change){
            case 0: break;
            case 1: m[f][4*other+3]=.25f;break;
            case 2: m[f][4*other+2]=.125f;break;
            case 3: m[f][4*forward]=2;break;
            case 4: m[f][4*forward+3]=0;break;
            case 5: m[f][4*other]=.85f;break;
            case 6: for(unsigned k=0;k<4;++k)m[f][4*k+1]*=-1;break;
            case 7: for(unsigned k=0;k<3;++k)m[f][4*k+1]=0;break;
            }
        }
        float input[6][16];
        std::memcpy(input,m,sizeof m);
        const FaceClip clip(input);
        // The scalar fallback must own its projection after the caller
        // recycles the scratch matrices for the next light.
        std::memset(input,0,sizeof input);
        for(unsigned i=0;i<512;++i){
            Box b{};
            for(unsigned k=0;k<3;++k){
                b.lo[k]=origin[k]+delta(rng);
                b.hi[k]=b.lo[k]+std::fabs(delta(rng))*.25f;
            }
            const auto reference=faceMask(b.lo,b.hi,true,m);
            const FaceClip::PreparedBounds bounds(b.lo,b.hi,true);
            assert(clip.mask(bounds)==reference);
            assert(clip.mask(b.lo,b.hi,true)==reference);
        }
    }
}
static void blockLists(){
    struct Range{uint32_t first,count;};
    using Vertex=std::array<float,3>;
    constexpr auto block=CasterBlocks::BlockVertices;
    constexpr uint32_t count=block*130+3;
    std::vector<Vertex> vertices(count);
    float m[6][16],p[3]={};
    assert(centeredCube(p,.1f,16,128,CenteredProjection::InvertedYReverseZ,m));
    const FaceClip clip(m);
    CasterBlocks blocks;
    std::array<Range,4> runs{};
    uint32_t used=0;
    auto build=[&]{blocks.build(count,[&](uint32_t i){return vertices[i];});};
    std::fill(vertices.begin(),vertices.end(),Vertex{40.f,0.f,0.f});
    build();
    assert(blocks.select(count,clip,0,runs,used)&&used==0);
    assert(!blocks.select(count-3,clip,0,runs,used)&&!blocks.select(count,clip,6,runs,used));
    vertices[count-1]={2,2,2};
    build();
    for(unsigned f:{0u,2u,4u}){
        assert(blocks.select(count,clip,f,runs,used)&&used==1);
        assert(runs[0].first==count-3&&runs[0].count==3);
    }
    for(unsigned i=0;i<count;i+=block){
        const unsigned f=(i/block)%12;
        if(f>=6)continue;
        Vertex v{};v[f/2]=f%2?-3.f:3.f;
        std::fill_n(vertices.begin()+i,std::min(block,count-i),v);
    }
    vertices[45*block][1]=NAN;
    build();
    for(unsigned f=0;f<6;++f){
        assert(blocks.select(count,clip,f,runs,used)&&used==runs.size());
        std::vector<bool> emitted(count);
        uint32_t previous=0;
        for(auto run:runs){
            assert(run.first>=previous&&run.first%3==0&&run.count%3==0&&run.count&&run.count<=count-run.first);
            previous=run.first+run.count;
            std::fill_n(emitted.begin()+run.first,run.count,true);
        }
        for(unsigned i=0;i<count;++i)if(shaderInside(vertices[i].data(),f,16)||i/block==45)assert(emitted[i]);
        assert(std::count(emitted.begin(),emitted.end(),false)>block);
    }
    blocks.build(2,[&](uint32_t i){return vertices[i];});
    assert(!blocks.select(count,clip,0,runs,used)&&!used);
}
template<class Tag> static void tagSearch(){
    // Exercise every tail and both dword halves of each unaligned block.
    // Recycled identities can reject an early candidate with the same tag.
    const Tag wanted=Tag(0xf0123456abcd4321ULL);
    for(size_t n=0;n<=161;++n){
        std::vector<Tag> tags(n+1,wanted);
        for(size_t i=0;i<n;++i){
            if(i%3==0)tags[i+1]^=1;
            if(i%3==1)tags[i+1]^=Tag(1)<<(sizeof(Tag)*8-1);
        }
        for(size_t minimum=0;minimum<=n;++minimum){
            size_t next=0;
            const auto advance=[&]{while(next<n&&tags[next+1]!=wanted)++next;};
            advance();
            const auto result=findTagged(tags.data()+1,n,wanted,[&](size_t i){
                assert(i==next);
                if(i>=minimum)return true;
                ++next;advance();return false;
            });
            assert(result==next);
        }
    }
}
int main(int argc,char** argv){
    tagSearch<std::uint32_t>();tagSearch<std::uint64_t>();
    {
        RecentSlots<3> memo;
        assert(memo.insert(5,1)==0&&memo.insert(5,1)==1&&memo.insert(7,1)==2);
        unsigned comparisons=0;
        assert(memo.find(6,2,[&](size_t){++comparisons;return true;})==3&&comparisons==0);
        assert(memo.find(5,2,[&](size_t i){++comparisons;return i==1;})==1&&comparisons==2);
        assert(memo.find(5,2,[](size_t i){return i==0;})==0);
        assert(memo.insert(8,3)==2);
        assert(memo.insert(9,3)==0); // Full hot set still makes bounded progress.
        memo.clear();
        assert(memo.find(9,4,[](size_t){return true;})==3);
        using namespace NorthlightComposite;
        for(unsigned bits=0;bits<64;++bits)for(Fog fog:{Fog::Missing,Fog::InComposite,Fog::Separate}){
            const auto passes=distancePasses(bits&1,bits&2,bits&4,bits&8,bits&16,fog,bits&32);
            const bool usable=(bits&7)==1;
            assert(passes.main==(usable&&(bits&8)));
            assert(passes.room==(usable&&(bits&16)&&(fog==Fog::Separate||(fog==Fog::InComposite&&(bits&32)))));
        }
    }
    for(unsigned axis=0;axis<3;++axis){
        Box box{{-2.f,1.f,-4.f},{-1.f,3.f,2.f}};
        double extent[3];
        assert(detail::bounds(box.lo,box.hi,extent));
        assert(extent[0]==2&&extent[1]==3&&extent[2]==4);
        for(float invalid:{NAN,INFINITY,-INFINITY}){
            auto a=box,b=box;
            a.lo[axis]=invalid;b.hi[axis]=invalid;
            assert(!detail::bounds(a.lo,a.hi,extent)&&!detail::bounds(b.lo,b.hi,extent));
        }
    }
    centeredProjections();
    atypicalPlanes();
    blockLists();
    std::mt19937 rng(0x30739543);std::uniform_real_distribution<float> unit(-1,1);unsigned checks=0;
    for(unsigned cube=0;cube<320;++cube){float matrices[6][16],p[3];for(float& x:p)x=unit(rng)*20000;
        // Use signed exponents explicitly; unsigned underflow must not make an invalid fixture.
        const float range=std::ldexp(1.f,int(cube%18)-8)+.2f;
        for(unsigned f=0;f<6;++f)assert(faceMatrix(p,.1f,range,f,matrices[f]));
        if(cube%11==0)matrices[cube%6][cube%16]=NAN;
        if(cube%13==0)matrices[cube%6][cube%16]=INFINITY;
        if(cube%17==0)for(auto& face:matrices)for(auto& x:face)x*=1e34f;
        const FaceClip prepared(matrices);
        NorthlightLocalLights::Light light{};std::copy_n(p,3,light.position);light.attenuationEnd=range;
        const FaceClip sphere(matrices,light);
        for(unsigned i=0;i<512;++i){Box b;
            for(unsigned k=0;k<3;++k){const float a=p[k]+unit(rng)*range*2;const float size=std::fabs(unit(rng))*range*.3f;b.lo[k]=a-size;b.hi[k]=a+size;}
            if(i%37==0)b.lo[i%3]=NAN;if(i%41==0)b.hi[i%3]=INFINITY;if(i%43==0)b.lo[i%3]=b.hi[i%3]+1;if(i%47==0)b.valid=false;
            const auto full=faceMask(b.lo,b.hi,b.valid,matrices);
            const FaceClip::PreparedBounds bounds(b.lo,b.hi,b.valid);
            assert(prepared.mask(b.lo,b.hi,b.valid)==full);
            assert(prepared.mask(bounds)==full);
            const unsigned requested=rng()&127;
            assert(prepared.mask(b.lo,b.hi,b.valid,requested)==(full&requested));++checks;
            const auto sphereMask=outsideSphere(b,p,range)?0:full;
            assert(sphere.mask(b.lo,b.hi,b.valid,requested)==(sphereMask&requested));
            assert(sphere.mask(bounds,requested)==(sphereMask&requested));
            if(i<4)for(unsigned subset=0;subset<128;++subset)assert(prepared.mask(b.lo,b.hi,b.valid,subset)==(full&subset));
            if(i<4)for(unsigned subset:{0u,1u,3u,7u,63u,127u}){
                const FaceClip partial(matrices,subset);
                assert(partial.mask(b.lo,b.hi,b.valid,subset)==(full&subset));
                assert(partial.mask(b.lo,b.hi,b.valid)==((full&subset)|(63&~subset)));
                assert(FaceClip(matrices,light,subset).mask(b.lo,b.hi,b.valid,subset)==(sphereMask&subset));
                assert(FaceClip(matrices,light,subset).mask(bounds,subset)==(sphereMask&subset));
            }
            if(i<4)for(unsigned invalid=0;invalid<4;++invalid){auto unknown=light;
                if(invalid==0)unknown.attenuationEnd=-1;if(invalid==1)unknown.attenuationEnd=NAN;
                if(invalid==2)unknown.position[0]=INFINITY;if(invalid==3)unknown.position[1]=NAN;
                assert(FaceClip(matrices,unknown).mask(b.lo,b.hi,b.valid,requested)==(full&requested));}
        }
    }
    {float matrices[6][16],p[]={10000.f,-5000.f,750.f};for(unsigned f=0;f<6;++f)assert(faceMatrix(p,.1f,48,f,matrices[f]));const FaceClip prepared(matrices);
        NorthlightLocalLights::Light light{};std::copy_n(p,3,light.position);light.attenuationEnd=48;const FaceClip sphere(matrices,light);
        assert(prepared.mask(nullptr,nullptr,true)==63);
        for(unsigned subset=0;subset<128;++subset)assert(prepared.mask(nullptr,nullptr,true,subset)==(subset&63));
        for(unsigned axis=0;axis<3;++axis)for(float delta:{-.1f,0.f,.1f,48.f,-48.f})for(int step=-16;step<=16;++step){Box b;
            for(unsigned k=0;k<3;++k)b.lo[k]=b.hi[k]=p[k];
            float x=p[axis]+delta;for(int n=0;n<std::abs(step);++n)x=std::nextafter(x,step<0?-INFINITY:INFINITY);
            b.lo[axis]=b.hi[axis]=x;assert(prepared.mask(b.lo,b.hi,true)==faceMask(b.lo,b.hi,true,matrices));++checks;
            assert(sphere.mask(b.lo,b.hi,true)==(outsideSphere(b,p,48)?0:prepared.mask(b.lo,b.hi,true)));
        }
    }
    // Adjacent floats around the shared overflow proof must keep the old masks.
    {float matrices[6][16],p[3]={};double maximum=0;
        for(unsigned f=0;f<6;++f){assert(faceMatrix(p,.1f,48,f,matrices[f]));for(float x:matrices[f])maximum=std::max(maximum,std::fabs(double(x)));}
        const float boundary=float(double(std::numeric_limits<float>::max())/(64.*8.*maximum));const FaceClip prepared(matrices);
        for(int step=-8;step<=8;++step)for(unsigned axis=0;axis<3;++axis)for(float sign:{-1.f,1.f}){Box b{};float x=boundary;
            for(int n=0;n<std::abs(step);++n)x=std::nextafter(x,step<0?-INFINITY:INFINITY);
            b.lo[axis]=b.hi[axis]=sign*x;assert(prepared.mask(b.lo,b.hi,true)==faceMask(b.lo,b.hi,true,matrices));++checks;}
    }
    // Arbitrary finite clip transforms include cancellation and overflow-adjacent inputs.
    for(unsigned n=0;n<10000;++n){float matrices[6][16];Box b;
        for(auto& face:matrices)for(float& x:face)x=std::ldexp(unit(rng),int(rng()%220)-110);
        for(unsigned k=0;k<3;++k){b.lo[k]=std::ldexp(unit(rng),int(rng()%220)-110);b.hi[k]=std::ldexp(unit(rng),int(rng()%220)-110);if(b.lo[k]>b.hi[k])std::swap(b.lo[k],b.hi[k]);}
        assert(FaceClip(matrices).mask(b.lo,b.hi,true)==faceMask(b.lo,b.hi,true,matrices));++checks;
    }
    std::printf("Prepared clip exact masks: %u cases; bytes=%zu\n",checks,sizeof(FaceClip));
    if(argc==1)return 0;
    const unsigned requested=argc>2?unsigned(std::strtoul(argv[2],nullptr,0))&63:63;
    float matrices[6][16],p[]={1345.f,-2499.f,317.f};for(unsigned f=0;f<6;++f)assert(faceMatrix(p,.1f,48,f,matrices[f]));const FaceClip prepared(matrices);
    const bool sphereBench=argc>3;const float spread=sphereBench?std::strtof(argv[3],nullptr):64;
    NorthlightLocalLights::Light light{};std::copy_n(p,3,light.position);light.attenuationEnd=48;const FaceClip sphere(matrices,light);
    std::vector<Box> boxes(8192);for(auto& b:boxes)for(unsigned k=0;k<3;++k){float a=p[k]+unit(rng)*spread,s=std::fabs(unit(rng))*8;b.lo[k]=a-s;b.hi[k]=a+s;}
    std::vector<double> times[2];volatile unsigned checksum=0;
    for(unsigned run=0;run<16;++run){const unsigned mode=(run/2)%2?1-run%2:run%2;unsigned sum=0;auto start=std::chrono::steady_clock::now();
        for(unsigned repeat=0;repeat<20;++repeat){
            if(sphereBench)for(const auto& b:boxes)sum+=mode?sphere.mask(b.lo,b.hi,b.valid,requested):
                outsideSphere(b,p,48)?0:prepared.mask(b.lo,b.hi,b.valid,requested);
            else for(const auto& b:boxes)sum+=argc>2?
                (mode?prepared.mask(b.lo,b.hi,true,requested):(prepared.mask(b.lo,b.hi,true)&requested)):
                (mode?prepared.mask(b.lo,b.hi,true):faceMask(b.lo,b.hi,true,matrices));
        }
        const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();checksum+=sum;if(run>=4)times[mode].push_back(ms);
    }
    for(unsigned mode=0;mode<2;++mode){std::sort(times[mode].begin(),times[mode].end());std::printf("mode=%u medianMs=%.6f candidates=163840 repeats=6 requested=%u\n",mode,(times[mode][2]+times[mode][3])*.5,requested);}
    std::printf("checksum=%u sphere=%u spread=%.1f\n",unsigned(checksum),sphereBench,spread);
}
