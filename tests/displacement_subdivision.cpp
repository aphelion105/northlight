#include <windows.h>
#include <d3d9.h>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <fstream>
#define NorthlightDisplacementGeometry NorthlightDisplacementReference
#ifdef NORTHLIGHT_DISPLACEMENT_REFERENCE
#include NORTHLIGHT_DISPLACEMENT_REFERENCE
#else
#include "fixtures/reference/displacement_geometry-93fd5436.h"
#endif
#undef NorthlightDisplacementGeometry
#include "displacement_geometry.h"

namespace G=NorthlightDisplacementGeometry;
namespace R=NorthlightDisplacementReference;
struct Vertex {float position[3],normal[3],uv[2],weights[4];unsigned char bones[4];DWORD color;};
const D3DVERTEXELEMENT9 declaration[]={
    {0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},
    {0,12,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_NORMAL,0},
    {0,24,D3DDECLTYPE_FLOAT2,0,D3DDECLUSAGE_TEXCOORD,0},
    {0,32,D3DDECLTYPE_FLOAT4,0,D3DDECLUSAGE_BLENDWEIGHT,0},
    {0,48,D3DDECLTYPE_UBYTE4,0,D3DDECLUSAGE_BLENDINDICES,0},
    {0,52,D3DDECLTYPE_D3DCOLOR,0,D3DDECLUSAGE_COLOR,0},D3DDECL_END()};
