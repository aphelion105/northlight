    template<class W,class=void> struct HasFogScreen : std::false_type {};
    template<class W> struct HasFogScreen<W,std::void_t<decltype(std::declval<W&>().fogScreen)>> : std::true_type {};
    template<class W,class=void> struct HasComposite : std::false_type {};
    template<class W> struct HasComposite<W,std::void_t<decltype(std::declval<W&>().composite)>> : std::true_type {};
    template<class W,class=void> struct HasLightHistory : std::false_type {};
    template<class W> struct HasLightHistory<W,std::void_t<decltype(std::declval<W&>().history)>> : std::true_type {};
    template<class W,class=void> struct HasNormalsOwner : std::false_type {};
    template<class W> struct HasNormalsOwner<W,std::void_t<decltype(std::declval<W&>().worldNormals)>> : std::true_type {};
    template<class W> static bool normalTargetsAbsent(const W& w){
        if constexpr(HasNormalsOwner<W>::value)return !w.worldNormals.texture()&&!w.worldNormals.surface();
        else return !w.normalBuffer&&!w.normalSurface;
    }
    template<class W> static bool normalShadersAbsent(const W& w){
        if constexpr(HasNormalsOwner<W>::value)return !w.worldNormals.shader_&&!w.worldNormals.normalsOnly_&&!w.worldNormals.normalsOnlyRefused_;
        else return !w.normalsPS;
    }
    template<class W> static bool isNormalShader(const W& w,IDirect3DPixelShader9* shader){
        if constexpr(HasNormalsOwner<W>::value)return shader==w.worldNormals.shader_||shader==w.worldNormals.normalsOnly_;
        else return shader==w.normalsPS||shader==w.normalsNoDistancePS;
    }
    template<class W,class=void> struct HasScreenLighting : std::false_type {};
    template<class W> struct HasScreenLighting<W,std::void_t<decltype(std::declval<W&>().screenLighting)>> : std::true_type {};
    template<class W> static bool lightingTargetsAbsent(const W& w){
        if constexpr(HasScreenLighting<W>::value)return !w.screenLighting.raw().texture&&!w.screenLighting.raw().surface&&
            !w.screenLighting.baseline().texture&&!w.screenLighting.baseline().surface&&
            !w.screenLighting.prelit().texture&&!w.screenLighting.prelit().surface;
        else return !w.light&&!w.lightSurface&&!w.baselineLight&&!w.prelitDaylight;
    }
    template<class W> static bool isLightingShader(const W& w,IDirect3DPixelShader9* shader){
        if constexpr(HasScreenLighting<W>::value)
            return shader==w.screenLighting.directional_||shader==w.screenLighting.unshadowed_||shader==w.screenLighting.unshadowedGi_;
        else return shader==w.lightingPS||shader==w.lightingUnshadowedPS||shader==w.lightingUnshadowedGIPS;
    }
    template<class W> static bool& refuseUnshadowedGi(W& w){
        if constexpr(HasScreenLighting<W>::value)return w.screenLighting.unshadowedGiRefused_;
        else return w.lightingUnshadowedGIRefused;
    }
    template<class W> static auto& unshadowedGi(W& w){
        if constexpr(HasScreenLighting<W>::value)return w.screenLighting.unshadowedGi_;
        else return w.lightingUnshadowedGIPS;
    }
    template<class W> static auto& historyValid(W& w){
        if constexpr(HasLightHistory<W>::value)return w.history.valid_;
        else return w.temporalValid;
    }
#ifdef NORTHLIGHT_OPTIONAL_LAYER_CURRENT
    static bool isHistoryShader(const WorldRenderer& w,IDirect3DPixelShader9* shader){
        return shader==w.history.lightingShader_||shader==w.history.mergedShader_;
    }
