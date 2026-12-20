#define main previous_gpu_scene_main
#include "test_shared_gpu_residency.cpp"
#undef main
#include "scene_native_store.h"

static void presentTail(){
 using namespace NorthlightGpuScene;
 Device d;NativeStore scene;NativeClient material(scene,Consumer::Material);Binding binding;
 auto mesh=authored(14);
 scene.deferMaterialTail(true);scene.setFrame(1);
 assert(!material.bind(&d,mesh,binding.vb,binding.ib,admit,binding.at));
 scene.setFrame(2);
 assert(!material.bind(&d,mesh,binding.vb,binding.ib,admit,binding.at));
 assert(!material.commitPending()&&!material.resident(mesh));
 scene.commitAfterPresent();
 assert(material.bind(&d,mesh,binding.vb,binding.ib,admit,binding.at)&&exact(*mesh,binding));
 assert(!material.commitPending());
 auto another=authored(16);material.bind(&d,another,binding.vb,binding.ib,admit,binding.at);
 scene.setFrame(3);assert(!material.bind(&d,another,binding.vb,binding.ib,admit,binding.at));
 scene.recentMeshes(true);
 assert(!material.resident(another)&&!material.resident(another)&&scene.recentHits()==1);
 scene.clearAll();scene.commitAfterPresent();assert(!material.resident(another));
 std::puts("CANONICAL_PRESENT_TAIL_PASS immutable_bytes=1 partial_group=1 reset_discards_pending=1");
}

static void indexWidthControls(){
 using namespace NorthlightGpuScene;
 for(unsigned mode=0;mode<5;++mode){
  NativeStore scene;NativeClient cache(scene,Consumer::Material);Device d;Binding x,y;
  auto a=std::const_pointer_cast<Mesh>(authored(1000+mode));a->streams[0].stride=4;
  a->vertexCount=mode==0?192:mode==2?65537:65536;a->streams[0].bytes.resize(size_t(a->vertexCount)*4);
  a->primitiveCount=1;a->indices={0,1,a->vertexCount-1};if(mode==3)a->indices[2]=UINT_MAX;
  auto b=std::const_pointer_cast<Mesh>(authored(2000+mode));b->vertexCount=3;b->primitiveCount=1;b->streams[0].stride=4;b->streams[0].bytes.resize(12);b->indices={0,1,2};
  scene.setFrame(1);cache.bind(&d,a,x.vb,x.ib,admit,x.at);if(mode==4)cache.bind(&d,b,y.vb,y.ib,admit,y.at);
  scene.setFrame(2);cache.bind(&d,a,x.vb,x.ib,admit,x.at);if(mode==4)cache.bind(&d,b,y.vb,y.ib,admit,y.at);assert(cache.commitPending());
  assert(cache.bind(&d,a,x.vb,x.ib,admit,x.at)&&exact(*a,x));if(mode==4)assert(cache.bind(&d,b,y.vb,y.ib,admit,y.at)&&exact(*b,y));
  D3DINDEXBUFFER_DESC desc{};assert(SUCCEEDED(x.ib->GetDesc(&desc)));
  const bool narrow=mode<2;assert(desc.Format==(narrow?D3DFMT_INDEX16:D3DFMT_INDEX32));
  const size_t expected=a->streams[0].bytes.size()+3*(narrow?2u:4u)+(mode==4?24u:0u);
  assert(cache.bytes()==expected&&cache.uploaded()==expected&&cache.chargedBytes()<=cache.limit());
 }
 assert(!alive);std::puts("CANONICAL_INDEX_WIDTH_PASS 65535 65536 mixed_batch invalid_wide physical_bytes effective_addresses");
}

static void indexPlacementControls(){
 using namespace NorthlightGpuScene;
 struct CappedDevice:Device{UINT cap=UINT_MAX;bool fail=false;unsigned capsCalls=0;
  HRESULT GetDeviceCaps(D3DCAPS9* out)override{++capsCalls;out->MaxVertexIndex=cap;return fail?D3DERR_INVALIDCALL:D3D_OK;}};
 for(unsigned mode=0;mode<4;++mode){NativeStore scene;NativeClient cache(scene,Consumer::Material);CappedDevice device;
  device.cap=mode==1?191:UINT_MAX;device.fail=mode==2;
  auto a=authored(0),b=authored(1);if(mode==3){auto invalid=std::make_shared<Mesh>(*b);invalid->indices[0]=invalid->vertexCount;b=invalid;}
  Binding x,y;scene.setFrame(1);cache.bind(&device,a,x.vb,x.ib,admit,x.at);cache.bind(&device,b,y.vb,y.ib,admit,y.at);
  scene.setFrame(2);cache.bind(&device,a,x.vb,x.ib,admit,x.at);cache.bind(&device,b,y.vb,y.ib,admit,y.at);cache.commitPending();
  assert(cache.bind(&device,a,x.vb,x.ib,admit,x.at)&&cache.bind(&device,b,y.vb,y.ib,admit,y.at));
  assert(exact(*a,x)&&exact(*b,y)&&device.capsCalls==1);
  assert(x.at.absoluteIndices==(mode!=2));assert(y.at.absoluteIndices==(mode==0));
  assert(x.at.minimumVertex()==0&&y.at.minimumVertex()==(mode==0?192u:0u));
 }
 assert(!alive);std::puts("CANONICAL_INDEX_PLACEMENT_PASS caps failure invalid_index effective_addresses exact");
}

