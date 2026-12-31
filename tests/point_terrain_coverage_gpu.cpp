// Production point-shadow camera coverage regression; no game/cache or timings.
#undef NDEBUG
#include "../src/proxy/renderer.cpp"
#include <cassert>
static void must(HRESULT hr){assert(SUCCEEDED(hr));}
struct PointCopyFaults:ForwardIDirect3DDevice9 {
  using ForwardIDirect3DDevice9::ForwardIDirect3DDevice9;bool fail=false,after=false,failPair=false,failStatic=false;unsigned failures=0,copies=0;
  bool refuseScratch=false,refuseCube=false;unsigned scratchFailures=0,cubeFailures=0;
  HRESULT STDMETHODCALLTYPE CreateCubeTexture(UINT size,UINT levels,DWORD usage,D3DFORMAT format,D3DPOOL pool,
     IDirect3DCubeTexture9** target,HANDLE* handle)override{
   if(refuseCube&&format==D3DFMT_R32F){refuseCube=false;++cubeFailures;*target=nullptr;return E_OUTOFMEMORY;}
   return real->CreateCubeTexture(size,levels,usage,format,pool,target,handle);
  }
  HRESULT STDMETHODCALLTYPE CreateTexture(UINT w,UINT h,UINT levels,DWORD usage,D3DFORMAT format,D3DPOOL pool,
     IDirect3DTexture9** target,HANDLE* handle)override{
   if(refuseScratch&&w==256&&h==256&&usage==D3DUSAGE_RENDERTARGET&&format==D3DFMT_R32F){
    ++scratchFailures;*target=nullptr;return E_OUTOFMEMORY;
   }
   if(failStatic&&w==256&&h==256&&usage==D3DUSAGE_RENDERTARGET&&format==D3DFMT_R32F){
    failStatic=false;*target=nullptr;return E_OUTOFMEMORY;
   }
   return real->CreateTexture(w,h,levels,usage,format,pool,target,handle);
  }
  HRESULT STDMETHODCALLTYPE SetRenderTarget(DWORD slot,IDirect3DSurface9* target)override{
   if(slot==1&&target&&failPair){failPair=false;return E_FAIL;}
   return real->SetRenderTarget(slot,target);
  }
 HRESULT STDMETHODCALLTYPE StretchRect(IDirect3DSurface9* a,const RECT* ar,IDirect3DSurface9* b,const RECT* br,D3DTEXTUREFILTERTYPE f)override{
   ++copies;if(!fail)return real->StretchRect(a,ar,b,br,f);fail=false;++failures;if(after)must(real->StretchRect(a,ar,b,br,f));return E_FAIL;
 }
};
struct PointTerrainCoverageTest {
 static void staticContentDemand(IDirect3DDevice9* d,bool attached){
  WorldRenderer w(d);auto records=std::make_shared<NorthlightLocalShadowSignature::Records>();
  NorthlightLocalShadowSignature::Record record;record.low={-1,-1,0};record.high={1,1,0};record.content.words={123,456};record.content.triangles=2;records->push_back(record);
  w.uploadedLocalShadowRecords=records;w.meshGeneration=1;
  auto& slot=w.pointSlot();slot.selected={ {0,0,4},{1,1,1},1,12,42,3,NorthlightLocalLights::CastShadow};slot.cacheSource=42;
  // The first stationary cube seeds six faces in one record walk. Attached
  // lights and subsequent moves must not walk the scene for each position.
  if(attached)slot.selected.flags|=NorthlightLocalLights::Attached;
  const unsigned seed=attached?0u:1u;
  for(unsigned n=0;n<10000;++n){slot.selected.position[0]=float(n%100)*.001f;
   assert(w.pointStaticRebuild(slot.selected,true)==63);
   for(unsigned face=0;face<6;++face){
    w.pointRememberStaticFace(face,true);
    assert(slot.faceKnown[face]==(!attached&&n==0));
   }
   slot.cacheValid=true;assert(w.pointStaticRebuild(slot.selected,false)==0);
  }
  assert(w.pointCold.contentPasses==seed&&w.pointCold.contentRecords==seed);
  ++w.meshGeneration;assert(w.pointStaticRebuild(slot.selected,false)==63);assert(w.pointCold.contentPasses==seed+1);
  for(unsigned face=0;face<6;++face)w.pointRememberStaticFace(face,false);
  ++w.meshGeneration;assert(w.pointStaticRebuild(slot.selected,false)==0);assert(w.pointCold.contentPasses==seed+2);
  auto changed=std::make_shared<NorthlightLocalShadowSignature::Records>(*records);(*changed)[0].content.words[0]++;
  w.uploadedLocalShadowRecords=changed;++w.meshGeneration;
  const auto expected=NorthlightPointShadow::staleFaces(slot.faceContent,slot.faceKnown,slot.faceSerial,w.pointFaceDigests(slot.selected),w.meshGeneration);
  assert(expected&&w.pointStaticRebuild(slot.selected,false)==expected);
  for(unsigned face=0;face<6;++face)if(expected&(1u<<face))w.pointRememberStaticFace(face,false);
  for(unsigned face=0;face<6;++face)slot.faceSerial[face]=w.meshGeneration;
  assert(!w.pointStaticRebuild(slot.selected,false));
  w.uploadedLocalShadowRecords.reset();++w.meshGeneration;assert(w.pointStaticRebuild(slot.selected,false)==63);
  std::printf("POINT_CONTENT_DEMAND_PASS movingPositions=10000 repeatedContentWalks=0 generations=exact changedContent=exact unknown=refresh attached=%u coldWalks=%u\n",unsigned(attached),seed);
 }
 static void directionalProofDemand(IDirect3DDevice9* d){
  WorldRenderer w(d);auto scene=std::make_shared<StaticShadow::Snapshot>();scene->map="proof-demand";scene->mapGeneration=1;
  auto model=std::make_shared<StaticShadow::Model>();model->key="opaque";model->contentRevision=1;
  model->vertices={{0,0,0,0,0},{1,0,0,1,0},{0,1,0,0,1}};model->indices={0,1,2};
  model->materials.push_back({});model->materials[0].width=model->materials[0].height=1;model->materials[0].rgba={255,255,255,255};model->materialKeys={1};
  model->batches.push_back({0,3,0,{0,0,0},{1,1,0}});scene->models[model->key]=model;
  StaticShadow::Placement place;place.modelKey=model->key;place.uid=1;place.category=2;scene->placements.push_back(place);
  w.staticScene=scene;w.lastRequest.map=scene->map;
  for(unsigned frame=1;frame<=64&&!w.staticCasters.stats().readyModels;++frame)assert(w.staticCasters.update(d,scene,frame));
  assert(w.staticCasters.stats().readyModels==1);
  for(unsigned i=0;i<640;++i)w.replays.push_back(std::make_unique<WorldRenderer::Replay>());
  w.prepareStaticProofs(true);const auto cursor=w.staticDedupCursor;
  const auto uploaded=w.staticCasters.stats().uploadedBytes;const auto bytes=w.staticCasters.stats().residentBytes;
  for(unsigned frame=0;frame<1000;++frame){
   for(auto& p:w.replays){p->staticProofMask=p->staticM2Mask=15;p->staticM2Model=&model->key;}
   w.prepareStaticProofs(false);assert(w.staticDedupCursor==cursor);
   for(const auto& p:w.replays)assert(!p->staticProofMask&&!p->staticM2Mask&&!p->staticM2Model);
  }
  assert(w.staticCasters.stats().readyModels==1&&w.staticCasters.stats().uploadedBytes==uploaded&&w.staticCasters.stats().residentBytes==bytes);
  w.prepareStaticProofs(true);assert(w.staticDedupCursor==cursor+1);
  std::puts("DIRECTIONAL_PROOF_DEMAND_PASS dormantFrames=1000 replays=640 masksCleared=1 cacheRetained=1 reentry=1");
 }
 static void movingLightCapture(IDirect3DDevice9* d){
  WorldRenderer w(d);w.valid=true;w.active=std::make_shared<WorldRenderer::Snapshot>();w.active->map="moving-lamp";
  std::vector<uint32_t> words={0xfffe0300};
  auto op=[&](unsigned code,std::initializer_list<uint32_t> args){words.push_back(code|(unsigned(args.size())<<24));words.insert(words.end(),args);};
  op(81,{0xa00f0000,0x40400000,0x3f800000,0,0});
  op(31,{0x80000000,0x900f0000});op(31,{0x80000002,0x900f0001});op(31,{0x80000005,0x900f0003});
  op(31,{0x80000000,0xe00f0000});op(31,{0x80000005,0xe0030001});
  op(1,{0x80080000,0xa0550000});op(5,{0x80010001,0x90000001,0xa0000000});op(46,{0xb0010000,0x80000001});
  for(unsigned row=0;row<3;++row)op(9,{0x80000000u|(1u<<(16+row)),0xa0e4201fu+row,0xb0000000,0x90e40000});
  for(unsigned row=0;row<4;++row)op(9,{0xe0000000u|(1u<<(16+row)),0xa0e40002u+row,0x80e40000});
  op(1,{0xe0030001,0x90e40003});words.push_back(0xffff);
  auto program=std::make_shared<NorthlightActorDeformation::Program>();assert(NorthlightActorDeformation::compile(words.data(),words.size(),*program));assert(program->kernel.singleSkin());
  std::vector<uint32_t> patched;assert(NorthlightShadowShader::patch(words.data(),words.size(),patched));
  IDirect3DVertexShader9* original=nullptr;WorldRenderer::CaptureShader metadata;
  must(d->CreateVertexShader(reinterpret_cast<const DWORD*>(words.data()),&original));
  must(d->CreateVertexShader(reinterpret_cast<const DWORD*>(patched.data()),&metadata.replacement));
  metadata.program=program;metadata.skinned=true;metadata.projectionKind=2;metadata.usage=NorthlightShaderConstants::analyze(words.data(),words.size(),2);
  w.captureShaders.emplace(original,metadata);w.actorPrograms.emplace(original,program);
  D3DVERTEXELEMENT9 elements[]={{0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},{0,12,D3DDECLTYPE_UBYTE4,0,D3DDECLUSAGE_BLENDINDICES,0},{0,16,D3DDECLTYPE_FLOAT2,0,D3DDECLUSAGE_TEXCOORD,0},D3DDECL_END()};
  IDirect3DVertexDeclaration9* declaration=nullptr;must(d->CreateVertexDeclaration(elements,&declaration));must(d->SetVertexDeclaration(declaration));
  struct Vertex {float x,y,z;uint32_t bone;float u,v;};std::vector<Vertex> vertices;
  for(unsigned i=0;i<99;++i)for(auto v:{Vertex{0,0,0,1,0,0},Vertex{1,0,0,1,1,0},Vertex{0,1,0,1,0,1}})vertices.push_back(v);
  NorthlightLightAttachments::Attachment attachment;attachment.sourceId=42;attachment.bone=1;attachment.reference=0;attachment.witness={0,0,0,1,0,0,0,1,0};attachment.point[2]=2;
  attachment.placement[0]=attachment.placement[4]=attachment.placement[8]=1;attachment.placement[9]=10;attachment.placement[10]=20;attachment.placement[11]=30;
  w.active->lightAttachments=std::make_shared<const NorthlightLightAttachments::Records>(NorthlightLightAttachments::Records{attachment});
  w.active->localLights.push_back({{10,20,32},{.2f,.5f,1},1,12,42,3,NorthlightLocalLights::CastShadow});
  for(unsigned i=0;i<16;++i)w.context.inverseView[i]=i%5==0?1.f:0.f;w.projection[0]=w.projection[1]=w.projection[2]=1;
  float constants[1024]{};constants[8]=constants[13]=constants[18]=constants[22]=1;
  for(unsigned bone=0;bone<2;++bone){float* r=constants+4*(31+3*bone);r[0]=r[5]=r[10]=1;r[3]=10;r[7]=20;r[11]=30;}
  must(d->SetRenderState(D3DRS_COLORWRITEENABLE,15));must(d->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE));must(d->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE));
  must(d->SetSamplerState(0,D3DSAMP_ADDRESSU,D3DTADDRESS_WRAP));must(d->SetSamplerState(0,D3DSAMP_ADDRESSV,D3DTADDRESS_WRAP));must(d->SetTexture(0,nullptr));
  w.quality.actorShadows=0;w.quality.gi=0;w.captureMode=WorldRenderer::CaptureFresh;w.minSkinnedShadowTriangles=100;
  assert(w.replaySnapshots.configureBudget(32*1048576,16*1048576));
  std::vector<NorthlightLocalLights::Light> moved;
  for(float x:{11.f,12.f}){constants[4*34+3]=x;must(d->SetVertexShaderConstantF(0,constants,256));
   w.captureModel(D3DPT_TRIANGLELIST,0,0,unsigned(vertices.size()),0,99,false,original,false,nullptr,D3DFMT_INDEX16,vertices.data(),sizeof(Vertex));
   assert(!w.replays.empty()&&w.replays.back()->count==99&&w.replays.back()->shadowSelected&&!w.replays.back()->shadowSmall);
   const auto& lights=w.lightAttachments.apply(w.active->localLights,moved);assert(lights[0].sourceId==42&&lights[0].position[0]==x&&lights[0].position[2]==32);
  }
  // The same shader can draw a multi-bone character section: keep its threshold.
  vertices.back().bone=0;const auto retained=w.replays.size();
  w.captureModel(D3DPT_TRIANGLELIST,0,0,unsigned(vertices.size()),0,99,false,original,false,nullptr,D3DFMT_INDEX16,vertices.data(),sizeof(Vertex));
  assert(w.replays.size()==retained);
  w.minSkinnedShadowTriangles=99;
  w.captureModel(D3DPT_TRIANGLELIST,0,0,unsigned(vertices.size()),0,99,false,original,false,nullptr,D3DFMT_INDEX16,vertices.data(),sizeof(Vertex));
  assert(w.replays.size()==retained+1);
  // The smallest section spanning two bones must reach the shared caster list
  // in both detailed presets, including when GI capture is disabled.
  vertices[2].bone=0;
  for(auto preset:{NorthlightQuality::Preset::Quality,NorthlightQuality::Preset::Balanced}){
   auto next=NorthlightSettings::Config{};
   next.quality=NorthlightQuality::preset(preset);next.quality.gi=0;
   w.applyLiveSettings(next);
   const auto before=w.replays.size();
   w.captureModel(D3DPT_TRIANGLELIST,0,0,3,0,1,false,original,false,nullptr,D3DFMT_INDEX16,vertices.data(),sizeof(Vertex));
   assert(w.replays.size()==before+1&&w.replays.back()->shadowSelected&&!w.replays.back()->shadowSmall);
  }
  original->Release();declaration->Release();std::puts("POINT_MOVING_LIGHT_CAPTURE_PASS triangles=99 minimum=100 poses=2 sameSource=1");
 }
 static void run(IDirect3DDevice9* d){
  staticContentDemand(d,false);staticContentDemand(d,true);
  directionalProofDemand(d);
  movingLightCapture(d);
  // One cached terrain blocker. The camera may see a different native portion
  // of the same chunk: that is not proof that this blocker was captured live.
  PointCopyFaults calls(d);WorldRenderer w(&calls);w.valid=true;w.active=std::make_shared<WorldRenderer::Snapshot>();w.active->bvh=std::make_shared<NorthlightGI::BVH>();w.active->map="authored-point-coverage";w.uploadedMap=w.active->map;w.uploaded=w.active->bvh;w.meshGeneration=1;
  const NorthlightGI::WorldVertex vertices[]={{{-1,-1,0},{0,0,1},0,0},{{1,-1,0},{0,0,1},1,0},{{-1,1,0},{0,0,1},0,1},{{1,1,0},{0,0,1},1,1}};const WORD indices[]={0,1,2,2,1,3};
  assert(w.meshStore.beginStaging({NorthlightMeshPageKey::keyOf(vertices,sizeof vertices,indices,sizeof indices)}));w.meshStore.commit();w.meshBuffers.resize(w.meshStore.entries().size());auto& page=w.meshBuffers[w.meshStore.bufferOf(0)];
  must(d->CreateVertexBuffer(sizeof vertices,0,0,D3DPOOL_MANAGED,&page.vb,nullptr));must(d->CreateIndexBuffer(sizeof indices,0,D3DFMT_INDEX16,D3DPOOL_MANAGED,&page.ib,nullptr));void* bytes=nullptr;
  must(page.vb->Lock(0,sizeof vertices,&bytes,0));std::memcpy(bytes,vertices,sizeof vertices);must(page.vb->Unlock());must(page.ib->Lock(0,sizeof indices,&bytes,0));std::memcpy(bytes,indices,sizeof indices);must(page.ib->Unlock());w.vertices=page.vb;w.indices=page.ib;
  D3DVERTEXELEMENT9 elements[]={{0,0,D3DDECLTYPE_FLOAT3,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_POSITION,0},{0,24,D3DDECLTYPE_FLOAT2,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_TEXCOORD,0},D3DDECL_END()};must(d->CreateVertexDeclaration(elements,&w.shadowPrograms.worldLayout_));must(d->CreatePixelShader(kShadowUnionShader,&w.shadowPrograms.union_));
  w.materials.push_back(nullptr);w.uploadedAlphaCutoffs.push_back(-1);WorldRenderer::Batch batch{};batch.page=0;batch.start=0;batch.count=2;batch.minVertex=0;batch.vertexCount=4;batch.material=0;batch.terrain=true;batch.chunkX=7;batch.chunkY=9;batch.boundsLow={-1,-1,0};batch.boundsHigh={1,1,0};w.batches.push_back(batch);
  IDirect3DTexture9* white=nullptr;must(d->CreateTexture(1,1,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&white,nullptr));D3DLOCKED_RECT whiteLock{};
  must(white->LockRect(0,&whiteLock,nullptr,0));*static_cast<DWORD*>(whiteLock.pBits)=0xffffffff;must(white->UnlockRect(0));
  w.materials.push_back(white);w.uploadedAlphaCutoffs.push_back(.5f);
  IDirect3DTexture9* transparent=nullptr;must(d->CreateTexture(2,2,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&transparent,nullptr));D3DLOCKED_RECT transparentLock{};
  must(transparent->LockRect(0,&transparentLock,nullptr,0));for(unsigned y=0;y<2;++y)std::memset(static_cast<char*>(transparentLock.pBits)+y*transparentLock.Pitch,0,8);must(transparent->UnlockRect(0));
  w.materials.push_back(transparent);w.uploadedAlphaCutoffs.push_back(0);
  auto first=batch;first.count=1;first.vertexCount=3;auto second=first;second.start=3;second.minVertex=1;
  const std::vector<size_t> pair={0,1};
  w.batches={first,second};size_t cursor=0;auto merged=w.pointBatchRun(pair,cursor);
  assert(cursor==2&&merged.start==0&&merged.count==2&&merged.minVertex==0&&merged.vertexCount==4);
  for(unsigned difference=0;difference<4;++difference){auto other=second;
   if(difference==0)++other.page;if(difference==1)++other.material;if(difference==2)other.pointOnly=true;if(difference==3)other.start=6;
   w.uploadedAlphaCutoffs[0]=difference==2?.5f:-1.f;
   w.batches={first,other};cursor=0;merged=w.pointBatchRun(pair,cursor);assert(cursor==1&&merged.count==1);
  }
  w.uploadedAlphaCutoffs[0]=-1.f;
  auto opaque=second;opaque.material=2;opaque.pointOnly=true;w.batches={first,opaque};cursor=0;merged=w.pointBatchRun(pair,cursor);assert(cursor==2&&merged.count==2);
  auto overflow=second;overflow.minVertex=UINT_MAX;overflow.vertexCount=2;
  w.batches={first,overflow};cursor=0;merged=w.pointBatchRun(pair,cursor);assert(cursor==1&&merged.count==1);
  w.batches={batch};
  w.pointLiveBatches.push_back({0,1,{30,30,0},{31,31,1}});w.quality.pointShadowFacesPerFrame=6;w.quality.pointShadowRefreshMs=0;
  const NorthlightLocalLights::Light light{{0,0,4},{1,.4f,.1f},1,12,12345,3,NorthlightLocalLights::CastShadow};
  IDirect3DSurface9* readback=nullptr;must(d->CreateOffscreenPlainSurface(256,256,D3DFMT_R32F,D3DPOOL_SYSTEMMEM,&readback,nullptr));std::vector<float> reference,referenceCube;
  for(unsigned frame=0;frame<8;++frame){w.liveTerrainChunks.clear();if(frame&1)w.liveTerrainChunks.emplace(7,9);
   // Single draw, coalesced splits, and forced separate draws of the exact
   // same index/vertex stream must produce identical six-face cubes.
   const bool split=frame%4!=0,merge=frame%4==1;
   w.batches=split?std::vector<WorldRenderer::Batch>{first,second}:std::vector<WorldRenderer::Batch>{batch};
   if(split){w.batches[1].material=merge?2:1;w.batches[1].pointOnly=merge;}
   if(frame>=4)for(auto& b:w.batches)b.terrain=false;
   w.terrainBatchListGeneration=UINT64_MAX;w.pointSlot().cacheValid=false;
   const unsigned mergedBefore=w.pointBatchesMerged;
   // Full scan, shared terrain list, stale generation, then rebuilt list.
   if(frame==2||frame==6)w.rebuildTerrainLists();
   if(frame==4)++w.meshGeneration;
   must(d->BeginScene());const bool rendered=w.renderPointShadow(light,true,false);must(d->EndScene());assert(rendered&&w.pointSlot().ready);IDirect3DSurface9* face=nullptr;must(w.pointSlot().cube->GetCubeMapSurface(D3DCUBEMAP_FACE_NEGATIVE_Z,0,&face));must(d->GetRenderTargetData(face,readback));face->Release();D3DLOCKED_RECT lock{};must(readback->LockRect(&lock,nullptr,D3DLOCK_READONLY));std::vector<float> image(256*256);for(unsigned y=0;y<256;++y)std::memcpy(image.data()+256*y,static_cast<char*>(lock.pBits)+y*lock.Pitch,256*4);must(readback->UnlockRect());
   std::printf("POINT_TERRAIN_FRAME nativeChunkVisible=%u centerDepth=%.9f draws=%u\n",frame&1,image[128*256+128],w.pointDraws);std::fflush(stdout);
   assert(image[128*256+128]<1.f);if(reference.empty())reference=image;else assert(image==reference);
   assert((w.pointBatchesMerged>mergedBefore)==merge);
   assert(w.pointSlot().faceWeights[D3DCUBEMAP_FACE_NEGATIVE_Z]==(frame<4?(split?2u:1u):0u));
   std::vector<float> cube(6*256*256);
   for(unsigned faceIndex=0;faceIndex<6;++faceIndex){must(d->GetRenderTargetData(w.pointSlot().faces[faceIndex],readback));must(readback->LockRect(&lock,nullptr,D3DLOCK_READONLY));
    for(unsigned y=0;y<256;++y)std::memcpy(cube.data()+faceIndex*256*256+256*y,static_cast<char*>(lock.pBits)+y*lock.Pitch,256*4);must(readback->UnlockRect());}
   if(referenceCube.empty())referenceCube=std::move(cube);else assert(cube==referenceCube);
  }
  std::uint64_t cubeDigest=14695981039346656037ull;
  for(float depth:referenceCube){std::uint32_t bits;std::memcpy(&bits,&depth,sizeof bits);cubeDigest=(cubeDigest^bits)*1099511628211ull;}
  std::printf("POINT_TERRAIN_CUBE_HASH faces=6 r32=%016llx\n",(unsigned long long)cubeDigest);
  std::puts("POINT_BATCH_COALESCING_GPU_PASS cases=8 faces=6 pixels=exact pageMaterialFilterGapOverflow=separate triangleOrder=preserved");
  // The production candidate path must address appended subranges while the
  // coarse directional/terrain indices keep their original meaning.
  for(unsigned mode=0;mode<4;++mode){auto parent=batch;parent.terrain=false;w.batches={parent};
   auto left=first,right=second;left.terrain=right.terrain=false;
   w.pointSubBatches={left,right};w.pointSubRanges={{0,2}};
   if(mode==1){w.pointSubBatches.clear();w.pointSubRanges.clear();}
   if(mode>=2){auto distantBatch=parent;distantBatch.boundsLow={500,500,500};distantBatch.boundsHigh={501,501,501};
    while(w.batches.size()<16){distantBatch.terrain=w.batches.size()%2;w.batches.push_back(distantBatch);w.pointSubRanges.push_back({});}
    w.pointTree=NorthlightWorldMeshPages::PointTree::build(w.batches,w.pointSubBatches);assert(w.pointTree);
    if(mode==3){w.batches.push_back(distantBatch);w.pointSubRanges.push_back({});}
   }
   w.pointSlot().cacheValid=false;w.terrainBatchListGeneration=UINT64_MAX;
   must(d->BeginScene());assert(w.renderPointShadow(light,true,false));must(d->EndScene());
   for(unsigned face=0;face<6;++face){must(d->GetRenderTargetData(w.pointSlot().faces[face],readback));D3DLOCKED_RECT lock{};must(readback->LockRect(&lock,nullptr,D3DLOCK_READONLY));
    for(unsigned y=0;y<256;++y)assert(!std::memcmp(referenceCube.data()+face*256*256+y*256,static_cast<char*>(lock.pBits)+y*lock.Pitch,256*4));must(readback->UnlockRect());}
  }
  w.pointSubBatches.clear();w.pointSubRanges.clear();w.pointTree.reset();
  std::puts("POINT_SUBRANGE_CANDIDATES_PASS faces=6 pixels=exact coarseFallback=1");
  const bool minSupported=w.pointMinBlend,pairSupported=w.pointPairedTargets;
  if(minSupported)for(unsigned path=0;path<(pairSupported?6u:4u);++path){
   auto cached=batch;cached.terrain=false;w.batches={batch,cached};w.terrainBatchListGeneration=UINT64_MAX;w.pointSlot().cacheValid=false;
   w.pointMinBlend=path!=0;w.pointPairedTargets=path>=4;calls.fail=path==2||path==3;calls.failPair=path==5;calls.after=path==3;
   const auto failures=calls.failures,unions=w.pointWork.unions,copies=calls.copies,paired=w.pointWork.pairedFaces;
   must(d->BeginScene());assert(w.renderPointShadow(light,true,false));must(d->EndScene());assert(w.pointSlot().ready);
   if(path==2||path==3)assert(calls.failures==failures+1&&!w.pointMinBlend);else assert(calls.failures==failures);
   assert((w.pointWork.unions>unions)==(path==0||path==2||path==3));
   if(path==4){assert(calls.copies==copies&&w.pointWork.pairedFaces>paired);}
   if(path==5){assert(!calls.failPair&&!w.pointPairedTargets&&calls.copies>copies);}
   if(path==1||path==4)std::printf("POINT_FACE_SUBMIT path=%u copies=%u paired=%u\n",path,calls.copies-copies,w.pointWork.pairedFaces-paired);
   for(unsigned face=0;face<6;++face){must(d->GetRenderTargetData(w.pointSlot().faces[face],readback));D3DLOCKED_RECT lock{};must(readback->LockRect(&lock,nullptr,D3DLOCK_READONLY));
    for(unsigned y=0;y<256;++y)assert(!std::memcmp(referenceCube.data()+face*256*256+y*256,static_cast<char*>(lock.pBits)+y*lock.Pitch,256*4));must(readback->UnlockRect());}
  }
  w.pointMinBlend=minSupported;w.pointPairedTargets=pairSupported;
  std::puts(minSupported?"POINT_MIN_BLEND_GPU_PASS cases=4 faces=6 pixels=exact legacy=1 min=1 copyFaultBeforeAfter=1 unionEliminated=1":"POINT_MIN_BLEND_GPU_SKIP unsupported-format legacy-retained");
  // Refuse a new static face after the shared attachments have been warmed.
  // The partially written cube must not be published, and the retry must
  // recover the reference depth using the same attachments.
  auto cached=batch;cached.terrain=false;w.batches={batch,cached};w.terrainBatchListGeneration=UINT64_MAX;
  auto& slot=w.pointSlot();
  for(unsigned face=0;face<6;++face){drop(slot.cacheSurface[face]);drop(slot.cacheFace[face]);}
  slot.cacheValid=false;calls.failStatic=true;
  const auto retries=w.pointFailures;
  must(d->BeginScene());assert(!w.renderPointShadow(light,true,false));must(d->EndScene());
  assert(!calls.failStatic&&!slot.ready&&!slot.cacheValid&&w.pointFailures==retries+1);
  slot.retryAt=0;
  must(d->BeginScene());assert(w.renderPointShadow(light,true,false));must(d->EndScene());
  assert(slot.ready&&slot.cacheValid);
  for(unsigned face=0;face<6;++face){
   must(d->GetRenderTargetData(slot.faces[face],readback));D3DLOCKED_RECT lock{};must(readback->LockRect(&lock,nullptr,D3DLOCK_READONLY));
   for(unsigned y=0;y<256;++y)assert(!std::memcmp(referenceCube.data()+face*256*256+y*256,static_cast<char*>(lock.pBits)+y*lock.Pitch,256*4));
   must(readback->UnlockRect());
  }
  std::puts("POINT_STATIC_ALLOCATION_RECOVERY_PASS unpublished=1 exactFaces=6");
  w.batches={batch};w.rebuildTerrainLists();
  // The actual pool must spend its full budget on visible sources, even when
  // closer/brighter offscreen bulbs would win the old camera-distance ranking.
  for(unsigned i=0;i<16;++i)w.context.inverseView[i]=i%5==0?1.f:0.f;
  w.projection[0]=w.projection[1]=w.projection[2]=1;
  w.localScissorView=NorthlightLocalLightScissor::view(w.context.inverseView,w.projection,.1f,.1f,64,64);
  for(unsigned limit:{16u,64u}){
   w.releasePointGPU();w.quality.pointShadowLimit=limit;
   NorthlightLocalLightSelection::Selection selection;selection.count=2*limit;
   for(unsigned i=0;i<limit;++i){selection.sources[i]={{0,0,-13},{16,8,4},1,12,100+i,3,NorthlightLocalLights::CastShadow};
    selection.sources[limit+i]={{0,0,4},{1,.4f,.1f},1,12,1000+i,3,NorthlightLocalLights::CastShadow};}
   if(limit==64){
    const auto drawPool=[&]{
     must(d->BeginScene());w.renderPointShadows(selection,true,false);must(d->EndScene());
     unsigned ready=0;
     for(const auto& item:w.pointTargets.slots())ready+=item.ready;
     return ready;
    };
    // Every lamp needs this one texture. Its failure belongs to the pool.
    calls.refuseScratch=true;
    assert(!drawPool()&&!w.pointReady&&!w.pointTargets.scratch());
    unsigned cooling=0;
    for(const auto& item:w.pointTargets.slots())cooling+=item.retryAt!=0;
    std::printf("POINT_SHARED_CHECK lamps=%u failures=%u cooling=%u\n",limit,calls.scratchFailures,cooling);std::fflush(stdout);
    assert(calls.scratchFailures==1);
    calls.refuseScratch=false;
    const unsigned recovered=drawPool();
    w.releasePointGPU();
    // Persistent allocation pressure must not cause one driver call per frame.
    calls.refuseScratch=true;calls.scratchFailures=0;
    for(unsigned frame=0;frame<8;++frame){
     assert(!drawPool());
     if(frame==1)assert(w.pointSharedRetry.waiting);
    }
    std::printf("POINT_PERSISTENT_CHECK frames=8 failures=%u recovered=%u\n",calls.scratchFailures,recovered);std::fflush(stdout);
    assert(calls.scratchFailures==2&&cooling==0&&recovered==limit);
    calls.refuseScratch=false;
    w.pointSharedRetry.failedAt=GetTickCount()-1000;
    assert(drawPool()==limit&&!w.pointSharedRetry.waiting);
    w.releasePointGPU();
    calls.refuseScratch=true;
    assert(!drawPool()&&!w.pointSharedRetry.waiting);
    assert(!drawPool()&&w.pointSharedRetry.waiting);
    calls.refuseScratch=false;
    w.releasePointGPU();
    assert(!w.pointSharedRetry.waiting);
    // A failed private cube only affects its own lamp.
    calls.refuseCube=true;
    assert(drawPool()==limit-1&&calls.cubeFailures==1&&w.pointReady);
    w.releasePointGPU();
    std::puts("POINT_SHARED_RECOVERY_PASS lamps=64 sharedAttempts=1 repeatedAttempts=2 privateFailure=isolated");
   }
   must(d->BeginScene());w.renderPointShadows(selection,true,false);must(d->EndScene());
   unsigned ready=0,resident=0;for(const auto& slot:w.pointTargets.slots()){resident+=slot.cube!=nullptr;if(slot.ready){++ready;assert(slot.selected.sourceId>=1000&&slot.selectionGain==1);}}
   assert(ready==limit&&resident==limit);std::printf("POINT_VISIBLE_POOL_PASS limit=%u ready=%u cubeSlots=%u\n",limit,ready,resident);
  }
  w.releasePointGPU();w.localScissorView={};
  // The live quality distance must govern both capture prediction and actual
  // cube submission. This lamp's influence starts 84 yards from the camera.
  w.context.camera[2]=100;w.active->localLights={light};w.effects.shadows=true;w.lastRenderDebug=0;
  NorthlightLocalLightSelection::Selection distant;distant.count=1;distant.sources[0]=light;
  for(unsigned distance:{48u,96u,8u,192u}){
   w.releasePointGPU();w.quality.pointShadowDistance=distance;const bool expected=distance>=84;
   assert(w.pointRefreshPredicted()==expected);
   must(d->BeginScene());w.renderPointShadows(distant,true,false);must(d->EndScene());
   assert(w.pointReady==expected);unsigned resident=0;for(const auto& slot:w.pointTargets.slots())resident+=slot.cube!=nullptr;
   assert(resident==unsigned(expected));std::printf("POINT_DISTANCE_PASS distance=%u ready=%u cubeSlots=%u\n",distance,unsigned(w.pointReady),resident);
  }
  w.releasePointGPU();w.quality.pointShadowDistance=48;w.context.camera[2]=0;w.active->localLights.clear();
  // An authored model VS using the client's row projection layout, patched by
  // the production patcher. Its plane must match the static reference above.
  const uint32_t original[]={0xfffe0300,
   0x0200001f,0x80000000,0x900f0000,0x0200001f,0x80000005,0x900f0001,
   0x0200001f,0x80000000,0xe00f0000,0x0200001f,0x80000005,0xe0030001,
   0x03000009,0xe0010000,0xa0e40002,0x90e40000,0x03000009,0xe0020000,0xa0e40003,0x90e40000,
   0x03000009,0xe0040000,0xa0e40004,0x90e40000,0x03000009,0xe0080000,0xa0e40005,0x90e40000,
   0x02000001,0xe0030001,0x90e40001,0xffff};
  std::vector<uint32_t> patched;assert(NorthlightShadowShader::patch(original,sizeof(original)/4,patched));
  auto replay=std::make_unique<WorldRenderer::Replay>();must(d->CreateVertexShader(reinterpret_cast<const DWORD*>(patched.data()),&replay->shader));
  replay->decl=w.shadowPrograms.worldLayout();replay->decl->AddRef();replay->stream[0]=page.vb;page.vb->AddRef();replay->stride[0]=sizeof(NorthlightGI::WorldVertex);
  replay->index=page.ib;page.ib->AddRef();replay->type=D3DPT_TRIANGLELIST;replay->indexed=true;
  replay->base=0;replay->min=0;replay->start=0;replay->vertices=4;replay->count=2;
  replay->projectionKind=2;replay->constantUsage.floats={2,4};replay->constantUsage.booleans={};replay->constantUsage.integers={};
  for(unsigned i=0;i<16;++i)w.context.inverseView[i]=(i%5)==0?1.f:0.f;
  auto image=[&](){
   IDirect3DSurface9* face=nullptr;must(w.pointSlot().cube->GetCubeMapSurface(D3DCUBEMAP_FACE_NEGATIVE_Z,0,&face));must(d->GetRenderTargetData(face,readback));face->Release();
   D3DLOCKED_RECT lock{};must(readback->LockRect(&lock,nullptr,D3DLOCK_READONLY));std::vector<float> pixels(256*256);
   for(unsigned y=0;y<256;++y)std::memcpy(pixels.data()+256*y,static_cast<char*>(lock.pBits)+y*lock.Pitch,256*4);must(readback->UnlockRect());return pixels;
  };
  auto render=[&](const NorthlightLocalLights::Light& lamp,bool fresh,bool actors){
   must(d->BeginScene());const bool rendered=w.renderPointShadow(lamp,fresh,actors);must(d->EndScene());return rendered;
  };
  unsigned transitions=0;
  for(float height:{.11f,.2f,.5f,1.f,2.f,4.f}){
   auto lamp=light;lamp.position[2]=height;w.batches={batch};assert(render(lamp,true,false));const auto expected=image();assert(expected[128*256+128]<1.f);
   w.batches.clear();w.replays.push_back(std::move(replay));assert(render(lamp,true,true));assert(image()==expected);
   replay=std::move(w.replays.back());w.replays.clear();
   w.quality.pointShadowRefreshMs=60000;w.captureDemand=false;
   assert(render(lamp,false,true)&&w.pointSlot().ready&&!w.captureDemand);assert(image()==expected);++transitions;
   w.quality.pointShadowRefreshMs=0;
   auto retained=[&](){w.captureDemand=false;assert(render(lamp,false,true)&&w.pointSlot().ready&&w.captureDemand);const auto actual=image();
    if(actual!=expected){std::printf("POINT_DYNAMIC_DROPOUT expectedDepth=%.9f actualDepth=%.9f\n",expected[128*256+128],actual[128*256+128]);std::fflush(stdout);}
    assert(actual==expected);++transitions;};
   retained();
   // A usable cube mid-cycle remains valid when capture is skipped, including
   // a change back to the default six faces per frame.
   w.pointSlot().schedule.stale();retained();
   for(unsigned change=0;change<5;++change){auto changed=lamp;
    if(change==0)++changed.sourceId;else if(change==1)changed.position[2]+=.1f;else if(change==2)changed.attenuationEnd+=1;
    else if(change==3)changed.attenuationStart+=.1f;else changed.flags^=NorthlightLocalLights::CastShadow;
    if(change==4){
     NorthlightPointShadow::SelectionTracker selection;const float camera[3]={};
     assert(selection.update(&lamp,1,camera,1,1)[0].index==0);
     assert(selection.update(&changed,1,camera,1,2)[0].index<0);
    }else{
     w.captureDemand=false;const bool compatible=change==3;
     assert(render(changed,false,true)==compatible&&w.pointSlot().ready==compatible&&w.captureDemand);
    }
    assert(image()==expected);++transitions;
   }
   // Invalidation cannot turn the previous character shadow into an empty
   // static-only cube, nor publish it as ready. The next capture recovers it.
   w.pointSlot().schedule.invalidate();w.pointSlot().cacheValid=false;w.captureDemand=false;
   assert(!render(lamp,false,true)&&!w.pointSlot().ready&&w.captureDemand);assert(image()==expected);++transitions;
   w.replays.push_back(std::move(replay));assert(render(lamp,true,true)&&w.pointSlot().ready&&w.pointSlot().schedule.complete);assert(image()==expected);
   replay=std::move(w.replays.back());w.replays.clear();
  }
  std::printf("POINT_DYNAMIC_CAPTURE_GPU_PASS distances=6 transitions=%u staticReplayExact=1 incompleteNotPublished=1 timings=0\n",transitions);
  // Publication precedes the bounded GPU upload. The old same-map pages,
  // materials and generation remain committed while active names a new BVH.
  // Keep rendering them with this frame's casters throughout that handoff.
  const auto previousScene=w.active;
  w.active=std::make_shared<WorldRenderer::Snapshot>(*previousScene);
  w.active->bvh=std::make_shared<NorthlightGI::BVH>();
  assert(w.uploaded.lock()==previousScene->bvh&&w.uploaded.lock()!=w.active->bvh);
  w.batches={batch};w.quality.pointShadowRefreshMs=0;
  const bool handoff=render(light,true,false);
  std::printf("POINT_UPLOAD_HANDOFF rendered=%u ready=%u\n",unsigned(handoff),unsigned(w.pointSlot().ready));std::fflush(stdout);
  assert(handoff&&w.pointSlot().ready&&image()==reference);
  w.batches.clear();w.replays.push_back(std::move(replay));
  assert(render(light,true,true)&&image()==reference);
  replay=std::move(w.replays.back());w.replays.clear();
  assert(render(light,true,true));const auto empty=image();
  assert(std::all_of(empty.begin(),empty.end(),[](float depth){return depth==1.f;}));
  w.replays.push_back(std::move(replay));
  assert(render(light,true,true)&&image()==reference);
  replay=std::move(w.replays.back());w.replays.clear();
  w.captureDemand=false;
  assert(render(light,false,true)&&w.pointSlot().ready&&w.captureDemand&&image()==reference);
  // Committing the replacement keeps the same result. A different map must
  // still reject the old pages without overwriting the complete cube.
  w.uploaded=w.active->bvh;++w.meshGeneration;w.batches={batch};
  assert(render(light,true,false)&&image()==reference);
  w.active->map="another-map";
  assert(!render(light,true,false)&&!w.pointSlot().ready&&image()==reference);
  w.active->map=w.uploadedMap;
  std::printf("POINT_UPLOAD_HANDOFF_GPU_PASS staticExact=1 currentCasters=1 skippedCaptureRetained=1 commitExact=1 mapMismatchRejected=1\n");
  // Compare all six faces across empty/dynamic/static transitions, then against
  // a forced rebuild. Alternate sources so shared scratch/depth cannot leak.
  auto cubeImage=[&](){std::vector<float> pixels(6*256*256);
   for(unsigned face=0;face<6;++face){must(d->GetRenderTargetData(w.pointSlot().faces[face],readback));D3DLOCKED_RECT lock{};must(readback->LockRect(&lock,nullptr,D3DLOCK_READONLY));
    for(unsigned y=0;y<256;++y)std::memcpy(pixels.data()+face*256*256+256*y,static_cast<char*>(lock.pBits)+y*lock.Pitch,256*4);must(readback->UnlockRect());}
   return pixels;
  };
  for(unsigned step=0;step<12;++step){
   auto source=light;if(step==6)source.position[0]=.5f;if(step==7)source.attenuationEnd=16;
   if(step==8)++source.sourceId;
   w.pointIndex=step==9?1:0;w.quality.pointShadowFacesPerFrame=step==10?2:6;
   w.batches.clear();const bool actor=step==2||step==4||step==5||step==9||step==10;
   const bool actorsEnabled=step!=5;
   if(!actor&&step!=3){w.batches={batch};w.batches[0].terrain=false;}
   ++w.meshGeneration;w.rebuildTerrainLists();
   if(actor){replay->pointBounds.valid=step!=4;const float low[]={-1,-1,0},high[]={1,1,0};
    std::memcpy(replay->pointBounds.low,low,sizeof low);std::memcpy(replay->pointBounds.high,high,sizeof high);w.replays.push_back(std::move(replay));}
   // Three calls also complete a two-face refresh cycle.
   for(unsigned refresh=0;refresh<3;++refresh)assert(render(source,true,actorsEnabled));
   const auto expected=cubeImage();
   for(unsigned refresh=0;refresh<3;++refresh)assert(render(source,true,actorsEnabled));
   assert(cubeImage()==expected);
   w.pointSlot().cacheValid=false;w.pointSlot().schedule.invalidate();
   assert(render(source,true,actorsEnabled)&&cubeImage()==expected);
   if(step==3||step==5)assert(std::all_of(expected.begin(),expected.end(),[](float depth){return depth==1.f;}));
   else assert(expected[5*256*256+128*256+128]<1.f);
   uint64_t hash=14695981039346656037ull;for(size_t i=0;i<expected.size()*sizeof(float);++i){hash^=reinterpret_cast<const unsigned char*>(expected.data())[i];hash*=1099511628211ull;}
   std::printf("POINT_FACE_REUSE_CASE step=%u hash=%016llx\n",step,(unsigned long long)hash);
   if(actor){replay=std::move(w.replays.back());w.replays.clear();}
  }
  w.pointIndex=0;w.quality.pointShadowFacesPerFrame=6;w.batches={batch};++w.meshGeneration;w.rebuildTerrainLists();
  std::puts("POINT_FACE_REUSE_GPU_PASS cases=12 faces=6 forcedRebuildExact=1 sourceIsolation=1 invalidBoundsFailOpen=1");
  // Reusing every face must leave the caller's bindings alone, even when the
  // completed cube is still sampled. A real rebuild must establish draw state.
  w.pointIndex=0;w.quality.pointShadowFacesPerFrame=6;w.batches={batch};w.batches[0].terrain=false;++w.meshGeneration;w.rebuildTerrainLists();
  assert(render(light,true,false));const auto unchanged=cubeImage();
  must(d->SetTexture(0,w.pointSlot().cube));must(d->SetRenderState(D3DRS_COLORWRITEENABLE,7));
  assert(render(light,true,false)&&w.pointFacesReused==6&&w.pointDraws==0);
  IDirect3DBaseTexture9* sampled=nullptr;must(d->GetTexture(0,&sampled));assert(sampled==w.pointSlot().cube);sampled->Release();
  DWORD mask=0;must(d->GetRenderState(D3DRS_COLORWRITEENABLE,&mask));assert(mask==7&&cubeImage()==unchanged);
  w.pointSlot().cacheValid=false;assert(render(light,true,false)&&cubeImage()==unchanged);
  must(d->GetTexture(0,&sampled));assert(!sampled);must(d->GetRenderState(D3DRS_COLORWRITEENABLE,&mask));assert(mask==15);
  std::puts("POINT_REUSE_STATE_PASS cachedBindingsUntouched=1 rebuildUnbindsCube=1 exactFaces=6");
  if(minSupported&&pairSupported){
   // Compare the same moving lamp against ordinary paired static targets.
   // With a zero exclusion radius the flags do not change caster coverage.
   const auto savedInner=w.quality.attachedShadowInner;
   w.quality.attachedShadowInner=0;w.quality.pointShadowRefreshMs=0;
   w.pointMinBlend=w.pointPairedTargets=true;
   // The two triangles use different halves of the square. Losing either
   // the static depth or the replay is visible after the merge.
   w.batches={first};w.batches[0].terrain=false;++w.meshGeneration;w.rebuildTerrainLists();
   replay->count=1;replay->start=3;
   auto moving=light;moving.sourceId=0xfec0000000000011ull;
   const auto resident=[&](){
    const auto& slot=w.pointSlot();unsigned faces=0;
    for(unsigned f=0;f<6;++f){
     assert(bool(slot.cacheFace[f])==bool(slot.cacheSurface[f]));
     faces+=slot.cacheFace[f]!=nullptr;
    }
    return faces;
   };
   for(bool actors:{false,true}){
    if(actors){replay->pointBounds={};w.replays.push_back(std::move(replay));}
    for(unsigned slot:{2u,3u}){w.pointIndex=slot;w.pointSlot().reset();}
    for(unsigned pose=0;pose<4;++pose){
     moving.position[0]=.23f*float(pose);moving.position[2]=.75f+pose*.2f;
     auto held=moving;held.flags|=NorthlightLocalLights::Attached;
     w.pointIndex=2;assert(render(moving,true,actors)&&resident());
     const auto expected=cubeImage();assert(!w.pointCubeIsWhite(w.pointSlot()));
     w.pointIndex=3;const auto before=w.pointCold.statics,paired=w.pointWork.pairedFaces;
     assert(render(held,true,actors)&&cubeImage()==expected&&!w.pointCubeIsWhite(w.pointSlot()));
     std::printf("POINT_MOVING_BASE actors=%u pose=%u resident=%u allocations=%u paired=%u exact=1\n",
          unsigned(actors),pose,resident(),w.pointCold.statics-before,w.pointWork.pairedFaces-paired);
     std::fflush(stdout);
     assert(!resident()&&w.pointCold.statics==before&&w.pointWork.pairedFaces==paired);
     // Never refresh, reconstruct, or clear a currently usable image on a skipped capture.
     w.quality.pointShadowRefreshMs=60000;const auto updated=w.pointUpdates;
     assert(render(held,false,actors)&&cubeImage()==expected&&w.pointUpdates==updated&&!resident());
     w.quality.pointShadowRefreshMs=0;
    }
    auto held=moving;held.flags|=NorthlightLocalLights::Attached;
    w.pointIndex=2;const auto stopped=cubeImage();w.pointIndex=3;
    if(actors){
     // Partial refreshes need the static base of precisely the selected faces.
     w.quality.pointShadowFacesPerFrame=1;
     for(unsigned i=0;i<6;++i)assert(render(held,true,true)&&cubeImage()==stopped);
     assert(w.pointSlot().schedule.complete&&resident());
     w.quality.pointShadowFacesPerFrame=6;
     const auto statics=w.pointWork.statics;
     assert(render(held,true,true)&&cubeImage()==stopped&&w.pointWork.statics==statics);
     // New source, first stationary refresh. Losing just the separate
     // texture must invalidate the entire attempted update.
     w.pointSlot().reset();
     assert(render(held,true,true)&&cubeImage()==stopped&&!resident());
     calls.failStatic=true;
     const auto oldFaults=w.pointFailures;
     assert(!render(held,true,true)&&!calls.failStatic&&w.pointFailures==oldFaults+1);
     assert(!w.pointSlot().ready&&!w.pointSlot().schedule.usable&&!w.pointSlot().cacheValid);
     w.pointSlot().retryAt=0;
     assert(render(held,true,true)&&cubeImage()==stopped&&!resident());
     // Disabling either capability between movement and rest leaves the
     // ordinary paired, copy and union fallback paths available.
     for(unsigned mode=0;mode<3;++mode){
      w.pointPairedTargets=(mode&1)!=0;w.pointMinBlend=(mode&2)!=0;
      assert(render(held,true,true)&&cubeImage()==stopped&&resident());
      w.pointSlot().reset();
      assert(render(held,true,true)&&cubeImage()==stopped&&resident());
      w.pointSlot().reset();w.pointMinBlend=w.pointPairedTargets=true;
      assert(render(held,true,true)&&cubeImage()==stopped&&!resident());
     }
     replay=std::move(w.replays.back());w.replays.clear();
     w.pointIndex=2;assert(render(moving,true,false));const auto background=cubeImage();
     unsigned added=0,kept=0;
     for(size_t i=0;i<stopped.size();++i){
      added+=background[i]==1.f&&stopped[i]<1.f;
      kept+=background[i]<1.f&&stopped[i]==background[i];
     }
     assert(added>100&&kept>100);
     w.pointIndex=3;assert(render(held,true,false)&&cubeImage()==background);
     std::puts("POINT_MOVING_REFILL_PASS independent=1 failure=1 recovered=1 capabilities=3 departed=1");
    }else{
     assert(render(held,true,false)&&cubeImage()==stopped&&!w.pointDraws&&!resident());
     w.keepPointSlot(w.pointSlot(),1);
     w.restorePointSlot(held);
     assert(!w.pointSlot().cacheValid);
    }
   }
   for(unsigned slot:{2u,3u}){w.pointIndex=slot;w.pointSlot().reset();}
   replay->count=2;replay->start=0;
   w.batches={batch};w.batches[0].terrain=false;++w.meshGeneration;w.rebuildTerrainLists();
   w.pointIndex=0;w.quality.attachedShadowInner=savedInner;
   std::puts("POINT_MOVING_BASE_PASS poses=4 faces=6 static=exact replay=exact allocations=0 stopped=exact");
  }else std::puts("POINT_MOVING_BASE_SKIP requires-min-and-pair");
  // The held-light exclusion changes both the cached static depth and the
  // replay depth. A long deadline, a skipped capture or a partial refresh
  // must never publish old depth for the new radius.
  {
   auto held=light;held.position[2]=.5f;held.flags|=NorthlightLocalLights::Attached;
   held.sourceId=0xfec0000000000012ull;
   const auto savedInner=w.quality.attachedShadowInner;
   w.quality.pointShadowRefreshMs=60000;w.quality.attachedShadowInner=0;
   assert(render(held,true,false));const auto solid=cubeImage();
   constexpr size_t center=5*256*256+128*256+128;
   assert(solid[center]<1.f);
   w.quality.attachedShadowInner=100;w.captureDemand=false;
   const bool published=render(held,false,false);
   assert(cubeImage()==solid);
   assert(render(held,true,false));const auto changed=cubeImage();
   w.pointSlot().cacheValid=false;w.pointSlot().schedule.invalidate();
   assert(render(held,true,false));const auto clipped=cubeImage();
   size_t differences=0;
   for(size_t i=0;i<changed.size();++i)differences+=changed[i]!=clipped[i];
   std::printf("POINT_INNER_CHECK skippedReady=%u demand=%u differentPixels=%zu\n",unsigned(published),unsigned(w.captureDemand),differences);
   std::fflush(stdout);
   assert(clipped[center]==1.f&&solid!=clipped&&!published&&w.captureDemand&&!differences);
   const auto updates=w.pointUpdates;
   assert(render(held,true,false)&&w.pointUpdates==updates&&cubeImage()==clipped);
   // A fixture at the same position is not subject to the exclusion.
   auto fixture=held;fixture.flags&=~NorthlightLocalLights::Attached;
   assert(render(fixture,true,false)&&cubeImage()==solid);
   w.quality.attachedShadowInner=150;
   assert(render(fixture,true,false)&&w.pointUpdates==updates+1&&cubeImage()==solid);
   w.batches.clear();++w.meshGeneration;w.rebuildTerrainLists();
   w.quality.pointShadowRefreshMs=0;w.quality.pointShadowFacesPerFrame=1;
   w.quality.attachedShadowInner=0;w.replays.push_back(std::move(replay));
   w.pointSlot().cacheValid=false;w.pointSlot().schedule.invalidate();
   assert(render(held,true,true));const auto actorSolid=cubeImage();
   unsigned coverageMismatch=0;float maxDepthError=0;
   for(size_t i=0;i<actorSolid.size();++i){
    coverageMismatch+=(actorSolid[i]<1.f)!=(solid[i]<1.f);
    maxDepthError=std::max(maxDepthError,std::fabs(actorSolid[i]-solid[i]));
   }
   std::printf("POINT_INNER_ACTOR_CHECK center=%.9f static=%.9f coverageMismatch=%u maxDepthError=%.9f\n",
       actorSolid[center],solid[center],coverageMismatch,maxDepthError);std::fflush(stdout);
   assert(actorSolid[center]==solid[center]&&!coverageMismatch);
   assert(render(held,true,true)&&w.pointSlot().faceCycle.active());
   w.quality.attachedShadowInner=100;
   assert(render(held,true,true)&&w.pointSlot().schedule.complete&&!w.pointSlot().faceCycle.active());
   const auto actorClipped=cubeImage();
   assert(actorClipped[center]==1.f&&actorClipped!=actorSolid);
   // Compare the entire cube with the same patched replay shader. Its side
   // faces use the native clip Z, while static meshes reconstruct that Z.
   w.pointSlot().cacheValid=false;w.pointSlot().schedule.invalidate();
   assert(render(held,true,true)&&cubeImage()==actorClipped);
   w.quality.pointShadowFacesPerFrame=6;w.quality.pointShadowRefreshMs=60000;w.quality.attachedShadowInner=0;
   NorthlightShadowRefreshBudget pressure(1,std::chrono::milliseconds(20));
   held.position[0]=.001f;
   must(d->BeginScene());assert(w.renderPointShadow(held,true,true,&pressure));must(d->EndScene());
   assert(!w.pointSlot().budgetHeld&&cubeImage()[center]<1.f);
   replay=std::move(w.replays.back());w.replays.clear();
   w.quality.attachedShadowInner=savedInner;
   ++w.meshGeneration;w.rebuildTerrainLists();
   std::puts("POINT_INNER_GPU_PASS static=exact replay=exact skipped=deferred partial=reset smallMotion=refreshed fixture=unchanged");
  }
  // A sphere outside the receiver scissor needs no cube work. Preserve its
  // static resources, then force all dynamic faces current when it returns.
  auto lamp=light;w.batches={batch};w.quality.pointShadowRefreshMs=60000;
  w.context.inverseView[14]=1000;
  const float projection[]={1,1,1};
  w.localScissorView=NorthlightLocalLightScissor::view(w.context.inverseView,projection,.1f,3.5f,128,128);
  assert(w.localScissorView.valid);auto* retainedCube=w.pointSlot().cube;const auto updates=w.pointUpdates;
  assert(!render(lamp,true,false)&&!w.pointSlot().ready&&w.pointUpdates==updates);
  assert(w.pointSlot().cube==retainedCube&&!w.pointSlot().schedule.usable);
  w.context.inverseView[14]=0;
  w.localScissorView=NorthlightLocalLightScissor::view(w.context.inverseView,projection,.1f,3.5f,128,128);
  w.quality.pointShadowFacesPerFrame=2;w.captureDemand=false;
  assert(!render(lamp,false,false)&&w.captureDemand&&!w.pointSlot().ready);
  assert(render(lamp,true,false)&&w.pointSlot().ready&&w.pointSlot().schedule.complete);
  assert(!w.pointSlot().faceCycle.active()&&image()==reference);
  // An unknown projection fails open, even for an apparently distant source.
  w.localScissorView.valid=false;lamp.position[0]=1000;
  assert(render(lamp,true,false)&&w.pointSlot().ready);
  std::printf("POINT_VISIBILITY_TRANSITIONS_PASS offscreenNoUpdate=1 resourcesRetained=1 skippedCaptureDeferred=1 reentryAllFaces=1 invalidViewFailOpen=1\n");
  readback->Release();std::printf("POINT_TERRAIN_COVERAGE_GPU_PASS cameraMembershipStates=8 cachedBlockerRetained=1 exactCube=1 sameSource=1 timings=0\n");
 }
 };
