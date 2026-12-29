#ifdef NORTHLIGHT_WATER
    IDirect3DTexture9 *tideglassMask=nullptr,*tideglassBaseline=nullptr;
    IDirect3DPixelShader9* tideglassForegroundPS=nullptr,*tideglassLitForegroundPS=nullptr;
    IDirect3DSurface9* tideglassBaselineTarget=nullptr;
    bool tideglassWaterDrawn=false,tideglassOverlayDrawn=false;
#ifndef _WIN64
    bool tideglassScalarReported=false;
#endif
    IDirect3DTexture9* waterLayerCoverage=nullptr; // borrowed from the current coverage plane
    // On classic MSAA the auxiliary MRTs are unsafe. Save one resolved
    // colour copy before the first post-liquid overlay, on the GPU only.
    void captureTideglassBaseline(){
        if(tideglassBaselineTarget||!worldDepthDescKnown||!worldDepthDesc.MultiSampleType||
           NorthlightBackend::isPackagedDxvk(selectedBackend))return;
        IDirect3DSurface9 *target=nullptr,*copy=nullptr;
        if(FAILED(ext->GetRenderTarget(0,&target))||!target)return;
        D3DSURFACE_DESC desc{},existing{};
        if(SUCCEEDED(target->GetDesc(&desc))&&desc.MultiSampleType&&desc.Width==width&&desc.Height==height){
            if(tideglassBaseline&&(FAILED(tideglassBaseline->GetLevelDesc(0,&existing))||
               desc.Width!=existing.Width||desc.Height!=existing.Height||desc.Format!=existing.Format))drop(tideglassBaseline);
            if(!tideglassBaseline)ext->CreateTexture(width,height,1,D3DUSAGE_RENDERTARGET,desc.Format,
                                                    D3DPOOL_DEFAULT,&tideglassBaseline,nullptr);
            if(tideglassBaseline&&SUCCEEDED(tideglassBaseline->GetSurfaceLevel(0,&copy))&&
               SUCCEEDED(ext->StretchRect(target,nullptr,copy,nullptr,D3DTEXF_NONE)))
                tideglassBaselineTarget=std::exchange(target,nullptr);
        }
        drop(copy);drop(target);
    }
    IDirect3DSurface9* tideglassMaskSurface=nullptr;
    IDirect3DPixelShader9 *tideglassMaskPS=nullptr,*tideglassRainPS=nullptr;
#ifdef _WIN64
    bool tideglassSurfaceLogged=false;
    unsigned tideglassSpecialLogged=0;
    unsigned directTideglassFrame=~0u;
    NorthlightTideglassX64::Inputs directTideglass;
    NorthlightTideglassX64::Wakes tideglassWakes;
    NorthlightTideglassX64::Transports tideglassTransports;
    const NorthlightTideglassX64::Inputs& tideglassInputs(){
        if(streamStats){
            static const NorthlightTideglassX64::Inputs empty;
            const auto* snapshot=NorthlightStream::activeSnapshot;
            return snapshot&&snapshot->water64?*snapshot->water64:empty;
        }
        if(directTideglassFrame!=frame){
            directTideglass={};captureTideglass64(directTideglass);directTideglassFrame=frame;
        }
        return directTideglass;
    }
    bool tideglassSubmerged(){
        if(!cooperativeWaterEnabled)return false;
        const auto camera=tideglassInputs().camera;
        return camera==WaterHostLiquidWater||camera==WaterHostLiquidSlime;
    }
    void reportTideglassFeature(unsigned bit,const char* feature){
        if(tideglassSpecialLogged&bit)return;
        tideglassSpecialLogged|=bit;
        logf("TIDEGLASS x64 %s frame=%u hdr=%u stream=%u",feature,frame,unsigned(hdr.active),unsigned(streamStats!=nullptr));
    }
    unsigned tideglassTransportLogs=0,tideglassTransportLogged=0;
    // Where transports drop out before reaching the core: every 5 s while either source has transports, else every minute.
    void reportTideglassTransports(const NorthlightTideglassX64::Inputs& inputs,unsigned now,const WaterHostWorldFrame& frame){
        if(tideglassTransportLogs&&(tideglassTransportLogs>=240||now-tideglassTransportLogged<(inputs.shipCount?5000u:60000u)))return;
        ++tideglassTransportLogs;tideglassTransportLogged=now;
        const auto& stats=tideglassTransports.stats;
        logf("TIDEGLASS x64 transports layout=0x%x ships=%u known=%u posed=%u tracked=%u moving=%u in_range=%u emitted=%u nearest=%.0f display=%u",
             inputs.layout,inputs.shipCount,inputs.knownTransports,stats.posed,stats.tracked,stats.moving,stats.inRange,
             frame.reflectionObjectCount,double(stats.nearest),stats.display);
    }
    void reportTideglassSurface(){
        if(tideglassSurfaceLogged)return;
        WaterHostSurfaceStatus status{};
        if(cooperativeWater.SurfaceStatus(status)&&status.outcome==WaterHostSurfaceShaded){
            tideglassSurfaceLogged=true;
            logf("TIDEGLASS x64 water surface shaded frame=%u hdr=%u stream=%u",frame,unsigned(hdr.active),unsigned(streamStats!=nullptr));
        }
    }