static void nativeShadowPageControls(){
 using namespace NorthlightGpuScene;
 NativeStore scene;scene.enableNativeShadowPages();
 NativeClient cache(scene,Consumer::Shadow);
 Device device;Binding first,second,third;
 auto a=authored(310),b=authored(311,false,false),c=authored(312);
 auto promote=[&](unsigned frame,const Owner& mesh,Binding& binding){
  scene.setFrame(frame);
  assert(!cache.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at));
  scene.setFrame(frame+1);
  assert(!cache.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at)&&cache.commitPending());
  assert(cache.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at)&&exact(*mesh,binding));
 };
 promote(1,a,first);promote(3,b,second);promote(5,c,third);
 auto cold=authored(313);Binding deferred;
 scene.setFrame(7);cache.bind(&device,cold,deferred.vb,deferred.ib,admit,deferred.at);
 scene.setFrame(8);scene.allowShadowAllocations(false);
 assert(!cache.bind(&device,cold,deferred.vb,deferred.ib,admit,deferred.at)&&cache.commitPending());
 assert(cache.bind(&device,cold,deferred.vb,deferred.ib,admit,deferred.at)&&exact(*cold,deferred));
 assert(device.calls==2&&cache.batchStats().batches==1);
 assert(first.vb[0]==second.vb[0]&&first.vb[0]==third.vb[0]&&first.ib==third.ib&&!second.ib);
 assert(first.at.vertexBase<second.at.vertexBase&&second.at.vertexBase<third.at.vertexBase);
 assert(first.at.indexStart<third.at.indexStart&&exact(*a,first)&&exact(*b,second)&&exact(*c,third));
 assert(cache.chargedBytes()<=cache.limit());
 scene.clearAll();
 assert(exact(*a,first)&&exact(*b,second)&&exact(*c,third));
 std::puts("NATIVE_SHADOW_PAGE_PASS append reuses VB/IB exact indexed and nonindexed geometry retained through clear");
}

