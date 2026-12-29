// One skinned replay packet, shared by the D3D9 near-map and screen resolve fixtures.
 static void pose(WorldRenderer& w,float x){
  if(!w.replays.empty()){w.replays[0]->writableConstants()[4*31+3]=x;w.captureMode=WorldRenderer::CaptureFresh;w.shadowSelectionDone=true;return;}
  const auto checkPose=[](HRESULT hr){assert(SUCCEEDED(hr));};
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
  checkPose(w.d->CreateVertexShader(reinterpret_cast<const DWORD*>(original.data()),&p->originalShader));
  auto program=std::make_shared<NorthlightActorDeformation::Program>();assert(NorthlightActorDeformation::compile(original.data(),original.size(),*program));w.actorPrograms[p->originalShader]=program;
  for(unsigned i=0;i<16;++i)p->writableConstants()[8+i]=i%5==0?1.f:0.f;
  p->writableConstants()[4*31]=p->writableConstants()[4*32+1]=p->writableConstants()[4*33+2]=1;
  std::vector<uint32_t> patched;assert(NorthlightShadowShader::patch(original.data(),original.size(),patched));checkPose(w.d->CreateVertexShader(reinterpret_cast<const DWORD*>(patched.data()),&p->shader));
  D3DVERTEXELEMENT9 elements[]={{0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},{0,12,D3DDECLTYPE_UBYTE4,0,D3DDECLUSAGE_BLENDINDICES,0},{0,16,D3DDECLTYPE_FLOAT2,0,D3DDECLUSAGE_TEXCOORD,0},D3DDECL_END()};checkPose(w.d->CreateVertexDeclaration(elements,&p->decl));
  struct Vertex{float x,y,z;uint32_t bone;float u,v;};const Vertex face[]={{-1,-1,2,0,0,0},{1,-1,2,0,1,0},{-1,1,2,0,0,1},{-1,1,2,0,0,1},{1,-1,2,0,1,0},{1,1,2,0,1,1}};
  std::vector<Vertex> vertices;for(unsigned i=0;i<12;++i)vertices.insert(vertices.end(),std::begin(face),std::end(face));
  auto& mesh=p->snapshot;mesh.streams[0].bytes.resize(vertices.size()*sizeof(Vertex));std::memcpy(mesh.streams[0].bytes.data(),vertices.data(),mesh.streams[0].bytes.size());mesh.streams[0].stride=sizeof(Vertex);mesh.vertexCount=72;mesh.primitiveCount=24;p->shared=std::make_shared<const NorthlightDrawSnapshot::Mesh>(std::move(mesh));
  p->stride[0]=sizeof(Vertex);p->vertices=72;p->count=24;p->type=D3DPT_TRIANGLELIST;p->indexed=false;p->projectionKind=2;p->constantUsage.floats={2,32};
  p->shadowSkinned=true;p->writableConstants()[4*31+3]=x;
  w.replays.push_back(std::move(p));w.captureMode=WorldRenderer::CaptureFresh;w.shadowSelectionDone=true;
  for(unsigned warm=0;warm<8&&!w.replays[0]->pointBounds.valid;++warm){w.replayBoundsBegin();w.replayBoundsKick();w.replayBoundsJoin();}
 }