#endif

    void supplyTideglassEnvironment(){
        bool wantsLamps=false;
        if(!world)return;
        float gain[2];
        if(world->tideglassCloudLight(gain))cooperativeWater.CausticLight(gain);
        if(!cooperativeWater.WantsEnvironment(wantsLamps))return;
        WaterEnvironmentValues values{};
        WaterLampSamples lamps{};
        if(world->tideglassEnvironment(values,lamps,wantsLamps,farZ,hdr.active?hdr.settings.lightBoost:0.f))
            cooperativeWater.Environment(values,nullptr,0.f,lamps);
    }

    bool legacyTideglassTarget(){
        IDirect3DSurface9* target=nullptr;
        if(ext->peekRenderTarget(0,target))return target==hdrWorldBack();
        const bool legacy=SUCCEEDED(ext->GetRenderTarget(0,&target))&&target==hdrWorldBack();
        drop(target);
        return legacy;
    }
    bool preparePuddles(WaterHostPuddleResources& out){
        if(!world||!world->hasContext()||menuScene||world->isMenu()||!terrain||!worldDepth||waterSurfacePaused())return false;
        const auto& map=world->tideglassMap();
        const auto& weather=world->weather();
        const float rain=puddleSettings.testRain>=0?puddleSettings.testRain:
            weather.kind==NorthlightWeather::Kind::Rain?weather.intensity:0.f;
        if(map.empty()||!puddleWetness.advanceOnce(frame,map,GetTickCount64(),rain,
                puddleSettings.fillSeconds,puddleSettings.drySeconds))return false;
        if(puddleSettings.strength<=0||puddleWetness.value()<=0){
#ifdef _WIN64
            puddleGround.reset();
#endif
            return false;
        }
        if(world->underwaterScale()<.99f||!world->supplementalWeatherOutdoors())return false;
#ifdef _WIN64
        float eye[3]{};
        const auto sceneBvh=world->tideglassTerrain(eye);
        if(tideglassInputs().camera!=WaterHostLiquidUnknown||
           !puddleGround.prepare(ext,map,eye,sceneBvh,out))return false;
#endif
        out.wetness=puddleWetness.value();
        out.rain=puddleWetness.rain();
        return true;
    }
    void releaseTideglassTargets(){
#ifdef _WIN64
        puddleGround.reset();
#endif
        drop(tideglassBaselineTarget);drop(tideglassBaseline);drop(tideglassForegroundPS);drop(tideglassLitForegroundPS);
        drop(tideglassMaskSurface);drop(tideglassMask);drop(tideglassMaskPS);drop(tideglassRainPS);
#ifdef _WIN64
        directTideglassFrame=~0u;
        tideglassWakes.reset();
        tideglassTransports.reset();
        waterInputs.reset();
#endif
    }
    IDirect3DTexture9* tideglassCoverage(IDirect3DTexture9* mask){
        D3DSURFACE_DESC desc{};
        if(!mask||FAILED(mask->GetLevelDesc(0,&desc)))return nullptr;
        if(desc.Format==D3DFMT_G32R32F)return mask;
        if(desc.Format!=D3DFMT_R32F)return nullptr;
#ifndef _WIN64
        // Audited DXVK 3 samples R32F as (R,1,1,1). The depth shader
        // reconstructs binary coverage in registers, avoiding a full-size RG target.
        if(backendX86Dxvk32&&cooperativeWater.SupportsScalarMask()){
            if(!tideglassScalarReported){
                logf("TIDEGLASS x86 scalar surface depth R32F %ux%u stream=%u",
                     desc.Width,desc.Height,unsigned(streamStats!=nullptr));
                tideglassScalarReported=true;
            }
            return mask;
        }
#endif
        D3DSURFACE_DESC existing{};
        if(tideglassMask&&(FAILED(tideglassMask->GetLevelDesc(0,&existing))||
           desc.Width!=existing.Width||desc.Height!=existing.Height)){
            drop(tideglassMaskSurface);drop(tideglassMask);
        }
        if(!tideglassMask){
            if(FAILED(ext->CreateTexture(desc.Width,desc.Height,1,D3DUSAGE_RENDERTARGET,D3DFMT_G32R32F,
                                        D3DPOOL_DEFAULT,&tideglassMask,nullptr)))return nullptr;
            if(FAILED(tideglassMask->GetSurfaceLevel(0,&tideglassMaskSurface))){
                drop(tideglassMask);return nullptr;
            }
        }
        if(!tideglassMaskPS&&FAILED(ext->CreatePixelShader(kTideglassCoverageShader,&tideglassMaskPS)))return nullptr;
        SavedState state(ext,&stateBlocks);
        if(!state.ok)return nullptr;
        effectState();
        const bool drew=SUCCEEDED(ext->SetRenderTarget(0,tideglassMaskSurface))&&
            SUCCEEDED(ext->SetTexture(0,mask))&&SUCCEEDED(ext->SetPixelShader(tideglassMaskPS))&&
            SUCCEEDED(quad(desc.Width,desc.Height));
        return state.restore()&&drew?tideglassMask:nullptr;
    }
    bool snapshotTideglassRain(IDirect3DSurface9* target,IDirect3DTexture9* coverage){
        return coverage&&SUCCEEDED(ext->StretchRect(target,nullptr,sceneSurface.get(),nullptr,D3DTEXF_NONE));
    }
    void restoreTideglassLayers(IDirect3DSurface9* target,IDirect3DTexture9* foreground,IDirect3DTexture9* water,
                                IDirect3DTexture9* coverage,IDirect3DTexture9* liquid,IDirect3DTexture9* color,
                                bool sceneSaved,DWORD nameStencil,bool surfaceOnly=false){
        // Native MSAA snapshots already include the rain. Restore those pixels
        // last, while the independent MRT foreground belongs under the rain.
        const bool compare=foreground&&!effectCoverage.hasEmission();
        if(!compare)restoreTideglassForeground(target,foreground,water,nameStencil);
        restoreTideglassRain(target,coverage,liquid,color,sceneSaved,nameStencil,surfaceOnly);
        if(compare)restoreTideglassForeground(target,foreground,water,nameStencil);
    }
    void restoreTideglassRain(IDirect3DSurface9* target,IDirect3DTexture9* coverage,IDirect3DTexture9* liquid,
                              IDirect3DTexture9* color,bool sceneSaved,DWORD nameStencil,bool surfaceOnly){
        if(!coverage||!liquid||(!color&&!sceneSaved)||
           (!tideglassRainPS&&FAILED(ext->CreatePixelShader(kTideglassRetainRainShader,&tideglassRainPS))))return;
        blendTideglassLayer(target,color?color:scene.get(),coverage,liquid,nullptr,tideglassRainPS,
                            nameStencil,color?1.f:0.f,surfaceOnly?1.f:0.f,0.f);
    }
    void restoreTideglassForeground(IDirect3DSurface9* target,IDirect3DTexture9* layer,IDirect3DTexture9* liquid,
                                     DWORD nameStencil){
        if(!layer||!liquid||!depthTex||farZ<=nearZ)return;
        const float scale=(worldMaxDepth-worldMinDepth)*farZ/(farZ-nearZ);
        const float mode=layer==tideglassBaseline?1.f:waterLayerCoverage?
            (effectCoverage.hasEmission()?3.f:4.f):effectCoverage.hasEmission()?0.f:2.f;
        auto& shader=mode>=3?tideglassLitForegroundPS:tideglassForegroundPS;
        if(!shader&&FAILED(ext->CreatePixelShader(mode>=3?kTideglassLitForegroundShader:kTideglassForegroundShader,&shader)))return;
        blendTideglassLayer(target,mode?scene.get():layer,depthTex,liquid,layer,shader,
                            nameStencil,worldMinDepth+scale,-nearZ*scale,mode);
    }
    void blendTideglassLayer(IDirect3DSurface9* target,IDirect3DTexture9* source,IDirect3DTexture9* mask,
                             IDirect3DTexture9* liquid,IDirect3DTexture9* layer,IDirect3DPixelShader9* shader,
                             DWORD nameStencil,float x,float y,float mode){
        SavedState state(ext,&stateBlocks);
        if(!state.ok)return;
        effectState();
        if(FAILED(ext->SetRenderTarget(0,target)))return;
        NameMaskCompositeBind protect(ext,nameStencil?worldDepth:nullptr);
        if(nameStencil&&!protect.bound)return;
        const float info[]={x,y,mode,0};
        if(FAILED(ext->SetPixelShaderConstantF(0,info,1))||
           FAILED(ext->SetTexture(0,source))||FAILED(ext->SetTexture(1,mask))||FAILED(ext->SetTexture(3,layer))||
           FAILED(ext->SetTexture(4,liquid))||
           (mode>=3&&FAILED(ext->SetTexture(2,waterLayerCoverage)))||
           FAILED(ext->SetPixelShader(shader))||
           FAILED(ext->SetRenderState(D3DRS_COLORWRITEENABLE,7))||
           FAILED(ext->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE))||
           FAILED(ext->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_ONE))||
           FAILED(ext->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA))||
           FAILED(ext->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD)))return;
        ext->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_POINT);
        ext->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_POINT);
        if(mode>=3){
            ext->SetSamplerState(2,D3DSAMP_MINFILTER,D3DTEXF_POINT);
            ext->SetSamplerState(2,D3DSAMP_MAGFILTER,D3DTEXF_POINT);
            ext->SetSamplerState(2,D3DSAMP_SRGBTEXTURE,FALSE);
        }
        ext->SetSamplerState(4,D3DSAMP_MINFILTER,D3DTEXF_POINT);
        ext->SetSamplerState(4,D3DSAMP_MAGFILTER,D3DTEXF_POINT);
        ext->SetSamplerState(4,D3DSAMP_MIPFILTER,D3DTEXF_NONE);
        ext->SetSamplerState(4,D3DSAMP_SRGBTEXTURE,FALSE);
        quad(width,height);
    }
    void prepareCooperativeWater(const D3DSURFACE_DESC& desc,const D3DVIEWPORT9& viewport,bool liquid=true) {
        if((hdr.active&&!legacyTideglassTarget())||!projectionValid||!world||menuScene||
           debugMode||worldDebug||waterSurfacePaused())return;
        if(!cooperativeWater.Attempted()){
#ifdef _WIN64
            // The renderer's world context comes from this frame's validated draw and camera.
            // In CommandStream mode this uses the context already built from the producer snapshot.
            if(fogForward<=0.f)return;
            WaterHostWorldFrame inputsFrame{};
            if(!world->tideglassFrame(inputsFrame))return;
            auto& values=inputsFrame.values;
            values.viewport=viewport;
            values.viewport.MinZ=worldMinDepth;
            values.viewport.MaxZ=worldMaxDepth;
            // Tideglass expects [-1,1] clip Z. D3D9 receives the same projection remapped to [0,1].
            const float extent=farZ-nearZ;
            values.glProjection[0]=scaleX;values.glProjection[5]=scaleY;
            values.glProjection[10]=1.f+2.f*nearZ/extent;
            values.glProjection[11]=1.f;
            values.glProjection[14]=-2.f*nearZ*(farZ/extent);
            const auto& inputs=tideglassInputs();
            values.cameraInWater=inputs.camera==WaterHostLiquidWater;
            values.cameraInSlime=inputs.camera==WaterHostLiquidSlime;
            if(values.cameraInWater||values.cameraInSlime){
                values.cameraWaterHeightKnown=1;
                values.cameraWaterHeight=values.cameraPosition[2]+inputs.depth;
            }
            const unsigned now=GetTickCount();
            waterInputs.supply(*world,inputsFrame,rootPath);
            if(values.splashCount)reportTideglassFeature(32,"native rain impacts accepted");
            if(values.moverCount)reportTideglassFeature(64,"unit contacts accepted");
            if(inputsFrame.ground.revision)reportTideglassFeature(128,"water depth and shore distances supplied");
            tideglassWakes.sample(inputs,now,values);
            tideglassTransports.sample(inputs,now,inputsFrame);
            reportTideglassTransports(inputs,now,inputsFrame);
            if(inputs.mapId>=0){
                inputsFrame.mapId=inputs.mapId;
                inputsFrame.zoneId=inputs.zoneId;
                inputsFrame.modelMilliseconds=inputs.modelMilliseconds;
            }
            if(inputs.skyPaletteKnown){
                inputsFrame.skyPaletteKnown=1;
                std::copy_n(inputs.skyPalette,6,inputsFrame.skyPalette);
            }
            const auto waterFrame=northlightWaterSettings.Module().Copy(inputsFrame);
#else
            const auto* snapshot=NorthlightStream::activeSnapshot;
            const auto waterFrame=SelectNorthlightWaterFrame(snapshot?&snapshot->waterFrame:nullptr,streamStats!=nullptr,
                                                       [&]{return captureNativeWater(viewport);});
#endif
            ExtensionDevice::RawScope raw(*ext);
            if(!cooperativeWater.Begin(ext,waterFrame))return;
#ifdef _WIN64
            if(values.boatCount)reportTideglassFeature(1,"wake tracks accepted");
            if(inputsFrame.reflectionObjectCount)reportTideglassFeature(16,"transport reflections supplied");
#endif
        }
        if(!liquid||!cooperativeWater.Current()||cooperativeWater.Liquid())return;
        rainMrtUnbind();
        ExtensionDevice::RawScope raw(*ext);
        SavedState saved(ext,&stateBlocks);
        if(saved.ok&&resources(desc.Width,desc.Height,desc.Format)){
            captured=false; // This snapshot belongs to the pre-liquid scene.
            if(resolveDepthInto(depthTex,false))cooperativeWater.BeforeLiquid(depthTex,worldDepth);
        }
    }
    WaterHostLiquidKind cooperativeSurfaceDraw=WaterHostLiquidUnknown;
    const NorthlightAutoDisplacement::Args* cooperativeDrawArgs=nullptr;
