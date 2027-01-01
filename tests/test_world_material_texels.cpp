#include "world_gi.h"
#include <cassert>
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
