#include "world_gi.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <set>
using namespace NorthlightGI;
static void word(FILE* f,uint32_t v){assert(fwrite(&v,4,1,f)==1);}
static void scalar(FILE* f,float v){assert(fwrite(&v,4,1,f)==1);}
static void checkGrowingScene(){
    WorldScene s;
    WorldScene::AppendFootprint cursor;
    auto storage=std::make_shared<uint8_t>(12);
    auto combiner=std::make_shared<ProbeMaterialCombiner>();
    combiner->second.pixels=storage;
    assert(s.measureAppendOnly(cursor)==s.retainedBytes());
    for(unsigned i=0;i<137;++i){
        WorldMaterial m;
        if(i%3==0)m.rgba.reserve(i+3);
        else{m.sharedTexels=storage;m.sharedTexelBytes=1;}
        if(i%7==0)m.probeCombiner=combiner;
        s.materials.push_back(std::move(m));
        if(i%2==0)s.completePlacements.emplace_back().modelKey=std::string(64,'x');
        if(i%3==0){
            auto& p=s.sourcePieces.emplace_back();
            p.placement.modelKey=std::string(64,'y');p.materialMap.resize(i);
        }
        s.vertices.push_back({});s.triangles.push_back({});
        const auto expected=s.retainedBytes();
        assert(s.measureAppendOnly(cursor)==expected);
        assert(s.measureAppendOnly(cursor)==expected);
        assert(cursor.materials==i+1);
    }
    // Growth without new elements still changes the top-level capacities.
    s.materials.reserve(1024);s.vertices.reserve(1024);s.sourcePieces.reserve(512);
    assert(s.measureAppendOnly(cursor)==s.retainedBytes());
}
static void checkCrop(const std::filesystem::path& root){
    std::vector<std::string> files;
    for(unsigned tile:{0u,1u}){
        files.push_back((root/(std::to_string(tile)+".fg3")).string());
        FILE* f=fopen(files.back().c_str(),"wb");assert(f);
        assert(fwrite("FGS3",1,4,f)==4);word(f,3);word(f,2);
        for(unsigned category:{0u,2u}){
            // Same UID in two categories. The second tile conflicts with the first.
            unsigned char key[32]={};key[31]=tile+category+1;assert(fwrite(key,1,32,f)==32);
            word(f,7);word(f,1);word(f,category);
            for(float v:{-2.f,-2.f,-2.f,25.f,2.f,2.f,1.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f,1.f,1.f,0.f,0.f})scalar(f,v);
        }
        fclose(f);
    }
    auto model=std::make_shared<WorldScene>();model->sourceIdentity=42;
    model->vertices={{{-1,-1,0}},{{1,-1,0}},{{0,1,0}},{{19,-1,0}},{{21,-1,0}},{{20,1,0}}};
    model->materials.resize(1);model->triangles={{0,1,2,0},{3,4,5,0}};
    const std::string hash=std::string(63,'0')+"1",path=root.string()+"/"+hash+".fgs";
    unsigned buildingReads=0;
    SceneSourceProvider provider=[&](const std::string& name,std::string&,const AllocationAdmission&){
        if(name!=path){assert(name==root.string()+"/"+std::string(63,'0')+"3.fgs");++buildingReads;}
        return model;
    };
    SceneSourceRevision revision=[&](const std::string&){return model->sourceIdentity;};
    LocalSceneCache cache;std::string error;
#if defined(_M_X64)||defined(__x86_64__)
    StaticSelection selection;
#endif
    for(bool fast:{true,true,false}){
        BVH crop;
        assert(cache.build(files,root.string(),"map",{-3,-4,-5},{6,7,8},crop,error,{},fast,provider,revision
#if defined(_M_X64)||defined(__x86_64__)
                          ,false,nullptr,{},{},&selection
#endif
                          ));
        assert(crop.triangleCount()==2&&crop.scene().vertices.size()==6);
        assert(crop.trace({1,0,1},{0,0,-1},0,4).hit&&!crop.trace({21,0,1},{0,0,-1},0,4).hit);
        if(fast)assert(buildingReads==1);
#if defined(_M_X64)||defined(__x86_64__)
        if(!fast){
            assert(selection.models.empty()&&selection.reason==StaticSelection::FastDisabled);
            continue;
        }
        assert(selection.reason==StaticSelection::Ready&&selection.models.size()==2);
        assert(selection.map=="map"&&selection.low.y==-4&&selection.high.z==8);
        for(unsigned i=0;i<2;++i){
            const auto& group=selection.models[i];
            assert(group.hash==std::string(63,'0')+(i?"3":"1")&&group.path==root.string()+"/"+group.hash+".fgs");
            assert(group.sourceIdentity==42&&group.placements.size()==1);
            const auto& p=group.placements.front();
            assert(p.category==i*2&&p.uid==0x100000007ull&&p.low.x==-2&&p.high.x==25);
            assert(p.matrix[0]==1&&p.matrix[4]==1&&p.matrix[8]==1&&p.translation.x==1);
        }
#endif
    }
#if defined(_M_X64)||defined(__x86_64__)
    BVH result;
    auto capture=[&](const AllocationAdmission& admit,const SceneSourceProvider& source){
        return cache.build(files,root.string(),"map",{-3,-4,-5},{6,7,8},result,error,admit,true,source,revision,false,nullptr,{},{},&selection);
    };
    assert(capture([](uint64_t bytes){return bytes!=sizeof(StaticPlacement);},provider));
    assert(selection.reason==StaticSelection::CaptureFailed&&selection.models.empty()&&result.triangleCount()==2);
    // Reject just the region index (two nodes, one pair and one index per piece).
    const auto metadata=cache.stats().tlasPieces*(2*40+64+4);assert(metadata);
    bool denied=false;
    assert(capture([&](uint64_t bytes){
        if(!denied&&bytes==metadata){denied=true;return false;}
        return true;
    },provider));
    assert(denied&&cache.stats().legacyFallbacks==1&&result.triangleCount()==2);
    assert(selection.models.size()==2&&selection.models[0].placements[0].high.x==25);
    assert(!capture({},{})&&!error.empty());
    assert(selection.models.empty()&&selection.reason!=StaticSelection::Ready);
#endif
}