#ifndef _WIN64
    NorthlightLiquidBounds::Cache liquidCache;
#endif
    bool cooperativeLiquidBounds(){
        if(!cooperativeDrawArgs)return false;
        const auto& args=*cooperativeDrawArgs;
        const auto& draw=args.draw;
        const UINT count=LiquidDrawVertices(draw.topology,draw.primitives);
        const LiquidDraw liquidDraw{draw.base,draw.indexed?draw.minimum:draw.start,
            draw.indexed?draw.vertices:count,args.vertices,args.stride,draw.start,
            draw.indexed?count:0,args.indices,args.format};
        const auto read=[&]{return LiquidDrawBounds<NorthlightReplayCopies::Reader>(ext,liquidDraw,liquidBounds);};
#ifndef _WIN64
        // Native and packaged DXVK both publish VB/IB range revisions
        // at the replay position while the stream owns the mirror.
        if(NorthlightBackend::supportsStreamedDraws(selectedBackend)&&mirrorState.gate.exclusive.load(std::memory_order_relaxed))
            return liquidCache.bounds(mirrorState,liquidDraw,NorthlightTrackedBuffers::captureMetadata,liquidBounds,read);
#endif
        return read();
    }
    float liquidBounds[6]{};
    bool liquidBoundsKnown=false;
    int liquidRamp=-1;