struct Fixture {
    G::Mesh mesh;std::vector<std::array<float,2>> uv;std::vector<float> blend;
    G::Height height;R::Height reference;
    Fixture(unsigned side,bool seams,bool duplicate=false){
        height.width=height.height=32;height.values.resize(1024);
        for(unsigned i=0;i<1024;++i)height.values[i]=float((i*37+i/11)%256)/255;
        reference.width=height.width;reference.height=height.height;reference.values=height.values;
        mesh.indexed=true;mesh.topology=D3DPT_TRIANGLELIST;mesh.streams[0].stride=sizeof(Vertex);
        const auto vertex=[&](unsigned x,unsigned y){
            Vertex v={{float(x),float(y),float((x+y)%3)*.02f},{.1f,.2f,1},{float(x)/side,float(y)/side}, {.5f,.25f,.25f,0},{0,3,7,0},0x7f123456};
            const unsigned id=mesh.vertexCount++;const auto* p=reinterpret_cast<const unsigned char*>(&v);
            mesh.streams[0].bytes.insert(mesh.streams[0].bytes.end(),p,p+sizeof v);
            uv.push_back({v.uv[0],v.uv[1]});blend.push_back(float((x+y)%5)/4);return id;
        };
        if(!seams)for(unsigned y=0;y<=side;++y)for(unsigned x=0;x<=side;++x)vertex(x,y);
        for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){
            unsigned a,b,c,d;
            if(seams){a=vertex(x,y);b=vertex(x+1,y);c=vertex(x,y+1);d=vertex(x+1,y+1);}
            else{a=y*(side+1)+x;b=a+1;c=a+side+1;d=c+1;}
            mesh.indices.insert(mesh.indices.end(),{a,b,c,c,b,d});
        }
        if(duplicate){const auto indices=mesh.indices;for(size_t i=0;i<indices.size();i+=3)mesh.indices.insert(mesh.indices.end(),{indices[i+2],indices[i+1],indices[i]});}
        mesh.primitiveCount=unsigned(mesh.indices.size()/3);
    }
    bool build(bool old,G::Mesh& output,unsigned factor,bool terrain,bool gpu,bool layered,unsigned influences,const D3DVERTEXELEMENT9* decl=declaration,unsigned count=7)const{
        if(old)return R::build(mesh,decl,count,uv,reference,factor,terrain,true,false,output,
            layered?&reference:nullptr,layered?&uv:nullptr,layered?&blend:nullptr,influences,gpu);
        return G::build(mesh,decl,count,uv,height,factor,terrain,true,false,output,
            layered?&height:nullptr,layered?&uv:nullptr,layered?&blend:nullptr,influences,gpu);
    }
};
static unsigned cases=0;static std::uint64_t compared=0;
static void equal(const G::Mesh& a,const G::Mesh& b){
    assert(a.vertexCount==b.vertexCount&&a.primitiveCount==b.primitiveCount&&a.indices==b.indices);
    for(unsigned s=0;s<4;++s){assert(a.streams[s].stride==b.streams[s].stride&&a.streams[s].bytes==b.streams[s].bytes);compared+=a.streams[s].bytes.size();}
}
struct ScratchMemory:std::pmr::memory_resource {
    std::pmr::memory_resource* upstream=std::pmr::get_default_resource();
    size_t allocations=0,live=0,peak=0;
    ScratchMemory(){std::pmr::set_default_resource(this);}
    ~ScratchMemory(){std::pmr::set_default_resource(upstream);assert(live==0);}
    void* do_allocate(size_t bytes,size_t alignment)override{
        void* p=upstream->allocate(bytes,alignment);++allocations;live+=bytes;peak=std::max(peak,live);return p;
    }
    void do_deallocate(void* p,size_t bytes,size_t alignment)override{assert(live>=bytes);live-=bytes;upstream->deallocate(p,bytes,alignment);}
    bool do_is_equal(const std::pmr::memory_resource& other)const noexcept override{return this==&other;}
};
static void compare(const Fixture& f,unsigned factor,bool terrain,bool gpu,bool layered,unsigned influences,const D3DVERTEXELEMENT9* decl=declaration,unsigned count=7){
    G::Mesh a,b;const bool before=f.build(true,a,factor,terrain,gpu,layered,influences,decl,count);
    ScratchMemory memory;
    const bool after=f.build(false,b,factor,terrain,gpu,layered,influences,decl,count);
    assert(memory.live==0&&memory.peak<4u*1024*1024);
    assert(before==after);equal(a,b);
    ++cases;
}
static volatile unsigned sink;
static void benchmark(const char* name,const Fixture& f,unsigned factor,unsigned influences,bool gpu,const D3DVERTEXELEMENT9* decl=declaration,unsigned count=7){
    std::vector<double> times[2];
    for(unsigned round=0;round<13;++round)for(unsigned turn=0;turn<2;++turn){
        const unsigned mode=(round+turn)&1;const auto start=std::chrono::steady_clock::now();
        for(unsigned repeat=0;repeat<8;++repeat){G::Mesh output;assert(f.build(mode==0,output,factor,false,gpu,false,influences,decl,count));sink=output.vertexCount;}
        if(round>=3)times[mode].push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/8);
    }
    for(auto& t:times)std::sort(t.begin(),t.end());
    const double a=times[0][times[0].size()/2],b=times[1][times[1].size()/2];
    std::printf("SUBDIVISION_BENCH name=%s baselineMs=%.6f currentMs=%.6f ratio=%.4f\n",name,a,b,b/a);
}
static void edgeSamples(){
    for(bool gpu:{false,true}){
        // The triangle cap reduces this odd factor from three to one.
        Fixture dense(45,false);
        compare(dense,3,true,gpu,false,0);
        // Share an edge across more than two faces. Reverse both winding
        // and first arrival, and reject the final degenerate triangle.
        Fixture varied(3,false);
        varied.mesh.indices.insert(varied.mesh.indices.end(),{0,1,4,0,1,5,0,1,7,0,0,1});
        varied.mesh.primitiveCount=unsigned(varied.mesh.indices.size()/3);
        for(unsigned factor=2;factor<15;++factor){
            compare(varied,factor,false,gpu,false,0);
            std::reverse(varied.mesh.indices.begin(),varied.mesh.indices.end());
            compare(varied,factor,false,gpu,false,0);
        }
    }
}
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET) && defined(__SSE2__)
static void channelRounding(){
    const auto saved=_mm_getcsr();
    for(unsigned mode=0;mode<8;++mode){
        _mm_setcsr((saved&~0xe040u)|((mode&3u)<<13)|((mode&4u)?0x8040u:0));
        for(unsigned type:{4u,5u,8u})for(int i=-1;i<257;++i){
            const float m=(i+.5f)/(type==5?1.f:255.f);
            G::Four values={m,std::nextafter(m,-INFINITY),std::nextafter(m,INFINITY),float(i)};
            unsigned char a[4],b[4];
            assert(R::encode(a,type,values)&&G::encode(b,type,values)&&!std::memcmp(a,b,4));
        }
    }
    _mm_setcsr(saved);
}
#endif
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET) && defined(__SSE2__)
static void parallelSubdivision(bool timing){
    const D3DVERTEXELEMENT9 layout[]={declaration[0],declaration[1],declaration[2],declaration[5],D3DDECL_END()};
    NorthlightWmoVertexColor::Layout lighting;
    lighting.count=3;lighting.color.inputs={{0,0,0},{1,3,0},{2,10,0}};
    lighting.semantic={1,2,3,4,5,8,9,10,11,12};
    NorthlightJobs::System pool;
    const auto check=[&](const Fixture& f,unsigned factor,bool terrain,bool gpu,bool layer,bool midpoint,bool valid=true){
        const auto build=[&](G::Mesh& out,NorthlightJobs::System* jobs){
            return G::build(f.mesh,layout,5,f.uv,f.height,factor,terrain,true,false,out,
                layer?&f.height:nullptr,layer?&f.uv:nullptr,layer?&f.blend:nullptr,0,gpu,
                terrain?nullptr:&lighting,midpoint,jobs);
        };
        G::Mesh serial,parallel;
        assert(build(serial,nullptr)==valid);
        pool.timing(true);pool.take();
        assert(build(parallel,&pool)==valid);
        const auto stats=pool.take();pool.timing(false);
        equal(serial,parallel);++cases;
        if(!valid){assert(!parallel.vertexCount&&parallel.indices.empty()&&parallel.streams[0].bytes.empty());return;}
        if(!pool.workers()||serial.vertexCount<1536)assert(!stats.jobs);
        else assert(stats.jobs>1&&stats.jobs<=pool.workers()+1);
        if(!timing||!pool.workers()||factor!=4||f.mesh.vertexCount!=1089)return;
        std::vector<double> us[2];
        for(unsigned block=0;block<10;++block)for(unsigned turn:{0u,1u,1u,0u}){
            const auto mode=turn^(block&1);
            const auto start=std::chrono::steady_clock::now();
            G::Mesh output;assert(build(output,mode?&pool:nullptr));sink=output.vertexCount;
            if(block>=2)us[mode].push_back(std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count());
            equal(serial,output);
        }
        for(auto& values:us)std::sort(values.begin(),values.end());
        std::printf("SUBDIVISION_POOL workers=%u terrain=%u gpuHeight=%u vertices=%u serialUs=%.2f parallelUs=%.2f\n",
            pool.workers(),unsigned(terrain),unsigned(gpu),serial.vertexCount,us[0][8],us[1][8]);
    };
    Fixture grid(32,false);
    check(grid,4,false,false,false,true); // A pool which has not started stays inline.
    for(unsigned workers:{4u,8u}){
        assert(pool.startWithWorkers(workers));
        check(grid,4,false,false,false,true);
        // A single WMO draw with mixed island factors, private colour payloads
        // and shared diagonal samples must agree across the job boundary.
        for(bool gpu:{false,true}){
            Fixture panels(16,true);
            for(auto& coord:panels.uv)for(auto& x:coord)x*=32;
            auto run=[&](G::Mesh& out,NorthlightJobs::System* workers){
                G::WmoFocus focus{{.5f,.5f,1.f},1.f};
                assert(G::build(panels.mesh,layout,5,panels.uv,panels.height,16,false,false,false,out,
                    nullptr,nullptr,nullptr,0,gpu,&lighting,false,workers,&focus));
                assert(out.indices[2*16*16*3]==17*17);
            };
            G::Mesh serial,parallel;
            run(serial,nullptr);run(parallel,&pool);
            equal(serial,parallel);++cases;
        }
        check(grid,4,true,false,true,true);
        check(grid,4,true,true,false,true);
        check(Fixture(4,false),4,false,false,false,true);
        check(Fixture(16,true),8,false,false,false,true);
        check(Fixture(16,false,true),4,false,false,false,false);
        check(Fixture(64,false),2,false,false,false,true);
        check(Fixture(64,false),2,false,false,false,false);
        check(Fixture(1,false),128,true,false,true,false);
        check(Fixture(64,true),2,false,false,false,true,false); // Vertex limit.
        Fixture invalid(16,false);
        std::memset(invalid.mesh.streams[0].bytes.data()+12,0,12);
        check(invalid,8,false,false,false,true,false);
        // Workers predate the caller's rounding/denormal change.
        const auto saved=_mm_getcsr();
        for(unsigned mode=0;mode<8;++mode){
            const auto csr=(saved&~0xe040u)|((mode&3u)<<13)|((mode&4u)?0x8040u:0);
            _mm_setcsr(csr);
            check(Fixture(12,false),4,false,false,true,true);
            assert((_mm_getcsr()&0xffc0u)==(csr&0xffc0u));
        }
        _mm_setcsr(saved);
        pool.shutdown();
    }
    check(grid,4,true,true,false,true);
}
#endif
int main(int argc,char** argv){
    edgeSamples();
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET) && defined(__SSE2__)
    channelRounding();
