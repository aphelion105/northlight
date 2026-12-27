// Coordinates the single native submission and its capture and replay adapters.
    template<class Capture,class Draw> HRESULT drawHook(D3DPRIMITIVETYPE t,UINT count,Capture capture,Draw draw,bool* nativeSky=nullptr,bool* skyCaptured=nullptr,
                                                       [[maybe_unused]] const NorthlightAutoDisplacement::Args* geometry=nullptr,bool* spellDeferred=nullptr){
#ifdef NORTHLIGHT_WATER
        cooperativeSurfaceDraw=WaterHostLiquidUnknown;
        cooperativeDrawArgs=geometry;
#endif
        checkCameraDepthOrder();
        skyPlanet.clear();
        questMarkerDraw=false;
        auroraDrawProven=false;auroraDrawScale={};auroraDrawIntensity=1;
        const HRESULT resumed=hdrResumeWorld();if(FAILED(resumed))return resumed;
        if(!enabled&&!failed&&!hdr.active&&worldDebug==0&&!diagnostics()){++drawCalls;if(uiDrawDiagnostic.left)captureUiDraw();return draw();}
        if(gpuScene&&!gpuScene->native.currentFrame(frame)){ExtensionDevice::RawScope raw(*ext);gpuScene->setFrame(frame);}
        if(autoBump)autoBump->beginDraw();
        struct MaterialDrawScope {
            NorthlightAutoBump* material;
            ~MaterialDrawScope(){if(material)material->endNativeMaterialDraw();}
        } materialDraw{autoBump.get()};
        bool claimed=false,rainBlend=false,mist=false,nativeRain=false;
        auto nativeDraw=[&]{
            if(autoBump)autoBump->beforeNativeDraw();
            if(uiDrawDiagnostic.left&&!claimed&&!mist&&!nativeRain)captureUiDraw();
            return nativeEffectDraw(nativeRain,[&]{return aoActorNativeDraw(draw);});
        };
        bool linearSky=false;
        if(hdr.active)extensionWork("HDR sky preparation",[&]{linearSky=hdrSkyAdmission();});
        if(nativeSky)*nativeSky=linearSky;
        // 0.3.198 (rain): the whole per-draw cost of weather detection, before any other work and in both gate paths: one pointer comparison.
        if(weatherDetect.hot&&mirrorState.textureKnown[0]&&mirrorState.textures[0]==weatherDetect.hot){weatherSample.primitives+=count;++weatherSample.draws;nativeRain=weatherDetect.hotKind==NorthlightWeather::Kind::Rain;rainBlend=nativeRain&&world&&world->rainBlendSetting();} /* 0.3.199 (rain): counted after applied too (the rest of the rain); 0.3.202: no boundary here, the effects run at the UI again */
        else if(weatherDetect.mistArmed)mist=mistDraw(count); /* 0.3.199 (rain mist): a mist puff in rain is skipped; unarmed, one bool test */
        if(!skyBandSeen&&mirrorState.viewportKnown&&NorthlightWorldDrawDomain::classify(worldMinDepth,worldMaxDepth,mirrorState.viewport.MinZ,mirrorState.viewport.MaxZ)==NorthlightWorldDrawDomain::Band::Sky)skyBandSeen=true; /* Weather diagnostics: sky-band evidence, never an exposure or weather-state gate. */
        if(rainMrtBound&&!rainBlend)rainMrtUnbind(); /* 0.3.202 (rain mask MRT): every other draw (and all its capture/effect work) meets the game's targets only; dry frames one bool test */
        waterPending.valid=false; /* 0.3.214 (water MRT): set by this draw's captureWater only */
        if(water&&water->isMrtBound()&&(rainBlend||applied||!enabled||failed||!nextDrawIsWater()))rainMrtUnbind(); /* the water mask's target 1 stays bound across consecutive water draws only */
        NorthlightSkyComposition::Role skyRole=NorthlightSkyComposition::Role::Unknown;
        bool skyboxFlash=false;
        mirrorState.gate.noteFirst(mirrorState.gate.drawTid);
        dropTerrainShadowSwap();dropBlobFaint();
        const bool sky=count<=4&&drawGates.sky;
        bool opaquePacket=false;
        if(!frameDrawGates){
            extensionWork("draw capture/effects",[&]{prepareDrawImpl(capture,count);composeSkyBackground();});
            {CpuScope hooks(sampledHookTimer());
                extensionWork("native sky claim",[&]{skyLayersBefore(t,count,skyRole,skyboxFlash,claimed);if(!claimed)skyClaim(t,count,claimed);});
                if(!claimed&&blobFilterActive())extensionWork("blob shadow filter",[&]{blobFilter(count,claimed);});}
        }else{
            const char* stage="draw capture/effects";
            extensionWork(stage,[&]{
                prepareDrawImpl(capture,count);
                composeSkyBackground();
                opaquePacket=!linearSky&&opaqueWorldPacket(t,sky,mist||rainBlend||nativeRain);
                if(opaquePacket)return;
                CpuScope hooks(sampledHookTimer());
                stage="skybox cloud order";skyLayersBefore(t,count,skyRole,skyboxFlash,claimed);
                if(sky&&!claimed){stage="native sky claim";skyClaim(t,count,claimed);}
                if(!claimed&&drawGates.blob){stage="blob shadow filter";if(blobFilterActive())blobFilter(count,claimed);}
            });
        }
#ifndef NORTHLIGHT_NATIVE_GX
        if(skyRole==NorthlightSkyComposition::Role::Planet)
            extensionWork("skybox planet scale",[&]{prepareSkyPlanet();});
#endif
        if(skyRole==NorthlightSkyComposition::Role::Celestial){
            extensionWork("skybox celestial ownership",[&]{if(!claimed)claimed=celestialDiscs->claimSkyArtwork();});
            skyRole=NorthlightSkyComposition::Role::Unknown;
        }
        if(!claimed&&!mist&&!nativeRain&&skyRole==NorthlightSkyComposition::Role::Unknown)
            extensionWork("world quest marker",[&]{questMarkerDraw=worldQuestMarker(count);});
        if(opaquePacket&&!failed){
            // Spell hazards and the name/receiver stencil still see the draw.
            if(spellOn&&spellGate()&&spellDraw(false,false)){
                if(spellDeferred)*spellDeferred=true;
                return D3D_OK;
            }
#ifndef NORTHLIGHT_REPLAY_STAND
            HRESULT result;
            if(geometry&&geometry->draw.indexed&&resumeActorStencil(draw,result))return result;
#endif
            return nameMaskDraw(false,false,nativeDraw);
        }
        NorthlightParticleCapture::Prepared particle;
        const bool particleSkipped=claimed||mist||rainBlend||blobOriginal||shadowSwapOriginal;
        const bool skyFlashCaptured=!particleSkipped&&captureSkyFlash(skyboxFlash,draw);
        if(!skyFlashCaptured&&mayPrepareParticleDraw(t,count,particleSkipped))extensionWork("particle light capture",[&]{particle=prepareParticleDraw(particleSkipped);});
        if(spellOn&&spellGate()&&spellDraw(claimed||mist||blobOriginal||shadowSwapOriginal,rainBlend||mist)){
            if(spellDeferred)*spellDeferred=true;
            submitParticleDraw(particle,true,true);return D3D_OK;
        }
        skyLayersReplay(skyRole,!claimed&&!mist,draw);
        auto submit=[&]{return waterMrtDraw(nativeDraw,[&]{return nameMaskDraw(rainBlend,claimed||mist,nativeDraw);});};
#ifdef NORTHLIGHT_WATER
        const HRESULT hr=cooperativeWaterEnabled
            ? cooperativeSurface(t,geometry?geometry->stride:0,particleSkipped,submit) : submit();
        // A pending spell batch can drain just before the first water draw.
        // Only later native submissions and early drains belong over the water.
        if(SUCCEEDED(hr)&&drawWaterVS&&cooperativeWater.Liquid())tideglassWaterDrawn=true;
#else
        const HRESULT hr=submit();
#endif
        if(SUCCEEDED(hr))hdrReplaySky(linearSky,claimed||mist||(skyCaptured&&*skyCaptured),draw);
        if(FAILED(hr)&&skyRole!=NorthlightSkyComposition::Role::Unknown)skyLayers.invalidate();
        submitParticleDraw(particle,SUCCEEDED(hr)&&!claimed&&!mist&&!blobOriginal&&!shadowSwapOriginal,false);
        if((!frameDrawGates||sky)&&!claimed){CpuScope hooks(sampledHookTimer());extensionWork("native sky observation",[&]{skyObserve(hr,t,count);});}
        return hr;
    }