// Textured, cutout, all-passing cutout and untextured quads, each under its own ray.
static void checkSimplified(const std::filesystem::path& root){
    std::vector<std::string> files;
    for(unsigned tile=0;tile<2;++tile){
        files.push_back((root/("surface"+std::to_string(tile)+".fg3")).string());
        FILE* f=fopen(files.back().c_str(),"wb");assert(f);
        assert(fwrite("FGS3",1,4,f)==4);word(f,3);word(f,1);
        unsigned char key[32]={};key[31]=9;assert(fwrite(key,1,32,f)==32);
        word(f,tile+1);word(f,0);word(f,2);
        for(float v:{-2.f,-2.f,-1.f,14.f,2.f,1.f,1.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f,1.f,0.f,tile*8.f,0.f})scalar(f,v);
        fclose(f);
    }
    auto model=std::make_shared<WorldScene>();model->sourceIdentity=77;
    const auto add=[&](std::vector<uint8_t> texels,float cutoff){
        const float x=4.f*model->materials.size();const auto v=uint32_t(model->vertices.size());
        model->vertices.push_back({{x-1,-1,0},{0,0,1},0,0});model->vertices.push_back({{x+1,-1,0},{0,0,1},1,0});model->vertices.push_back({{x,1,0},{0,0,1},.5f,1});
        model->triangles.push_back({v,v+1,v+2,uint32_t(model->materials.size())});
        WorldMaterial m;m.albedo={.5f,.25f,1};m.roomDiffuse={.1f,.2f,.3f};m.alphaCutoff=cutoff;m.addressU=2;m.lampLocalId=uint32_t(model->materials.size()==3?5:0);
        m.width=texels.empty()?0:2;m.height=texels.empty()?0:1;m.rgba=std::move(texels);model->materials.push_back(std::move(m));
    };
    add({0,0,0,255,255,255,255,255},0);
    add({200,200,200,255,200,200,200,0},.5f);
    add({255,0,0,255,255,0,0,255},.5f);
    add({},.5f);
    unsigned reads=0;
    SceneSourceProvider provider=[&](const std::string&,std::string&,const AllocationAdmission&){++reads;return model;};
    SceneSourceRevision revision=[&](const std::string&){return model->sourceIdentity;};
    const auto build=[&](LocalSceneCache& cache,BVH& crop,int simplified,bool fast,float shift,const AllocationAdmission& admit={}){
        std::string error;
#if defined(_M_X64)||defined(__x86_64__)
        StaticSelection selection;
        const bool ok=simplified<0?cache.build(files,root.string(),"map",{-3+shift,-3,-3},{15+shift,12,3},crop,error,admit,fast,provider,revision)
            :cache.build(files,root.string(),"map",{-3+shift,-3,-3},{15+shift,12,3},crop,error,admit,fast,provider,revision,false,nullptr,{},{},&selection,simplified!=0);
        if(simplified>=0)assert(selection.reason==(fast?StaticSelection::Ready:StaticSelection::FastDisabled));
#else
        assert(simplified<0);
        const bool ok=cache.build(files,root.string(),"map",{-3+shift,-3,-3},{15+shift,12,3},crop,error,admit,fast,provider,revision);
#endif
        if(!ok)std::fprintf(stderr,"%s\n",error.c_str());
        assert(ok);
    };
    const auto original=[&](const BVH& crop){
        assert(crop.triangleCount()==8);
        for(const auto& t:crop.scene().triangles){
            const float x=crop.scene().vertices[t.v2].position.x;const auto& a=crop.material(t.material);const auto& b=model->materials[size_t(x/4+.5f)];
            assert(a.texels()==b.texels()&&a.width==b.width&&a.height==b.height&&a.alphaCutoff==b.alphaCutoff&&a.addressU==b.addressU);
            assert(a.albedo.x==b.albedo.x&&a.albedo.y==b.albedo.y&&a.albedo.z==b.albedo.z&&a.roomDiffuse.y==b.roomDiffuse.y&&a.lampLocalId==b.lampLocalId);
        }
        assert(crop.trace({3.6f,-.9f,1},{0,0,-1},0,4).hit); // the opaque half of the cutout
    };
    for(bool fast:{true,false}){
        LocalSceneCache cache;BVH crop;
        build(cache,crop,-1,fast,0);original(crop);build(cache,crop,-1,fast,0);original(crop);
    }
#if defined(_M_X64)||defined(__x86_64__)
    const auto same=[](float a,float b){return std::fabs(a-b)<1e-6f;};
    const auto reduced=[&](const BVH& crop,float whiteMean){
        assert(crop.triangleCount()==8);
        for(const auto& t:crop.scene().triangles){
            const auto source=size_t(crop.scene().vertices[t.v2].position.x/4+.5f);const auto& m=crop.material(t.material);
            assert(m.roomDiffuse.x==.1f&&m.roomDiffuse.z==.3f&&m.addressU==2&&m.wmo&&!m.terrain&&m.lampLocalId==(source==3?5u:0u));
            assert(source==1?m.texelBytes()==4:!m.texelBytes()&&!m.width&&!m.height);
        }
        for(float y:{0.f,8.f}){
            for(float x:{-.4f,.4f})for(const Vec3 down:{Vec3(0,0,-1),Vec3(0,0,1)}){
                const Vec3 from{0,0,-down.z};
                const auto hit=[&](float at){return crop.trace(from+Vec3(at+x,y-.5f,0),down,0,4);};
                auto h=hit(0);assert(h.hit&&same(h.albedo.x,.5f*whiteMean)&&same(h.albedo.y,.25f*whiteMean)&&same(h.albedo.z,whiteMean));
                assert(!hit(4).hit&&!crop.occluded(from+Vec3(4+x,y-.5f,0),down,4));
                h=hit(8);assert(h.hit&&same(h.albedo.x,.5f)&&!h.albedo.y&&!h.albedo.z);
                h=hit(12);assert(h.hit&&same(h.albedo.x,.5f)&&same(h.albedo.y,.25f)&&same(h.albedo.z,1));
            }
        }
    };
    for(bool fast:{true,false}){
        LocalSceneCache cache;BVH crop;
        build(cache,crop,1,fast,0);reduced(crop,.5f);           // cold
        reads=0;build(cache,crop,1,fast,0);reduced(crop,.5f);   // warm
        assert(!cache.stats().convertMs);
        if(fast)assert(!reads&&cache.stats().pieceReuses==2);
        build(cache,crop,1,fast,.5f);reduced(crop,.5f);         // moved
        build(cache,crop,0,fast,.5f);original(crop);
        assert(!cache.stats().convertMs);
        assert(!cache.stats().pieceReuses);
        build(cache,crop,1,fast,.5f);reduced(crop,.5f);
        assert(!cache.stats().pieceReuses);
    }
    // The means survive a move that rebuilds every cut piece, until the source changes.
    {
        LocalSceneCache cache(LocalSceneCache::Limits{0});BVH crop;
        build(cache,crop,1,true,0);reduced(crop,.5f);
        const auto kept=model->materials[0].rgba;
        model->materials[0].rgba.assign(8,255);
        build(cache,crop,1,true,.5f);reduced(crop,.5f);
        ++model->sourceIdentity;
        build(cache,crop,1,true,0);reduced(crop,1);
        model->materials[0].rgba=kept;++model->sourceIdentity;
    }
    // A texture big enough that averaging it takes measurable time.
    {
        LocalSceneCache cache;BVH crop;
        const auto kept=model->materials[0];
        auto& large=model->materials[0];large.width=large.height=256;large.rgba.assign(256*256*4,255);++model->sourceIdentity;
        build(cache,crop,1,true,0);reduced(crop,1);
        assert(cache.stats().captureMs>0&&cache.stats().convertMs>0);
        build(cache,crop,1,true,0);
        assert(cache.stats().captureMs>0&&!cache.stats().convertMs);
        build(cache,crop,-1,true,0);
        assert(!cache.stats().captureMs&&!cache.stats().convertMs);
        model->materials[0]=kept;++model->sourceIdentity;
    }
    // The flat fallback that follows a refused region index.
    {
        LocalSceneCache cache;BVH crop;build(cache,crop,1,true,0);
        const auto metadata=cache.stats().tlasPieces*(2*40+64+4);bool denied=false;
        build(cache,crop,1,true,0,[&](uint64_t bytes){if(!denied&&bytes==metadata){denied=true;return false;}return true;});
        assert(denied&&cache.stats().legacyFallbacks==1);reduced(crop,.5f);
    }
    WorldMaterial refused=model->materials[0],output;output.width=7;refused.width=3;
    assert(!simplifyStaticMaterial(refused,output)&&output.width==7);
    assert(simplifyStaticMaterial(model->materials[1],output)&&!output.terrain);
    StaticMaterialSummary again;assert(summarizeStaticMaterial(output,again)&&again.cutout);
    std::puts("PASS simplified surfaces: cold, warm, moved, switched and fallback builds");
#endif
}