static void sceneControls(){
 using namespace NorthlightGpuScene;NativeStore scene;NativeClient mat(scene,Consumer::Material),shadow(scene,Consumer::Shadow);Device d;auto m=authored(11);Binding first,second;
 NativeStore shared(true);const auto total=NativeStore::MaterialLimit+NativeStore::ShadowLimit;
 assert(shared.limit(Consumer::Material)==NativeStore::MaterialLimit&&shared.totalLimit()==total);
 assert(!scene.setNormalCaptureDemand(10000)&&scene.limit(Consumer::Material)==NativeStore::MaterialLimit);
 assert(!shared.setNormalCaptureDemand(4095)&&shared.limit(Consumer::Material)==NativeStore::MaterialLimit);
 assert(shared.setNormalCaptureDemand(4096)&&shared.limit(Consumer::Material)==NativeStore::ShadowLimit);
 assert(shared.setNormalCaptureDemand(3072)&&shared.limit(Consumer::Material)==NativeStore::ShadowLimit);
 shared.setMemoryPressure(true,false);
 assert(shared.limit(Consumer::Material)==NativeStore::MaterialLimit&&shared.limit(Consumer::Shadow)==NativeStore::MaterialLimit&&shared.totalLimit()==total);
 shared.setMemoryPressure(true,true);assert(shared.totalLimit()==NativeStore::MaterialLimit);
 shared.setMemoryPressure(false,false);
 assert(shared.limit(Consumer::Material)==NativeStore::ShadowLimit&&shared.limit(Consumer::Shadow)==NativeStore::ShadowLimit&&shared.totalLimit()==total);
 assert(!shared.setNormalCaptureDemand(3071)&&shared.limit(Consumer::Material)==NativeStore::MaterialLimit);
 scene.setFrame(1);assert(!mat.bind(&d,m,first.vb,first.ib,admit,first.at));assert(!shadow.bind(&d,m,second.vb,second.ib,admit,second.at));
 assert(mat.population().entries+shadow.population().entries==1&&!d.calls);
 scene.setFrame(2);assert(!mat.bind(&d,m,first.vb,first.ib,admit,first.at));assert(mat.commitPending());assert(mat.bind(&d,m,first.vb,first.ib,admit,first.at)&&exact(*m,first));
 auto rebuilt=std::make_shared<Mesh>(*m);m.reset();const auto calls=d.calls;
 scene.setFrame(3);assert(shadow.bind(&d,rebuilt,second.vb,second.ib,admit,second.at)&&exact(*rebuilt,second)&&d.calls==calls&&shadow.stats().reconstructedHits==1);
 mat.clear();assert(!mat.bytes()&&shadow.bytes()&&scene.resident(rebuilt));assert(shadow.bind(&d,rebuilt,second.vb,second.ib,admit,second.at)&&d.calls==calls);
 mat.setLimit(32u<<20);assert(mat.bind(&d,rebuilt,first.vb,first.ib,admit,first.at));shadow.clear();assert(!shadow.bytes()&&mat.bytes()&&scene.resident(rebuilt));
 // An independent device cannot consume this scene's buffers.
 Device other;assert(!mat.bind(&other,rebuilt,first.vb,first.ib,admit,first.at));assert(exact(*rebuilt,first));
 scene.clearAll();assert(exact(*rebuilt,first)&&exact(*rebuilt,second));
 std::puts("CANONICAL_SCENE_CONTROLS_PASS one_identity one_upload reconstructed_source cross_pass source_release consumer_off ownership_transfer held_views device_isolation");
}
static void faultsAndCollisions(bool predict){
 using namespace NorthlightGpuScene;
 for(unsigned failure=0;failure<4;++failure){NativeStore scene;NativeClient c(scene,Consumer::Material);Device d;auto m=authored(90);Binding b;
  scene.setFrame(1);assert(!c.bind(&d,m,b.vb,b.ib,admit,b.at));scene.setFrame(2);assert(!c.bind(&d,m,b.vb,b.ib,admit,b.at));
  if(failure<2)d.failAt=d.calls+failure+1;else if(failure==2)d.lockFail=true;else d.failUnlockAt=d.calls+1;
  c.commitPending();assert(!c.bytes()&&!alive&&c.population().probation==1&&c.chargedBytes()<=c.limit());
  d.failAt=d.failUnlockAt=0;d.lockFail=false;scene.setFrame(3);assert(!c.bind(&d,m,b.vb,b.ib,admit,b.at));assert(c.commitPending());assert(c.bind(&d,m,b.vb,b.ib,admit,b.at)&&exact(*m,b));
 }
 assert(!alive);
 NativeStore scene;NativeClient c(scene,Consumer::Material);Device d;auto a=std::const_pointer_cast<Mesh>(authored(201)),b=std::const_pointer_cast<Mesh>(authored(202));
 constexpr uint64_t prime=1099511628211ull,offset=1469598103934665603ull;uint64_t inverse=1;for(unsigned i=0;i<6;++i)inverse*=2-prime*inverse;
 a->sourceIdentity=NorthlightSourceIdentity::make({0x111,0x222});uint64_t prefix=(offset^0x333)*prime;
 b->sourceIdentity=NorthlightSourceIdentity::make({0x333,(a->sourceIdentity->hash*inverse)^prefix});
 assert(a->sourceIdentity->hash==b->sourceIdentity->hash&&!NorthlightSourceIdentity::same(a->sourceIdentity,b->sourceIdentity));
 scene.recentMeshes(predict);
 Binding x,y;scene.setFrame(1);assert(!c.bind(&d,a,x.vb,x.ib,admit,x.at)&&!c.bind(&d,b,y.vb,y.ib,admit,y.at)&&c.population().entries==2);
 scene.setFrame(2);c.bind(&d,a,x.vb,x.ib,admit,x.at);c.bind(&d,b,y.vb,y.ib,admit,y.at);c.commitPending();
 assert(c.bind(&d,a,x.vb,x.ib,admit,x.at)&&c.bind(&d,b,y.vb,y.ib,admit,y.at)&&exact(*a,x)&&exact(*b,y));
 if(predict){
  // Identical fingerprints must still resolve distinct meshes in one slot.
  const unsigned hits=scene.recentHits();
  assert(c.resident(b)&&scene.recentHits()==hits+1);
  assert(c.resident(a)&&scene.recentHits()==hits+1);
  assert(c.resident(a)&&scene.recentHits()==hits+2);
  assert(c.resident(b)&&scene.recentHits()==hits+2);
 }
 UINT vertices=0;
 assert(c.bindSource(&d,a->sourceIdentity->words,vertices,y.vb,y.ib,y.at)&&vertices==a->vertexCount&&exact(*a,y));
 assert(c.bindSource(&d,b->sourceIdentity->words,vertices,x.vb,x.ib,x.at)&&exact(*b,x));
 std::puts("CANONICAL_SCENE_FAULTS_PASS partial_create lock unlock retry full_64bit_hash_collision exact_words");
}
static void rawLeaseControls(){
 using namespace NorthlightGpuScene;NativeStore store;NativeClient cache(store,Consumer::Material);
 Device device,other;Binding held;UINT vertices=0;
 auto source=authored(101,false,false);const auto words=source->sourceIdentity->words;
 auto lease=[&](Device& d,const auto& key){return cache.bindSource(&d,key,vertices,held.vb,held.ib,held.at);};
 store.setFrame(1);assert(!lease(device,words));assert(!cache.bind(&device,source,held.vb,held.ib,admit,held.at));
 store.setFrame(2);assert(!cache.bind(&device,source,held.vb,held.ib,admit,held.at));assert(cache.commitPending());
 auto expected=*source;source.reset();assert(lease(device,words)&&vertices==expected.vertexCount&&exact(expected,held));
 auto stale=words;++stale.back();assert(!lease(device,stale)&&!lease(other,words));store.clearAll();
 assert(!lease(device,words)&&exact(expected,held));std::puts("RAW_GPU_LEASE_PASS nonindexed expired_owner revision reset device");
}
static void limitsAndClock(){
 using namespace NorthlightGpuScene;Device d;Binding b;
 {
  NativeStore scene;NativeClient m(scene,Consumer::Material),s(scene,Consumer::Shadow);scene.setFrame(1);
  auto unknown=std::const_pointer_cast<Mesh>(authored(60));unknown->sourceIdentity.reset();unknown->replayIdentity.reset();
  assert(!m.bind(&d,unknown,b.vb,b.ib,admit,b.at));unknown.reset();scene.setFrame(2);assert(!m.population().entries);
  m.setLimit(16384);s.setLimit(32768);std::vector<Owner> meshes;
  for(unsigned i=0;i<80;++i)meshes.push_back(authored(1000+i));
  for(unsigned frame=3;frame<20;++frame){scene.setFrame(frame);
   for(auto& mesh:meshes){m.bind(&d,mesh,b.vb,b.ib,admit,b.at);s.bind(&d,mesh,b.vb,b.ib,admit,b.at);}
   m.commitPending();s.commitPending();assert(m.chargedBytes()<=16384&&s.chargedBytes()<=32768);
  }
  m.trimTo(0);s.trimTo(0);assert(!scene.chargedBytes()&&!scene.bytes());
 }
 {
  NativeStore scene;NativeClient m(scene,Consumer::Material);scene.setFrame(1);std::vector<Owner> meshes;
  for(unsigned i=0;i<8300;++i){auto mesh=authored(10000+i);meshes.push_back(mesh);m.bind(&d,mesh,b.vb,b.ib,admit,b.at);}
  assert(m.population().entries==NativeStore::entryLimit()&&m.stats().roomRejected);
  scene.setFrame(2);m.bind(&d,meshes.back(),b.vb,b.ib,admit,b.at);assert(m.population().entries==NativeStore::entryLimit()&&m.stats().probationEvictions);
 }
 std::puts("CANONICAL_SCENE_LIMITS_PASS private_lifetime count_cap current_frame_protection exact_lane_caps simultaneous_trim no_budget_pingpong");
}
static void boundedCommits(){
 using namespace NorthlightGpuScene;
 for(unsigned lane=0;lane<2;++lane)for(bool batched:{false,true}){
  NativeStore scene;NativeClient client(scene,Consumer(lane));Device device;Binding binding;std::vector<Owner> meshes;
  const unsigned promoted=batched?256:16;for(unsigned i=0;i<=promoted;++i)meshes.push_back(authored(88000+i,!batched));
  scene.setFrame(1);for(auto& mesh:meshes)assert(!client.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at));
  scene.setFrame(2);for(auto& mesh:meshes)client.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at);
  assert(client.stats().attemptDeferred==1&&client.stats().created==promoted);
  assert(client.commitPending()==batched);assert(!client.commitPending());
  for(unsigned i=0;i<promoted;++i)assert(scene.resident(meshes[i]));assert(!scene.resident(meshes.back()));
  assert(device.calls==(batched?32u:48u)); // Sixteen groups, with unchanged per-group buffer count.
  scene.setFrame(3);client.bind(&device,meshes.back(),binding.vb,binding.ib,admit,binding.at);assert(client.commitPending()==batched);
  for(auto& mesh:meshes)assert(client.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at)&&exact(*mesh,binding));
 }
 assert(!alive);std::puts("CANONICAL_SCENE_BATCH_LIMIT_PASS both_consumers 256_grouped_or_16_separate sixteen_groups notification_after_auto_commit exact_bytes");
}
static void reentrantAdmission(){
 using namespace NorthlightGpuScene;
 for(bool byteLimit:{false,true}){
  NativeStore scene;NativeClient client(scene,Consumer::Material);Device device;Binding binding;std::vector<Owner> meshes;
  const unsigned count=byteLimit?2:257;for(unsigned i=0;i<count;++i)meshes.push_back(authored(99000+i));
  if(byteLimit){std::const_pointer_cast<Mesh>(meshes[0])->streams[0].bytes.resize(3u<<20);std::const_pointer_cast<Mesh>(meshes[1])->streams[0].bytes.resize(((2u<<20)/48)*48);}
  scene.setFrame(1);for(auto& mesh:meshes)assert(!client.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at));
  scene.setFrame(2);auto admission=[&](size_t){for(unsigned i=1;i<count;++i)assert(!client.bind(&device,meshes[i],binding.vb,binding.ib,admit,binding.at));return true;};
  assert(!client.bind(&device,meshes[0],binding.vb,binding.ib,admission,binding.at));
  assert(byteLimit?client.stats().uploadByteDeferred==1:client.stats().attemptDeferred==1);
  assert(client.commitPending()&&!scene.resident(meshes[0]));for(unsigned i=1;i<count;++i)assert(scene.resident(meshes[i]));
 }
 assert(!alive);std::puts("CANONICAL_SCENE_ADMISSION_REENTRY_PASS attempt_and_byte_limits rechecked_after_nested_submissions");
}
static void reentrantTimeBudget(){
 using namespace NorthlightGpuScene;const double saved=NorthlightReplayGPU::createBudgetMs();
 {NativeStore scene;NativeClient client(scene,Consumer::Material);Device device;Binding binding;std::vector<Owner> meshes;
  for(unsigned i=0;i<17;++i)meshes.push_back(authored(199000+i));
  scene.setFrame(1);for(auto& mesh:meshes)client.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at);
  scene.setFrame(2);for(unsigned i=0;i<16;++i)assert(!client.bind(&device,meshes[i],binding.vb,binding.ib,admit,binding.at));
  auto expire=[&](size_t){NorthlightReplayGPU::createBudgetMs()=0;return true;};
  assert(!client.bind(&device,meshes.back(),binding.vb,binding.ib,expire,binding.at));
  assert(client.timeDeferredLast()&&client.stats().timeDeferred==1&&!scene.resident(meshes.back())&&device.calls==2);
  assert(client.commitPending());NorthlightReplayGPU::createBudgetMs()=saved;
 }
 assert(!alive);std::puts("CANONICAL_SCENE_TIME_REENTRY_PASS completed_batch_budget rechecked_after_admission");
}
static void batchPreservation(){
 using namespace NorthlightGpuScene;
 for(unsigned lane=0;lane<2;++lane)for(bool ordered:{false,true})for(bool deny:{false,true})for(unsigned count:{1u,17u,64u,512u}){
  NativeStore scene;NativeClient source(scene,Consumer(lane)),other(scene,Consumer(1-lane));Device device;Binding binding;
  std::vector<Owner> meshes;for(unsigned i=0;i<count;++i)meshes.push_back(authored(123000+i));
  scene.setFrame(1);for(auto& mesh:meshes)assert(!source.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at));
  for(unsigned at=0;at<count;at+=16){scene.setFrame(2+at/16);
   for(unsigned i=at;i<std::min(at+16,count);++i)assert(!source.bind(&device,meshes[i],binding.vb,binding.ib,admit,binding.at));
   assert(source.commitPending());
  }
  for(unsigned i=0;i<count;++i)if(i%16==0||i%3==1)assert(other.bind(&device,meshes[i],binding.vb,binding.ib,admit,binding.at));
  // Put a shared entry first in each batch's LRU order, with unused siblings.
  if(ordered){scene.setFrame(1000);for(auto& mesh:meshes)assert(source.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at));}
  if(deny)other.trimTo(0); // Preservation must still obey the other consumer's retained budget.
  const auto creates=device.calls;source.clear();assert(!source.chargedBytes()&&!source.bytes());unsigned retained=0;
  for(unsigned i=0;i<count;++i){const bool keep=!deny&&(i%16==0||i%3==1);assert(scene.resident(meshes[i])==keep);retained+=keep;
   if(keep)assert(other.bind(&device,meshes[i],binding.vb,binding.ib,admit,binding.at)&&exact(*meshes[i],binding));
  }
  assert(other.population().entries==retained&&other.chargedBytes()<=other.limit()&&device.calls==creates);
 }
 assert(!alive);std::puts("CANONICAL_SCENE_PRESERVATION_PASS both_consumers sparse_shared_batches unused_siblings exact_bytes no_reupload");
}
static void retiredBatchMembers(){
 using namespace NorthlightGpuScene;
 for(unsigned lane=0;lane<2;++lane){
  NativeStore scene;NativeClient source(scene,Consumer(lane)),other(scene,Consumer(1-lane));Device device;std::array<Binding,16> bindings;
  std::vector<Owner> meshes;for(unsigned i=0;i<16;++i){auto mesh=std::const_pointer_cast<Mesh>(authored(230000+i));mesh->sourceIdentity.reset();meshes.push_back(mesh);}
  scene.setFrame(1);for(unsigned i=0;i<16;++i)source.bind(&device,meshes[i],bindings[i].vb,bindings[i].ib,admit,bindings[i].at);
  scene.setFrame(2);for(unsigned i=0;i<16;++i)source.bind(&device,meshes[i],bindings[i].vb,bindings[i].ib,admit,bindings[i].at);
  assert(source.commitPending());const auto creates=device.calls;
  for(unsigned i:{0u,7u,15u})meshes[i].reset(); // tail, middle and head of one shared buffer
  scene.setFrame(3);assert(source.population().entries==13&&source.stats().expiredEntries==3);
  for(unsigned i=0;i<16;++i)if(meshes[i])assert(source.bind(&device,meshes[i],bindings[i].vb,bindings[i].ib,admit,bindings[i].at)&&exact(*meshes[i],bindings[i]));
  Binding shared;for(unsigned i:{1u,8u,14u})assert(other.bind(&device,meshes[i],shared.vb,shared.ib,admit,shared.at)&&exact(*meshes[i],shared));
  source.clear();assert(!source.chargedBytes()&&other.population().entries==3);
  other.clear();assert(!other.chargedBytes()&&!scene.bytes()&&device.calls==creates);
  for(unsigned i=0;i<16;++i)if(meshes[i])assert(exact(*meshes[i],bindings[i])); // held native views survive both consumers
 }
 assert(!alive);std::puts("CANONICAL_SCENE_BATCH_RETIRE_PASS both_consumers expired_head_middle_tail sparse_transfer final_release held_views exact_bytes no_reupload");
}
static void partialTrimOrder(){
 using namespace NorthlightGpuScene;
 for(unsigned lane=0;lane<2;++lane){
  NativeStore scene;NativeClient source(scene,Consumer(lane)),other(scene,Consumer(1-lane));Device device;Binding binding;std::vector<Owner> meshes;
  scene.setFrame(1);
  for(unsigned i=0;i<128;++i){auto unrelated=authored(310000+i);other.bind(&device,unrelated,binding.vb,binding.ib,admit,binding.at);}
  for(unsigned i=0;i<6;++i){meshes.push_back(authored(320000+i));source.bind(&device,meshes.back(),binding.vb,binding.ib,admit,binding.at);}
  source.ignoreTimeBudget(true);scene.setFrame(2);
  for(auto& mesh:meshes)assert(source.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at)); // separate one-member batches
  assert(other.bind(&device,meshes[2],binding.vb,binding.ib,admit,binding.at));
  scene.setFrame(3);for(unsigned i:{0u,3u})assert(source.bind(&device,meshes[i],binding.vb,binding.ib,admit,binding.at));
  const auto creates=device.calls;
  source.trimTo(source.chargedBytes()-1);assert(!scene.resident(meshes[1])&&source.population().resident==5);
  source.trimTo(source.chargedBytes()-1);assert(scene.resident(meshes[2])&&source.population().resident==4&&other.population().resident==1);
  source.trimTo(source.chargedBytes()-1);assert(!scene.resident(meshes[4])&&source.population().resident==3);
  for(unsigned i:{0u,3u,5u})assert(source.bind(&device,meshes[i],binding.vb,binding.ib,admit,binding.at)&&exact(*meshes[i],binding));
  assert(other.bind(&device,meshes[2],binding.vb,binding.ib,admit,binding.at)&&exact(*meshes[2],binding)&&device.calls==creates);
 }
 for(unsigned lane=0;lane<2;++lane){
  NativeStore scene;NativeClient source(scene,Consumer(lane)),other(scene,Consumer(1-lane));Device device;Binding binding;std::array<Owner,4> a,b;
  scene.setFrame(1);for(unsigned i=0;i<4;++i){a[i]=authored(330000+i);b[i]=authored(340000+i);
   source.bind(&device,a[i],binding.vb,binding.ib,admit,binding.at);other.bind(&device,b[i],binding.vb,binding.ib,admit,binding.at);}
  source.ignoreTimeBudget(true);other.ignoreTimeBudget(true);scene.setFrame(2);
  for(unsigned i=0;i<4;++i){assert(source.bind(&device,a[i],binding.vb,binding.ib,admit,binding.at));assert(other.bind(&device,b[i],binding.vb,binding.ib,admit,binding.at));}
  assert(other.bind(&device,a[0],binding.vb,binding.ib,admit,binding.at));other.setLimit(other.chargedBytes());const auto creates=device.calls;
  // Preserving a[0] must first evict b[0], which immediately follows it in LRU.
  source.clear();assert(!source.chargedBytes()&&!scene.resident(b[0])&&scene.resident(a[0])&&other.population().resident==4);
  for(unsigned i=1;i<4;++i)assert(!scene.resident(a[i])&&other.bind(&device,b[i],binding.vb,binding.ib,admit,binding.at)&&exact(*b[i],binding));
  assert(other.bind(&device,a[0],binding.vb,binding.ib,admit,binding.at)&&exact(*a[0],binding)&&device.calls==creates);
 }
 assert(!alive);std::puts("CANONICAL_SCENE_TRIM_ORDER_PASS both_consumers unrelated_prefix partial_budgets oldest_first touched_order shared_transfer destination_eviction exact_bytes no_reupload");
}
static void fragmentedBatches(){
 using namespace NorthlightGpuScene;
 for(unsigned lane=0;lane<2;++lane){
  NativeStore scene;NativeClient source(scene,Consumer(lane)),other(scene,Consumer(1-lane));Device device;
  constexpr unsigned count=80;std::array<Owner,count> meshes;std::array<Binding,count> bindings;
  scene.setFrame(1);for(unsigned i=0;i<count;++i){meshes[i]=authored(350000+i);source.bind(&device,meshes[i],bindings[i].vb,bindings[i].ib,admit,bindings[i].at);}
  source.ignoreTimeBudget(true);
  for(unsigned i=0;i<count;++i){if(i%16==0)scene.setFrame(2+i/16);assert(source.bind(&device,meshes[i],bindings[i].vb,bindings[i].ib,admit,bindings[i].at));}
  assert(source.batchStats().batches==count);const auto creates=device.calls;
  scene.setFrame(100);Binding shared;
  for(unsigned i=0;i<count;++i){const unsigned at=(i*37+11)%count;assert(source.bind(&device,meshes[at],bindings[at].vb,bindings[at].ib,admit,bindings[at].at));
   if(at%7==0)assert(other.bind(&device,meshes[at],shared.vb,shared.ib,admit,shared.at));}
  unsigned retained=0;
  for(unsigned i=0;i<count;++i){const unsigned at=(i*37+11)%count;source.trimTo(source.chargedBytes()-1);retained+=at%7==0;
   assert(scene.resident(meshes[at])==(at%7==0)&&source.population().resident==count-i-1&&other.batchStats().batches==retained);}
  size_t inventoried=0;scene.buffers([&](auto* buffer){inventoried+=buffer!=nullptr;});assert(inventoried==retained*2);
  source.clear();other.clear();assert(!scene.chargedBytes()&&!scene.bytes()&&device.calls==creates);
  for(unsigned i=0;i<count;++i)assert(exact(*meshes[i],bindings[i]));
  // Refill the retained owner array while the original native leases stay live.
  scene.setFrame(200);for(unsigned i=0;i<17;++i)assert(!source.bind(&device,meshes[i],shared.vb,shared.ib,admit,shared.at));
  for(unsigned i=0;i<17;++i){if(i%16==0)scene.setFrame(201+i/16);assert(source.bind(&device,meshes[i],shared.vb,shared.ib,admit,shared.at)&&exact(*meshes[i],shared));}
  source.clear();assert(!scene.bytes());for(unsigned i=0;i<count;++i)assert(exact(*meshes[i],bindings[i]));
 }
 assert(!alive);std::puts("CANONICAL_SCENE_FRAGMENTED_PASS both_consumers eighty_independent_buffers permuted_LRU sparse_transfer moved_buffers inventory refill held_views exact_bytes");
}
static void automaticPressure(){
 using namespace NorthlightGpuScene;
 for(unsigned lane=0;lane<2;++lane){
  NativeStore scene;NativeClient source(scene,Consumer(lane)),other(scene,Consumer(1-lane));Device device;Binding binding;std::array<Owner,6> meshes;
  scene.setFrame(1);for(unsigned i=0;i<64;++i){auto unrelated=authored(370000+i);other.bind(&device,unrelated,binding.vb,binding.ib,admit,binding.at);}
  for(unsigned i=0;i<6;++i){meshes[i]=authored(380000+i);source.bind(&device,meshes[i],binding.vb,binding.ib,admit,binding.at);}
  auto big=std::const_pointer_cast<Mesh>(authored(390000));big->streams[0].bytes.resize((32768/48)*48);big->vertexCount=UINT(big->streams[0].bytes.size()/48);
  source.bind(&device,big,binding.vb,binding.ib,admit,binding.at);source.ignoreTimeBudget(true);scene.setFrame(2);
  for(auto& mesh:meshes)assert(source.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at));
  const auto cost=(source.chargedBytes()-source.bytes())/7+source.bytes()/6,reserve=big->byteSize()+big->streams[0].stride;
  source.setLimit(source.chargedBytes()+reserve-(cost*2-1));
  assert(!source.bind(&device,big,binding.vb,binding.ib,admit,binding.at)&&source.stats().roomRejected);
  for(auto& mesh:meshes)assert(scene.resident(mesh)); // all were drawn this frame: no legal victim
  source.ignoreTimeBudget(false);scene.setFrame(3);assert(source.bind(&device,meshes[0],binding.vb,binding.ib,admit,binding.at));
  assert(!source.bind(&device,big,binding.vb,binding.ib,admit,binding.at));
  assert(source.stats().evictions==2&&source.stats().evictionChecks==2&&!source.stats().roomRejected);
  assert(!scene.resident(meshes[1])&&!scene.resident(meshes[2]));
  assert(source.commitPending()&&source.bind(&device,big,binding.vb,binding.ib,admit,binding.at)&&exact(*big,binding));
  for(unsigned i:{0u,3u,4u,5u})assert(source.bind(&device,meshes[i],binding.vb,binding.ib,admit,binding.at)&&exact(*meshes[i],binding));
  assert(source.chargedBytes()<=source.limit()&&other.population().entries==64&&!other.bytes());
 }
 assert(!alive);std::puts("CANONICAL_SCENE_AUTO_PRESSURE_PASS both_consumers byte_budget current_frame_protection retry oldest_eligible foreign_prefix exact_survivors exact_bytes");
}
static void repeatedOwnerPressure(){
 using namespace NorthlightGpuScene;
 constexpr unsigned prefix=2048,attempts=512;
 for(unsigned lane=0;lane<2;++lane){
  NativeStore scene;NativeClient source(scene,Consumer(lane)),other(scene,Consumer(1-lane));Device device;Binding binding;
  std::vector<Owner> foreign;
  scene.setFrame(1);
  for(unsigned i=0;i<prefix;++i){foreign.push_back(authored(440000+i));assert(!other.bind(&device,foreign.back(),binding.vb,binding.ib,admit,binding.at));}
  auto protectedMesh=authored(450000);
  scene.setFrame(2);assert(!source.bind(&device,protectedMesh,binding.vb,binding.ib,admit,binding.at));
  source.setLimit(source.chargedBytes());
  const auto started=std::chrono::steady_clock::now();
  for(unsigned i=0;i<attempts;++i){auto missed=authored(451000+i);assert(!source.bind(&device,missed,binding.vb,binding.ib,admit,binding.at));}
  const auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
  const auto& stats=source.stats();
  assert(stats.roomRejected==attempts&&stats.evictions==0);
  assert(stats.ownerVictimVisits==prefix+1);
  assert(other.population().entries==prefix&&source.population().entries==1&&!device.calls);
  scene.setFrame(3);
  auto replacement=authored(460000);
  assert(!source.bind(&device,replacement,binding.vb,binding.ib,admit,binding.at));
  assert(source.stats().evictions==1&&source.population().entries==1&&other.population().entries==prefix);
  std::printf("CANONICAL_SCENE_OWNER_SCAN_PASS lane=%u attempts=%u foreignPrefix=%u cpuMs=%.3f\n",lane,attempts,prefix,elapsed);
 }
 assert(!alive);
}
static void protectedClock(){
 using namespace NorthlightGpuScene;
 for(unsigned lane=0;lane<2;++lane)for(uint64_t later:{uint64_t(2),uint64_t(UINT32_MAX)}){
  NativeStore scene;NativeClient client(scene,Consumer(lane));Device device;Binding binding;
  auto a=authored(410000),b=authored(410001),c=authored(410002);const uint64_t first=later==2?1:0;
  scene.setFrame(first);assert(!client.bind(&device,a,binding.vb,binding.ib,admit,binding.at));
  scene.setFrame(later);assert(!client.bind(&device,b,binding.vb,binding.ib,admit,binding.at));client.setLimit(client.chargedBytes());
  scene.setFrame(first);assert(!client.bind(&device,c,binding.vb,binding.ib,admit,binding.at));
  // The oldest entry is current again, but b is still a legal victim. A clock
  // rewind/wrap must decline the ordered-LRU shortcut and perform the scan.
  assert(client.stats().evictions==1&&!client.stats().roomRejected&&client.population().entries==2);
  const auto hits=client.stats().identityHits;
  for(auto& mesh:{a,c})assert(!client.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at));
  assert(client.stats().identityHits==hits+2&&!client.stats().roomRejected);
  assert(!client.bind(&device,b,binding.vb,binding.ib,admit,binding.at)&&client.stats().roomRejected==1);
  scene.clearAll();scene.setFrame(100);
  for(auto& mesh:{a,b})assert(!client.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at));
  assert(!client.bind(&device,c,binding.vb,binding.ib,admit,binding.at)&&client.population().entries==2&&client.stats().roomRejected==1&&!device.calls);
 }
 assert(!alive);std::puts("CANONICAL_SCENE_PROTECTED_CLOCK_PASS both_consumers rewind renderer_frame_wrap legal_future_victim current_protection exact_identity_hits reset no_GPU");
}
static void entryRehashLifetime(){
 using namespace NorthlightGpuScene;
 for(unsigned lane=0;lane<2;++lane)for(bool tracked:{false,true}){
  NativeStore scene;scene.recentMeshes(true);NativeClient source(scene,Consumer(lane)),other(scene,Consumer(1-lane));Device device;std::array<Owner,16> meshes;std::array<Binding,16> held;
  scene.setFrame(1);for(unsigned i=0;i<16;++i){auto mesh=std::const_pointer_cast<Mesh>(authored(420000+i));if(!tracked)mesh->sourceIdentity.reset();meshes[i]=mesh;source.bind(&device,mesh,held[i].vb,held[i].ib,admit,held[i].at);}
  scene.setFrame(2);for(unsigned i=0;i<16;++i)assert(!source.bind(&device,meshes[i],held[i].vb,held[i].ib,admit,held[i].at));
  // Rehash repeatedly while the pending list already points at old nodes.
  Binding binding;for(unsigned i=0;i<2048;++i){auto extra=authored(430000+i);assert(!other.bind(&device,extra,binding.vb,binding.ib,admit,binding.at));}
  assert(source.commitPending());const auto creates=device.calls;
  for(unsigned i=0;i<16;++i)assert(source.bind(&device,meshes[i],held[i].vb,held[i].ib,admit,held[i].at)&&exact(*meshes[i],held[i]));
  for(unsigned i:{0u,7u,15u})assert(other.bind(&device,meshes[i],binding.vb,binding.ib,admit,binding.at));
  source.clear();assert(!source.chargedBytes()&&other.population().entries==2051&&other.population().resident==3&&device.calls==creates);
  other.clear();assert(!scene.chargedBytes()&&!scene.bytes());
  scene.setFrame(3);for(auto& mesh:meshes)assert(!source.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at));
  scene.setFrame(4);for(auto& mesh:meshes)assert(!source.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at));
  assert(source.commitPending());for(auto& mesh:meshes)assert(source.bind(&device,mesh,binding.vb,binding.ib,admit,binding.at)&&exact(*mesh,binding));
  source.clear();assert(!scene.bytes());for(unsigned i=0;i<16;++i)assert(exact(*meshes[i],held[i]));
 }
 assert(!alive);std::puts("CANONICAL_SCENE_ENTRY_REHASH_PASS both_consumers tracked_untracked pending_links batch_links LRU_links sparse_transfer refill held_views exact_bytes");
}
static void countPressureControls(){
 using namespace NorthlightGpuScene;
 for(unsigned lane=0;lane<2;++lane){
  NativeStore scene;NativeClient client(scene,Consumer(lane));Device device;Binding binding;
  std::vector<Owner> residents,cold;
  const auto tiny=[](unsigned id){auto m=std::const_pointer_cast<Mesh>(authored(id));m->vertexCount=3;m->primitiveCount=1;m->streams[0].bytes.resize(144);m->indices={0,1,2};return Owner(m);};
  scene.setFrame(1);
  for(unsigned i=0;i<4096;++i){auto m=tiny(500000+i);residents.push_back(m);assert(!client.bind(&device,m,binding.vb,binding.ib,admit,binding.at));}
  for(unsigned at=0;at<4096;at+=256){scene.setFrame(2+at/256);
   for(unsigned i=at;i<at+256;++i)client.bind(&device,residents[i],binding.vb,binding.ib,admit,binding.at);
   client.commitPending();
  }
  for(auto& m:residents)assert(scene.resident(m));
  for(unsigned i=0;i<4096;++i){auto m=tiny(600000+i);cold.push_back(m);assert(!client.bind(&device,m,binding.vb,binding.ib,admit,binding.at));}
  const auto creates=device.calls;const auto begin=std::chrono::steady_clock::now();
  for(unsigned frame=0;frame<64;++frame){scene.setFrame(100+frame);
   for(unsigned i=0;i<64;++i){auto m=tiny(700000+frame*64+i);cold.push_back(m);assert(!client.bind(&device,m,binding.vb,binding.ib,admit,binding.at));}
   assert(client.stats().probationEvictions==64&&!client.stats().residentEvictions&&!client.stats().roomRejected);
  }
  const auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
  assert(client.population().entries==8192&&client.population().resident==4096&&device.calls==creates);
  for(auto& m:residents)assert(scene.resident(m));
  // Every surviving probation identity must be reused; the evicted prefix must
  // miss. Refuse uploads so these membership probes cannot change residency.
  uint64_t digest=0;const auto deny=[](size_t){return false;};
  for(size_t i=cold.size();i--;){const auto hits=client.stats().identityHits;
   assert(!client.bind(&device,cold[i],binding.vb,binding.ib,deny,binding.at));
   const bool hit=client.stats().identityHits!=hits;assert(hit==(i>=4096));digest=digest*33+hit;
  }
  std::printf("CANONICAL_COUNT_PRESSURE_PASS lane=%u cpuMs=%.6f inserts=4096 residents=4096 creates=%u digest=%llu\n",lane,elapsed,creates,(unsigned long long)digest);
 }
 assert(!alive);
}
static Result unified(const std::vector<Owner>& meshes,bool audit,unsigned overlap,unsigned frames=96,bool reconstruct=false){
 using namespace NorthlightGpuScene;NativeStore scene;NativeClient mat(scene,Consumer::Material),world(scene,Consumer::Shadow);Device device;Result result;
 std::vector<Owner> material,actors;
 for(size_t i=0;i<meshes.size();++i){auto a=std::make_shared<Mesh>(*meshes[i]);actors.push_back(a);
  if(i*100/meshes.size()<overlap)material.push_back(a);else{auto b=std::make_shared<Mesh>(*a);b->sourceIdentity=NorthlightSourceIdentity::make({0x6975aa3,2000+i});material.push_back(b);}}
 auto clear=[](Binding& b){for(auto& p:b.vb){if(p)p->Release();p=nullptr;}if(b.ib)b.ib->Release();b.ib=nullptr;b.at={};};
 std::vector<std::unique_ptr<Binding>> materials,shadows;for(size_t i=0;i<meshes.size();++i){materials.push_back(std::make_unique<Binding>());shadows.push_back(std::make_unique<Binding>());}
 std::vector<bool> ready(meshes.size());const auto begin=std::chrono::steady_clock::now();
 for(unsigned frame=0;frame<frames;++frame){scene.setFrame(frame+1);
  if(reconstruct&&frame%5==4){for(auto& m:actors)m=std::make_shared<Mesh>(*m);for(size_t i=0;i<material.size();++i)material[i]=i*100/meshes.size()<overlap?actors[i]:std::make_shared<Mesh>(*material[i]);}
  for(size_t j=0;j<meshes.size();++j){const size_t i=(j+(frame/24)*13)%meshes.size();auto& b=*materials[i];clear(b);ready[i]=mat.bind(&device,material[i],b.vb,b.ib,admit,b.at);}
  mat.commitPending();
  for(size_t j=0;j<meshes.size();++j){size_t i=(j+(frame/24)*13)%meshes.size();auto& m=material[i];auto& b=*materials[i];
   if(!ready[i]&&mat.resident(m))ready[i]=mat.bind(&device,m,b.vb,b.ib,admit,b.at);
   if(ready[i]){if(audit)assert(exact(*m,b));}else result.up+=m->byteSize();result.digest=result.digest*33+uint64_t(m->vertexCount)*7+m->primitiveCount;}
  for(size_t i=0;i<meshes.size();++i){auto& b=*shadows[i];clear(b);ready[i]=world.bind(&device,actors[i],b.vb,b.ib,admit,b.at);}
  world.commitPending();
  for(size_t i=0;i<meshes.size();++i){auto& b=*shadows[i];if(!ready[i]&&world.resident(actors[i]))ready[i]=world.bind(&device,actors[i],b.vb,b.ib,admit,b.at);
   if(ready[i]){if(audit)assert(exact(*actors[i],b));}else result.up+=actors[i]->byteSize();}
  assert(mat.uploaded()<=4u*1024u*1024u&&world.uploaded()<=4u*1024u*1024u);
  result.uploaded+=mat.uploaded()+world.uploaded();result.peak=std::max(result.peak,mat.bytes()+world.bytes());
  assert(mat.chargedBytes()<=mat.limit()&&world.chargedBytes()<=world.limit());
  if(frame%47==46){mat.trimTo(0);world.trimTo(0);}
 }
 result.ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();result.creates=device.calls;scene.clearAll();materials.clear();shadows.clear();assert(!alive);return result;
}
int main(int argc,char** argv){
 rawLeaseControls();
 std::setvbuf(stdout,nullptr,_IONBF,0);assert(argc>=2);NorthlightReplayGPU::createBudgetMs()=1e6;
 if(std::string(argv[1])=="pressure"){countPressureControls();return 0;}auto meshes=load(argv[1]);
 if(argc>2){const auto overlap=argc>3?unsigned(std::stoul(argv[3])):100;const bool canonical=std::string(argv[2])=="canonical";
  auto r=canonical?unified(meshes,false,overlap):run(meshes,true,false,96,overlap);
  std::printf("CANONICAL_SCENE_TIMING canonical=%u overlap=%u cpuMs=%.6f uploads=%zu fallbackBytes=%zu peak=%zu creates=%u digest=%llu\n",canonical,overlap,r.ms,r.uploaded,r.up,r.peak,r.creates,(unsigned long long)r.digest);return 0;}
 presentTail();assert(!alive);indexWidthControls();indexPlacementControls();nativeShadowPageControls();sceneControls();assert(!alive);faultsAndCollisions(false);assert(!alive);faultsAndCollisions(true);assert(!alive);limitsAndClock();assert(!alive);boundedCommits();reentrantAdmission();reentrantTimeBudget();batchPreservation();retiredBatchMembers();partialTrimOrder();fragmentedBatches();automaticPressure();repeatedOwnerPressure();protectedClock();entryRehashLifetime();countPressureControls();
 for(unsigned overlap:{0u,50u,100u}){auto reference=run(meshes,true,true,96,overlap),current=unified(meshes,true,overlap),rebuilt=unified(meshes,true,overlap,96,true);
  std::printf("CANONICAL_SCENE_CHECK overlap=%u reference=%llu current=%llu reconstructed=%llu uploads=%zu/%zu fallback=%zu/%zu\n",overlap,(unsigned long long)reference.digest,(unsigned long long)current.digest,(unsigned long long)rebuilt.digest,reference.uploaded,current.uploaded,reference.up,current.up);
  // Earlier residency replaces repeated UP transfers: compare all transferred
  // bytes, while the per-frame cache upload cap above remains unchanged.
  assert(current.digest==reference.digest&&rebuilt.digest==reference.digest&&current.up<=reference.up&&current.uploaded+current.up<=reference.uploaded+reference.up);
  assert(rebuilt.uploaded==current.uploaded&&rebuilt.peak==current.peak);
  std::printf("CANONICAL_SCENE_EXACT_PASS overlap=%u uploads=%zu->%zu fallback=%zu->%zu peak=%zu->%zu creates=%u->%u reconstructedUploads=%zu digest=%llu\n",overlap,reference.uploaded,current.uploaded,reference.up,current.up,reference.peak,current.peak,reference.creates,current.creates,rebuilt.uploaded,(unsigned long long)current.digest);
 }
}