int main(int argc,char** argv){assert(argc==3);SetEnvironmentVariableA("NORTHLIGHT_QUALITY_FILE",argv[2]);auto path=std::wstring(argv[2],argv[2]+std::strlen(argv[2]));assert(GetFullPathNameW(path.c_str(),MAX_PATH,rootPath,nullptr));WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"NorthlightPointCoverage";assert(RegisterClassW(&wc));auto hwnd=CreateWindowW(wc.lpszClassName,L"",WS_OVERLAPPED,0,0,64,64,nullptr,nullptr,wc.hInstance,nullptr);assert(hwnd);auto module=LoadLibraryA(argv[1]);assert(module);auto create=reinterpret_cast<IDirect3D9*(WINAPI*)(UINT)>(reinterpret_cast<void*>(GetProcAddress(module,"Direct3DCreate9")));assert(create);auto api=create(D3D_SDK_VERSION);D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.hDeviceWindow=hwnd;pp.BackBufferWidth=pp.BackBufferHeight=64;pp.BackBufferFormat=D3DFMT_X8R8G8B8;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;IDirect3DDevice9* d=nullptr;must(api->CreateDevice(0,D3DDEVTYPE_HAL,hwnd,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_MULTITHREADED,&pp,&d));PointTerrainCoverageTest::run(d);d->Release();api->Release();FreeLibrary(module);DestroyWindow(hwnd);}