int main(int argc,char** argv){
    checkGrowingScene();
    assert(argc==2);const std::filesystem::path root=argv[1];
    std::filesystem::create_directories(root);const auto path=root/"lamps.fg3";
    FILE* f=fopen(path.string().c_str(),"wb");assert(f);
    assert(fwrite("FGS3",1,4,f)==4);word(f,3);word(f,300);
    for(unsigned i=0;i<300;++i){
        const unsigned char key[32]={};assert(fwrite(key,1,32,f)==32);
        word(f,i);word(f,0);word(f,2);
        for(float v:{-2.f,-2.f,-2.f,2.f,2.f,2.f,1.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f})scalar(f,v);
    }fclose(f);
    checkCrop(root);
    checkSimplified(root);
    auto model=std::make_shared<WorldScene>();
    model->vertices={{{-1,-1,0},{0,0,1},0,0},{{1,-1,0},{0,0,1},1,0},{{0,1,0},{0,0,1},.5f,1}};
    // Two identical lamps and one different image. Ownership and metadata must
    // stay distinct even when all repeated placements share their texel bytes.
    for(unsigned i=0;i<3;++i){WorldMaterial m;m.width=m.height=512;m.rgba.assign(512*512*4,255);
        m.lampLocalId=i+1;m.albedo={.2f+.1f*i,.4f,.6f};m.addressU=i+1;
        if(i==2)m.rgba[0]=17;model->materials.push_back(std::move(m));model->triangles.push_back({0,1,2,i});}
    SceneSourceProvider provider=[&](const std::string&,std::string&,const AllocationAdmission&){return model;};
    BVH held;std::string error;
    for(bool acceleration:{false,true}){
        LocalSceneCache cache;BVH result;
        const bool ok=cache.build({path.string()},root.string(),"test",{-8,-8,-8},{8,8,8},result,error,{},acceleration,provider);
        if(!ok)std::fprintf(stderr,"%s\n",error.c_str());assert(ok);
        assert(result.scene().materials.size()==900&&result.triangleCount()==900);
        std::set<const uint8_t*> storage;std::set<uint64_t> owners;
        for(size_t i=0;i<900;++i){const auto& m=result.scene().materials[i];const auto& source=model->materials[i%3];
            assert(m.texels()==source.texels()&&m.rgba.empty()&&m.sharedTexels);
            assert(m.albedo.x==source.albedo.x&&m.addressU==source.addressU&&m.wmo&&m.lampLocalId==source.lampLocalId);
            storage.insert(m.texels().data());owners.insert(m.lampSourceId);
        }
        assert(storage.size()==2&&owners.size()==900);
        assert(result.trace({0,0,1},{0,0,-1},0,4).hit);
        cache.reset();assert(result.scene().materials[2].texels()[0]==17);
        LocalSceneCache replacement(LocalSceneCache::Limits{0});BVH next;
        assert(replacement.build({path.string()},root.string(),"test",{-7,-8,-8},{9,8,8},next,error,{},false,provider,{},true,&result));
        for(size_t i=0;i<900;++i)assert(next.material(i).sharedTexels==result.material(i).sharedTexels);
        // A changed pixel cannot borrow a same-sized block from the old scene.
        model->materials[0].rgba[0]=99;BVH changed;replacement.reset();
        assert(replacement.build({path.string()},root.string(),"test",{-7,-8,-8},{9,8,8},changed,error,{},false,provider,{},true,&result));
        assert(changed.material(0).texels()[0]==99&&result.material(0).texels()[0]==255);
        assert(changed.material(0).sharedTexels!=result.material(0).sharedTexels);
        assert(changed.material(1).sharedTexels==result.material(1).sharedTexels);
        model->materials[0].rgba[0]=255;held=std::move(result);
    }
    // Same size, sampled words and edges. The only differing byte sits
    // between samples. Overflow candidates and retained data still need
    // an exact comparison, including the duplicate at the end.
    {
        auto similar=std::make_shared<WorldScene>();
        similar->vertices=model->vertices;
        for(unsigned i=0;i<13;++i){
            WorldMaterial m;m.width=m.height=64;m.rgba.assign(64*64*4,255);
            m.rgba[301]=uint8_t(i==12?9:i);
            similar->materials.push_back(std::move(m));similar->triangles.push_back({0,1,2,i});
        }
        LocalSceneCache cache(LocalSceneCache::Limits{0});
        auto build=[&](BVH& result,const BVH* prior){
            auto source=[&](const std::string&,std::string&,const AllocationAdmission&){return similar;};
            assert(cache.build({path.string()},root.string(),"test",{-8,-8,-8},{8,8,8},
                result,error,{},false,source,{},true,prior));
            assert(result.scene().materials.size()==13);
            for(unsigned i=0;i<13;++i)assert(result.material(i).texels()==similar->materials[i].texels());
        };
        BVH original,replacement;
        build(original,nullptr);
        assert(original.material(9).texelIdentity()==original.material(12).texelIdentity());
        similar->materials[9].rgba[301]=99;
        build(replacement,&original);
        for(unsigned i=0;i<13;++i){
            const bool shared=replacement.material(i).texelIdentity()==original.material(i).texelIdentity();
            assert(shared==(i!=9));
        }
        assert(original.material(9).texels()[301]==9);
    }
    // The D3D9 pressure loader uses the disk decoder with no source provider.
    // Every nonempty image must already be interned when build returns.
    {
        FILE* file=fopen((root/(std::string(64,'0')+".fgs")).string().c_str(),"wb");assert(file);
        assert(fwrite("FGS2",1,4,file)==4);word(file,2);word(file,3);word(file,3);word(file,3);
        for(const auto& v:model->vertices)assert(fwrite(&v,32,1,file)==1);
        for(const auto& t:model->triangles)assert(fwrite(&t,16,1,file)==1);
        for(const auto& m:model->materials){
            for(float c:{1.f,1.f,1.f})scalar(file,c);
            word(file,m.width);word(file,m.height);scalar(file,0);word(file,uint32_t(m.rgba.size()));
            assert(fwrite(m.rgba.data(),1,m.rgba.size(),file)==m.rgba.size());
        }
        fclose(file);
        for(bool chunked:{false,true}){
            LocalSceneCache cache(LocalSceneCache::Limits{0});BVH result;
            assert(cache.build({path.string()},root.string(),"test",{-8,-8,-8},{8,8,8},
                result,error,{},true,{},{},chunked));
            const auto& a=result.material(0);
            assert(a.texelIdentity()&&a.texelIdentity()==result.material(1).texelIdentity());
            assert(a.texelIdentity()!=result.material(2).texelIdentity());
            for(unsigned i=0;i<3;++i)assert(result.material(i).texels()==model->materials[i].texels());
        }
    }
    if(sizeof(void*)==4){
        for(auto& material:model->materials){material.width=material.height=64;material.rgba.resize(64*64*4);}
        LocalSceneCache bounded(LocalSceneCache::Limits{0});BVH packed;
        assert(bounded.build({path.string()},root.string(),"test",{-8,-8,-8},{8,8,8},packed,error,{},false,provider,{},true));
        const auto& a=packed.material(0);const auto& b=packed.material(1);const auto& c=packed.material(2);
        assert(a.sharedTexels==b.sharedTexels&&a.sharedTexels!=c.sharedTexels);
        assert(a.texelStorage()&&a.texelStorage()==c.texelStorage());
        assert(a.texels()==model->materials[0].texels()&&c.texels()==model->materials[2].texels());
        NorthlightMemoryFootprint::Counter usage;packed.scene().accountMemory(usage);
        assert(usage.complete()&&usage.bytes(NorthlightMemoryFootprint::Texels)==64*1024);
        auto retained=c.sharedTexels;bounded.reset();packed=BVH{};assert(retained.get()[0]==17);
        std::puts("PASS x86 small texels: unique images share one 64 KiB allocation with exact bytes and independent lifetime");
    }
    provider={};model.reset();assert(held.scene().materials[0].texels()[0]==255&&held.scene().materials[899].texels()[0]==17);
    assert(held.trace({0,0,1},{0,0,-1},0,4).hit);
    std::puts("PASS 900 MiB logical materials use 2 MiB immutable texels; distinct lamp owners, bytes, metadata, rays and lifetime retained");
}
