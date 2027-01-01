// Effect scheduling at the native scene/UI boundary.
    void renderEffects() {
        if(!enabled&&worldDebug==0&&!diagnostics())return;
        if(hdr.active&&(!hdrAtUiBoundary||!hdrBackTarget()))return;
        nameMaskRunEnd(); /* 0.3.212 (task 32): the effect passes and SavedState meet the game's stencil states */
        CpuScope cpu(sampled()?&cpuEffects:nullptr);
        using NorthlightEffectsBuckets::Bucket;
        // 0.3.154: sceneMs end = the last entry before effects apply; the read is billed to cpuEffects.
        if((gateFrame||NorthlightRenderThreadProbe::profiling())&&!applied){QueryPerformanceCounter(&gateSceneEnd);stallSceneIdle=streamStats?NorthlightStream::get(streamStats->replayIdleNs):0;gateSceneDraws=drawCalls;gateSceneReads=CpuScope::reads;}
        if(!applied&&worldDebug&&terrain&&world&&(!enabled||failed||!projectionValid)){
            ExtensionDevice::RawScope raw(*ext);D3DSURFACE_DESC desc{};IDirect3DSurface9* target=nullptr;
            if(fullViewport(desc,nullptr,true)&&SUCCEEDED(ext->GetRenderTarget(0,&target))&&target){applied=world->emptyDiagnosticView(target,desc.Width,desc.Height,worldDebug);target->Release();}
            return;
        }
        if(!applied&&enabled&&!failed)recoverWorldContext();
        if (applied || !enabled || failed || !projectionValid) return;
        if(mirrorState.rawCounting)mirrorState.epochProfile.effectsStarted=true;
        // Keep rare slow frames attributable too. No-op calls after composition
        // leave the valid first split untouched; raw draw counting stays sampled.
        effectsBucketed=NorthlightRenderThreadProbe::profiling();
        {static const unsigned drawMethods[4]={rawMethodIndex("DrawIndexedPrimitive"),rawMethodIndex("DrawPrimitive"),rawMethodIndex("DrawIndexedPrimitiveUP"),rawMethodIndex("DrawPrimitiveUP")};
         const std::uint32_t* counters[4]={};if(mirrorState.rawCounting)for(unsigned i=0;i<4;++i)counters[i]=drawMethods[i]<ExtensionDevice::RawMethods?&mirrorState.rawMethodCalls[drawMethods[i]]:nullptr;
         effectsBuckets.begin(effectsBucketed,&qpcNow,counters,4);}
        struct BucketsEnd {NorthlightEffectsBuckets::Frame& f;~BucketsEnd(){f.end();}} bucketsEnd{effectsBuckets};
        // task 45: the always-on effects span for the CPU budget (applying frames only; every return path below ends it).
        struct EffectsSpan { std::int64_t& out; std::int64_t start; ~EffectsSpan(){out=qpcNow()-start;} } effectsSpan{cpuEffectsQpc,qpcNow()};
        // RenderProfile: every applying frame (two clock reads), the FRAME cost effects series.
        CpuScope frameCostScope(!sampled()&&NorthlightRenderThreadProbe::profiling()?&cpuEffects:nullptr);
        // Flush sampled light/caster diagnostics together, inside both CPU spans.
        LogFlushBatch logBatch;
        // The scope outlives every SavedState, including nested depth passes.
        // Game captures remain outside; the device gate stays held throughout.
        rainMrtUnbind(); /* 0.3.202 (rain mask MRT) */
        ExtensionDevice::RawScope rawEffects(*ext);
        NorthlightD3D9Timing::Recorder::Scope monitor(monitorFamilies.get(),"EffectsFinish",gpuProfile.get());
        // Every early return must leave a blank diagnostic view, including
        // missing depth/context and device-call failures. Never clear an
        // intermediate effect target: retain the original frame target here.
        struct DebugViewEnd {
            Device& owner;IDirect3DSurface9* target=nullptr;D3DSURFACE_DESC desc{};
            explicit DebugViewEnd(Device& device):owner(device){
                if(owner.worldDebug&&owner.world&&SUCCEEDED(owner.ext->GetRenderTarget(0,&target))&&target)
                    if(FAILED(target->GetDesc(&desc))){target->Release();target=nullptr;}
            }
            ~DebugViewEnd(){if(target){if(!owner.diagnosticWorld)owner.world->emptyDiagnosticView(target,desc.Width,desc.Height,owner.worldDebug);target->Release();}}
        } debugViewEnd(*this);
        D3DSURFACE_DESC desc;
        const bool sceneSplit=gpuSceneProfile&&!gpuSceneSplit;
        if(sceneSplit){gpuSceneProfile->mark("GameScene");if(materialProfile)materialProfile->sceneBoundary();}
        if (!fullViewport(desc) || !resources(desc.Width, desc.Height, desc.Format)) return;
#if defined(NORTHLIGHT_WINDOWS_WORKERS)
        const bool requestChoice=world&&!debugMode&&!worldDebug&&world->requestActorChoice();
#endif
        submitSceneBeforeEffects();
        if (!resolveDepth()) return;
        if(sceneSplit)gpuSceneProfile->mark("DepthResolve");
        monitor.mark("DepthResolve");
#if defined(NORTHLIGHT_WINDOWS_WORKERS)
        // Retry only unfinished preparation. A failed allocation or dispatch
        // is final for this attempt. No additional work in the draw path.
        bool pendingChoice=requestChoice;
        const auto tryChoice=[&]{
            if(!pendingChoice||!world||!world->actorChoiceReady())return;
            pendingChoice=false;
            world->startActorChoice();
        };
        tryChoice();
#endif
        SavedState saved(ext,&stateBlocks);
        if (!saved.ok) return;
        const bool normalsView=worldDebug==NormalsView;
        const bool ssaoView=worldDebug==SsaoView;
        bool resolvedAlpha=false;
        IDirect3DTexture9* coverage=effectCoverage.texture(ext,saved.targets[0],&resolvedAlpha);
        // Include deferred material/model captures; in-scene MRT work is part
        // of GameScene and cannot be attributed by this interval alone.
        surfaceTimerOpen=world&&world->gpuBudgetMs()&&gpuTimer->begin(frame);
        IDirect3DSurface9* materialDepth=nullptr;
        if(autoBump&&autoBump->finishCaptures()){
            materialDepth=autoBump->completedPrivateDepth();
            if(!autoBump->finishFusedM2(worldDepth,depthTex,nearZ,farZ,worldMinDepth,worldMaxDepth))return;
        }
        if(sceneSplit)gpuSceneProfile->mark("MaterialCapture");
        monitor.mark("MaterialCapture");
#if defined(NORTHLIGHT_WINDOWS_WORKERS)
        tryChoice();
#endif
        if(modelNormals){const NorthlightModelNormals::DepthSeed seed{depthTex,nearZ,farZ,worldMinDepth,worldMaxDepth};
            const bool timed=sceneSplit&&NorthlightRenderThreadProbe::sampleFrame(frame)&&cpuFrequency.QuadPart>0;
            const auto started=timed?qpcNow():0;
            // After this boundary, composition either completes or disables
            // further capture for the frame. Material depth is no longer read.
            bool sampleGrid=false;
#if !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_NATIVE_GX)
            const bool supportsGrid=selectedBackend==NorthlightBackend::Kind::Native||
                NorthlightBackend::isPackagedDxvk(selectedBackend);
            sampleGrid=world&&world->surfaceSettings().modelNormalSampleGrid&&supportsGrid&&
                !debugMode&&!worldDebug&&!gpuDiagnosticFrame&&!nativeCaptureDiagnostic&&!frameParity.pending()&&!world->needsDiagnosticFallback();
#endif
            modelNormals->finishCaptures(true,&seed,materialDepth,sampleGrid);
            if(sampleGrid&&timed)logf("MODEL_NORMALS sample grid frame=%u used=%u",frame,unsigned(modelNormals->usedSampleGrid()));
            if(timed)modelNormals->reportReplay(frame,1000.0*double(qpcNow()-started)/double(cpuFrequency.QuadPart),
                [](const char* format,auto... args){logf(format,args...);});
        }
        if(sceneSplit){gpuSceneProfile->mark("ModelNormals");gpuSceneSplit=true;}
        monitor.mark("ModelNormals");
#if defined(NORTHLIGHT_WINDOWS_WORKERS)
        tryChoice();
#endif
        // 0.3.200 (gpu budget): the frame timer brackets every effect pass (closed on every return path by the guard, after the profile's end).
        if(diagnostics())gpuProfile->beginFrame(frame,NorthlightRenderThreadProbe::sampleFrame(frame)); // otherwise no queries; mark/endFrame are no-ops
        effectsBuckets.mark(Bucket::Setup);
        // spellReplay closes profiling after both deferred spells and precipitation.
        const auto* lightAudit=world&&debugMode==0&&!normalsView&&!ssaoView?frameParity.lightHistoryAudit(frame):nullptr;
        std::optional<NorthlightLightingCapture::Capture> atmosphereAudit;
        if(lightAudit)atmosphereAudit.emplace(ext,*lightAudit,frame,frame,frame,width,height,"frame-parity-atmosphere");
        IDirect3DTexture9* rainMaskTex=world&&debugMode==0&&!normalsView&&!ssaoView?rainMaskPrepare(atmosphereAudit?&*atmosphereAudit:nullptr):nullptr;
        IDirect3DTexture9* rainColorTex=resolveRainColor(rainMaskTex);
        if(rainMaskTex||rainColorTex)monitor.mark("RainMask");
        IDirect3DTexture9 *waterMask=nullptr,*waterDiffuse=nullptr,*lavaMask=nullptr;
        if(water&&water->maskRequested()&&debugMode==0&&!normalsView){
            if(atmosphereAudit){
                bool recorded=false;
                const bool resolved=water->resolveMask([&](const char* entry,unsigned mask,HRESULT hr,IDirect3DSurface9* source){
                    atmosphereAudit->bindings(entry,mask,hr,source);recorded=true;
                });
                if(!recorded)atmosphereAudit->bindingSkip("WaterMaskResolve",resolved?"no-resolve-draw":"resolve-failed");
            }else water->resolveMask();
            waterMask=water->maskTextureForDepth(worldMinDepth,worldMaxDepth);
            monitor.mark("WaterMask");
        }else if(atmosphereAudit)atmosphereAudit->bindingSkip("WaterMaskResolve","mask-not-requested");
        IDirect3DTexture9* hdrDecodeDepth=depthTex;
        bool hdrWaterShaded=false,hdrWaterFinalized=false,hdrSkyOccluded=false,deferHdrWater=false;
        const bool fold=world&&debugMode==0&&world->screenReady();
#ifdef NORTHLIGHT_WATER
        bool underwaterShadows=false,bedShadows=false;
        std::function<void(const WaterHostCausticResources*)> finishSurface;
        WaterHostCausticResources bounce{};
        WaterHostShoreMasks shoreMasks{};
        const WaterHostCausticResources* sdrShadows=nullptr;
        std::function<void(const WaterHostCausticResources*)> finishHdrWater;
        IDirect3DTexture9 *liquidMask=nullptr,*liquidForeground=nullptr;
        bool liquidShaded=false;
        if(cooperativeWaterEnabled&&debugMode==0&&worldDebug==0){
            WaterHostPuddleResources puddles{};
            const bool wetGround=preparePuddles(puddles);
#ifdef _WIN64
            // Water behind the camera can still light a wall. Preparation checks
            // the scene and projection for every consumer.
            const bool bounce=puddleSettings.caustics>0&&world&&world->hasContext()&&world->directionalShadowWork();
            if(!cooperativeWater.Attempted()&&(wetGround||tideglassSubmerged()||bounce))
                prepareCooperativeWater(desc,saved.viewport,false);
#else
            prepareCooperativeWater(desc,saved.viewport,false);
#endif
            if(cooperativeWater.Current()){
                const DWORD waterNameStencil=nameMask.armed()&&nameMask.hasMarks()&&maskStencil&&worldDepth
                    ?NorthlightNameStencil::kBit:0;
                supplyTideglassEnvironment();
                monitor.mark("WaterMask");
                // Apply wet ground once to encoded scene colour, before deferred
                // liquids and HDR decode. A land-only frame has no liquid snapshot.
                if(wetGround){
                    puddles.base={sizeof(puddles),depthTex,worldDepth,waterMask};
                    puddles.actors=aoActorOn?aoActorMask->textureForDepth(worldDepth):nullptr;
                    puddles.effects=coverage;
                    puddles.emission=effectCoverage.hasEmission();
                    puddles.rainMask=rainMaskTex;
                    puddles.nameStencil=waterNameStencil;
                    if(cooperativeWater.Puddles(puddles)){
                        gpuProfile->mark("TideglassPuddles");
                        if(!puddlesReported){
                            logf("TIDEGLASS puddles active map=%s wetness=%.3f rain=%.3f",world->tideglassMap().c_str(),
                                 puddles.wetness,puddles.rain);
                            puddlesReported=true;
                        }
                    }
                }
                liquidMask=cooperativeWater.Liquid()?tideglassCoverage(waterMask):nullptr;
                const bool keepRain=!rainColorTex&&cooperativeWater.HasSurface()&&snapshotTideglassRain(saved.targets[0],rainMaskTex);
                if(liquidMask){
                    shoreMasks={aoActorOn?aoActorMask->textureForDepth(worldDepth):nullptr,
                                coverage,rainMaskTex,uint32_t(effectCoverage.hasEmission())};
                    if(tideglassOverlayDrawn){
                        liquidForeground=tideglassBaselineTarget==saved.targets[0]?tideglassBaseline:coverage;
                        // Reuse the existing scene target and rain copy. A lit
                        // model only needs restoration where water passes depth.
                        if(liquidForeground&&liquidForeground!=tideglassBaseline&&effectCoverage.waterDraws)
                            waterLayerCoverage=effectCoverage.aoTexture(ext,saved.targets[0]);
                        if(liquidForeground&&(!effectCoverage.hasEmission()||waterLayerCoverage)&&!keepRain&&
                           FAILED(ext->StretchRect(saved.targets[0],nullptr,sceneSurface.get(),nullptr,D3DTEXF_NONE))){
                            waterLayerCoverage=nullptr;
                            if(!effectCoverage.hasEmission())liquidForeground=nullptr;
                        }
                    }
                    // The proxy observes the terrain bank after the producer captured the liquid frame.
                    const auto fog=world?world->legacyFogConstants():NorthlightLegacyFog::Constants{};
                    const auto surfaceFog=NorthlightWater::observedSurfaceFog(fog.parameters,fog.color,fogForward);
                    const bool diffuse=liquidMask&&world&&world->screenReady()&&debugMode==0&&!normalsView&&!ssaoView&&
                        ((world->surfaceSettings().gi&&world->surfaceSettings().giPrelitMix)||
                         (world->surfaceSettings().localLights&&world->surfaceSettings().localLightLimit));
                    // Capture depth now. Only the surface draw waits for current-frame
                    // cascades. Leave debug frames and older water cores on their old path.
                    bedShadows=fold&&!normalsView&&!ssaoView&&worldDepth&&puddleSettings.caustics>0&&
                        world->directionalShadowWork()&&cooperativeWater.HasCausticDetail()&&
                        !cooperativeWater.WantsUnderwaterShadows();
                    cooperativeWater.Composite(depthTex,liquidMask,worldDepth,nearZ,farZ,worldMinDepth,worldMaxDepth,
                                               false,nullptr,nullptr,false,waterNameStencil,surfaceFog,diffuse?&waterDiffuse:nullptr,bedShadows,&shoreMasks);
                    if(bedShadows&&!northlightWaterSettings.CompositeAfterEffects()){
                        finishSurface=[&,waterNameStencil,keepRain,diffuse](const WaterHostCausticResources* shadows){
                            cooperativeWater.WorldDone(worldDepth,saved.targets[0],depthTex,&saved.viewport,
                                                       waterNameStencil,shadows,true,diffuse?&waterDiffuse:nullptr,&shoreMasks);
                            WaterHostSurfaceStatus result{};
                            liquidShaded=cooperativeWater.SurfaceStatus(result)&&result.outcome==WaterHostSurfaceShaded;
                            if(!liquidShaded)return;
                            restoreTideglassLayers(saved.targets[0],liquidForeground,liquidMask,rainMaskTex,
                                                   liquidMask,rainColorTex,keepRain,waterNameStencil);
                            if(hdr.active&&cooperativeWater.SurfaceDepth()){
                                hdrWaterShaded=true;
                                hdrDecodeDepth=cooperativeWater.SurfaceDepth();
                            }
                        };
                    }
                    WaterHostSurfaceStatus status{};
                    liquidShaded=cooperativeWater.SurfaceStatus(status)&&status.outcome==WaterHostSurfaceShaded;
                    if(liquidShaded&&hdr.active&&cooperativeWater.SurfaceDepth()){
                        hdrWaterShaded=true;
                        hdrDecodeDepth=cooperativeWater.SurfaceDepth();
                    }
                }
                IDirect3DTexture9* shadedMask=liquidShaded?liquidMask:nullptr;
                bool surfaceOnly=false;
                if(cooperativeWater.HasSurface()&&cooperativeWater.CompositeSurfaces(depthTex,worldDepth)){
                    if(!resolveDepthInto(depthTex,false)||
                       !cooperativeWater.RefreshLiquidDepth(depthTex,liquidMask,nearZ,farZ,worldMinDepth,worldMaxDepth))return;
                    if(auto* effectsMask=cooperativeWater.EffectsMask(depthTex,worldDepth,waterMask)){
                        lavaMask=shadedMask=waterMask=effectsMask;
                        surfaceOnly=!liquidShaded;
                    }
                    if(hdr.active)hdrDecodeDepth=cooperativeWater.SurfaceDepth();
                }
                restoreTideglassLayers(saved.targets[0],liquidForeground,liquidShaded?liquidMask:nullptr,
                                       rainMaskTex,shadedMask,rainColorTex,keepRain,waterNameStencil,surfaceOnly);
                underwaterShadows=worldDepth&&world&&world->directionalShadowWork()&&cooperativeWater.WantsUnderwaterShadows();
                // Tideglass takes encoded game colour. HDR decodes that result once.
                if(hdr.active){
                    auto finish=[&,waterNameStencil,keepRain](const WaterHostCausticResources* shadows){
#if defined(NORTHLIGHT_NATIVE_GX) && defined(_WIN64)
                        std::string tideglassDirectory;
                        std::optional<NorthlightLightingCapture::Capture> tideglassAudit;
                        using namespace NorthlightDiagnosticCapture;
                        if((pending().load(std::memory_order_relaxed)&Hdr)&&tideglassSubmerged()){
                            gpuDiagnosticFrame=true;
                            tideglassDirectory=NorthlightWorldDiagnostics::directory(NorthlightFiles::pathUtf8(rootPath));
                            if(!tideglassDirectory.empty()){
                                tideglassAudit.emplace(ext,tideglassDirectory,1,frame,frame,desc.Width,desc.Height,"tideglass-underwater-inputs");
                                tideglassAudit->image("tideglass-underwater-before",saved.targets[0]);
                                tideglassAudit->sampledDepthSaved("tideglass-underwater-depth",depthTex);
                                IDirect3DTexture9* preLiquidColour=nullptr;
                                IDirect3DTexture9* preLiquidDepth=nullptr;
                                if(cooperativeWater.SceneBeforeLiquid(preLiquidColour,preLiquidDepth)){
                                    IDirect3DSurface9* colourSurface=nullptr;
                                    if(SUCCEEDED(preLiquidColour->GetSurfaceLevel(0,&colourSurface))){
                                        tideglassAudit->image("tideglass-underwater-pre-liquid",colourSurface);
                                        colourSurface->Release();
                                    }
                                }
                                if(auto* hostDepth=cooperativeWater.SurfaceDepth();hostDepth&&hostDepth!=depthTex){
                                    IDirect3DSurface9* depthSurface=nullptr;
                                    if(SUCCEEDED(hostDepth->GetSurfaceLevel(0,&depthSurface))){
                                        tideglassAudit->image("tideglass-underwater-host-depth",depthSurface);
                                        depthSurface->Release();
                                    }
                                }
                                logf("TIDEGLASS_HDR_CAPTURE frame=%u near=%.9g far=%.9g depthRange=%.9g,%.9g directory=%s",
                                    frame,nearZ,farZ,worldMinDepth,worldMaxDepth,tideglassDirectory.c_str());
                            }
                        }
#endif
                        hdrWaterFinalized=cooperativeWater.WorldDone(worldDepth,saved.targets[0],depthTex,&saved.viewport,waterNameStencil,shadows,false,nullptr,&shoreMasks);
                        // A shaded water surface only occludes its own pixels via hdrDecodeDepth.
                        // Suppress the whole sky only for a full underwater draw or an unknown outcome.
                        if(hdrWaterFinalized&&hdrSkyValid){
                            WaterHostDrawStatus draws{};
                            hdrSkyOccluded=!cooperativeWater.DrawStatus(draws)||draws.underwater!=0;
                        }
                        WaterHostSurfaceStatus status{};
                        if(liquidMask&&!liquidShaded&&cooperativeWater.SurfaceStatus(status)&&status.outcome==WaterHostSurfaceShaded){
                            restoreTideglassLayers(saved.targets[0],liquidForeground,liquidMask,
                                                   rainMaskTex,liquidMask,rainColorTex,keepRain,waterNameStencil);
                        }
#if defined(NORTHLIGHT_NATIVE_GX) && defined(_WIN64)
                        if(tideglassAudit){
                            tideglassAudit->image("tideglass-underwater-composite",saved.targets[0]);
                            tideglassAudit->finish(hdrWaterFinalized);
                        }
#endif
#ifdef _WIN64
                        if(hdrWaterFinalized&&tideglassSubmerged())reportTideglassFeature(8,"underwater view drawn");
                        reportTideglassSurface();
#endif
                    };
                    deferHdrWater=fold&&(underwaterShadows||bedShadows);
                    if(deferHdrWater)finishHdrWater=finish;
                    else finish(nullptr);
                }
#ifdef _WIN64
                else reportTideglassSurface();
#endif
                monitor.mark("WaterMask");
            }
        }
#endif
        gpuProfile->mark("PreCelestial"); /* task 45: the rain and water mask preparation (and GPU work still pending from the game's scene) end here, so CelestialDiscs bills the discs and the terrain mask alone */
        // Discs and glare precede the scene copy; the veil follows water.
        const bool celestial=celestialDiscs&&celestialEnabled()&&debugMode==0&&worldDebug==0;
        const bool renderDiscs=celestial&&!skyLayers.native(frame);
        const bool renderClouds=world&&!debugMode&&!worldDebug&&NorthlightQuality::visibleSkyClouds(world->surfaceSettings())&&!skyLayers.native(frame);
        const bool renderCelestialSky=renderDiscs||renderClouds;
        float sunElevation=0;
        publishSkyFlash();
        if(celestial)world->sampleNativeSky(skyLayers.transmission(frame),width,height,frame);
        auto renderCelestial=[&](IDirect3DSurface9* target){
            NorthlightCelestial::Context sky;float inverseView[16],projection[3];
            if(world->celestialContext(sky,inverseView,projection)){sunElevation=sky.sun.direction[2]-sky.horizonSine; /* over the camera's far edge, as the composite's haze band */
                if(!renderDiscs){
                    world->renderMoonCloudSky(target,depthTex,width,height,worldMinDepth,worldMaxDepth,hdr.active,nullptr,nullptr);
                    return;
                }
                celestialDiscs->setWeatherGain(world->weatherEffects().discGain()*world->underwaterScale()); /* 0.3.198 (rain): the discs, glare and veil follow the weather */
                celestialDiscs->setSkyLayers(skyLayers.texture(frame));
                const bool forever=NorthlightQuality::foreverCelestial(world->surfaceSettings());
                celestialDiscs->render(target,depthTex,waterMask,width,height,world->legacyFogParameters(),worldMinDepth,worldMaxDepth,nearZ,farZ,projection,inverseView,sky,celestialGlowHue(),replacesWorldSkyBackground(),forever);
                world->renderMoonCloudSky(target,depthTex,width,height,worldMinDepth,worldMaxDepth,hdr.active,
                    sky.clockOnly&&sky.moonWeight>0&&!celestialDiscs->claimedClockBody(1,forever)?celestialDiscs->clockMoonTexture():nullptr,skyLayers.texture(frame));}
        };
        if(renderCelestialSky&&!hdr.active)renderCelestial(saved.targets[0]);
        gpuProfile->mark("CelestialDiscs");
        effectsBuckets.mark(Bucket::Celestial); /* discs, glare, the terrain mask prepare */
        auto copyScene=[&]{
            if(error(ext->StretchRect(saved.targets[0],nullptr,sceneSurface.get(),nullptr,D3DTEXF_NONE),"copy scene"))return false;
            if(atmosphereAudit)atmosphereAudit->image("scene-input-color",sceneSurface.get());
            monitor.mark("SceneCopy");
            return true;
        };
        // HDR contact AO reads depth only. SDR bloom needs the completed
        // surface colour, so defer both the copy and the contact pass together.
#ifdef NORTHLIGHT_WATER
        const bool deferSdrWater=finishSurface&&!hdr.active;
#else
        constexpr bool deferSdrWater=false;
#endif
        const bool deferScene=deferHdrWater||deferSdrWater;
        if(!deferScene&&!copyScene())return;
        effectState();
        if(normalsView){
            if(world)world->setModelNormals(modelNormals?modelNormals->texture():nullptr);
            diagnosticWorld=world&&world->render(saved.targets[0],depthTex,width,height,sceneFormat,nearZ,farZ,
                    worldMinDepth,worldMaxDepth,worldDebug,gpuProfile.get(),nullptr,scene.get());
            gpuProfile->mark("WorldNormalsView");
            applied=true;
            return;
        }
        const bool linearHdr=hdr.active&&debugMode==0&&worldDebug==0;
        bool neutralAOPending=false;
        auto effectError=[this](HRESULT hr,const char* stage){return error(hr,stage);};
        auto clearNeutralAO=[&]{return NorthlightContactAO::clearNeutral(ext,gpuProfile.get(),aoSurface,neutralAOPending,effectError);};
        float contact[4][4]={};
        const bool indirect=!(menuScene||(world&&world->screenReady())||ssaoView);
        NorthlightEffectRegisters::contactRows({width,height,scaleX,scaleY,nearZ,farZ,worldMinDepth,worldMaxDepth},
            ssaoView&&aoStrength<=0.f?NorthlightEffectRegisters::contactStrength(100):aoStrength,
            indirect?NorthlightEffectRegisters::ContactBounce:0.f,aoRadius,contact);
        contact[2][0]=ssaoView?0.f:NorthlightEffectRegisters::ContactBloom;
        contact[2][2]=ssaoView?1.f:float(debugMode);
        float waterFlags[]={waterMask?1.f:0.f,0,0,0};
        auto bindLegacyFog=[&]{
            auto nativeFog=world?world->legacyFogConstants():NorthlightLegacyFog::Constants{};
            nativeFog.parameters[0]*=fogForward; // Position() reconstructs positive view distance.
            ext->SetPixelShaderConstantF(5,nativeFog.parameters,1);ext->SetPixelShaderConstantF(6,nativeFog.color,1);
        };
        auto bindEffects=[&](IDirect3DTexture9* ambient){
            ext->SetPixelShaderConstantF(4,waterFlags,1);ext->SetTexture(3,waterMask);
            ext->SetPixelShaderConstantF(0,contact[0],4);
            bindLegacyFog();
            ext->SetTexture(0,scene.get()); ext->SetTexture(1,depthTex); ext->SetTexture(2,ambient);
        };
        // A folded SDR frame still needs the weighted bloom in ambient.rgb.
        // HDR has its own decoder and the diagnostic passes retain their inputs.
        const bool neutralLegacy=!linearHdr&&!fold&&!ssaoView&&!gpuDiagnosticFrame&&!frameParity.pending()&&
            NorthlightEffectRegisters::contactInput(contactAO,debugMode)==NorthlightEffectRegisters::ContactInput::Neutral;
        if(neutralLegacy&&!compositeNeutralPS&&!compositeNeutralRefused&&
           FAILED(ext->CreatePixelShader(kCompositeNeutralShader,&compositeNeutralPS))){
            drop(compositeNeutralPS);compositeNeutralRefused=true;
        }
        const bool skipAmbient=neutralLegacy&&compositeNeutralPS;
        auto renderContact=[&]{
            bindEffects(nullptr);
            if(skipAmbient)return true;
            return NorthlightContactAO::render<CpuScope>(ext,gpuProfile.get(),effectsBuckets,
                {scene.get(),ao,aoRaw,waterMask,aoSurface,aoRawSurface},
                {aoPS,aoOnlyPS,ssaoView?aoPS:aoContactBloomPS,contactBloomPS,aoBlurPS,aoBlurNoWaterPS},
                {width,height,ssaoView?0u:aoMethod,ssaoView||contactAO,linearHdr,fold,cpuFrequency.QuadPart>0,contact[1][3],contact[2][0]},
                {neutralAOPending,aoActorUsed,diagnosticAoRaw,diagnosticAo,cpuAOBlur},effectError,
                [this](unsigned w,unsigned h,bool viewport){return quad(w,h,viewport);},
                [this,ssaoView](bool alphaOnly)->NorthlightContactAO::Actor{
                    if(ssaoView)return {};
                    auto* texture=aoActorOn?aoActorMask->textureForDepth(worldDepth):nullptr;
                    if(texture&&aoActorShaders(alphaOnly))return {texture,aoActorPreparePS,alphaOnly?aoActorAlphaPS:aoActorPS};
                    return {};
                },[&]{
                    NorthlightEffectCoverage::Capture::bind(ext,ssaoView?nullptr:effectCoverage.aoTexture(ext,saved.targets[0]));
                    bindLegacyFog();
                });
        };
        if(!deferSdrWater&&!renderContact())return;
        // 0.3.174 FOLD: with a ready world and no effect debug view, WorldComposite applies the
        // AO and bloom (AOContactBloom: bloom rgb, AO alpha) to the scene copy itself, so the
        // full-resolution composite and the world's colour copy are skipped. LEGACY (any other
        // frame) keeps the composite before the world, exactly as before.
        /* 0.3.212 (task 32): this frame's name marks: the composite quads draw with the world depth-stencil bound and reject marked pixels; no marks, or the feature off: exactly the old calls */
        const bool maskOn=nameMask.armed()&&nameMask.hasMarks()&&maskStencil&&worldDepth&&worldDebug==0;nameMask.composited=maskOn;
        IDirect3DSurface9* outputTarget=linearHdr?hdrPresentBack:saved.targets[0];
        NorthlightWorldAppearance::Stage stagedGrade{};
        if(linearHdr)hdrFrameSettings=effectiveHdrSettings();
        const bool inlineHdrBase=linearHdr&&!deferHdrWater&&!hdrWaterShaded&&!hdrWaterFinalized&&fold&&!maskOn&&!renderCelestialSky&&hdrFrameSettings.legacyExpansion==0&&
            (sceneFormat==D3DFMT_A8R8G8B8||sceneFormat==D3DFMT_X8R8G8B8||sceneFormat==D3DFMT_A16B16G16R16F);
        auto decodeHdr=[&]{
            struct HdrSkyAudit{NorthlightLightingCapture::Capture* capture;bool drew=false;} skyAudit{atmosphereAudit?&*atmosphereAudit:nullptr};
            const auto recordSky=+[](void* context,HRESULT draw,IDirect3DSurface9* source){
                auto& audit=*static_cast<HdrSkyAudit*>(context);
                audit.capture->bindings("HdrDecodeWorldSky",3u,draw,source);audit.drew=true;
            };
            if(error(hdrFrame.prepareLegacy(ext,scene.get(),hdrDecodeDepth,hdrSkyValid&&!hdrSkyOccluded?hdrSkyTarget():nullptr,width,height,worldMinDepth,worldMaxDepth,hdrFrameSettings,&stateBlocks,!inlineHdrBase,
                   atmosphereAudit?recordSky:nullptr,&skyAudit),"HDR legacy decode"))return false;
            if(atmosphereAudit&&!skyAudit.drew)atmosphereAudit->bindingSkip("HdrDecodeWorldSky",hdrSkyValid?"no-sky-decode-draw":"no-captured-sky");
            gpuProfile->mark("HDRBase");
            if(renderCelestialSky){renderCelestial(hdrFrame.surface());gpuProfile->mark("HDRCelestial");}
            hdrLegacyPrepared=true;
            if(maskOn){
                IDirect3DSurface9* markedDepth=nullptr;
#if defined(_WIN32) && !defined(_WIN64)
                // World and the folded legacy fallback replace the zero-stencil
                // region. A warm appearance pass can grade directly from this
                // composition. No extra surface or second world pass is needed.
                if(!deferHdrWater&&backendX86Dxvk32&&hdr.dxvk&&hdr.stream&&fold&&world->canSeedHdr(width,height)&&
                   !nameMask.debug&&!frameMarkers&&!lightAudit&&!gpuDiagnosticFrame&&!frameParity.pending()&&worldDepthDescKnown&&
                   worldDepthDesc.Format==D3DFMT_D24S8&&worldDepthDesc.Width==width&&worldDepthDesc.Height==height&&
                   worldDepthDesc.MultiSampleType==D3DMULTISAMPLE_NONE&&hdr.logical.MultiSampleType==D3DMULTISAMPLE_NONE){
                    markedDepth=worldDepth;
                    stagedGrade=world->stageGrade(outputTarget,hdrFrame.copyShader());
                    if(stagedGrade.source)outputTarget=stagedGrade.source;
                }
#endif
                if(error(hdrFrame.copyBase(ext,outputTarget,&stateBlocks,markedDepth),"HDR base"))return false;
            }
            return true;
        };
        if(linearHdr){
            if(deferHdrWater){
                // Reserve the linear target for the world without decoding
                // the scene or resolving the captured sky prematurely.
                if(error(hdrFrame.prepareLegacy(ext,scene.get(),hdrDecodeDepth,nullptr,width,height,worldMinDepth,worldMaxDepth,
                    hdrFrameSettings,&stateBlocks,false),"HDR water targets"))return;
            }else if(!decodeHdr())return;
        }else if(atmosphereAudit)atmosphereAudit->bindingSkip("HdrDecodeWorldSky","sdr-frame");
        auto legacyComposite=[&]{
            if (error(ext->SetRenderTarget(0,outputTarget),"composition render target")) return false;
            if(linearHdr){if(error(hdrFrame.bindLegacyComposite(ext,scene.get(),depthTex,ao,worldMinDepth,worldMaxDepth,nearZ,farZ),"HDR fallback composite"))return false;}
            else if(skipAmbient)ext->SetPixelShader(compositeNeutralPS);
            else{ext->SetTexture(2,ao); ext->SetPixelShader(compositePS);}
            NorthlightEffectCoverage::Capture::bind(ext,coverage,effectCoverage.hasEmission());
            {NameMaskCompositeBind mask(ext,maskOn?worldDepth:nullptr); /* 0.3.212 (task 32): the same bind as WorldComposite */
             if (error(quad(width,height),"composition pass")) return false;}
            gpuProfile->mark("AOComposite");effectsBuckets.mark(Bucket::Composite);return true;
        };
        if(ssaoView){
            diagnosticWorld=legacyComposite();
            if(diagnosticWorld&&world)world->render(outputTarget,depthTex,width,height,sceneFormat,nearZ,farZ,
                    worldMinDepth,worldMaxDepth,worldDebug,gpuProfile.get(),waterMask);
            applied=true;
            return;
        }
        if(!fold&&!legacyComposite())return;
        if(world&&debugMode==0){
            auroraSources.end();
            traceWorld=0;
            world->setMaterialDetail(autoBump?autoBump->texture():nullptr,autoBump?autoBump->gain():0.f,autoBump?autoBump->distance():48.f,autoBump?autoBump->occlusionTexture():nullptr,autoBump?autoBump->occlusionDistance():8.f,autoBump&&autoBump->active()&&autoBump->hasCaptureResources(),autoBump&&autoBump->capturedFoliage());
            world->setModelNormals(modelNormals?modelNormals->texture():nullptr,modelNormals&&modelNormals->usedSampleGrid());
            // Partial glyph coverage protects the text without cutting a hole
            // in the fog behind its antialiased edges. Keep the stencil for
            // unsupported draws and for the later weather/appearance passes.
            world->setNameMask(maskOn&&(!resolvedAlpha||nameMask.alphaCaptureMissed)?worldDepth:nullptr);
            submitSceneBeforeEffects(SceneBoundary::Lighting);
            auto supplyCoverage=[&]{
                auto* rain=packRainForeground(rainMaskTex,rainColorTex,scene.get(),coverage,effectCoverage.hasEmission(),linearHdr);
                world->setEffectCoverage(rain?rain:coverage,rain||effectCoverage.hasEmission());
            };
            if(!deferScene)supplyCoverage();
#ifdef NORTHLIGHT_WATER
            bool hdrWaterAttempted=false,hdrWaterReady=false;
            std::function<bool(const WaterHostCausticResources*,IDirect3DTexture9*&)> prepareHdrWater;
            if(deferScene)prepareHdrWater=[&](const WaterHostCausticResources* shadows,
                                                             IDirect3DTexture9*& diffuse){
                hdrWaterAttempted=true;
                SavedState shadowState(ext,&stateBlocks);
                if(!shadowState.ok)return false;
                if(finishSurface)finishSurface(shadows);
                diffuse=waterDiffuse;
                if(deferHdrWater)finishHdrWater(shadows);
                if(FAILED(ext->SetTexture(0,nullptr))||!copyScene())return false;
                if(deferSdrWater){
                    // The shadow pass left its render state bound. SDR always
                    // writes the fold AO texture, even with contact AO disabled.
                    effectState();
                    if(!renderContact())return false;
                }else if(!decodeHdr())return false;
                supplyCoverage();
                hdrWaterReady=shadowState.restore();
                return hdrWaterReady;
            };
#endif
            world->setPrelitMask(prelitMarks&&maskStencil&&!nameMask.disabled&&worldDebug==0?worldDepth:nullptr);
            world->setAuthoredMask(authoredMarks&&maskStencil&&!nameMask.disabled&&worldDebug==0?worldDepth:nullptr,roomLevels);
            world->setUnlitMask(unlitMarks&&maskStencil&&!nameMask.disabled&&worldDebug==0?worldDepth:nullptr); /* 0.3.212 (task 32) */
            // Expanded HDR can omit the FP16 world/material intermediate on
            // verified DXVK 3.1.1 and 3.2. DXVK 2 regresses with MSAA; retain its guard.
            const bool hdrMaterialCombine=hdrFrameSettings.legacyExpansion==0||backendHdrExpandedMaterial;
            // This is the terminal world pass inside saved. Fallback and later
            // celestial/mask passes bind their own state; saved restores the game.
            const bool rendered=world->render(outputTarget,depthTex,width,height,sceneFormat,nearZ,farZ,worldMinDepth,worldMaxDepth,worldDebug,gpuProfile.get(),waterMask,fold?scene.get():nullptr,fold&&!neutralAOPending?ao:nullptr,frame,linearHdr?(inlineHdrBase&&!hdrSkyValid?scene.get():hdrFrame.texture()):nullptr,inlineHdrBase&&!hdrSkyValid,hdrMaterialCombine,inlineHdrBase&&hdrSkyValid,!contactAO,&saved,lightAudit,waterDiffuse
#ifdef NORTHLIGHT_WATER
                ,prepareHdrWater
#endif
                ,hdrFrameSettings.lightBoost);
            diagnosticWorld=rendered;
#ifdef NORTHLIGHT_WATER
            // A world skip before the callback still needs an encoded water
            // draw and a decoded base for the folded legacy fallback.
            if(prepareHdrWater&&!(hdrWaterAttempted?hdrWaterReady:prepareHdrWater(nullptr,waterDiffuse)))return;
            if(rendered&&worldDebug==0&&cooperativeWaterEnabled&&cooperativeWater.Current()&&worldDepth&&
               (!underwaterShadows||!hdr.active)&&world->causticShadows(bounce)){
                if(underwaterShadows||bedShadows)sdrShadows=&bounce;
                if(!underwaterShadows){
                    bounce.base={sizeof(bounce),depthTex,worldDepth,waterMask};
                    bounce.target=outputTarget;bounce.effects=coverage;bounce.emission=effectCoverage.hasEmission();
                    bounce.rainMask=rainMaskTex;bounce.nameStencil=maskOn?NorthlightNameStencil::kBit:0;
                    if(cooperativeWater.CausticBounce(bounce))gpuProfile->mark("TideglassCausticBounce");
                }
            }
#endif
            if(world->diagnosticCaptureInLastRender()){
                gpuDiagnosticFrame=true;
                logf("WORLD GPU_DIAGNOSTIC_FRAME rendererFrame=%u device=%ld worldRendered=%u hdrSky=%u hdrInlineBase=%u excludeFromFps=1",frame,diagnosticId,unsigned(rendered),unsigned(hdrSkyValid),unsigned(inlineHdrBase));
            }
            if(!rendered){
                if(++worldSkippedFrames<=8||(worldSkippedFrames%120==0&&diagnostics()))
                    logf("WORLD skipped frame=%u tick=%lu context=%d ready=%d count=%u reason=%s",frame,(unsigned long)GetTickCount(),world->hasContext(),world->ready(),worldSkippedFrames,world->lastSkipReason());
                worldSkipLast=world->lastSkipReason();if(!worldSkipRun++){worldSkipStart=GetTickCount();worldSkipFirst=worldSkipLast;
                    if(worldSkipEpisodes<32||diagnostics())logf("WORLD skip episode begin reason=%s",worldSkipFirst);}
            }else if(traceWorld=1,(worldDrawSeen?0:(worldDrawSeen=true,worldDrawFrame=frame,0)),(frameMarkers?frameMarker(0,frame):void()),worldSkipRun){
                if(++worldSkipEpisodes<=32||diagnostics())logf("WORLD skip episode reason=%s last=%s frames=%u ms=%lu",worldSkipFirst,worldSkipLast,worldSkipRun,(unsigned long)(GetTickCount()-worldSkipStart));
                worldSkipRun=0;
            }
            // A folded frame the world did not composite (skipped or failed; it left the target
            // untouched): re-establish the effect state it changed, then the legacy composite.
            if(fold&&!world->composited){
                if(inlineHdrBase&&error(hdrFrame.prepareLegacy(ext,scene.get(),depthTex,hdrSkyValid?hdrFrame.surface():nullptr,width,height,worldMinDepth,worldMaxDepth,hdrFrameSettings,&stateBlocks),"HDR fallback decode"))return;
                effectState();
                if(neutralAOPending&&!clearNeutralAO())return;
                bindEffects(ao);if(!legacyComposite())return;
            }
        }
        if(renderDiscs){
            const auto& haze=world->horizonHazeConstants();
            // HDR bloom spreads the visible linear source. The old SDR veil
            // would add a second, amplified halo directly over geometry.
            if(!linearHdr)celestialDiscs->renderVeil(outputTarget,NorthlightCelestialGlow::hazeAtSun(haze.haze[3],haze.shape[2],sunElevation),world->skyTransmittance());
            gpuProfile->mark("CelestialVeil");effectsBuckets.mark(Bucket::Veil);
        }
#ifdef NORTHLIGHT_WATER
        // A mask in the world composite does not prove that Tideglass shaded
        // water. Report the SDR outcome after deferred composition as well.
        static const bool stressWater=std::getenv("NORTHLIGHT_STRESS_ROUTE")!=nullptr;
        const bool sampleWater=stressWater&&!hdr.active&&frame%8==0;
        const bool currentWater=!hdr.active&&cooperativeWater.Current();
        bool waterFinalDraw=false;
        if(currentWater){
            const DWORD waterNameStencil=maskOn?NorthlightNameStencil::kBit:0;
            const bool deferredLayers=liquidMask&&!liquidShaded&&(rainMaskTex||liquidForeground);
            const bool keepRain=deferredLayers&&!rainColorTex&&snapshotTideglassRain(outputTarget,rainMaskTex);
            const bool tideglassDrawn=cooperativeWater.WorldDone(worldDepth,outputTarget,depthTex,&saved.viewport,waterNameStencil,sdrShadows,false,nullptr,&shoreMasks);
            waterFinalDraw=tideglassDrawn;
            WaterHostSurfaceStatus status{};
            if(deferredLayers&&cooperativeWater.SurfaceStatus(status)&&status.outcome==WaterHostSurfaceShaded){
                restoreTideglassLayers(outputTarget,liquidForeground,liquidMask,
                                       rainMaskTex,liquidMask,rainColorTex,keepRain,waterNameStencil);
            }
#ifdef _WIN64
            if(tideglassDrawn&&tideglassSubmerged())reportTideglassFeature(8,"underwater view drawn");
            reportTideglassSurface();
#endif
            if(tideglassDrawn)gpuProfile->mark("Tideglass");
        }
        if(sampleWater){
            WaterHostSurfaceStatus surfaceStatus{};
            const bool shaded=liquidShaded||(currentWater&&cooperativeWater.SurfaceStatus(surfaceStatus)&&
                surfaceStatus.outcome==WaterHostSurfaceShaded);
            WaterHostDrawStatus draws{};
            const bool known=currentWater&&cooperativeWater.DrawStatus(draws);
            logf("STRESS_WATER frame=%u current=%u shaded=%u finalDraw=%u halfCaps=%u drawStatus=%u underwater=%u reflection=%u",
                unsigned(frame),unsigned(currentWater),unsigned(shaded),unsigned(waterFinalDraw),unsigned(memoryGuard.capsHalved()),
                unsigned(known),unsigned(draws.underwater),unsigned(draws.reflection));
        }
#endif
        if(stagedGrade.source)outputTarget=hdrPresentBack;
        if(world&&debugMode==0&&worldDebug==0&&world->gradeScene(outputTarget,maskOn?worldDepth:nullptr,linearHdr,
             [&]{effectState();},[&]{return quad(width,height);},stagedGrade))
            gpuProfile->mark("WorldAppearance");
        else if(stagedGrade.source&&error(stagedGrade.restore(ext,outputTarget),"HDR ungraded fallback"))return;
        if(linearHdr&&maskOn&&debugMode==0&&!nameMask.debug&&coverage&&effectCoverage.hasEmission()&&
           drawHdrNameContrast(outputTarget,scene.get(),coverage))
            gpuProfile->mark("HDRNameContrast");
        if(surface&&world&&world->hasContext()&&!world->isMenu()&&projectionValid&&world->underwaterScale()>=.9f&&
           !debugMode&&!worldDebug&&!normalsView&&!ssaoView&&!nameMask.debug){
            auto heat=world->heatShimmer(width,height,nearZ,farZ,worldMinDepth,worldMaxDepth,float(surfaceTime),lavaMask!=nullptr);
            if(surface->shimmer(outputTarget,linearHdr?hdrFrame.texture():scene.get(),linearHdr?hdrFrame.surface():sceneSurface.get(),
                                depthTex,coverage,effectCoverage.hasEmission(),lavaMask,maskOn?worldDepth:nullptr,heat))
                gpuProfile->mark("HeatShimmer");
        }
        if(maskOn&&nameMask.debug)nameMaskDebugView(outputTarget); /* 0.3.212 (task 32): the last effect pass, the mask itself */
        hdrSceneReady=linearHdr;
        if(atmosphereAudit){
            if(linearHdr&&frameParity.finalAuditFrame(frame))
                atmosphereAudit->image("hdr-after-world",outputTarget);
            atmosphereAudit->finish(true);
        }
        applied = true; ++appliedFrames;
        if (appliedFrames==1) logf("FIRST EFFECT FRAME: near=%.5f far=%.2f scale=%.4f,%.4f depthRange=%.9g..%.9g (before UI)",nearZ,farZ,scaleX,scaleY,worldMinDepth,worldMaxDepth);
    }
