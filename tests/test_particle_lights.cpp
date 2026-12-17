#include "particle_lights.h"
#include "emission_catalog.h"
#include "particle_uploads.h"
#include <cassert>
#include <iostream>
using namespace NorthlightParticleLights;
int main(){
    {
        assert(NorthlightEmission::skyModelPath("Environments/Stars/IcecrownStormySky.m2"));
        assert(!NorthlightEmission::skyModelPath("World/Expansion01/IcecrownStormySky.m2"));
        assert(NorthlightEmission::skyFlashTexture("World/NetherstormLightning.blp"));
        assert(NorthlightEmission::skyFlashTexture("Environments/Stars/CoA_Black_MeteorFlash.blp"));
        assert(!NorthlightEmission::skyFlashTexture("Environments/Stars/MeteorTail.blp"));
        assert(!NorthlightEmission::skyFlashTexture("Environments/Stars/Icecrown_CloudsA02_Mask01.blp"));
        const float inverse[16]={0,1,0,0, -1,0,0,0, 0,0,1,0, 42,91,23,1};
        const float eye[3]={10,20,30};
        Frame proxy,native;
        proxy.observeSky({{1,0,1},{.2f,.4f,.75f}});
        native.observeSky({{0,1,1},{.2f,.4f,.75f}});
        proxy.projectSky(inverse,eye);
        native.projectSky(nullptr,eye);
        NorthlightLocalLightSelection::Tracker proxyTracker,nativeTracker;
        const std::vector<Light> noFixtures;
        proxy.publish(nullptr,0,noFixtures,eye,proxyTracker);
        native.publish(nullptr,0,noFixtures,eye,nativeTracker);
        assert(proxy.outputCount==1&&native.outputCount==1);
        const auto& light=native.output[0];
        assert(light.attenuationEnd==2000&&light.flags&NorthlightLocalLights::Flash);
        for(unsigned k=0;k<3;++k)assert(std::fabs(light.position[k]-proxy.output[0].position[k])<1e-5f);
        assert(std::fabs(light.position[0]-10.f)<1e-5f&&std::fabs(light.position[1]-370.f)<1e-4f&&
               std::fabs(light.position[2]-380.f)<1e-4f);
        native.nextFrame();
        native.projectSky(nullptr,eye);
        native.publish(nullptr,0,noFixtures,eye,nativeTracker);
        assert(!native.outputCount);
    }
    {
        const std::array<float,4> tint{.5f,.25f,.75f,.5f};
        const std::array<float,4> base{.4f,.2f,.8f,.25f};
        const std::array<float,4> env{.1f,.9f,.2f,.5f};
        const auto check = [&](ModelEmission kind, const std::array<float,4>& expected){
            const auto actual = reflectionEmission(kind,tint,base,env);
            for(unsigned c=0;c<4;++c)assert(std::fabs(actual[c]-expected[c])<1e-6f);
        };
        check(ModelEmission::MaskedReflection,{.08f,.08f,.33f,.5f});
        check(ModelEmission::AddReflection,{.25f,.5f,.7f,.5f});
        check(ModelEmission::CutoutAddReflection,{.21875f,.134375f,.65625f,.5f});
        check(ModelEmission::RetailGlow,{.1f,.05f,.2f,.5f});
    }
    {
        float camera[3]={};Frame mesh;NorthlightLocalLightSelection::Tracker selected;std::vector<Light> fixed;
        Sample herb{{0,0,2},{.2f,.4f,.8f}};
        mesh.observe(herb,camera);mesh.publish(nullptr,0,fixed,camera,selected);
        assert(mesh.outputCount==1&&!mesh.output[0].flags&&mesh.output[0].diffuse[2]>0);
        const auto id=mesh.output[0].sourceId;
        mesh.nextFrame();mesh.observe(herb,camera);mesh.publish(nullptr,0,fixed,camera,selected);
        assert(mesh.outputCount==1&&mesh.output[0].sourceId==id&&!mesh.output[0].flags);
        mesh.nextFrame();mesh.observe(herb,camera);mesh.observe(herb,camera);
        mesh.publish(nullptr,0,fixed,camera,selected);assert(mesh.outputCount==1&&!mesh.output[0].flags);
        mesh.nextFrame();mesh.publish(nullptr,0,fixed,camera,selected);assert(!mesh.outputCount);
    }
    std::uint64_t indices[3],v=0;
    assert(triangleIndices(4,3,indices)&&indices[0]==9&&indices[2]==11);
    assert(triangleIndices(5,3,indices)&&indices[0]==3&&indices[2]==5);
    assert(triangleIndices(6,3,indices)&&indices[0]==0&&indices[2]==5);
    assert(!triangleIndices(1,0,indices)&&!triangleIndices(4,UINT32_MAX,indices));
    Draw d{true,-10,10,4,123};
    assert(d.vertex(0,10,v)&&v==0);assert(!d.vertex(0,14,v)&&!d.vertex(0,9,v));
    d.base=-11;assert(!d.vertex(0,10,v));d={false,0,0,0,UINT32_MAX};assert(!d.vertex(1,0,v));
    float camera[3]={0,0,0};std::vector<Light> fixed;
    NorthlightLocalLightSelection::Tracker selection;Frame frame;
    Sample blue{{0,0,4},{.04f,.12f,.7f}};
    frame.observe(blue,camera);blue.position[0]=.2f;frame.observe(blue,camera);
    frame.publish(nullptr,0,fixed,camera,selection);assert(frame.outputCount==1&&frame.immediateCount==1);
    const auto id=frame.output[0].sourceId;assert(frame.output[0].diffuse[2]>frame.output[0].diffuse[0]*5);
    auto lit=selection.update(fixed,camera,32,1.f/120,true,nullptr,frame.output.data(),frame.outputCount,frame.immediate.data(),frame.immediateCount);
    assert(lit.count==1&&std::fabs(lit.color[0][2]-frame.output[0].diffuse[2])<1e-6f);
    frame.nextFrame();blue.position[0]=.3f;frame.observe(blue,camera);frame.publish(nullptr,0,fixed,camera,selection);
    assert(frame.output[0].sourceId==id);
    frame.nextFrame();frame.publish(nullptr,0,fixed,camera,selection);
    lit=selection.update(fixed,camera,32,1.f/120,true,nullptr,frame.output.data(),frame.outputCount,frame.immediate.data(),frame.immediateCount);
    assert(lit.count==0&&selection.count==0); // no 250ms TTL or 400ms fade tail
    frame.reset();frame.observe(blue,camera);Light native{};
    for(unsigned k=0;k<3;++k){native.position[k]=blue.position[k];native.diffuse[k]=blue.rgb[k];}
    native.kind=2;native.attenuationStart=.5f;native.attenuationEnd=8;native.sourceId=0xfec0000000000001ull;
    // A matching glow must preserve the emitter's identity, range and shadow policy.
    for(unsigned flags:std::array<unsigned,3>{0u,NorthlightLocalLights::CastShadow,NorthlightLocalLights::NativeSceneEmitter}){
        native.flags=flags;
        for(unsigned i=0;i<4;++i){frame.nextFrame();if(i%2==0)frame.observe(blue,camera);
            frame.publish(&native,1,fixed,camera,selection);
            assert(frame.outputCount==1&&frame.immediateCount==0&&frame.output[0].sourceId==native.sourceId&&frame.output[0].flags==native.flags&&frame.output[0].attenuationEnd==native.attenuationEnd);}
    }
    frame.reset();for(unsigned i=0;i<40;++i){blue.position[0]=float(i)*2;frame.observe(blue,camera);}
    frame.publish(nullptr,0,fixed,camera,selection);assert(frame.outputCount<=8);
    frame.reset();blue.position[0]=0;frame.observe(blue,camera);native.position[0]=0;fixed.push_back(native);
    frame.publish(nullptr,0,fixed,camera,selection);assert(frame.outputCount==0);
    // Samples of different hues at one place are one light: the average colour at the strongest sample's level.
    {fixed.clear();frame.reset();Sample white{{0,0,4},{.5f,.5f,.5f}},pale=blue;pale.rgb[0]=.3f;
     frame.observe(blue,camera);frame.observe(white,camera);frame.observe(pale,camera);frame.publish(nullptr,0,fixed,camera,selection);
     assert(frame.outputCount==1&&std::fabs(peak(frame.output[0].diffuse)-.7f*.7f)<1e-5f&&frame.output[0].diffuse[2]>frame.output[0].diffuse[0]);}
    // At high refresh rates established glows survive a skipped capture.
    const float dt=1.f/170,goal=blue.rgb[2]*.7f;fixed.clear();frame.reset();
    frame.observe(blue,camera);frame.publish(nullptr,0,fixed,camera,selection,dt);
    assert(frame.outputCount==1&&std::fabs(frame.output[0].diffuse[2]-goal)<1e-6f);const auto flash=frame.output[0].sourceId;
    for(unsigned f=0;f<20;++f){frame.nextFrame();frame.observe(blue,camera);frame.publish(nullptr,0,fixed,camera,selection,dt);}
    assert(frame.outputCount==1&&frame.output[0].sourceId==flash);
    frame.nextFrame();frame.publish(nullptr,0,fixed,camera,selection,dt);
    assert(frame.outputCount==1&&frame.output[0].sourceId==flash&&frame.output[0].diffuse[2]==goal);
    for(float step:{1.f/30,1.f/60,1.f/170}){
        frame.reset();
        const auto tick=[&](bool draw,float delta){
            frame.nextFrame();if(draw)frame.observe(blue,camera);
            frame.publish(nullptr,0,fixed,camera,selection,delta);
        };
        tick(true,step);const auto glow=frame.output[0].sourceId;
        tick(false,step);assert(!frame.outputCount); // isolated flashes stay instantaneous
        tick(true,step);tick(false,step);
        assert(frame.outputCount==1&&frame.output[0].sourceId==glow&&frame.output[0].diffuse[2]==goal);
        blue.position[0]+=.25f;tick(true,step);
        assert(frame.output[0].sourceId==glow&&frame.output[0].position[0]<blue.position[0]);
        tick(false,.075f);assert(frame.outputCount==1&&std::fabs(frame.output[0].diffuse[2]-goal*.5f)<1e-5f);
        tick(false,.026f);assert(!frame.outputCount);
        tick(true,step);tick(true,step);tick(false,0);assert(!frame.outputCount);
        tick(true,step);tick(true,step);
        native.position[0]=blue.position[0];native.flags=0;frame.nextFrame();
        frame.publish(&native,1,fixed,camera,selection,step);
        assert(frame.outputCount==1&&frame.output[0].sourceId==native.sourceId);
        blue.position[0]=0;
    }

    // Native lights at equal reach retain source-id ordering; nearby spheres
    // outrank farther bulbs even when the latter have lower source ids.
    {Frame ordered;NorthlightLocalLightSelection::Tracker tracker;std::array<Light,8> lamps{};
     for(unsigned i=0;i<lamps.size();++i){auto& l=lamps[i];l.sourceId=80-i;l.kind=2;l.position[0]=10;l.diffuse[0]=.2f;l.attenuationEnd=4;}
     ordered.publish(lamps.data(),unsigned(lamps.size()),{},camera,tracker);
     assert(ordered.outputCount==lamps.size());
     for(unsigned i=0;i<lamps.size();++i)assert(ordered.output[i].sourceId==73+i);
     lamps[0].position[0]=15;lamps[0].attenuationEnd=12;
     ordered.publish(lamps.data(),unsigned(lamps.size()),{},camera,tracker);
     assert(ordered.output[0].sourceId==80);for(unsigned i=1;i<lamps.size();++i)assert(ordered.output[i].sourceId==72+i);
    }

    // Exercise the renderer's entire publication path. Native sources after
    // index eight must reach Selection, without enlarging the particle budget.
    {NorthlightEquipmentLights::Tracker nativePool;NorthlightLocalLightSelection::Tracker selected;Frame combined;
     NorthlightEquipmentLights::Native source{};source.color[0]=.97254908f;source.color[1]=.92941183f;source.color[2]=.627451f;
     source.attenuation[1]=.7f;source.attenuation[2]=.03f;
     for(unsigned i=0;i<32;++i){source.position[0]=2.f*(i%8);source.position[1]=2.f*(i/8);source.position[2]=4;nativePool.observe(source,1000,{},camera);}
     nativePool.publish(1000);nativePool.publish(1100);assert(nativePool.outputCount==32);
     const auto lateId=nativePool.output[31].sourceId;
     for(unsigned i=0;i<16;++i){Sample s{{-8.f,2.f*float(i),4},{.1f,.2f,.7f}};combined.observe(s,camera);}
     combined.publish(nativePool.output.data(),nativePool.outputCount,{},camera,selected);
     assert(combined.outputCount==40&&combined.immediateCount==ParticleCapacity);
     auto all=selected.update({},camera,NorthlightLocalLightSelection::Capacity,.016f,false,nullptr,combined.output.data(),combined.outputCount,combined.immediate.data(),combined.immediateCount);
     assert(all.count==40);bool lateLit=false;
     for(unsigned i=0;i<all.count;++i)if(all.sources[i].sourceId==lateId){lateLit=true;assert(all.color[i][0]>0&&all.color[i][1]>0&&all.color[i][2]>0);}
     assert(lateLit);
     for(unsigned limit:{1u,8u,16u,32u}){NorthlightLocalLightSelection::Tracker capped;
         assert(capped.update({},camera,limit,.016f,false,nullptr,combined.output.data(),combined.outputCount).count<=limit);}
     // Native duplicate suppression also covers entries beyond the old cap.
     combined.reset();Sample same{};std::copy_n(nativePool.output[31].position,3,same.position);std::copy_n(source.color,3,same.rgb);
     combined.observe(same,camera);combined.publish(nativePool.output.data(),nativePool.outputCount,{},camera,selected);
     assert(combined.outputCount==32&&combined.immediateCount==0);
     assert(std::any_of(combined.output.begin(),combined.output.begin()+combined.outputCount,[&](const auto& v){return v.sourceId==lateId;}));
     assert(std::any_of(selected.entries.begin(),selected.entries.begin()+selected.count,[&](const auto& v){return v.id==lateId;}));
     // A full native pool shares the global publication cap, while ordinary
     // particles and flashes retain their independent eight/two limits.
     combined.reset();std::array<Light,NativeCapacity> lamps{};
     for(unsigned i=0;i<lamps.size();++i){lamps[i]=nativePool.output[i%32];lamps[i].sourceId=0xfec0000000010000ull+i;lamps[i].position[0]+=40;}
     for(unsigned i=0;i<16;++i){Sample s{{-8.f,2.f*float(i),4},{.1f,.2f,.7f}};combined.observe(s,camera);}
     combined.publish(lamps.data(),unsigned(lamps.size()),{},camera,selected);
     assert(combined.outputCount==NorthlightLocalLightSelection::Capacity&&combined.immediateCount==ParticleCapacity);
    }

    NorthlightParticleUploads::Cache uploads;int key=0;unsigned in[4]={1,2,3,4},out[4]={};
    bool hasBuffer=true;
    assert(!uploads.read(&key,16,4,out,&hasBuffer)&&!hasBuffer); // An empty cache still records demand.
    uploads.forget(&key);
    uploads.write(&key,1,16,in,sizeof in,true);assert(uploads.bytes()==0);
    assert(!uploads.read(&key,16,4,out));
    uploads.write(&key,1,16,in,sizeof in,true);assert(uploads.read(&key,16,4,out)&&out[0]==1);
    uploads.clear();
    uploads.write(&key,1,16,in,sizeof in,false);assert(uploads.read(&key,16,sizeof out,out)&&out[3]==4);
    assert(!uploads.read(&key,0,4,out,&hasBuffer)&&hasBuffer); // Another range can still be sampled.
    uploads.invalidate(&key,20,4);assert(!uploads.read(&key,16,4,out));
    uploads.write(&key,1,16,in,sizeof in,true);assert(uploads.read(&key,20,4,out)&&out[0]==2);
    uploads.invalidate(&key,0,4,true);assert(!uploads.read(&key,20,4,out));
    uploads.write(&key,2,0,in,8,false);uploads.write(&key,2,8,in+2,8,false);
    assert(uploads.read(&key,0,16,out)&&out[3]==4); // adjacent known writes
    uploads.write(&key,3,0,in,4,false);assert(!uploads.read(&key,4,4,out)); // reused lifetime
    uploads.forget(&key);assert(!uploads.read(&key,0,4,out));
    assert(!uploads.read(&key,UINT32_MAX,4,out));
    // A hit protects the oldest resident slot, even across a full cycle
    // of monotone appends and a reused address with another lifetime.
    uploads.clear();
    for(unsigned i=0;i<64;++i)uploads.write(&key,9,4*i,&i,4,false);
    assert(uploads.read(&key,0,4,out)&&out[0]==0);
    unsigned lastWord=64;
    uploads.write(&key,9,256,&lastWord,4,false);
    assert(!uploads.read(&key,4,4,out));
    assert(uploads.read(&key,0,4,out)&&out[0]==0);
    assert(uploads.read(&key,244,16,out)&&out[0]==61&&out[3]==64);
    uploads.invalidate(&key,256,1);
    assert(!uploads.read(&key,256,4,out));
    uploads.write(&key,9,256,&lastWord,4,false);
    uploads.write(&key,10,260,in,sizeof in,false);
    assert(!uploads.read(&key,0,4,out)&&uploads.bytes()==sizeof in);
    assert(uploads.read(&key,260,16,out)&&out[3]==4);
    uploads.clear();
    // Colliding address hints must not skip overlap detection.
    alignas(1024) unsigned char slots[512]{};
    for(unsigned i=0;i<32;++i)uploads.write(slots+i*16,1,128,in,16,false);
    for(unsigned i=0;i<32;++i)uploads.write(slots+i*16,1,124,in+2,8,false);
    for(unsigned i=0;i<32;++i){
        assert(!uploads.read(slots+i*16,132,4,out));
        assert(uploads.read(slots+i*16,124,8,out)&&out[1]==4);
        uploads.invalidate(slots+i*16,132,4);
        assert(uploads.read(slots+i*16,128,4,out)&&out[0]==4);
        uploads.invalidate(slots+i*16,132,4,true);
    }
    assert(!uploads.bytes());
    std::vector<unsigned char> large(NorthlightParticleUploads::MaxChunk,42);
    std::array<int,24> keys{};uploads.clear();
    for(unsigned i=0;i<keys.size();++i)uploads.write(&keys[i],1,0,large.data(),unsigned(large.size()),false);
    assert(uploads.bytes()<=NorthlightParticleUploads::ByteBudget);
    uploads.nextFrame();for(unsigned i=unsigned(keys.size());i>0;--i)uploads.write(&keys[i-1],1,0,large.data(),unsigned(large.size()),false);
    assert(uploads.bytes()<=NorthlightParticleUploads::ByteBudget&&uploads.stats().evictions>0);
    uploads.clear();assert(uploads.bytes()==0);
    std::cout<<"PASS particle lights: colour, clustering, bounds, shared cap, native priority, isolated flashes, bounded glow continuity and replay upload bytes\n";
}
