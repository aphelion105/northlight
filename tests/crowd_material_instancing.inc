    // Test only. These shader hashes originate in the indexed-draw census. The
    // mesh is a bounded section of the stock human fixture, not a game capture.
    {
        using Words=std::vector<std::uint32_t>;
        using NorthlightDrawSnapshot::Ref;
        const auto words=[&](const char* name){
            const auto bytes=read(dir+name);assert(bytes.size()%4==0);
            Words result(bytes.size()/4);std::memcpy(result.data(),bytes.data(),bytes.size());return result;
        };
        std::vector<std::uint32_t> section;
        for(unsigned i=0;i<ni;i+=3){
            bool fits=true;
            for(unsigned k=0;k<3;++k)for(unsigned lane=0;lane<4;++lane)
                fits&=vertices[m->indices[i+k]*Stride+16+lane]<8;
            if(fits)section.insert(section.end(),m->indices.begin()+i,m->indices.begin()+i+3);
        }
        assert(!section.empty());
        Ref<IDirect3DVertexBuffer9> vertexBuffer;
        Ref<IDirect3DIndexBuffer9> indexBuffer;
        void* mapped=nullptr;
        ok(d->CreateVertexBuffer(nv*Stride,0,0,D3DPOOL_MANAGED,vertexBuffer.out(),nullptr));
        ok(vertexBuffer.p->Lock(0,0,&mapped,0));std::memcpy(mapped,vertices,nv*Stride);ok(vertexBuffer.p->Unlock());
        ok(d->CreateIndexBuffer(UINT(section.size()*4),0,D3DFMT_INDEX32,D3DPOOL_MANAGED,indexBuffer.out(),nullptr));
        ok(indexBuffer.p->Lock(0,0,&mapped,0));std::memcpy(mapped,section.data(),section.size()*4);ok(indexBuffer.p->Unlock());
        const auto drawSection=[&]{ok(d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,nv,0,UINT(section.size()/3)));};
        const float settings[9][4]={{.06f,64,.001f,0},{1,1,1,0},{},{0,0,.7f,48},{},{},{1,0,0,0},{0,1,0,0},{0,0,1,0}};
        for(const auto& ids:{std::pair{"9fc660afba57ebef.bin","d8a9f0acf8d263d3.bin"},
                             std::pair{"bc62083b7435826c.bin","777239a63edea3a1.bin"}}){
            const auto originalVS=words(ids.first),originalPS=words(ids.second);
            Words matVS,matPS,covered,finalVS,finalPS;
            unsigned control=0,semantic=0;
            assert(!NorthlightWaterShaderPatch::patch(originalVS.data(),originalVS.size(),matVS));
            assert(NorthlightNativeMaterialCapture::patch(originalPS.data(),originalPS.size(),matPS,control,false,false,false,true,3));
            assert(NorthlightEffectCoverage::patch(matPS.data(),matPS.size(),NorthlightEffectCoverage::Write::Replace,covered,1));
            assert(NorthlightModelNormalMrt::vertex(matVS.data(),matVS.size(),covered.data(),covered.size(),finalVS,semantic));
            assert(NorthlightModelNormalMrt::pixel(covered.data(),covered.size(),2,true,semantic,finalPS));
            Ref<IDirect3DVertexShader9> scalar;
            Ref<IDirect3DPixelShader9> pixel;
            ok(d->CreateVertexShader(reinterpret_cast<const DWORD*>(finalVS.data()),scalar.out()));
            ok(d->CreatePixelShader(reinterpret_cast<const DWORD*>(finalPS.data()),pixel.out()));
            NorthlightModelNormalPalette palette(raw);
            const auto* program=palette.program(scalar.p,pixel.p,true);
            if(!program){std::printf("CROWD_MRT_SHADER_REJECT vs=%s reason=palette-proof\n",ids.first);continue;}
            NorthlightVertexDeclarations::Cache declarations;
            auto* layout=palette.declaration(decl,program->semantic,declarations);
            constexpr unsigned instances=4,boneRows=24;
            const unsigned shared=program->instanceRows,packed=shared+boneRows;
            assert(layout&&31+instances*packed<=program->limit);
            auto* instanceIds=palette.instanceIds(packed/3*sizeof(float));assert(instanceIds);
            const auto render=[&](bool batch,bool collapse,bool queued=false){
                auto color=target(W,H,D3DFMT_A8R8G8B8,4),mask=target(W,H,D3DFMT_A8R8G8B8,4);
                auto normal=target(W,H,D3DFMT_A16B16G16R16F,8),material=target(W,H,D3DFMT_A16B16G16R16F,8);
                state(color);
                for(auto* t:{&color,&mask,&normal,&material})ok(d->ColorFill(t->s,nullptr,0));
                ok(d->Clear(0,nullptr,D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL,0,1,0));
                ok(d->SetRenderTarget(1,mask.s));ok(d->SetRenderTarget(2,normal.s));ok(d->SetRenderTarget(3,material.s));viewport(color);
                for(auto key:{D3DRS_COLORWRITEENABLE1,D3DRS_COLORWRITEENABLE2,D3DRS_COLORWRITEENABLE3})ok(d->SetRenderState(key,15));
                bind(1,checker);bind(14,checker);
                ok(d->SetVertexShader(scalar.p));ok(d->SetPixelShader(pixel.p));ok(d->SetPixelShaderConstantF(control,settings[0],9));
                ok(d->SetStreamSource(0,vertexBuffer.p,0,Stride));ok(d->SetIndices(indexBuffer.p));
                pose(3,0);
                const auto actorPose=[&](unsigned i){
                    const unsigned actor=collapse?0:i;
                    const float z=3+.5f*actor,side=-.65f+.4f*actor;
                    for(unsigned b=0;b<8;++b){
                        auto* rows=bank+31+3*b;
                        rows[0][0]=rows[1][1]=.4f*z;
                        rows[0][3]=z*side;rows[1][3]=-.3f*z;rows[2][3]=z;
                    }
                    ok(d->SetVertexShaderConstantF(31,bank[31],boneRows));
                    bank[10][0]=.4f+.15f*actor;ok(d->SetVertexShaderConstantF(10,bank[10],1));
                };
#ifdef NORTHLIGHT_M2_BATCH
                NorthlightGameIndexedPair pair(&calls,&extension);
                NorthlightDrawSnapshot::Frame capture;
                std::shared_ptr<const NorthlightDrawSnapshot::Mesh> source;
                const NorthlightDrawSnapshot::Draw range{D3DPT_TRIANGLELIST,0,0,nv,0,UINT(section.size()/3),true};
                if(queued){
                    pair.setMixedConstants(true);pair.verifyInstances=true;
                    capture.setIdentityProvider(+[](void* p,bool){return std::uint64_t(reinterpret_cast<std::uintptr_t>(p));});
                    capture.setVersionProvider(+[](void*,bool){return std::uint64_t(1);});
                    capture.setSnapshotCacheLimit(1u<<20);
                    NorthlightDrawSnapshot::Mesh local;
                    assert(capture.read(d,decl,range,local,nullptr,false,&source)&&source&&source->hasCheckedIndices());
                    ok(d->SetRenderState(D3DRS_STENCILENABLE,TRUE));
                    ok(d->SetRenderState(D3DRS_STENCILFUNC,D3DCMP_ALWAYS));
                    ok(d->SetRenderState(D3DRS_STENCILPASS,D3DSTENCILOP_KEEP));
                }
#endif
                calls.submissions=0;
                ok(d->BeginScene());
                std::vector<float> poses(instances*packed*4);
                for(unsigned i=0;i<instances;++i){
                    actorPose(i);
#ifdef NORTHLIGHT_M2_BATCH
                    if(queued){
                        pair.noteSource(scalar.p,decl,source);
                        ok(pair.submit(range,2,[]{return E_FAIL;},false,scalar.p));
                        if(pair.hasPending())extension.armModelInstances(&pair,[](void* p,const char* site,unsigned line){
                            ok(static_cast<NorthlightGameIndexedPair*>(p)->flush(site,line));
                        },[](void* p,UINT first,const float* values,UINT count){
                            return static_cast<NorthlightGameIndexedPair*>(p)->allowsConstants(first,values,count);
                        });
                        continue;
                    }
#endif
                    if(!batch){drawSection();continue;}
                    auto* dest=poses.data()+i*packed*4;
                    for(auto run:program->instanceReads){
                        std::memcpy(dest,bank[run.first],run.count*16);dest+=run.count*4;
                    }
                    std::memcpy(poses.data()+(i*packed+shared)*4,bank[31],boneRows*16);
                }
#ifdef NORTHLIGHT_M2_BATCH
                if(queued){
                    mirror.finishInstances();
                    assert(pair.saved==instances-1&&pair.batches==1&&pair.verifiedInstances==instances);
                    assert(pair.changedPoses==instances-1&&!pair.failures&&!pair.hasPending());
                    ok(d->SetRenderState(D3DRS_STENCILENABLE,FALSE));
                    std::printf("CROWD_QUEUE vs=%s physical=%u poses=%u lights=%u verified=%u\n",
                        ids.first,calls.submissions,pair.changedPoses,pair.changedLights,pair.verifiedInstances);
                }else
#endif
                if(batch){
                    const float bias[]={-float(shared),0,0,0};
                    if(shared)ok(d->SetVertexShaderConstantF(program->biasConstant,bias,1));
                    ok(d->SetVertexShaderConstantF(31,poses.data(),instances*packed));
                    ok(d->SetVertexShader(program->instanced.p));ok(d->SetVertexDeclaration(layout));
                    ok(d->SetStreamSource(1,instanceIds,(74+shared/3)*sizeof(float),packed/3*sizeof(float)));
                    ok(d->SetStreamSourceFreq(1,D3DSTREAMSOURCE_INSTANCEDATA|1));
                    ok(d->SetStreamSourceFreq(0,D3DSTREAMSOURCE_INDEXEDDATA|instances));
                    drawSection();
                    ok(d->SetStreamSourceFreq(0,1));ok(d->SetStreamSourceFreq(1,1));ok(d->SetStreamSource(1,nullptr,0,0));
                }
                assert(calls.submissions==(batch?1:instances));
                ok(d->EndScene());
                for(unsigned s=1;s<=3;++s)ok(d->SetRenderTarget(s,nullptr));
                std::vector<std::vector<unsigned char>> result;
                for(auto* t:{&color,&mask,&normal,&material})result.push_back(pixels(*t));
                ok(d->SetVertexDeclaration(decl));ok(d->SetVertexShader(scalar.p));ok(d->SetPixelShader(occluderPS));
                ok(d->SetRenderState(D3DRS_ZWRITEENABLE,FALSE));ok(d->SetRenderState(D3DRS_ZFUNC,D3DCMP_EQUAL));
                for(unsigned i=0;i<instances;++i){
                    actorPose(i);ok(d->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0));
                    ok(d->BeginScene());drawSection();ok(d->EndScene());result.push_back(pixels(color));
                }
                for(auto* t:{&color,&mask,&normal,&material})dispose(*t);
                return result;
            };
            const auto reference=render(false,false),candidate=render(true,false),collapsed=render(false,true);
#ifdef NORTHLIGHT_M2_BATCH
            assert(reference==render(true,false,true));
#endif
            assert(reference.size()==candidate.size());
            bool exact=true;
            for(unsigned i=0;i<reference.size();++i){
                const auto occupied=[](const auto& data){return unsigned(std::count_if(data.begin(),data.end(),[](auto v){return v!=0;}));};
                std::printf("CROWD_MRT_SURFACE vs=%s surface=%u occupied=%u instanced=%u equal=%u\n",ids.first,i,
                    occupied(reference[i]),occupied(candidate[i]),unsigned(reference[i]==candidate[i]));
                exact&=reference[i]==candidate[i]&&occupied(reference[i])>0;
            }
            assert(exact);
            assert(reference[1]!=collapsed[1]);
            std::printf("CROWD_MRT_PAIR_PASS vs=%s ps=%s instances=4 physical=1 triangles=%u targets=4 depthProbes=4\n",ids.first,ids.second,unsigned(section.size()/3));
        }
        return 0;
    }