#endif
    bool timing=false;std::vector<const char*> fixtures;
    for(int i=1;i<argc;++i){if(!std::strcmp(argv[i],"--benchmark"))timing=true;else fixtures.push_back(argv[i]);}
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET) && defined(__SSE2__)
    parallelSubdivision(timing);
#endif
    for(unsigned side:{1u,8u,32u})for(bool seams:{false,true})for(bool duplicate:{false,true}){
        Fixture f(side,seams,duplicate);
        for(unsigned factor:{2u,4u,8u,128u})for(bool terrain:{false,true})for(unsigned mode=0;mode<3;++mode)
            compare(f,factor,terrain,mode==1,mode==2,seams?4:0);
    }
    Fixture f(8,false);const D3DVERTEXELEMENT9 noNormal[]={declaration[0],declaration[2],declaration[5],D3DDECL_END()};
    compare(f,8,false,false,false,0,noNormal,4);
    for(auto& p:f.uv){p[0]*=7;p[1]-=3;}compare(f,8,false,false,true,4);
    for(unsigned i=0;i<f.mesh.vertexCount;++i)f.mesh.streams[0].bytes[i*sizeof(Vertex)+48]=static_cast<unsigned char>(i%31);
    compare(f,8,false,false,false,4);
    f.uv[0][0]=NAN;compare(f,8,false,false,false,0);
    f.uv[0][0]=0;f.mesh.indices[0]=UINT_MAX;compare(f,8,false,false,false,0);
    Fixture strip(1,false);strip.mesh.indexed=false;strip.mesh.topology=D3DPT_TRIANGLESTRIP;strip.mesh.indices.clear();compare(strip,8,true,true,false,0);
    // Float bone IDs exercise the accepted rounding tolerance; unused bad
    // skin data must not invalidate a draw that never references that vertex.
    for(float id:{.0004f,.0011f,-.0004f,255.0004f,NAN,INFINITY}){
        Fixture f(1,false);auto elements=std::array<D3DVERTEXELEMENT9,7>{};std::copy_n(declaration,7,elements.begin());
        elements[4].Type=D3DDECLTYPE_FLOAT4;elements[5].Offset=64;
        auto& stream=f.mesh.streams[0];std::vector<unsigned char> bytes(f.mesh.vertexCount*68);
        for(unsigned i=0;i<f.mesh.vertexCount;++i){std::memcpy(bytes.data()+i*68,stream.bytes.data()+i*stream.stride,48);const float ids[]={id,3,7,0};std::memcpy(bytes.data()+i*68+48,ids,16);std::memcpy(bytes.data()+i*68+64,stream.bytes.data()+i*stream.stride+52,4);}
        stream.stride=68;stream.bytes=std::move(bytes);compare(f,8,false,false,false,4,elements.data(),7);
    }
    {Fixture f(1,false);const auto stride=f.mesh.streams[0].stride;auto& bytes=f.mesh.streams[0].bytes;const auto start=bytes.size();bytes.resize(start+stride);std::memcpy(bytes.data()+start,bytes.data(),stride);
     const float invalid=NAN;std::memcpy(bytes.data()+start+32,&invalid,4);++f.mesh.vertexCount;f.uv.push_back({0,0});f.blend.push_back(0);compare(f,8,false,false,false,4);}
    {Fixture dense(32,true);ScratchMemory memory;G::Mesh output;assert(dense.build(false,output,4,false,true,false,0));
     assert(memory.live==0);std::printf("SUBDIVISION_SCRATCH allocations=%zu peakBytes=%zu retainedBytes=%zu vertices=%u\n",memory.allocations,memory.peak,memory.live,output.vertexCount);}
    // Corner reuse must survive changed first appearances and duplicate faces.
    for(unsigned rotation=0;rotation<3;++rotation)for(bool reverse:{false,true}){
        Fixture f(8,false,true);for(size_t i=0;i<f.mesh.indices.size();i+=3)std::rotate(f.mesh.indices.begin()+i,f.mesh.indices.begin()+i+rotation,f.mesh.indices.begin()+i+3);
        if(reverse)std::reverse(f.mesh.indices.begin(),f.mesh.indices.end());
        for(unsigned factor:{2u,4u,8u})for(bool gpu:{false,true})compare(f,factor,false,gpu,false,4);
    }
