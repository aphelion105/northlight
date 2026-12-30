#include "native_scene_light_fixture.h"
#include "model_light_attachments.h"
#include "particle_lights.h"
#include "point_light_shadow.h"
#include "native_fixture_shadow.h"
#include <cstdlib>
#include <filesystem>
#include <new>

static std::size_t allocations=0;
void* operator new(std::size_t size){if(void* p=std::malloc(size?size:1)){++allocations;return p;}throw std::bad_alloc();}
void operator delete(void* p)noexcept{std::free(p);}
void operator delete(void* p,std::size_t)noexcept{std::free(p);}
void* operator new[](std::size_t size){return ::operator new(size);}
void operator delete[](void* p)noexcept{std::free(p);}
void operator delete[](void* p,std::size_t)noexcept{std::free(p);}

static Bytes readBytes(const char* path){std::ifstream file(path,std::ios::binary|std::ios::ate);assert(file);Bytes b(std::size_t(file.tellg()));file.seekg(0);file.read(reinterpret_cast<char*>(b.data()),std::streamsize(b.size()));assert(file);return b;}
static bool eligible(const NorthlightLocalLights::Light& light){return NorthlightPointShadow::eligible(light);}
static void translatedProof(){
    using namespace NorthlightLightAttachments;
    auto records=std::make_shared<Records>();Attachment proof{};proof.sourceId=42;proof.flags=NativeSource;proof.point[2]=.2f;proof.offset[2]=1;records->push_back(proof);
    NorthlightLocalLights::Light reference{{2,3,5},{1,.5f,.25f},1,12,42,2,NorthlightLocalLights::CastShadow|NorthlightLocalLights::RequiresNative};
    std::vector<NorthlightLocalLights::Light> fixed{reference},output;Tracker tracker;tracker.bind(records);
    Snapshot scene;scene.valid=1;scene.scene=1;scene.count=1;auto& point=scene.lights[0];point.id=0xfea0000000000001ull;point.flags=RootAnchor;point.anchor[2]=1;
    point.position[0]=2;point.position[1]=3;point.position[2]=5;point.color[0]=.5f;point.color[1]=.25f;point.color[2]=.125f;point.attenuation[1]=.7f;point.attenuation[2]=.03f;
    tracker.observeScene(scene,fixed,1000);const auto& applied=tracker.apply(fixed,output);assert(applied.size()==1&&applied[0].sourceId==42&&eligible(applied[0])&&std::fabs(applied[0].position[2]-5.2f)<1e-5f&&tracker.claimedNativeCount==1);
    point.flags=RootAnchor|WorldFixture|ResolvedEmitter;point.reserved=1;point.emitterOffset[2]=.4f;
    tracker.observeScene(scene,fixed,1001);assert(std::fabs(tracker.apply(fixed,output)[0].position[2]-5.4f)<1e-5f);
    point.flags=RootAnchor;point.reserved=0;point.emitterOffset[2]=0;tracker.observeScene(scene,fixed,1000);
    Snapshot missing;tracker.observeScene(missing,fixed,1050);assert(tracker.apply(fixed,output).size()==1&&tracker.claimedNativeCount==1);
    tracker.observeScene(missing,fixed,1100);assert(tracker.apply(fixed,output).empty()&&!tracker.claimedNativeCount);
    tracker.observeScene(scene,fixed,1150);point.flags=0;tracker.observeScene(scene,fixed,1151);assert(tracker.apply(fixed,output).empty()&&!tracker.claimedNativeCount);point.flags=RootAnchor;
    tracker.observeScene(scene,fixed,0xfffffff0u);tracker.observeScene(missing,fixed,0x10u);assert(tracker.apply(fixed,output).size()==1);
    tracker.observeScene(missing,fixed,0x60u);assert(tracker.apply(fixed,output).empty());
    // Coincident sources retain the authored native record index. An unknown
    // duplicate placement cannot be assigned by hue/proximity alone.
    point.id++;tracker.releaseScene();tracker.observeScene(scene,fixed,1000);assert(tracker.apply(fixed,output).empty());point.id--;
    auto duplicate=proof;duplicate.sourceId=43;records->push_back(duplicate);auto second=reference;second.sourceId=43;fixed.push_back(second);tracker.reset();tracker.bind(records);tracker.observeScene(scene,fixed,1000);assert(tracker.apply(fixed,output).empty());
}
static void nativeCacheLifetime(){
    using Cache=NorthlightNativeFixtureShadow::Cache<int,int,int,int>;
    Cache cache;
    auto mesh=std::make_shared<const int>(0),catalog=std::make_shared<const int>(1),program=std::make_shared<const int>(2);
    Cache::Input in{mesh,catalog,program,23,12,4,false};
    cache.reject(in);assert(cache.find(in).rejected);
    in.strip=true;assert(!cache.find(in).rejected);in.strip=false;
    in.source=5;assert(!cache.find(in).rejected);in.source=4;
    in.declaration=24;assert(!cache.find(in).rejected);in.declaration=23;
    catalog=std::make_shared<const int>(1);assert(!cache.find(in).rejected);
    int payload=42;cache.publish(in,payload);assert(*cache.find(in).data==42);
    program=std::make_shared<const int>(2);assert(!cache.find(in).data);
    cache.reject(in);cache.clear();assert(!cache.find(in).rejected);
    mesh.reset();cache.reject(in);assert(!cache.find(in).rejected&&cache.publish(in,payload)==&payload);
}
static void nativeShellOwnership(){
    namespace Shadow=NorthlightNativeFixtureShadow;
    struct Vertex{float x,y,z;};
    using Triangle=std::array<Vertex,3>;
    std::vector<NorthlightNativeFixtures::Shell> shells;
    std::vector<Triangle> local;
    for(float x:{-4.f,-.125f,0.f,.125f,4.f}){
        NorthlightNativeFixtures::Shell shell;
        shell.triangle={x,0,0,x+1,0,0,x,1,0};shells.push_back(shell);
        // Reverse winding, with minima just across bucket boundaries.
        local.push_back({Vertex{x,1,0},Vertex{x+1,0,0},Vertex{x-.000009f,0,0}});
    }
    shells[2].source=1;
    const auto index=Shadow::indexShells(shells,0);
    assert(index.possible(local.front())&&!index.possible(std::array<Vertex,1>{{{25,0,0}}}));
    auto match=Shadow::prepare(shells,index,local);
    assert(match.valid()&&match.indices==std::vector<std::size_t>({0,1,3,4}));
    float origin[3]={};assert(Shadow::verify(match,local,local,origin));
    local.push_back(local.front());
    assert(!Shadow::prepare(shells,index,local).valid());
    shells.push_back(shells.front());
    assert(Shadow::prepare(shells,Shadow::indexShells(shells,0),local).indices.size()==5);
    local.pop_back();local[1][2].x-=.00001f;
    assert(!Shadow::prepare(shells,index,local).valid());
    shells[1].point[0]=1;
    assert(!Shadow::indexShells(shells,0).count);
}
int main(int argc,char** argv){
    nativeCacheLifetime();
    nativeShellOwnership();
    if(argc==3&&!std::strcmp(argv[1],"--invalid-catalog")){assert(!NorthlightNativeFixtures::load(argv[2]));return 0;}
    translatedProof();
    assert(argc==6);const Bytes blob=readBytes(argv[1]);
    // The checkout or output directory may itself be named after a lamp.
    const auto modelName=std::filesystem::path(argv[1]).filename().string();
    const bool dalaran=modelName.find("dalaran")!=std::string::npos,noPlacement=!std::strcmp(argv[3],"-");
    const auto catalog=NorthlightNativeFixtures::load(argv[2]);assert(catalog);
    std::vector<NorthlightLocalLights::Light> fixed,effective;
    if(std::strcmp(argv[3],"-"))assert(NorthlightLocalLights::readFile(argv[3],fixed));
    auto records=std::make_shared<NorthlightLightAttachments::Records>();
    if(std::strcmp(argv[4],"-"))assert(NorthlightLightAttachments::readFile(argv[4],*records));
    auto fixture=std::make_unique<Fixture>(blob);auto& f=*fixture;f.reader.fixtures(catalog);f.add(0,dalaran?3:0);
    if(modelName.find("noomni")!=std::string::npos){
        // Exact live failure: the loader relocates a shared constant timestamp
        // table repeatedly, but never needs it to evaluate a single value.
        const auto& asset=f.memory.object(f.data);const auto light=get<unsigned>(asset,268);
        for(unsigned offset:{16u,36u,56u,76u,96u,116u,136u}){
            const auto table=get<unsigned>(asset,light-f.data+offset+8);
            f.memory.set(table,4,0xea5d7de0u);
        }
    }
    if(!noPlacement){assert(!records->empty());const auto& m=records->front().placement;
        for(unsigned row=0;row<3;++row)for(unsigned k=0;k<3;++k)put(f.memory.object(f.models[0]),0xb4+row*16+k*4,m[row*3+k]);
        for(unsigned k=0;k<3;++k){put(f.memory.object(f.models[0]),0xe4+k*4,m[9+k]);f.camera[k]=m[9+k];}}
    const auto vertexAt=get<unsigned>(f.memory.object(f.data),64);f.memory.watchBegin=vertexAt;f.memory.watchEnd=vertexAt+get<unsigned>(blob,60)*48;
    f.update();assert(f.output.valid&&f.output.count==1);const auto original=f.output.lights[0];
    if(noPlacement){assert((original.flags&~ResolvedEmitter)==(RootAnchor|WorldFixture)&&fixed.empty());assert(f.memory.watchedReads==1);}
    NorthlightLightAttachments::Tracker attachments;attachments.bind(records);
    NorthlightEquipmentLights::Tracker bridge;NorthlightParticleLights::Frame particles;NorthlightLocalLightSelection::Tracker selection;
    NorthlightLocalLightSelection::Selection selected;
    for(unsigned frame=0;frame<30;++frame){const unsigned now=1000+frame*20;put(f.memory.object(f.scene),12,now);f.update();
        attachments.observeScene(f.output,fixed,now);const auto& lights=attachments.apply(fixed,effective);attachments.forgetInactive(selection);
        bridge.observeScene(f.output,now,lights,f.camera,attachments.claimedNative.data(),attachments.claimedNativeCount);bridge.publish(now,&lights);
        selection.forgetSorted(bridge.suppressed.data(),bridge.suppressedCount);
        particles.publish(bridge.output.data(),bridge.outputCount,lights,f.camera,selection);
        selected=selection.update(lights,f.camera,64,.02f,true,nullptr,particles.output.data(),particles.outputCount);
        if(frame)assert(selected.count==1&&eligible(selected.sources[0]));
    }
    if(noPlacement){const auto effectivePoint=emitterPosition(original);
        for(unsigned k=0;k<3;++k)assert(std::fabs(selected.sources[0].position[k]-effectivePoint[k])<.0001f);
        if(const auto* profile=catalog->resolution(original.reserved,0)){
            assert(original.flags&ResolvedEmitter);
            for(unsigned k=0;k<3;++k)assert(std::fabs(original.emitterOffset[k]-profile->offset[k])<.0001f);
            // Rotate model Z into world X and scale by two. Translation must not enter the offset.
            Fixture rotated(blob);rotated.reader.fixtures(catalog);rotated.add(0,dalaran?3:0);
            const float basis[3][3]={{0,0,-2},{0,2,0},{2,0,0}};
            for(unsigned row=0;row<3;++row)for(unsigned k=0;k<3;++k)put(rotated.memory.object(rotated.models[0]),0xb4+row*16+k*4,basis[row][k]);
            rotated.update();assert(rotated.output.count==1&&(rotated.output.lights[0].flags&ResolvedEmitter));
            for(unsigned k=0;k<3;++k){float expected=0;for(unsigned j=0;j<3;++j)expected+=profile->offset[j]*basis[j][k];assert(std::fabs(rotated.output.lights[0].emitterOffset[k]-expected)<.0001f);}
        }
    }
    const auto light=selected.sources[0];assert(light.flags==NorthlightLocalLights::CastShadow&&light.attenuationEnd==12);
    {const auto path=std::filesystem::path(argv[5]).parent_path()/"native-snapshot.bin";std::ofstream snapshot(path,std::ios::binary);snapshot.write(reinterpret_cast<const char*>(&f.output),sizeof f.output);assert(snapshot);}
    const auto warmReads=f.memory.watchedReads;
    for(unsigned i=0;i<100;++i)f.update();assert(f.memory.watchedReads==warmReads);
    if(noPlacement){
        // No FGL placement, palette draw or visibility stamp participates.
        assert(bridge.outputCount==1&&attachments.claimedNativeCount==0);
        assert(bridge.fixture(light.sourceId)&&bridge.fixture(light.sourceId)->fixtureTag==original.reserved);
        {NorthlightEquipmentLights::Native draw;std::copy_n(original.position,3,draw.position);std::copy_n(original.color,3,draw.color);std::copy_n(original.attenuation,3,draw.attenuation);bridge.observe(draw,1580,{});assert(bridge.fixture(light.sourceId));}
        const auto id=bridge.output[0].sourceId;put(f.memory.object(f.scene),12,1600u);f.update();bridge.observeScene(f.output,1600,{},f.camera);bridge.publish(1600);
        assert(bridge.outputCount==1&&bridge.output[0].sourceId==id&&bridge.output[0].flags==light.flags&&bridge.output[0].attenuationEnd==light.attenuationEnd);
        put(f.memory.object(f.models[0]),0x178,.25f);f.update();bridge.observeScene(f.output,1605,{},f.camera);bridge.publish(1605);assert(bridge.output[0].sourceId==id&&bridge.output[0].flags==light.flags&&bridge.output[0].attenuationEnd==light.attenuationEnd&&bridge.output[0].diffuse[0]<light.diffuse[0]);
        // A partial scene omitting this lamp cannot cancel the observed source
        // or its shadow identity. It still expires when neither producer sees it.
        Snapshot omitted=f.output;omitted.count=0;bridge.observeScene(omitted,1620,{},f.camera);bridge.publish(1620);
        assert(bridge.outputCount==1&&bridge.output[0].sourceId==id&&eligible(bridge.output[0]));
        bridge.publish(1720);bridge.publish(1820);bridge.publish(1920);assert(!bridge.outputCount);
        // Geometry, internal name and authored structure are independent proof
        // inputs. Native light survives a stale catalog without shadow intent.
        const unsigned name=get<unsigned>(blob,12),vertices=get<unsigned>(blob,64),bones=get<unsigned>(blob,48);
        for(unsigned at:{name,vertices,bones+76}){Bytes changed=blob;changed[at]^=1;Fixture negative(changed);negative.reader.fixtures(catalog);negative.add(0,dalaran?3:0);negative.update();assert(negative.output.count==1&&negative.output.lights[0].flags==RootAnchor);}
        {Fixture negative(blob);negative.add(0,dalaran?3:0);negative.update();assert(negative.output.count==1&&negative.output.lights[0].flags==RootAnchor);}
        {Fixture changed(blob);changed.reader.fixtures(catalog);changed.add(0,dalaran?3:0);changed.update();NorthlightEquipmentLights::Tracker tracker;tracker.observeScene(changed.output,1000,{},changed.camera);tracker.publish(1000);tracker.observeScene(changed.output,1100,{},changed.camera);tracker.publish(1100);assert(tracker.outputCount==1&&eligible(tracker.output[0]));const auto identity=tracker.output[0].sourceId;
            changed.reader.fixtures({});changed.update();tracker.observeScene(changed.output,1200,{},changed.camera);tracker.publish(1200);assert(tracker.outputCount==1&&tracker.output[0].sourceId==identity&&!eligible(tracker.output[0])&&!tracker.fixture(identity));}
        for(unsigned pointerAt:{12u,64u}){Fixture negative(blob);negative.reader.fixtures(catalog);negative.add(0,dalaran?3:0);put(negative.memory.object(negative.data),pointerAt,0x60000000u);negative.update();assert(negative.output.count==1&&negative.output.lights[0].flags==RootAnchor&&negative.reader.failures);
            const auto failed=negative.reader.failures;negative.update();assert(negative.output.count==1&&negative.reader.failures==failed);}
        {Fixture negative(blob);negative.reader.fixtures(catalog);const auto parent=negative.add(0,dalaran?3:0);negative.memory.set(negative.lights[0],0x64,0u);const auto child=negative.add(3,dalaran?3:0);put(negative.memory.object(child),0x48,parent);put(negative.memory.object(child),0x54,0xffffu);put(negative.memory.object(child),16,0x40001u);negative.update();assert(negative.output.count==1&&negative.output.lights[0].flags==0);}
        {Fixture negative(blob);negative.reader.fixtures(catalog);negative.add(NorthlightEquipmentLights::MaxDistance+20,dalaran?3:0);negative.update();assert(!negative.output.count);}
        {Bytes changed=blob;const auto at=get<unsigned>(changed,268);put<std::uint16_t>(changed,at+76,2);Fixture negative(changed);negative.reader.fixtures(catalog);negative.add(0,dalaran?3:0);negative.update();assert(!negative.output.count);}
#ifdef _WIN32
        if(modelName.find("lamppost")!=std::string::npos){
            Fixture baseline(blob),qualified(blob);qualified.reader.fixtures(catalog);
            for(unsigned i=0;i<128;++i){baseline.add(float(i%16)*2,3);qualified.add(float(i%16)*2,3);}
            baseline.memory.system=qualified.memory.system=true;for(unsigned i=0;i<4;++i){baseline.update();qualified.update();}
            assert(baseline.output.count==128&&qualified.output.count==128&&baseline.reader.readCalls()==qualified.reader.readCalls()&&baseline.reader.readBytes()==qualified.reader.readBytes());
            NorthlightEquipmentLights::Tracker population,oldPopulation;for(unsigned i=0;i<3;++i){population.observeScene(qualified.output,1000+i*100,{},qualified.camera);population.publish(1000+i*100);oldPopulation.observeScene(baseline.output,1000+i*100,{},baseline.camera);oldPopulation.publish(1000+i*100);}assert(population.outputCount==128&&oldPopulation.outputCount==128);
            const auto before=allocations;auto start=std::chrono::steady_clock::now();
            for(unsigned i=0;i<200;++i){baseline.update();oldPopulation.observeScene(baseline.output,1400+i*10,{},baseline.camera);oldPopulation.publish(1400+i*10);}
            const auto baselineMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/200;
            start=std::chrono::steady_clock::now();for(unsigned i=0;i<200;++i){qualified.update();population.observeScene(qualified.output,1400+i*10,{},qualified.camera);population.publish(1400+i*10);}
            const auto qualifiedMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/200;
            assert(allocations==before&&qualified.reader.readCalls()<=4096&&qualified.reader.readBytes()<=1024*1024);
            std::printf("NATIVE_WORLD_LAMP_WARM_PASS sources=128 baselineReaderAndBridgeMs=%.4f qualifiedReaderAndBridgeMs=%.4f reads=%u bytes=%zu allocations=0\n",baselineMs,qualifiedMs,qualified.reader.readCalls(),qualified.reader.readBytes());
        }
#endif
    }else{
        assert(attachments.claimedNativeCount==1&&bridge.outputCount==0&&light.sourceId==fixed[0].sourceId);
        Snapshot absent;absent.valid=1;absent.scene=1;attachments.observeScene(absent,fixed,1000);const auto& fallback=attachments.apply(fixed,effective);
        assert(fallback.size()==1&&fallback[0].sourceId==light.sourceId&&eligible(fallback[0]));
    }
    std::ofstream out(argv[5],std::ios::binary);const std::uint32_t header[]={2,sizeof(light),1};out.write("FGL1",4);out.write(reinterpret_cast<const char*>(header),12);out.write(reinterpret_cast<const char*>(&light),sizeof light);assert(out);
    std::printf("NATIVE_WORLD_LAMP_PASS model=%s noPlacement=%u nativeFlags=%u source=%llu flags=%u range=%.3f rgb=%.6f,%.6f,%.6f position=%.6f,%.6f,%.6f coldVertexReads=%u warmVertexReads=0\n",argv[1],unsigned(noPlacement),original.flags,(unsigned long long)light.sourceId,light.flags,light.attenuationEnd,light.diffuse[0],light.diffuse[1],light.diffuse[2],light.position[0],light.position[1],light.position[2],warmReads);
}