#endif
    template<class W> static IDirect3DPixelShader9* removalShader(const W& w){
        if constexpr(HasLightHistory<W>::value)return w.history.removalShader_;
        else return w.removalPS;
    }
    template<class W> static bool lightTargetsAbsent(const W& w){
        if constexpr(HasLightHistory<W>::value)
            return !w.history.pending().light.texture&&!w.history.produced().light.texture;
        else return !w.temporalLight[0]&&!w.temporalLight[1];
    }
    template<class W,class=void> struct HasActorShadows : std::false_type {};
    template<class W> struct HasActorShadows<W,std::void_t<decltype(std::declval<W&>().actorMaps)>> : std::true_type {};
    template<class W,class Visit> static void actorTextures(const W& w,const Visit& visit){
        if constexpr(HasActorShadows<W>::value)w.actorMaps.forEachTexture(visit);
        else{
            for(auto* t:w.actorShadow)visit(t);
            for(auto* t:w.actorTiles)visit(t);
            visit(w.actorTilesMid);
            visit(w.actorVisibility);
        }
    }
    template<class W> static bool actorDepthAbsent(const W& w,unsigned source){
        if constexpr(HasActorShadows<W>::value)return !w.actorMaps.depth(source).texture;
        else return !w.actorShadow[source];
    }
    template<class W,class=void> struct HasDirectionalTargets : std::false_type {};
    template<class W> struct HasDirectionalTargets<W,std::void_t<decltype(std::declval<W&>().directionalMaps)>> : std::true_type {};
    template<class W,class Texture,class Surface>
    static void directionalTargets(const W& w,const Texture& texture,const Surface& surface){
        if constexpr(HasDirectionalTargets<W>::value)w.directionalMaps.visit(texture,surface);
        else{
            for(auto* t:w.shadow)texture(t);
            for(auto* t:w.shadowCache)texture(t);
            texture(w.shadowScratch);
            surface(w.shadowDepth);surface(w.shadowCacheDepth);
        }
    }
    struct FogTarget {
        IDirect3DTexture9* texture;
        IDirect3DSurface9* surface;
    };
    struct FogTargets { FogTarget raw,scratch,history; };
    // Reference-header runs can still use the renderer from before the move.
    template<class W> static FogTargets fogTargets(const W& w){
        if constexpr(HasFogScreen<W>::value){
            const auto& screen=w.fogScreen;
            return {{screen.raw().texture,screen.raw().surface},
                    {screen.scratch().texture,screen.scratch().surface},
                    {screen.history().texture,screen.history().surface}};
        }else return {{w.fog,w.fogSurface},{w.fogBlurred,w.fogBlurredSurface},{w.fogHistory,w.fogHistorySurface}};
    }
    template<class W> static auto& fogHistoryValid(W& w){
        if constexpr(HasFogScreen<W>::value)return w.fogScreen.historyValid_;
        else return w.fogHistoryValid;
    }
    template<class W> static auto& fogTemporalShader(W& w){
        if constexpr(HasFogScreen<W>::value)return w.fogScreen.temporalShader_;
        else return w.fogTemporalPS;
    }
    static void fixtureContext(WorldRenderer& w){
        // A real frame reacquires the camera and lighting from a world draw after endFrame().
        w.valid=true;w.traceContext=2;
        for(unsigned i=0;i<16;++i)w.context.view[i]=w.context.inverseView[i]=(i%5==0)?1.f:0.f;
        for(unsigned i=0;i<3;++i){w.context.camera[i]=0;w.context.direct[i]=.6f;w.context.ambient[i]=.25f;}
        w.context.lightDirection[0]=.4f;w.context.lightDirection[1]=.2f;w.context.lightDirection[2]=-.8944272f;
        w.projection[0]=w.projection[1]=w.projection[2]=1;
        w.sourceDirections[0]={.4f,.2f,-.8944272f};w.sourceDirections[1]={0,0,1};
        w.rawSourceDirections[0]=w.sourceDirections[0];w.rawSourceDirections[1]=w.sourceDirections[1];
        w.sourceColors[0]=w.sourceGlowColors[0]={.6f,.5f,.4f};w.sourceColors[1]=w.sourceGlowColors[1]={0,0,0};w.sourceWeights[0]=1;w.sourceWeights[1]=0;
    }
