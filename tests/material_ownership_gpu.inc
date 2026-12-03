    {
        using Words=std::vector<std::uint32_t>;
        using NorthlightDrawSnapshot::Ref;
        auto words=[&](const char* name){
            auto bytes=read(dir+name);assert(bytes.size()%4==0);
            Words code(bytes.size()/4);std::memcpy(code.data(),bytes.data(),bytes.size());return code;
        };
        auto indicesInSection=m->indices;
        indicesInSection.resize(std::min<size_t>(indicesInSection.size(),3*128));
        const unsigned half=unsigned(indicesInSection.size()/6);
        assert(half>=16);
        const Words originalPS=words("777239a63edea3a1.bin");
        const float settings[9][4]={{.06f,64,.001f,0},{1,1,1,0},{},{0,0,.7f,48},{},{},{1,0,0,0},{0,1,0,0},{0,0,1,0}};
        for(const auto* name:{"d26558bb3994fc81.bin","bc62083b7435826c.bin"}){
            const auto code=words(name);
            Words materialVS,materialPS,covered,finalVS,finalPS;
            unsigned control=0,semantic=0;
            assert(!NorthlightWaterShaderPatch::patch(code.data(),code.size(),materialVS));
            assert(NorthlightNativeMaterialCapture::patch(originalPS.data(),originalPS.size(),materialPS,control,false,false,false,true,3));
            assert(NorthlightEffectCoverage::patch(materialPS.data(),materialPS.size(),NorthlightEffectCoverage::Write::Replace,covered,1));
            assert(NorthlightModelNormalMrt::vertex(materialVS.data(),materialVS.size(),covered.data(),covered.size(),finalVS,semantic));
            assert(NorthlightModelNormalMrt::pixel(covered.data(),covered.size(),2,true,semantic,finalPS));
            Ref<IDirect3DVertexShader9> fusedVS,oldVS;
            Ref<IDirect3DPixelShader9> fusedPS;
            ok(d->CreateVertexShader(reinterpret_cast<const DWORD*>(finalVS.data()),fusedVS.out()));
            ok(d->CreateVertexShader(reinterpret_cast<const DWORD*>(code.data()),oldVS.out()));
            ok(d->CreatePixelShader(reinterpret_cast<const DWORD*>(finalPS.data()),fusedPS.out()));
            float previous[36]={};previous[0]=.25f;
            double usPerGroup=0;
            auto render=[&](unsigned mode,unsigned groups=1,bool varySampler=false){
                auto color=target(W,H,D3DFMT_A8R8G8B8,4),mask=target(W,H,D3DFMT_A8R8G8B8,4);
                auto normal=target(W,H,D3DFMT_A16B16G16R16F,8),material=target(W,H,D3DFMT_A16B16G16R16F,8);
                state(color);
                for(auto* t:{&color,&mask,&normal,&material})ok(d->ColorFill(t->s,nullptr,0));
                ok(d->Clear(0,nullptr,D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL,0,1,0));
                ok(d->SetRenderTarget(1,mask.s));ok(d->SetRenderTarget(2,normal.s));
                for(auto key:{D3DRS_COLORWRITEENABLE1,D3DRS_COLORWRITEENABLE2,D3DRS_COLORWRITEENABLE3})ok(d->SetRenderState(key,15));
                bind(1,checker);bind(14,checker);
                MaterialRunState::Bindings saved;
                saved.base=control;saved.keys[0]=D3DSAMP_ADDRESSU;saved.mask=1;
                saved.newSampler[0]=D3DTADDRESS_CLAMP;saved.oldSampler[0]=D3DTADDRESS_WRAP;
                std::memcpy(saved.original.data(),previous,sizeof previous);
                std::memcpy(saved.material.data(),settings,sizeof settings);
                unsigned run=1;
                auto bindings=[&](bool on,bool retained){
                    ok(d->SetRenderTarget(3,on?material.s:nullptr));viewport(color);
                    ok(d->SetVertexShader(on?fusedVS.p:oldVS.p));ok(d->SetPixelShader(on?fusedPS.p:nativePS));
                    ok(d->SetTexture(14,on?checker:nullptr));
                    if(on){
                        bool reused=false;run=1;
                        unsigned writes=saved.mask,rollback=saved.mask;
                        if(retained)assert(extension.claimMaterialRun(saved,run,reused,
                            varySampler?&writes:nullptr,varySampler?&rollback:nullptr));
                        if(reused&&!varySampler)writes=0;
                        if(writes&1)ok(d->SetSamplerState(14,D3DSAMP_ADDRESSU,saved.newSampler[0]));
                        if(!reused)ok(d->SetPixelShaderConstantF(control,settings[0],9));
                        return !reused;
                    }else if(retained&&extension.parkMaterialRun(saved,run))return false;
                    ok(d->SetPixelShaderConstantF(control,previous,9));
                    ok(d->SetSamplerState(14,D3DSAMP_ADDRESSU,saved.oldSampler[0]));
                    return false;
                };
                auto actor=[&](unsigned i){pose(3+.5f*i,-.65f+.4f*i);};
                auto section=[&](unsigned i){
                    const unsigned offset=(i%2)*3*half;
                    ok(d->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST,0,nv,half,
                        indicesInSection.data()+offset,D3DFMT_INDEX32,vertices,Stride));
                };
                bindings(false,false);float warm[36]{};ok(d->GetPixelShaderConstantF(control,warm,9));
                unsigned transactions=0;
                ok(d->BeginScene());
                const auto start=std::chrono::steady_clock::now();
                for(unsigned g=0;g<groups;++g)for(unsigned i=0;i<4;++i){
                    actor(mode==2?0:i);
                    if(varySampler){
                        saved.newSampler[0]=i&1?D3DTADDRESS_WRAP:D3DTADDRESS_CLAMP;
                        saved.mask=i&1?0:1;
                    }
                    transactions+=bindings(true,mode!=0);
                    section(i);
                    bindings(false,mode!=0);
                    if(i==3||(mode==3&&i==1)){
                        float logical[36];ok(d->GetPixelShaderConstantF(control,logical,9));assert(!std::memcmp(logical,previous,sizeof previous));
                        DWORD logicalU=0;ok(d->GetSamplerState(14,D3DSAMP_ADDRESSU,&logicalU));assert(logicalU==D3DTADDRESS_WRAP);
                        assert(mirror.finishDeferredTargets());
                    }
                    if(mode==3&&i==1){
                        Ref<IDirect3DPixelShader9> seen;ok(raw->GetPixelShader(seen.out()));assert(seen.p==nativePS);
                        Ref<IDirect3DSurface9> rt;assert(raw->GetRenderTarget(3,rt.out())==D3DERR_NOTFOUND&&!rt.p);
                        float observed[36];ok(raw->GetPixelShaderConstantF(control,observed,9));assert(!std::memcmp(observed,previous,sizeof observed));
                    }
                }
                usPerGroup=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count()/groups;
                ok(d->EndScene());
                Ref<IDirect3DVertexShader9> actualVS;Ref<IDirect3DPixelShader9> actualPS;Ref<IDirect3DBaseTexture9> actualTexture;
                ok(d->GetVertexShader(actualVS.out()));ok(d->GetPixelShader(actualPS.out()));ok(d->GetTexture(14,actualTexture.out()));
                assert(actualVS.p==oldVS.p&&actualPS.p==nativePS&&!actualTexture.p);
                float actual[36];ok(d->GetPixelShaderConstantF(control,actual,9));assert(!std::memcmp(actual,previous,sizeof actual));
                Ref<IDirect3DSurface9> actualTarget;assert(d->GetRenderTarget(3,actualTarget.out())==D3DERR_NOTFOUND&&!actualTarget.p);
                D3DVIEWPORT9 vp{};ok(raw->GetViewport(&vp));assert(!vp.X&&!vp.Y&&vp.Width==W&&vp.Height==H&&vp.MinZ==0&&vp.MaxZ==1);
                ok(d->SetRenderTarget(1,nullptr));ok(d->SetRenderTarget(2,nullptr));
                std::vector<std::vector<unsigned char>> images;
                for(auto* t:{&color,&mask,&normal,&material})images.push_back(pixels(*t));
                ok(d->SetVertexShader(fusedVS.p));ok(d->SetPixelShader(occluderPS));
                ok(d->SetRenderState(D3DRS_ZWRITEENABLE,FALSE));ok(d->SetRenderState(D3DRS_ZFUNC,D3DCMP_EQUAL));
                for(unsigned i=0;i<4;++i){actor(i);ok(d->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0));ok(d->BeginScene());section(i);ok(d->EndScene());images.push_back(pixels(color));}
                for(auto* t:{&color,&mask,&normal,&material})dispose(*t);
                assert(transactions==groups*(mode==0?4u:mode==3?2u:1u));return images;
            };
            const auto scalar=render(0),held=render(1),collapsed=render(2),observed=render(3);
            assert(scalar==held&&scalar==observed&&scalar[1]!=collapsed[1]);
            const auto changedScalar=render(0,1,true);
            const auto previousTransitions=mirror.materialRun.samplerTransitions;
            const auto previousWrites=mirror.materialRun.transitionWrites;
            assert(changedScalar==render(1,1,true)&&changedScalar==render(3,1,true));
            assert(mirror.materialRun.samplerTransitions-previousTransitions==5);
            assert(mirror.materialRun.transitionWrites-previousWrites==5);
            std::printf("MATERIAL_SAMPLER_DELTA_GPU_PASS vs=%s transitions=5 samplerWrites=5 targets=4 depthProbes=4 stateRestored=1\n",name);
            for(const auto& img:scalar)assert(std::any_of(img.begin(),img.end(),[](auto byte){return byte!=0;}));
            std::printf("MATERIAL_OWNERSHIP_GPU_PASS vs=%s draws=4 ranges=2 trianglesPerDraw=%u pixelBankBindsBefore=4 pixelBankBindsAfter=1 withMidpointObserver=2 targets=4 depthProbes=4 stateRestored=1 distinctPoses=1\n",name,half);
            if(std::getenv("STUDY_MATERIAL_MICRO")){
                std::vector<double> samples[2],deltas;
                unsigned faster=0;
                for(unsigned pair=0;pair<10;++pair){
                    double both[2]{};
                    for(unsigned turn=0;turn<2;++turn){
                        const unsigned mode=(pair+turn)%2;
                        assert(render(mode,64)==scalar);both[mode]=usPerGroup;
                    }
                    if(pair>=2){
                        for(unsigned i=0;i<2;++i)samples[i].push_back(both[i]);
                        deltas.push_back(both[0]-both[1]);faster+=both[1]<both[0];
                        std::printf("MATERIAL_RUN_SAMPLE vs=%s pair=%u scalarUs=%.3f heldUs=%.3f\n",name,pair-1,both[0],both[1]);
                    }
                }
                auto median=[](auto& v){std::sort(v.begin(),v.end());return (v[3]+v[4])/2;};
                std::printf("MATERIAL_RUN_CPU_MICRO vs=%s pairs=8 groupsPerArm=64 drawsPerGroup=4 scalarUs=%.3f heldUs=%.3f pairedDeltaUs=%.3f fasterPairs=%u\n",name,median(samples[0]),median(samples[1]),median(deltas),faster);
            }
        }
        return 0;
    }
