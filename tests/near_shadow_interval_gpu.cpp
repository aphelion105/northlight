// Production render loop: retained environment must never retain moving poses.
#undef NDEBUG
#define NORTHLIGHT_REPLAY_STAND 1
#include "../src/proxy/renderer.cpp"
#include <cassert>
static void must(HRESULT hr){assert(SUCCEEDED(hr));}
struct WorldScreenEffectsTest {
 static std::vector<float> image(IDirect3DDevice9* d,IDirect3DSurface9* surface){
  D3DSURFACE_DESC desc{};must(surface->GetDesc(&desc));assert(desc.Format==D3DFMT_R32F);
  IDirect3DSurface9* read=nullptr;must(d->CreateOffscreenPlainSurface(desc.Width,desc.Height,D3DFMT_R32F,D3DPOOL_SYSTEMMEM,&read,nullptr));
  must(d->GetRenderTargetData(surface,read));D3DLOCKED_RECT lock{};must(read->LockRect(&lock,nullptr,D3DLOCK_READONLY));
  std::vector<float> pixels(desc.Width*desc.Height);for(unsigned y=0;y<desc.Height;++y)std::memcpy(pixels.data()+y*desc.Width,static_cast<char*>(lock.pBits)+y*lock.Pitch,desc.Width*4);
  must(read->UnlockRect());read->Release();return pixels;
 }
 static void flightCoverage(IDirect3DDevice9* d,IDirect3DTexture9* depth,IDirect3DSurface9* target){
  WorldRenderer old(d),fixed(d);setup(old,1,0);setup(fixed,1,0);
  auto plan=std::make_shared<NorthlightWorldMesh::WorldMeshUploadPlan>();plan->shadowGround=-2;plan->shadowTerrainReach=1792;fixed.bindMeshPlan(plan);
#if defined(_WIN32) && !defined(_WIN64)
  const auto original=fixed.flightCoverage({0,0,1400},fixed.uploadedMap);
  plan.reset();assert(fixed.uploadedMeshPlan.expired());
  const auto retained=fixed.flightCoverage({0,0,1400},fixed.uploadedMap);
  assert(retained.center.z==original.center.z&&retained.radius==original.radius);
  assert(fixed.flightCoverage({0,0,1400},"different-map").center.z==1400);
#endif
  for(auto* w:{&old,&fixed}){
   w->context.camera[2]=1400;w->context.inverseView[14]=1400;w->context.view[14]=-1400;
   must(d->BeginScene());assert(w->render(target,depth,64,64,D3DFMT_A8R8G8B8,1,2000,0,1,1,nullptr,nullptr));must(d->EndScene());
  }
  for(unsigned source=0;source<2;++source){
   const auto before=image(d,old.directionalMaps.current(source*2+1).surface),after=image(d,fixed.directionalMaps.current(source*2+1).surface);
   const auto count=[](const auto& pixels){return std::count_if(pixels.begin(),pixels.end(),[](float v){return v<.999f;});};
   assert(count(before)==0&&count(after)>100);
  }
  assert(fixed.farShadowCoverage.radius==768&&fixed.farShadowCoverage.center.z==126);
  fixed.bindMeshPlan({});
  assert(fixed.flightCoverage({0,0,1400},fixed.uploadedMap).center.z==1400);
  fixed.farShadowCoverage.radius=288;assert(fixed.farMapRadius(0)==768&&fixed.farMapRadius(1)==768); // Deferred maps retain their own scale.
  std::puts("FLIGHT_SHADOW_PASS altitude=1400 sources=2 oldEmpty=1 fixedGround=1");
 }
 static void setup(WorldRenderer& w,unsigned interval,unsigned detail){
  w.valid=true;w.traceContext=2;w.gpuDiagnosticArmed=false;w.quality.nearShadowInterval=interval;w.quality.farShadowInterval=4;w.quality.actorShadowDetail=detail;
  w.quality.gi=0;w.quality.pointShadows=0;w.quality.fogClouds=0;w.effects.gi=w.effects.fog=false;
  for(unsigned i=0;i<16;++i)w.context.view[i]=w.context.inverseView[i]=i%5==0?1.f:0.f;
  w.projection[0]=w.projection[1]=w.projection[2]=1;
  w.context.lightDirection[0]=.4f;w.context.lightDirection[1]=.2f;w.context.lightDirection[2]=.8944272f;
  w.sourceDirections[0]={.4f,.2f,.8944272f};w.sourceDirections[1]={-.2f,.3f,.9327379f};
  w.sourceColors[0]=w.sourceGlowColors[0]={.6f,.5f,.4f};w.sourceColors[1]=w.sourceGlowColors[1]={.1f,.2f,.3f};w.sourceWeights[0]=w.sourceWeights[1]=1;
  w.active=std::make_shared<WorldRenderer::Snapshot>();w.active->bvh=std::make_shared<NorthlightGI::BVH>();w.active->map="near-interval-fixture";w.lastRequest.map=w.active->map;
  w.uploaded=w.active->bvh;w.uploadedMap=w.active->map;w.meshGeneration=1;
  const NorthlightGI::WorldVertex vertices[]={{{-20,-20,-2},{0,0,1},0,0},{{20,-20,-2},{0,0,1},1,0},{{-20,20,-2},{0,0,1},0,1},{{20,20,-2},{0,0,1},1,1}};const WORD indices[]={0,1,2,2,1,3};
  assert(w.meshStore.beginStaging({NorthlightMeshPageKey::keyOf(vertices,sizeof vertices,indices,sizeof indices)}));w.meshStore.commit();w.meshBuffers.resize(w.meshStore.entries().size());auto& page=w.meshBuffers[w.meshStore.bufferOf(0)];
  must(w.d->CreateVertexBuffer(sizeof vertices,0,0,D3DPOOL_MANAGED,&page.vb,nullptr));must(w.d->CreateIndexBuffer(sizeof indices,0,D3DFMT_INDEX16,D3DPOOL_MANAGED,&page.ib,nullptr));void* bytes=nullptr;
  must(page.vb->Lock(0,sizeof vertices,&bytes,0));std::memcpy(bytes,vertices,sizeof vertices);must(page.vb->Unlock());must(page.ib->Lock(0,sizeof indices,&bytes,0));std::memcpy(bytes,indices,sizeof indices);must(page.ib->Unlock());w.vertices=page.vb;w.indices=page.ib;
  w.materials.push_back(nullptr);w.uploadedAlphaCutoffs.push_back(-1);WorldRenderer::Batch batch{};batch.page=0;batch.count=2;batch.vertexCount=4;batch.terrain=true;batch.chunkX=7;batch.chunkY=9;batch.boundsLow={-20,-20,-2};batch.boundsHigh={20,20,-2};w.batches.push_back(batch);w.rebuildTerrainLists();
  assert(w.resources(64,64,D3DFMT_A8R8G8B8)&&w.geometryResources(64,64));
 }
 static void pose(WorldRenderer& w,float x){
  if(!w.replays.empty()){w.replays[0]->writableConstants()[4*31+3]=x;w.captureMode=WorldRenderer::CaptureFresh;w.shadowSelectionDone=true;return;}
  auto p=std::make_unique<WorldRenderer::Replay>();
  std::vector<uint32_t> original={0xfffe0300};
  auto op=[&](unsigned code,std::initializer_list<uint32_t> args){original.push_back(code|(unsigned(args.size())<<24));original.insert(original.end(),args);};
  op(81,{0xa00f0000,0x40400000,0x3f800000,0,0});
  op(31,{0x80000000,0x900f0000});op(31,{0x80000002,0x900f0001});op(31,{0x80000005,0x900f0003});
  op(31,{0x80000000,0xe00f0000});op(31,{0x80000005,0xe0030001});
  op(1,{0x80080000,0xa0550000});op(5,{0x80010001,0x90000001,0xa0000000});op(46,{0xb0010000,0x80000001});
  for(unsigned row=0;row<3;++row)op(9,{0x80000000u|(1u<<(16+row)),0xa0e4201fu+row,0xb0000000,0x90e40000});
  for(unsigned row=0;row<4;++row)op(9,{0xe0000000u|(1u<<(16+row)),0xa0e40002u+row,0x80e40000});
  op(1,{0xe0030001,0x90e40003});original.push_back(0xffff);
  must(w.d->CreateVertexShader(reinterpret_cast<const DWORD*>(original.data()),&p->originalShader));
  auto program=std::make_shared<NorthlightActorDeformation::Program>();assert(NorthlightActorDeformation::compile(original.data(),original.size(),*program));w.actorPrograms[p->originalShader]=program;
  for(unsigned i=0;i<16;++i)p->writableConstants()[8+i]=i%5==0?1.f:0.f;
  p->writableConstants()[4*31]=p->writableConstants()[4*32+1]=p->writableConstants()[4*33+2]=1;
  std::vector<uint32_t> patched;assert(NorthlightShadowShader::patch(original.data(),original.size(),patched));must(w.d->CreateVertexShader(reinterpret_cast<const DWORD*>(patched.data()),&p->shader));
  D3DVERTEXELEMENT9 elements[]={{0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},{0,12,D3DDECLTYPE_UBYTE4,0,D3DDECLUSAGE_BLENDINDICES,0},{0,16,D3DDECLTYPE_FLOAT2,0,D3DDECLUSAGE_TEXCOORD,0},D3DDECL_END()};must(w.d->CreateVertexDeclaration(elements,&p->decl));
  struct Vertex{float x,y,z;uint32_t bone;float u,v;};const Vertex face[]={{-1,-1,2,0,0,0},{1,-1,2,0,1,0},{-1,1,2,0,0,1},{-1,1,2,0,0,1},{1,-1,2,0,1,0},{1,1,2,0,1,1}};
  std::vector<Vertex> vertices;for(unsigned i=0;i<12;++i)vertices.insert(vertices.end(),std::begin(face),std::end(face));
  auto& mesh=p->snapshot;mesh.streams[0].bytes.resize(vertices.size()*sizeof(Vertex));std::memcpy(mesh.streams[0].bytes.data(),vertices.data(),mesh.streams[0].bytes.size());mesh.streams[0].stride=sizeof(Vertex);mesh.vertexCount=72;mesh.primitiveCount=24;p->shared=std::make_shared<const NorthlightDrawSnapshot::Mesh>(std::move(mesh));
  p->stride[0]=sizeof(Vertex);p->vertices=72;p->count=24;p->type=D3DPT_TRIANGLELIST;p->indexed=false;p->projectionKind=2;p->constantUsage.floats={2,32};
  p->shadowSkinned=true;p->writableConstants()[4*31+3]=x;
  w.replays.push_back(std::move(p));w.captureMode=WorldRenderer::CaptureFresh;w.shadowSelectionDone=true;
  for(unsigned warm=0;warm<8&&!w.replays[0]->pointBounds.valid;++warm){w.replayBoundsBegin();w.replayBoundsKick();w.replayBoundsJoin();}
 }
 static void boundsDemand(IDirect3DDevice9* d,IDirect3DTexture9* depth,IDirect3DSurface9* target){
  WorldRenderer w(d);setup(w,1,1);pose(w,0);
  w.sourceColors[0]=w.sourceColors[1]={};w.sourceGlowColors[0]=w.sourceGlowColors[1]={};
  w.quality.localLights=w.quality.pointShadows=1;w.quality.localLightLimit=w.quality.pointShadowLimit=2;w.quality.pointShadowRefreshMs=60000;
  auto draw=[&]{w.captureMode=WorldRenderer::CaptureFresh;w.shadowSelectionDone=true;must(d->BeginScene());const bool ok=w.render(target,depth,64,64,D3DFMT_A8R8G8B8,1,1000,0,1,0,nullptr,nullptr);must(d->EndScene());assert(ok&&!w.replayBoundsWorker.pending());};
  draw();assert(!w.replayBoundsResolved&&!w.replayBoundsRuns&&!w.pointBoundsValid&&!w.pointBoundOperations);
  const NorthlightLocalLights::Light light{{0,0,6},{1,.4f,.1f},1,12,171,3,NorthlightLocalLights::CastShadow};
  w.replays[0]->writableConstants()[4*31+3]=.5f;
  w.active->localLights.push_back(light);auto second=light;second.sourceId=172;second.position[0]=2;w.active->localLights.push_back(second);
  w.localLightQpc=0; // Publish both authored lights immediately, independent of driver speed/fade time.
  draw();std::printf("BOUNDS_DEMAND_STATE resolved=%u runs=%u updates=%u valid=%u packets=%zu\n",unsigned(w.replayBoundsResolved),w.replayBoundsRuns,w.pointUpdates,w.pointBoundsValid,w.replays.size());std::fflush(stdout);
  assert(w.replayBoundsResolved&&w.replayBoundsRuns==1&&w.pointUpdates>=2&&w.pointBoundsValid==w.replays.size());
  assert(std::fabs((w.replays[0]->pointBounds.low[0]+w.replays[0]->pointBounds.high[0])*.5f-.5f)<.02f);
  const auto updates=w.pointUpdates;draw();assert(!w.replayBoundsResolved&&!w.replayBoundsRuns&&w.pointUpdates==updates);
  // Flash is another shadow consumer; it shares the same frame result with cubes.
  NorthlightLocalLightSelection::Selection flashes;flashes.count=2;for(unsigned i=0;i<2;++i)flashes.sources[i]={{float(i),0,-1000},{4,2,1},.5f,2000,700+i,2,NorthlightLocalLights::Flash};
  w.replayBoundsBegin();must(d->BeginScene());w.renderFlashShadows(flashes,true,true);must(d->EndScene());w.replayBoundsJoin();assert(w.replayBoundsResolved&&w.replayBoundsRuns==1&&w.flashShadows.slots_[0].ready&&w.flashShadows.slots_[1].ready);
  w.pointSlot().schedule.invalidate();must(d->BeginScene());assert(w.renderPointShadow(light,true,true));must(d->EndScene());assert(w.replayBoundsRuns==1);
  w.replayBoundsBegin();must(d->BeginScene());w.renderFlashShadows(flashes,false,true);must(d->EndScene());assert(!w.replayBoundsResolved&&!w.replayBoundsRuns);
  const auto frame=w.frames;w.replayBoundsBegin();assert(w.frames==frame&&!w.replayBoundsResolved&&!w.replayBoundsRuns);
  std::puts("BOUNDS_DEMAND_GPU_PASS noConsumer=zero twoPoints=once cachedCube=zero twoFlashes=once pointAndFlash=once skippedCapture=zero");
 }
 static void alphaResourceRetry(IDirect3DDevice9* d,IDirect3DTexture9* depth,IDirect3DSurface9* target){
  WorldRenderer reference(d),retained(d);setup(reference,1,1);setup(retained,1,1);
  auto capture=[&](WorldRenderer& w,float x){w.valid=true;w.traceContext=2;pose(w,x);auto& p=*w.replays[0];
   if(!p.texture){IDirect3DTexture9* white=nullptr;must(d->CreateTexture(1,1,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&white,nullptr));D3DLOCKED_RECT lock{};must(white->LockRect(0,&lock,nullptr,0));*static_cast<DWORD*>(lock.pBits)=0xffffffff;must(white->UnlockRect(0));p.texture=white;}
   p.cutoff=128.f/255;p.alphaMode=NorthlightShadowAlpha::FixedTest|NorthlightShadowAlpha::GreaterEqual|(128u<<8)|(unsigned(D3DFMT_X8R8G8B8)<<18);
  };
  auto draw=[&](WorldRenderer& w,int debug=1){must(d->BeginScene());const bool result=w.render(target,depth,64,64,D3DFMT_A8R8G8B8,1,1000,0,1,debug,nullptr,nullptr);must(d->EndScene());return result;};
  auto compareShadows=[&]{
   for(unsigned source=0;source<2;++source){
    for(unsigned cascade=0;cascade<2;++cascade){const unsigned slot=source*2+cascade;
     assert(image(d,reference.directionalMaps.current(slot).surface)==image(d,retained.directionalMaps.current(slot).surface));
    }
    assert(retained.actorValid[source]&&image(d,reference.actorMaps.depth(source).surface)==image(d,retained.actorMaps.depth(source).surface));
   }
  };
  reference.nativeShadowOwned=retained.nativeShadowOwned=true;
  capture(reference,0);capture(retained,0);assert(draw(reference,0)&&draw(retained,0));
  const auto scratch=retained.shadowReplayAlpha.bytes();assert(scratch>0&&!retained.failed);
  // The production guard trims at the frame boundary before applying its caps.
  reference.endFrame();retained.endFrame();retained.trimMemory(true);
  retained.setMemoryPressure(true,true);retained.memoryPressureUntil=GetTickCount()+60000;
  capture(reference,2);capture(retained,2);assert(draw(reference,0)&&draw(retained,0));
  assert(retained.composited&&retained.shadowsComposited&&retained.shadowFrameReady&&!retained.shadowReplayAlpha.retryAt());
  assert(retained.shadowReplayAlpha.bytes()==scratch);
  compareShadows();
  // A cold scratch allocation is denied. Keep the normal scene composite
  // and the complete static cache, while withholding the unfinished maps.
  retained.shadowReplayAlpha.reset();retained.memoryPressureUntil=GetTickCount()+60000;
  capture(retained,4);assert(draw(retained,0)&&!retained.failed&&retained.composited&&!retained.shadowsComposited&&!retained.shadowFrameReady);
  const auto retry=retained.shadowReplayAlpha.retryAt();assert(retry&&retained.shadowReplayAlpha.fallback()&&retained.shadowReplayAlpha.bytes()==0);
  assert(retained.shadowCacheKey[0].valid);
  for(unsigned source=0;source<2;++source)assert(!retained.nearShadow[source].valid&&!retained.farShadow[source].valid&&!retained.actorValid[source]);
  for(const auto& slot:retained.pointTargets.slots())assert(!slot.ready);
  assert(!retained.flashShadows.ready());
  retained.memoryPressureUntil=0;capture(retained,14);assert(draw(retained,0)&&retained.composited&&!retained.shadowFrameReady);
  assert(retained.shadowReplayAlpha.retryAt()==retry&&retained.shadowReplayAlpha.bytes()==0&&retained.shadowCacheKey[0].valid);
  retained.shadowReplayAlpha.beginFrame(retry+999);assert(retained.shadowReplayAlpha.retryAt()==retry);
  retained.shadowReplayAlpha.beginFrame(retry+1000);assert(!retained.shadowReplayAlpha.retryAt());
  // Resume with the newly captured pose, not the packet from the refused job.
  retained.setMemoryPressure(false,false);reference.invalidateShadowCache();capture(reference,14);
  assert(draw(reference)&&draw(retained)&&!retained.failed&&!retained.shadowReplayAlpha.fallback()&&retained.shadowFrameReady);
  compareShadows();
  assert(!retained.shadowReplayAlpha.supported(D3DFMT_A8));
  std::puts("ALPHA_RESOURCE_RETRY_PASS retainedAcrossTrim=1 currentPoseAfterTrim=1 deniedJob=1 cooldown=1 currentPoseRecovery=1 noPartialMaps=1 worldRetained=1 unsupportedFormat=1");
 }
 static void actorSettings(IDirect3DDevice9* d,IDirect3DTexture9* depth,IDirect3DSurface9* target){
  WorldRenderer reference(d),retained(d);setup(reference,1,1);setup(retained,1,1);
  auto draw=[&](WorldRenderer& w){pose(w,0);must(d->BeginScene());assert(w.render(target,depth,64,64,D3DFMT_A8R8G8B8,1,1000,0,1,1,nullptr,nullptr));must(d->EndScene());};
  draw(reference);draw(retained);
  retained.pointIndex=0;assert(retained.pointResources()&&retained.pointCacheResources(0));
  auto& point=retained.pointSlot();point.cacheValid=true;
  must(d->SetRenderTarget(0,point.cacheSurface[0]));must(d->Clear(0,nullptr,D3DCLEAR_TARGET,D3DCOLOR_COLORVALUE(.25f,.25f,.25f,1),1,0));
  const auto staticPixels=image(d,point.cacheSurface[0]);assert(staticPixels[0]>0&&staticPixels[0]<1);
  retained.staticStream.reset();retained.staticScene=std::make_shared<StaticShadow::Snapshot>();
  auto shared=[&](){std::vector<const void*> objects={retained.vertices,retained.indices,retained.shadowPrograms.worldLayout(),retained.shadowPrograms.liveLayout(),retained.screenLighting.directionalShader(),retained.composite.standardShader(),retained.screenLighting.giShader(),retained.regionalFogGpu.base(),retained.regionalFogGpu.actor(),retained.regionalFogGpu.noise(),retained.screenLighting.baseline().texture,retained.screenLighting.raw().texture,retained.worldNormals.texture(),retained.fogScreen.raw().texture,retained.fogScreen.scratch().texture,retained.fogScreen.history().texture,retained.directionalMaps.depth(),retained.directionalMaps.cacheDepth(),retained.directionalMaps.scratch().texture,retained.staticScene.get(),point.cube,point.cacheFace[0]};
   for(unsigned slot=0;slot<4;++slot){objects.push_back(retained.directionalMaps.current(slot).texture);objects.push_back(retained.directionalMaps.cache(slot).texture);}retained.probeAtlas.visitTextures([&](auto* texture){objects.push_back(texture);});return objects;};
  const auto original=shared();unsigned cases=0;
  for(const auto& state:std::array<std::pair<unsigned,unsigned>,4>{{{0,1},{1,1},{1,0},{1,1}}}){
   retained.history.valid_=retained.fogScreen.historyValid_=true;point.ready=point.schedule.usable=true;point.faceCycle.start(1,point.faceWeights,GetTickCount(),retained.meshGeneration);
   for(auto* w:{&reference,&retained}){
    NorthlightSettings::Config config;config.quality=w->quality;config.celestial=w->celestialProfiles;
    config.quality.actorShadows=state.first;config.quality.actorShadowDetail=state.second;w->applyLiveSettings(config);
   }
   assert(shared()==original&&retained.geometryTargetsReady&&retained.actorMaps.pending());
   assert(!retained.history.valid()&&!retained.fogScreen.historyValid_&&!point.ready&&!point.schedule.usable&&!point.faceCycle.active()&&point.cacheValid);
   for(unsigned source=0;source<2;++source)assert(!retained.nearShadow[source].valid&&!retained.farShadow[source].valid&&!retained.actorValid[source]&&!retained.nearActorSkip[source]);
   retained.actorMaps.forEachTexture([](auto* texture){assert(!texture);});assert(!retained.actorMaps.filter_);
   assert(retained.resources(64,64,D3DFMT_A8R8G8B8)&&retained.geometryResources(64,64)&&!retained.actorMaps.pending());
   assert(shared()==original&&image(d,point.cacheSurface[0])==staticPixels);
   if(state.first&&state.second)assert(retained.actorMaps.ready(0)&&retained.actorMaps.ready(1));
   else assert(!retained.actorMaps.filter_&&!retained.actorMaps.depth(0).texture&&!retained.actorMaps.visibility().texture);
   // The control retains the old full rebuild. Warm the same captured pose so
   // the oracle compares shadow coverage, independent of cold bounds scheduling.
   reference.releaseGPU(true);assert(reference.resources(64,64,D3DFMT_A8R8G8B8)&&reference.geometryResources(64,64));
   for(unsigned warm=0;warm<8;++warm){reference.replayBoundsBegin();reference.replayBoundsKick();reference.replayBoundsJoin();}
   draw(reference);draw(retained);
   for(unsigned source=0;source<2;++source){
    assert(image(d,reference.directionalMaps.current(source*2).surface)==image(d,retained.directionalMaps.current(source*2).surface));
    assert(image(d,reference.directionalMaps.current(source*2+1).surface)==image(d,retained.directionalMaps.current(source*2+1).surface));
    if(state.first&&state.second){assert(retained.actorValid[source]&&retained.actorCasterCount[source]>0);assert(image(d,reference.actorMaps.depth(source).surface)==image(d,retained.actorMaps.depth(source).surface));}
   }
   assert(image(d,point.cacheSurface[0])==staticPixels);++cases;
  }
  for(unsigned sampler=0;sampler<16;++sampler)must(d->SetTexture(sampler,nullptr));must(d->SetDepthStencilSurface(nullptr));must(d->SetRenderTarget(0,target));
  retained.releaseGPU(true);assert(!retained.geometryTargetsReady&&!retained.actorMaps.pending()&&!retained.screenLighting.raw().texture&&!retained.screenLighting.directionalShader()&&!retained.probeAtlas.channel(0)&&!point.cube&&!retained.staticScene);
  assert(retained.resources(64,64,D3DFMT_A8R8G8B8)&&retained.geometryResources(64,64));
  retained.reset();assert(!retained.geometryTargetsReady&&!retained.actorMaps.pending()&&!retained.screenLighting.raw().texture&&!retained.screenLighting.directionalShader()&&!retained.probeAtlas.channel(0));
  D3DCAPS9 caps={};must(d->GetDeviceCaps(&caps));
  auto& actor=retained.actorMaps;
  assert(actor.createShaders(d,caps,true,false));
  auto* filter=actor.filter_;
  const auto checkTarget=[](HRESULT hr,const char*){return SUCCEEDED(hr);};
  const auto makeTarget=[&](UINT w,UINT h,D3DFORMAT format,IDirect3DTexture9** texture,IDirect3DSurface9** surface){
   return NorthlightWorldRenderTarget::ensure(d,w,h,format,*texture,*surface,checkTarget,"scene texture","scene surface");
  };
  unsigned allocations=0;
  auto allocate=[&](UINT w,UINT h,D3DFORMAT format,IDirect3DTexture9** texture,IDirect3DSurface9** surface){
   if(*texture)return true;
   if(++allocations==2)return false;
   return makeTarget(w,h,format,texture,surface);
  };
  assert(!actor.createTargets(64,64,allocate)&&allocations==2);
  auto* first=actor.depth(0).texture;
  assert(first&&!actor.ready(0)&&!actor.ready(1));
  assert(actor.createTargets(64,64,allocate)&&allocations==7&&actor.depth(0).texture==first&&actor.ready(0)&&actor.ready(1));
  actor.releaseTextures();assert(actor.filter_==filter);
  actor.forEachTexture([](auto* texture){assert(!texture);});
  actor.reset();
  NorthlightWorldDirectionalTargets staged;
  unsigned allocationsLeft=0;
  std::vector<std::pair<UINT,D3DFORMAT>> allocationOrder;
  const auto take=[&](UINT w,UINT h,D3DFORMAT format){
   assert(w==h);
   if(!allocationsLeft)return false;
   --allocationsLeft;allocationOrder.emplace_back(w,format);return true;
  };
  const auto allocateMap=[&](UINT w,UINT h,D3DFORMAT format,IDirect3DTexture9** texture,IDirect3DSurface9** surface){
   return (*texture&&*surface)||(take(w,h,format)&&makeTarget(w,h,format,texture,surface));
  };
  const auto allocateDepth=[&](UINT w,UINT h,IDirect3DSurface9** surface,const char*){
   return *surface||(take(w,h,D3DFMT_D24S8)&&
       SUCCEEDED(d->CreateDepthStencilSurface(w,h,D3DFMT_D24S8,D3DMULTISAMPLE_NONE,0,TRUE,surface,nullptr)));
  };
  IDirect3DTexture9* firstMap=nullptr;
  for(unsigned frame=0;frame<11;++frame){
   allocationsLeft=1;
   assert(staged.create(allocateMap,allocateDepth)==(frame==10));
   if(frame==0)firstMap=staged.current(0).texture;
   assert(firstMap&&staged.current(0).texture==firstMap&&allocationOrder.size()==frame+1);
  }
  const std::vector<std::pair<UINT,D3DFORMAT>> expected={
      {1024,D3DFMT_R32F},{1024,D3DFMT_R32F},{1024,D3DFMT_R32F},{1024,D3DFMT_R32F},{1024,D3DFMT_D24S8},
      {1280,D3DFMT_R32F},{1280,D3DFMT_R32F},{1280,D3DFMT_R32F},{1280,D3DFMT_R32F},{1280,D3DFMT_D24S8},
      {1024,D3DFMT_R32F}};
  assert(allocationOrder==expected);
  unsigned invalidations=0;
  assert(staged.prepareNear(d,0,[]{return true;},[&]{++invalidations;})&&invalidations==1);
  auto* retainedNear=staged.nearEnvironment(0).texture;
  assert(staged.prepareNear(d,0,[]{return false;},[&]{++invalidations;})&&invalidations==1);
  assert(retainedNear&&staged.nearEnvironment(0).texture==retainedNear);
  staged.releaseNear();
  assert(!staged.nearEnvironment(0).texture&&staged.current(0).texture==firstMap);
  staged.releaseMaps();
  staged.visit([](auto* texture){assert(!texture);},[](auto* surface){assert(!surface);});
  std::puts("DIRECTIONAL_TARGETS_PASS stagedAllocations=11 retainedNear=1 pressureRelease=1");
  std::printf("ACTOR_SETTINGS_PASS cases=%u sharedObjects=%zu pointStaticPixels=exact nearFarActorMaps=exact fullRelease=1 reset=1 stagedRetry=1 trimRetainsShaders=1\n",cases,original.size());std::fflush(stdout);
 }
 static void interiorDaylight(IDirect3DDevice9* d,unsigned msaa,bool hdr){
  IDirect3DTexture9 *depth=nullptr,*scene=nullptr;IDirect3DSurface9 *mask=nullptr,*target=nullptr,*read=nullptr,*resolved=nullptr;
  must(d->CreateTexture(64,64,1,0,D3DFMT_R32F,D3DPOOL_MANAGED,&depth,nullptr));
  must(d->CreateTexture(64,64,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&scene,nullptr));
  D3DLOCKED_RECT lock{};must(depth->LockRect(0,&lock,nullptr,0));
  for(unsigned y=0;y<64;++y)for(unsigned x=0;x<64;++x)reinterpret_cast<float*>(static_cast<char*>(lock.pBits)+y*lock.Pitch)[x]=1000.f/999.f-1000.f/(999.f*2);
  must(depth->UnlockRect(0));must(scene->LockRect(0,&lock,nullptr,0));
  for(unsigned y=0;y<64;++y)for(unsigned x=0;x<64;++x)reinterpret_cast<DWORD*>(static_cast<char*>(lock.pBits)+y*lock.Pitch)[x]=0xff404040;
  must(scene->UnlockRect(0));
  must(d->CreateDepthStencilSurface(64,64,D3DFMT_D24S8,D3DMULTISAMPLE_TYPE(msaa),0,FALSE,&mask,nullptr));
  must(d->CreateRenderTarget(64,64,D3DFMT_A16B16G16R16F,D3DMULTISAMPLE_TYPE(msaa),0,FALSE,&target,nullptr));
  must(d->CreateOffscreenPlainSurface(64,64,D3DFMT_A16B16G16R16F,D3DPOOL_SYSTEMMEM,&read,nullptr));
  if(msaa)must(d->CreateRenderTarget(64,64,D3DFMT_A16B16G16R16F,D3DMULTISAMPLE_NONE,0,FALSE,&resolved,nullptr));
  auto half=[](uint16_t h){const unsigned e=h>>10&31,m=h&1023;return e==0?std::ldexp(float(m),-24):std::ldexp(float(1024+m),int(e)-25);};
  const float base=hdr?.0512695f:64.f/255;
  float pixels[5][2]={};
  for(unsigned mode=0;mode<5;++mode){WorldRenderer w(d);setup(w,1,mode==3?1:0);
   w.quality.localLights=w.quality.contactAO=w.quality.autoBump=w.quality.nightBrightness=w.quality.weather=0;
   w.quality.shadowStrength=100;w.quality.shadowSoftness=0;w.quality.softShadows=0;
   w.context.camera[2]=w.context.inverseView[14]=2;w.context.view[14]=2;
   w.context.view[10]=w.context.inverseView[10]=-1;
   w.context.lightDirection[0]=w.context.lightDirection[1]=0;w.context.lightDirection[2]=1;
   w.context.direct[0]=.6f;w.context.direct[1]=.5f;w.context.direct[2]=.4f;
   w.context.ambient[0]=w.context.ambient[1]=w.context.ambient[2]=.25f;
   w.rawSourceDirections[0]=w.sourceDirections[0]={0,0,1};w.sourceColors[0]=w.sourceGlowColors[0]={.6f,.5f,.4f};w.sourceWeights[0]=1;
   w.sourceColors[1]=w.sourceGlowColors[1]={};w.sourceWeights[1]=0;
   const float x=mode>=2?0.f:-20.f,z=mode?4.f:-2.f;
   const NorthlightGI::WorldVertex roof[]={{{x,-20,z},{0,0,1},0,0},{{20,-20,z},{0,0,1},1,0},{{x,20,z},{0,0,1},0,1},{{20,20,z},{0,0,1},1,1}};
   void* bytes=nullptr;must(w.vertices->Lock(0,sizeof roof,&bytes,0));std::memcpy(bytes,roof,sizeof roof);must(w.vertices->Unlock());
   w.batches[0].boundsLow={x,-20,z};w.batches[0].boundsHigh={20,20,z};
   if(mode==3){pose(w,-1);auto& p=*w.replays[0];p.writableConstants()[4*31]=p.writableConstants()[4*32+1]=.25f;p.writableConstants()[4*33+3]=-1;}
   if(mode==4)w.screenLighting.prelitRetryAt_=GetTickCount()+60000;
   must(d->SetRenderTarget(0,target));must(d->SetDepthStencilSurface(mask));D3DVIEWPORT9 vp{0,0,64,64,0,1};must(d->SetViewport(&vp));
   must(d->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_STENCIL,0xff404040,1,NorthlightUnlitReceiver::PrelitBit));must(d->SetDepthStencilSurface(nullptr));
   w.setPrelitMask(mask);must(d->BeginScene());assert(w.render(target,depth,64,64,D3DFMT_A16B16G16R16F,1,1000,0,1,0,nullptr,nullptr,scene,nullptr,0,hdr?scene:nullptr,hdr));must(d->EndScene());
   assert((w.screenLighting.prelit().surface!=nullptr)==(mode<4));
   if(msaa)must(d->StretchRect(target,nullptr,resolved,nullptr,D3DTEXF_NONE));
   must(d->GetRenderTargetData(msaa?resolved:target,read));must(read->LockRect(&lock,nullptr,D3DLOCK_READONLY));
   const auto* row=reinterpret_cast<uint16_t*>(static_cast<char*>(lock.pBits)+32*lock.Pitch);
   pixels[mode][0]=half(row[16*4]);pixels[mode][1]=half(row[48*4]);
   must(read->UnlockRect());
   // A following frame without caster coverage must not reuse the last daylight.
   w.effects.shadows=false;w.setPrelitMask(mask);w.history.invalidate();
   must(d->BeginScene());assert(w.render(target,depth,64,64,D3DFMT_A16B16G16R16F,1,1000,0,1,0,nullptr,nullptr,scene,nullptr,0,hdr?scene:nullptr,hdr));must(d->EndScene());
   if(msaa)must(d->StretchRect(target,nullptr,resolved,nullptr,D3DTEXF_NONE));
   must(d->GetRenderTargetData(msaa?resolved:target,read));must(read->LockRect(&lock,nullptr,D3DLOCK_READONLY));
   assert(std::fabs(half(reinterpret_cast<uint16_t*>(static_cast<char*>(lock.pBits)+32*lock.Pitch)[16*4])-base)<.002f);must(read->UnlockRect());
  }
  std::printf("INTERIOR_PIXELS hdr=%u msaa=%u open=%g/%g roof=%g/%g window=%g/%g actor=%g/%g unavailable=%g/%g\n",unsigned(hdr),msaa,pixels[0][0],pixels[0][1],pixels[1][0],pixels[1][1],pixels[2][0],pixels[2][1],pixels[3][0],pixels[3][1],pixels[4][0],pixels[4][1]);std::fflush(stdout);
  const auto baked=[&](float value){return std::fabs(value-base)<.002f;};
  assert(pixels[0][0]>base+.01f&&pixels[0][1]>base+.01f);
  assert(baked(pixels[1][0])&&baked(pixels[1][1]));
  assert(pixels[2][0]>base+.01f&&baked(pixels[2][1]));
  assert(pixels[3][0]+.01f<pixels[2][0]&&baked(pixels[3][1]));
  assert(baked(pixels[4][0])&&baked(pixels[4][1]));
  for(unsigned s=0;s<16;++s)d->SetTexture(s,nullptr);drop(read);drop(resolved);drop(target);drop(mask);drop(scene);drop(depth);
  std::printf("INTERIOR_SHADOW_PASS openSun=1 roofBehindCamera=1 aperture=1 actorShadow=1 bakedPreserved=1 unavailableFallback=1 staleDaylightRejected=1 hdr=%u msaa=%u\n",unsigned(hdr),msaa);
 }
 static void run(IDirect3DDevice9* d){
  IDirect3DTexture9* depth=nullptr;IDirect3DSurface9* target=nullptr;must(d->CreateTexture(64,64,1,0,D3DFMT_R32F,D3DPOOL_MANAGED,&depth,nullptr));D3DLOCKED_RECT lock{};must(depth->LockRect(0,&lock,nullptr,0));for(unsigned y=0;y<64;++y)for(unsigned x=0;x<64;++x)reinterpret_cast<float*>(static_cast<char*>(lock.pBits)+y*lock.Pitch)[x]=.5f;must(depth->UnlockRect(0));
  must(d->CreateRenderTarget(64,64,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&target,nullptr));unsigned cases=0,reuses=0,changes=0;
  boundsDemand(d,depth,target);
  flightCoverage(d,depth,target);
  for(unsigned msaa:{0u,2u})for(bool hdr:{false,true})interiorDaylight(d,msaa,hdr);
  for(unsigned detail:{0u,1u})for(unsigned interval:{2u,4u,16u}){
   auto reference=std::make_unique<WorldRenderer>(d),retained=std::make_unique<WorldRenderer>(d);setup(*reference,1,detail);setup(*retained,interval,detail);std::vector<float> previous;
   for(unsigned frame=0;frame<21;++frame){const float x=frame%3==0?0.f:frame%3==1?14.f:-4.f;
    if(frame==18){retained->releaseNearEnvironment();for(auto& retry:retained->directionalMaps.nearRetry_)retry=GetTickCount()+60000;}
    if(frame>=19){NorthlightSettings::Config config;config.quality=retained->quality;config.quality.nearShadowInterval=frame==19?1:interval;retained->history.valid_=true;retained->applyLiveSettings(config);assert(!retained->history.valid()&&!retained->directionalMaps.nearEnvironment(0).texture&&!retained->nearShadow[0].valid);}
    for(auto* w:{reference.get(),retained.get()}){pose(*w,x);must(d->BeginScene());const bool ok=w->render(target,depth,64,64,D3DFMT_A8R8G8B8,1,1000,0,1,1,nullptr,nullptr);must(d->EndScene());if(!ok)std::printf("render failed: %s\n",w->skipReason);assert(ok);}
    for(unsigned source=0;source<2;++source){const auto expected=image(d,reference->directionalMaps.current(source*2).surface);const auto actual=image(d,retained->directionalMaps.current(source*2).surface);
     if(expected!=actual){std::printf("NEAR_MISMATCH detail=%u interval=%u frame=%u source=%u\n",detail,interval,frame,source);std::fflush(stdout);}assert(expected==actual);
     assert(std::any_of(actual.begin(),actual.end(),[](float v){return v<1.f;}));
     if(detail){if(frame==0)assert(reference->actorCasterCount[source]>0&&retained->actorCasterCount[source]>0);assert(reference->replays[0]->pointBounds.valid&&retained->replays[0]->pointBounds.valid);assert(reference->actorValid[source]&&retained->actorValid[source]);assert(image(d,reference->actorMaps.depth(source).surface)==image(d,retained->actorMaps.depth(source).surface));}
     if(!detail&&source==0){if(!previous.empty()){assert(previous!=actual);++changes;}previous=actual;}++cases;
    }
   }
   assert(retained->directionalMaps.nearEnvironment(0).texture&&retained->directionalMaps.nearEnvironment(1).texture);
   assert(retained->nearReuses>0);reuses+=retained->nearReuses;
   std::printf("NEAR_INTERVAL_CASE detail=%u interval=%u nearReuses=%u farReuses=%u\n",detail,interval,retained->nearReuses,retained->farReuses);std::fflush(stdout);
  }
  actorSettings(d,depth,target);
  alphaResourceRetry(d,depth,target);
  for(unsigned s=0;s<16;++s)d->SetTexture(s,nullptr);depth->Release();target->Release();
  std::printf("NEAR_INTERVAL_PASS cases=%u movingChanges=%u environmentReuses=%u sources=2 detailOnOff=1 fallback=1 liveIntervalChange=1\n",cases,changes,reuses);
 }
};
static void farDirectionDrift(){
    using namespace NorthlightWorldMath;
    using NorthlightGI::Vec3;
    unsigned redraws=0,steps=0;
    for(float side:{-1.f,1.f}){
        Vec3 cached{0,0,1},prior=cached;
        const float texel=shadowFrame({},cached,288).texel;
        for(int i=1;i<=2000;++i){
            const auto raw=normalized(Vec3(side*i*.00001f,0,1));
            const auto q=quantizeDirection(raw);
            if(dot(q-prior,q-prior)>0)++steps;
            prior=q;
            if(dot(q-cached,q-cached)>0&&!retainFarDirection(cached,raw,q,texel)){
                ++redraws;cached=q;
            }
            assert(dot(raw-cached,raw-cached)<=std::pow(texel*2/ShadowDepthSpan,2));
        }
        assert(!retainFarDirection(cached,{0,1,0},cached,texel));
        assert(!retainFarDirection(cached,cached,{0,1,0},texel));
        assert(!retainFarDirection(cached,cached,cached,0));
    }
    assert(redraws>0&&redraws<steps);
    unsigned compactRedraws=0;
    for(float side:{-1.f,1.f}){
        Vec3 cached{0,0,1};
        const float texel=shadowFrame({},cached,288).texel;
        for(int i=1;i<=2000;++i){
            const auto raw=normalized(Vec3(side*i*.00001f,0,1));
            const auto q=quantizeDirection(raw);
            if(dot(q-cached,q-cached)>0&&!retainFarDirection(cached,raw,q,texel,true)){
                ++compactRedraws;cached=q;
            }
            assert(dot(raw-cached,raw-cached)<=std::pow(texel*3/ShadowDepthSpan,2));
        }
    }
    assert(compactRedraws<redraws);
    std::printf("FAR_COMPACT_PASS full=%u compact=%u maxHalfDepthTexels=1.5\n",redraws,compactRedraws);
    assert(!retainFarDirection({0,0,1},{.0005f,0,1},{.0005f,0,1},.125f));
    assert(!retainFarDirection({.31225f,0,.95f},{.31225f,0,.95001f},{.31225f,0,.95001f},.5625f));
    std::printf("FAR_DIRECTION_PASS changes=%u redraws=%u maxHalfDepthTexels=1\n",steps,redraws);
}
int main(int argc,char** argv){
    farDirectionDrift();
 assert(argc==2);WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.lpszClassName=L"NearInterval";wc.hInstance=GetModuleHandleW(nullptr);assert(RegisterClassW(&wc));HWND window=CreateWindowExW(0,wc.lpszClassName,L"",WS_OVERLAPPED,0,0,64,64,nullptr,nullptr,wc.hInstance,nullptr);assert(window);
 HMODULE module=LoadLibraryA(argv[1]);assert(module);auto create=reinterpret_cast<IDirect3D9*(WINAPI*)(UINT)>(reinterpret_cast<void*>(GetProcAddress(module,"Direct3DCreate9")));assert(create);auto* api=create(D3D_SDK_VERSION);
 D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.hDeviceWindow=window;pp.BackBufferWidth=pp.BackBufferHeight=64;pp.BackBufferFormat=D3DFMT_X8R8G8B8;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;IDirect3DDevice9* device=nullptr;must(api->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_FPU_PRESERVE,&pp,&device));
 WorldScreenEffectsTest::run(device);device->Release();api->Release();FreeLibrary(module);DestroyWindow(window);
}