#ifdef NORTHLIGHT_DISPLACEMENT_REFERENCE
    // The optional frozen production reference also supports WMO colour payloads.
    for(unsigned count=1;count<=3;++count)for(bool duplicate:{false,true}){
        Fixture f(4,false,duplicate);for(unsigned i=0;i<f.mesh.vertexCount;++i){const DWORD color=0x70123456u+i*12345;std::memcpy(f.mesh.streams[0].bytes.data()+i*sizeof(Vertex)+52,&color,4);}
        NorthlightWmoVertexColor::Layout color;color.count=count;
        for(unsigned i=0;i<count;++i)color.color.inputs.push_back({i,i==0?10u:i==1?0u:3u,0});
        const unsigned semantic[]={1,2,3,4,5,8,9,10,11,12};std::copy_n(semantic,color.attributes(),color.semantic.begin());
        for(unsigned factor:{2u,4u,8u})for(bool gpu:{false,true}){
            G::Mesh a,b;const bool before=R::build(f.mesh,declaration,7,f.uv,f.reference,factor,false,true,false,a,nullptr,nullptr,nullptr,0,gpu,&color);
            const bool after=G::build(f.mesh,declaration,7,f.uv,f.height,factor,false,true,false,b,nullptr,nullptr,nullptr,0,gpu,&color);
            assert(before&&after);equal(a,b);++cases;
        }
    }