#ifdef _WIN64
    bool tideglassMagmaShader(){
#ifdef NORTHLIGHT_NATIVE_GX
        unsigned id=0;
        const int bank=NorthlightNativeClient::liquidDraw(id);
        return bank==2||bank==3;
#else
        IDirect3DPixelShader9* pixel=nullptr;
        if(!ext->peekPixelShader(pixel)||!pixel)return false;
        const auto hash=psHashes.find(pixel);
        // Stock psLiquidMagma variants from the client archive. The shader is
        // shared by magma and slime. The native material bank decides which.
        return hash!=psHashes.end()&&
            (hash->second==UINT64_C(0x5ae01f3dfba83ace)||hash->second==UINT64_C(0x2965e7011e79b205));
#endif
    }
#endif
    WaterHostLiquidKind cooperativeLiquidKind(const D3DSURFACE_DESC& desc,const D3DVIEWPORT9& viewport){
#ifdef _WIN64
        const auto& inputs=tideglassInputs();
#ifdef NORTHLIGHT_NATIVE_GX
        unsigned id=0;
        const auto kind=NorthlightTideglassX64::liquidKind(NorthlightNativeClient::liquidDraw(id));
        const NorthlightTideglassX64::Material material{0,kind,kind==WaterHostLiquidMagma&&id==15?-2:-1};
#else
        IDirect3DBaseTexture9* texture=nullptr;
        if(!ext->peekTexture(0,texture)||!texture)return WaterHostLiquidUnknown;
        const auto material=inputs.material(reinterpret_cast<std::uintptr_t>(texture));
#endif
        if(material.kind==WaterHostLiquidUnknown||
           (material.kind==WaterHostLiquidMagma&&inputs.camera==WaterHostLiquidMagma))return WaterHostLiquidUnknown;
        prepareCooperativeWater(desc,viewport,false);
        if(!cooperativeWater.Current())return WaterHostLiquidUnknown;
        liquidBoundsKnown=cooperativeLiquidBounds();
        liquidRamp=material.ramp;
        return material.kind;
#else
        prepareCooperativeWater(desc,viewport,false);
        if(!cooperativeWater.Current())return WaterHostLiquidUnknown;
        for(DWORD stage=0;stage<8;++stage){
            IDirect3DBaseTexture9* texture=nullptr;
            if(FAILED(ext->GetTexture(stage,&texture)))return WaterHostLiquidUnknown;
            if(!texture)continue;
            const bool colour=texture->GetType()==D3DRTYPE_TEXTURE;
            liquidBoundsKnown=colour&&cooperativeLiquidBounds();
            const auto kind=colour
                ? cooperativeWater.ClassifyLiquid(texture,liquidBoundsKnown?liquidBounds:nullptr,&liquidRamp)
                : WaterHostLiquidUnknown;
            texture->Release();
            if(colour){
                cooperativeWater.ObserveLiquid(kind,liquidBoundsKnown?liquidBounds:nullptr);
                return kind;
            }
        }
        return WaterHostLiquidUnknown;
#endif
    }
    template<class Draw> HRESULT cooperativeSurface(D3DPRIMITIVETYPE type,UINT userStride,bool skipped,Draw draw){
        if(skipped||debugMode||worldDebug||!enabled||applied||failed||!terrain||!projectionValid||!worldDepth||type!=D3DPT_TRIANGLESTRIP)return draw();
        const bool outdoors=cooperativeSurfaceDraw!=WaterHostLiquidUnknown;
#ifdef _WIN64
        if(!cooperativeWaterEnabled||(!outdoors&&!tideglassMagmaShader()))return draw();
#endif
        if(hdr.active&&!legacyTideglassTarget())return draw();
        WaterHostLiquidKind surfaceKind=cooperativeSurfaceDraw;
        UINT stride=userStride;
        if(!outdoors&&!stride){
            IDirect3DVertexBuffer9* buffer=nullptr;UINT offset=0;
            if(FAILED(ext->GetStreamSource(0,&buffer,&offset,&stride)))return draw();
            drop(buffer);
        }
        if(!outdoors&&stride!=24)return draw();
        DWORD blend=0,destination=0,write=0,depth=0;
        if(FAILED(ext->GetRenderState(D3DRS_ALPHABLENDENABLE,&blend))||
           FAILED(ext->GetRenderState(D3DRS_DESTBLEND,&destination))||
           FAILED(ext->GetRenderState(D3DRS_ZWRITEENABLE,&write))||
           FAILED(ext->GetRenderState(D3DRS_ZENABLE,&depth))||!depth||(blend&&destination==D3DBLEND_ONE))return draw();
        D3DSURFACE_DESC desc={};D3DVIEWPORT9 viewport={};
        if(!worldDepthBound()||!fullViewport(desc,&viewport))return draw();
        // The native cloud dome also uses a textured 24-byte triangle strip.
        // Only classify liquid colours inside the current world's depth interval.
        if(!NorthlightWorldDrawDomain::accepts(projectionValid,depth!=FALSE,worldMinDepth,worldMaxDepth,viewport.MinZ,viewport.MaxZ))return draw();
        if(!outdoors)surfaceKind=cooperativeLiquidKind(desc,viewport);
        // Indoor fade uses the same path as slime.
        if(!outdoors&&surfaceKind==WaterHostLiquidFade)surfaceKind=WaterHostLiquidSlime;
        if(surfaceKind!=WaterHostLiquidSlime&&surfaceKind!=WaterHostLiquidMagma&&surfaceKind!=WaterHostLiquidFade)return draw();
        rainMrtUnbind();
        bool ready=false;
        {
            ExtensionDevice::RawScope raw(*ext);
            if(outdoors)prepareCooperativeWater(desc,viewport);
            captured=false;
            ready=resources(desc.Width,desc.Height,desc.Format)&&resolveDepthInto(depthTex,false)&&cooperativeWater.BeforeSurface(depthTex,worldDepth,outdoors,surfaceKind,liquidBoundsKnown?liquidBounds:nullptr,liquidRamp);
        }
        if(!ready)return draw();
        // The native translucent duplicate over the player's tile is not a new
        // surface. Suppress it only after the enabled core accepts the capture.
        if(!outdoors&&blend&&!write){cooperativeWater.AfterSurface(depthTex,worldDepth,false);return D3D_OK;}
        if(FAILED(ext->SetRenderState(D3DRS_ZWRITEENABLE,TRUE))){
            cooperativeWater.AfterSurface(depthTex,worldDepth,false);
            return draw();
        }
        struct DepthWriteRestore {
            IDirect3DDevice9* device;
            DWORD value;
            ~DepthWriteRestore(){device->SetRenderState(D3DRS_ZWRITEENABLE,value);}
        } restore{ext,write};
        const HRESULT hr=draw();
        {
            ExtensionDevice::RawScope raw(*ext);
            const bool resolved=SUCCEEDED(hr)&&resolveDepthInto(depthTex,false);
            const bool capturedSurface=cooperativeWater.AfterSurface(depthTex,worldDepth,resolved);
#ifdef _WIN64
            if(capturedSurface)reportTideglassFeature(surfaceKind==WaterHostLiquidMagma?2:4,
                surfaceKind==WaterHostLiquidMagma?"magma surface captured":"slime surface captured");
#else
            (void)capturedSurface;
#endif
        }
        captured=false;
        return hr;
    }
#endif