#endif
    const D3DVERTEXELEMENT9 native[]={
        {0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},{0,12,D3DDECLTYPE_UBYTE4N,0,D3DDECLUSAGE_BLENDWEIGHT,0},
        {0,16,D3DDECLTYPE_UBYTE4,0,D3DDECLUSAGE_BLENDINDICES,0},{0,20,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_NORMAL,0},
        {0,32,D3DDECLTYPE_FLOAT2,0,D3DDECLUSAGE_TEXCOORD,0},D3DDECL_END()};
    const auto stock=[](Fixture& f){
        auto& stream=f.mesh.streams[0];std::vector<unsigned char> bytes(size_t(f.mesh.vertexCount)*48);
        for(unsigned i=0;i<f.mesh.vertexCount;++i){const auto* src=stream.bytes.data()+size_t(i)*stream.stride;auto* dst=bytes.data()+size_t(i)*48;
            std::memcpy(dst,src,12);const unsigned char weights[]={128,64,63,0};std::memcpy(dst+12,weights,4);std::memcpy(dst+16,src+48,4);
            std::memcpy(dst+20,src+12,12);std::memcpy(dst+32,src+24,8);}
        stream.stride=48;stream.bytes=std::move(bytes);
    };
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET) && defined(__SSE2__)
    {
        NorthlightJobs::System pool;
        assert(pool.startWithWorkers(5));pool.timing(true);
        const auto check=[&](const Fixture& f,bool dispatch,bool valid=true,bool gpu=true,unsigned influences=4){
            const bool packed=f.mesh.streams[0].stride==48;
            const auto build=[&](G::Mesh& out,NorthlightJobs::System* jobs){
                return G::build(f.mesh,packed?native:declaration,packed?6:7,f.uv,f.height,4,false,true,false,
                    out,nullptr,nullptr,nullptr,influences,gpu,nullptr,false,jobs);
            };
            G::Mesh serial,parallel;
            assert(build(serial,nullptr)==valid);
            pool.take();assert(build(parallel,&pool)==valid);
            const auto jobs=pool.take().jobs;
            if(dispatch)assert(jobs>1&&jobs<=pool.workers()+1);
            else assert(!jobs);
            assert(serial.topology==parallel.topology&&serial.indexed==parallel.indexed);
            equal(serial,parallel);++cases;
            if(!valid)assert(!parallel.vertexCount&&parallel.indices.empty()&&parallel.streams[0].bytes.empty());
        };
        Fixture small(9,false),large(10,false),seams(32,true),mixed(32,false);
        stock(small);stock(large);stock(seams);stock(mixed);
        check(small,false);check(large,true); // 1351 vs 1663 emitted vertices.
        check(seams,false);check(Fixture(32,false),false); // All pinned or float weights.
        check(mixed,false,true,true,0);
        auto& m=mixed.mesh;auto& bytes=m.streams[0].bytes;
        const unsigned char single[]={127,0,0,0,7,0,0,0};
        for(unsigned v=0;v<m.vertexCount;++v)if(v%33>16)std::memcpy(bytes.data()+size_t(v)*48+12,single,8);
        const auto saved=_mm_getcsr();
        for(unsigned mode=0;mode<8;++mode){
            const auto csr=(saved&~0xe040u)|((mode&3u)<<13)|((mode&4u)?0x8040u:0);
            _mm_setcsr(csr);check(mixed,true,true,mode&1);
            assert((_mm_getcsr()&0xffc0u)==(csr&0xffc0u));
        }
        _mm_setcsr(saved);
        // Unused zero weights are legal. Referencing them fails before dispatch.
        const unsigned tail=m.vertexCount++;bytes.resize(size_t(m.vertexCount)*48);mixed.uv.push_back({0,0});
        check(mixed,true);m.indices.back()=tail;check(mixed,false,false);
        // A bad normal is rejected by emit after dispatch and clears all output.
        std::memset(large.mesh.streams[0].bytes.data()+20,0,12);check(large,true,false);
        pool.shutdown();
    }
#endif
    for(unsigned side:{1u,8u,32u})for(bool seams:{false,true})for(bool duplicate:{false,true}){
        Fixture f(side,seams,duplicate);stock(f);
        for(unsigned factor:{2u,4u,8u,128u})for(unsigned influences:{0u,1u,4u})for(bool gpu:{false,true})compare(f,factor,false,gpu,false,influences,native,6);
        if(timing&&side==32&&!duplicate)benchmark(seams?"stock-m2-seams":"stock-m2-grid",f,4,4,true,native,6);
        for(unsigned i=0;i<f.mesh.vertexCount;++i)f.mesh.streams[0].bytes[size_t(i)*48+16]=static_cast<unsigned char>(i%31);
        compare(f,4,false,true,false,4,native,6);
        if(timing&&side==32&&!duplicate)benchmark(seams?"stock-m2-seams-variable":"stock-m2-variable",f,4,4,true,native,6);
        for(unsigned i=0;i<f.mesh.vertexCount;++i){auto* p=f.mesh.streams[0].bytes.data()+size_t(i)*48;const unsigned char weights[]={127,0,0,0},bones[]={7,0,0,0};std::memcpy(p+12,weights,4);std::memcpy(p+16,bones,4);}
        for(unsigned factor:{2u,4u,8u,128u})for(unsigned influences:{1u,2u,3u,4u})for(bool gpu:{false,true})compare(f,factor,false,gpu,false,influences,native,6);
        if(timing&&side==32&&!duplicate)benchmark(seams?"stock-m2-single-seams":"stock-m2-single",f,4,4,true,native,6);
        f.mesh.streams[0].bytes[12]=f.mesh.streams[0].bytes[13]=f.mesh.streams[0].bytes[14]=0;compare(f,4,false,true,false,4,native,6);
    }
    for(float invalid:{NAN,INFINITY,std::numeric_limits<float>::max()}){Fixture f(1,false);stock(f);std::memcpy(f.mesh.streams[0].bytes.data()+20,&invalid,4);compare(f,4,false,true,false,4,native,6);}
    {Fixture f(1,false);stock(f);const float negativeZero=-0.f;std::memcpy(f.mesh.streams[0].bytes.data(),&negativeZero,4);f.uv[0][0]=negativeZero;compare(f,4,false,true,false,4,native,6);}
    for(const auto* path:fixtures){
        std::ifstream file(path,std::ios::binary|std::ios::ate);assert(file);const auto bytes=file.tellg();file.seekg(0);
        uint32_t header[3];file.read(reinterpret_cast<char*>(header),sizeof header);
        assert(file&&header[0]==0x314d3246&&header[1]&&header[1]<=32768&&header[2]&&header[2]%3==0&&uint64_t(bytes)==12+uint64_t(header[1])*48+uint64_t(header[2])*4);
        Fixture f(1,false);f.mesh={};f.mesh.vertexCount=header[1];f.mesh.primitiveCount=header[2]/3;f.mesh.indexed=true;f.mesh.topology=D3DPT_TRIANGLELIST;f.mesh.streams[0].stride=48;
        auto& source=f.mesh.streams[0].bytes;source.resize(size_t(header[1])*48);f.mesh.indices.resize(header[2]);
        file.read(reinterpret_cast<char*>(source.data()),source.size());file.read(reinterpret_cast<char*>(f.mesh.indices.data()),f.mesh.indices.size()*4);assert(file);
        f.uv.resize(header[1]);f.blend.assign(header[1],.5f);for(unsigned i=0;i<header[1];++i)std::memcpy(f.uv[i].data(),source.data()+i*48+32,8);
        for(unsigned factor:{2u,4u,8u,128u})for(unsigned influences:{0u,1u,4u})for(bool gpu:{false,true})compare(f,factor,false,gpu,false,influences,native,6);
        if(timing)benchmark(path,f,4,4,false,native,6);
        std::printf("SUBDIVISION_NATIVE_PASS vertices=%u triangles=%u\n",header[1],header[2]/3);
    }
    std::printf("SUBDIVISION_EXACT_PASS cases=%u comparedBytes=%llu\n",cases,(unsigned long long)compared);
    if(timing){benchmark("wmo-grid",Fixture(32,false),4,0,true);benchmark("wmo-seams",Fixture(32,true),4,0,true);benchmark("model",Fixture(16,false),8,4,false);
        Fixture animated(32,false);for(unsigned i=0;i<animated.mesh.vertexCount;++i)animated.mesh.streams[0].bytes[i*sizeof(Vertex)+48]=static_cast<unsigned char>(i%31);
        benchmark("model-variable",animated,4,4,false);benchmark("centroid",Fixture(32,false),2,4,false);}
}
