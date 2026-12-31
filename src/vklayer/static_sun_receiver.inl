// D3D9's compiled directional shadow receiver for the layer's sun and moon maps (included by static_sun.inl).
// Maps are converted into D3D9's depth form, then the compiled entry resolves a half-resolution dual-channel
// visibility target (1 = lit, .r = sun, .g = moon) that WorldLightingSoft and the apply composite read.

// One layer map -> D3D9 form (1 - depth, rows flipped, +.5 texel offset absorbed; see static_sun_convert.frag).
const HostTarget* convertSunMap(Device* dev,VkCommandBuffer cb,HostFrame& frame,const HostTarget& map,const char* targetName,const char* passName,
                                const HostTarget* actors=nullptr,const HostTarget* into=nullptr){
    const HostTarget* converted=into;
    if(!converted){
        std::lock_guard<std::mutex> guard(hostLock);
        converted=hostTarget(dev,frame,targetName,map.w,map.h,VK_FORMAT_R32_SFLOAT);
    }
    if(!converted)return nullptr;
    HostPass pass;
    pass.name=passName;pass.code=static_sun_convert_frag_spv;pass.bytes=sizeof static_sun_convert_frag_spv;
    pass.target=converted;pass.textures[0]={map.view};
    if(actors){ // the actor casters of this cascade join the converted map (static_sun_convert_actor.frag)
        pass.code=static_sun_convert_actor_frag_spv;pass.bytes=sizeof static_sun_convert_actor_frag_spv;
        pass.textures[1]={actors->view,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    }
    return hostDraw(dev,cb,frame,pass,nlvk::Family::Shadows)?converted:nullptr;
}

// Visibility of one source (0 = sun -> .r, 1 = moon -> .g) for every half-resolution cell into `visibility`.
bool drawSunStaticVisibility(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                             const nlvk::AoSettings& settings,const HostTarget& water,unsigned src,
                             StaticSunSource& sun,const HostTarget* normals,const HostTarget& visibility,
                             VkColorComponentFlags channelMask){
    const uint32_t width=frame.world.key.w,height=frame.world.key.h;
    const HostTarget* nearMap=convertSunMap(dev,cb,frame,*sun.nearMap,
        src?"static moon map d3d9":"static sun map d3d9",
        src?"static moon map convert":"static sun map convert",sun.nearActors);
    if(!nearMap)return false;
    const HostTarget* farMap=sun.farMap?convertSunMap(dev,cb,frame,*sun.farMap,
        src?"static moon far map d3d9":"static sun far map d3d9",
        src?"static moon far map convert":"static sun far map convert",sun.farActors):nullptr;
    sun.farConverted=farMap!=nullptr;

    // D3D9's register rows (its numbers; see the decisions log for the resource list of each entry).
    float rows[116][4]{};
    const auto& projection=state.projection;
    NorthlightEffectRegisters::cameraRows({width,height,projection.px,projection.py,projection.nearZ,
                                          projection.farZ,0.f,settings.depthMax},state.inverseView,rows);
    // worldPosition() adds the inverse view's translation row: D3D9's light matrices are in absolute world space.
    std::copy_n(state.position,3,rows[6]);rows[6][3]=1.f;
    rows[2][1]=NorthlightShadowCascades::NearRadius;rows[2][2]=sun.farRadius;rows[2][3]=1.f/float(sun.mapSize);
    std::memcpy(rows[7],sun.nearMatrix,sizeof sun.nearMatrix);
    // Without a far map the far matrix puts every point beyond the depth range, which the receiver treats as lit.
    if(farMap)std::memcpy(rows[11],sun.farMatrix,sizeof sun.farMatrix);
    else rows[14][2]=2.f;
    std::copy_n(sun.direction,3,rows[16]);
    rows[24][0]=NorthlightWorldMath::ShadowBiasWorld*NorthlightWorldMath::InverseShadowDepth;rows[24][1]=2.f;
    rows[35][0]=NorthlightWorldMath::InverseShadowDepth;
    NorthlightDirectionalShadow::Tuning(settings.staticShadows,settings.staticShadowSoftness,
                                        settings.staticShadowContactRadius).write(rows[115]);rows[115][3]=1.f;

    HostPass pass;
    pass.rows=rows;pass.rowCount=std::size(rows);pass.target=&visibility;pass.loadTarget=true;
    pass.blend.colorWriteMask=channelMask;
    pass.textures[0]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[1]={normals->view};
    pass.textures[2]={nearMap->view};pass.textures[3]={(farMap?farMap:nearMap)->view};
    pass.textures[4]={water.view};
    pass.name=src?"static moon visibility":"static sun visibility";
    if(!sun.fading[0]&&!sun.fading[1]){
        const auto entry=settings.shadow.soft?nlvk::directionalDirectionalShadow():nlvk::directionalHardDirectionalShadow();
        pass.code=entry.code;pass.bytes=entry.bytes;
        return hostDraw(dev,cb,frame,pass,nlvk::Family::Shadows);
    }

    // A direction fade (step 7a), even at SoftShadows=0: D3D9's transition entries with the constants
    // NorthlightWorldShadowTransition::bind sets. The layer's maps carry no dynamic casters, so the
    // dynamic inputs are a white target (1 = no caster).
    const HostTarget* white;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        white=hostTarget(dev,frame,"static sun white",1,1,VK_FORMAT_R32_SFLOAT);
    }
    if(!white)return false;
    HostPass fill;
    fill.name="static sun white";fill.code=static_sun_convert_frag_spv;fill.bytes=sizeof static_sun_convert_frag_spv;
    fill.target=white;fill.textures[0]={nearMap->view};fill.clearTarget=true;fill.clearColor={{1.f,1.f,1.f,1.f}};
    fill.blend.colorWriteMask=0;
    if(!hostDraw(dev,cb,frame,fill,nlvk::Family::Shadows))return false;
    const float* currentMatrix[2]={sun.nearMatrix,sun.farMatrix};
    const float* currentDirection[2]={sun.direction,sun.farDirection};
    const float* oldDirection[2];
    float previousMatrix[2][16]{},info[4]={1.f,1.f,settings.shadow.soft?1.f:0.f,0.f};
    const HostTarget* history[2]={white,white};
    for(unsigned c=0;c<2;++c){
        const bool fade=sun.fading[c]&&(c==0||farMap);
        float reproject[16]={};
        oldDirection[c]=fade?sun.previousDirection[c]:currentDirection[c];
        if(fade){
            const auto& old=sun.previousFrame[c];
            const float oldRadius=sun.previousRadius[c]>0.f?sun.previousRadius[c]:old.texel*(float(sun.mapSize)*.5f);
            NorthlightWorldMath::shadowMatrixFrom(old,oldRadius,previousMatrix[c]);
            ShadowTransitionMath::reproject(old,currentMatrix[c],oldRadius,reproject);
            history[c]=sun.history[c];info[c]=sun.fadeWeight[c];
        }else{
            std::memcpy(previousMatrix[c],currentMatrix[c],sizeof previousMatrix[c]);
            for(unsigned i=0;i<4;++i)reproject[i*5]=1.f;
        }
        std::memcpy(rows[80+c*4],previousMatrix[c],sizeof reproject);
        std::copy_n(oldDirection[c],3,rows[c?98:88]);
        std::memcpy(rows[90+c*4],reproject,sizeof reproject);
        std::memcpy(rows[105+c*4],currentMatrix[c],sizeof reproject);
    }
    if(!farMap)rows[112][2]=2.f;
    std::memcpy(rows[89],info,sizeof info);
    std::copy_n(sun.farDirection,3,rows[99]);
    rows[100][0]=rows[100][1]=NorthlightWorldMath::ShadowBiasWorld*NorthlightWorldMath::InverseShadowDepth;
    rows[100][2]=rows[100][3]=NorthlightWorldMath::InverseShadowDepth;
    std::copy_n(sun.direction,3,rows[113]);std::copy_n(sun.farDirection,3,rows[114]);
    pass.textures[7]={history[0]->view};pass.textures[8]={history[1]->view};
    pass.textures[9]=pass.textures[10]={white->view};
    auto entry=nlvk::directionalDirectionalShadowTransitionCurrent();
    pass.code=entry.code;pass.bytes=entry.bytes;
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Shadows))return false;

    // The previous epoch adds into the same target channel: c7/c11/c16 become the old matrices and near direction.
    float previous[116][4];
    std::memcpy(previous,rows,sizeof previous);
    std::memcpy(previous[7],previousMatrix[0],64);
    if(farMap)std::memcpy(previous[11],previousMatrix[1],64);
    std::copy_n(oldDirection[0],3,previous[16]);previous[16][3]=0.f;
    std::copy_n(oldDirection[1],3,previous[99]);
    info[3]=1.f;std::memcpy(previous[89],info,sizeof info);
    entry=nlvk::directionalDirectionalShadowTransitionPrevious();
    pass.name=src?"static moon visibility previous":"static sun visibility previous";
    pass.code=entry.code;pass.bytes=entry.bytes;pass.rows=previous;
    pass.loadTarget=true;
    pass.blend={VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,
                VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,channelMask};
    return hostDraw(dev,cb,frame,pass,nlvk::Family::Shadows);
}

// D3D9's actor map resolve (ActorTiles x2, then ActorShadow or ActorShadowUniform by SoftShadows) into this source's channel of
// the visibility target, combined with the static visibility by min as UnifiedDirectionalShadow does and as the hard path combines
// ActorVisibility (world_effects_lighting.hlsl:185).
bool drawSunActorVisibility(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const nlvk::AoSettings& settings,
                            const HostTarget& water,unsigned src,const StaticSunSource& sun,const HostTarget* normals,
                            const HostTarget& visibility,VkColorComponentFlags channelMask){
    constexpr uint32_t Mid=NorthlightActorShadowMap::Size/NorthlightActorShadowMap::TileStep,Tiles=NorthlightActorShadowMap::Size/NorthlightActorShadowMap::TileTexels;
    const uint32_t width=frame.world.key.w,height=frame.world.key.h;
    const HostTarget *mid,*tiles;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        mid=hostTarget(dev,frame,"actor tiles mid",Mid,Mid,VK_FORMAT_R32_SFLOAT);
        tiles=hostTarget(dev,frame,"actor tiles",Tiles,Tiles,VK_FORMAT_R32_SFLOAT);
    }
    if(!mid||!tiles)return false;
    float rows[116][4]{};
    const auto& projection=state.projection;
    NorthlightEffectRegisters::cameraRows({width,height,projection.px,projection.py,projection.nearZ,
                                          projection.farZ,0.f,settings.depthMax},state.inverseView,rows);
    std::copy_n(state.position,3,rows[6]);rows[6][3]=1.f;
    std::copy_n(sun.direction,3,rows[16]);
    rows[24][0]=NorthlightWorldMath::ShadowBiasWorld*NorthlightWorldMath::InverseShadowDepth;rows[24][1]=2.f;
    rows[35][0]=NorthlightWorldMath::InverseShadowDepth;
    NorthlightDirectionalShadow::Tuning(settings.staticShadows,settings.staticShadowSoftness,
                                        settings.staticShadowContactRadius).write(rows[115]);rows[115][3]=1.f;
    std::memcpy(rows[68],sun.actorMatrix,sizeof sun.actorMatrix);
    rows[72][0]=1.f;rows[72][1]=1.f/NorthlightActorShadowMap::Size;rows[72][2]=NorthlightActorShadowMap::Radius;

    HostPass pass;
    pass.rows=rows;pass.rowCount=std::size(rows);
    auto entry=nlvk::directionalActorTiles();
    pass.name="actor tiles";pass.code=entry.code;pass.bytes=entry.bytes;pass.target=mid;
    pass.textures[5]={sun.detailMap->view,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Shadows))return false;
    rows[72][1]=1.f/Mid;
    pass.name="actor tiles coarse";pass.target=tiles;pass.textures[5]={mid->view};
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Shadows))return false;

    rows[72][1]=1.f/NorthlightActorShadowMap::Size;   // the visibility pass reads the full map: the coarse tile step above left 1/Mid here
    entry=settings.shadow.soft?nlvk::directionalActorShadow():nlvk::directionalActorShadowUniform();
    HostPass resolve;
    resolve.rows=rows;resolve.rowCount=std::size(rows);
    resolve.name=src?"actor moon shadow visibility":"actor shadow visibility";
    resolve.code=entry.code;resolve.bytes=entry.bytes;
    resolve.target=&visibility;resolve.loadTarget=true;
    resolve.textures[0]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    resolve.textures[1]={normals->view};resolve.textures[4]={water.view};
    resolve.textures[5]={sun.detailMap->view,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    resolve.textures[6]={tiles->view};
    resolve.blend={VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_MIN,
                   VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_MIN,channelMask};
    return hostDraw(dev,cb,frame,resolve,nlvk::Family::Shadows);
}

const HostTarget* drawSunReceiver(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                                  const nlvk::AoSettings& settings,const HostTarget& water,StaticSunFrame& sun){
    const uint32_t width=frame.world.key.w,height=frame.world.key.h;
    const HostTarget* visibility;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        visibility=hostTarget(dev,frame,"directional visibility",std::max(1u,width/2),std::max(1u,height/2),VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    if(!visibility)return nullptr;
    HostPass clear;
    clear.name="directional visibility clear";clear.code=effect_copy_frag_spv;clear.bytes=sizeof effect_copy_frag_spv;
    clear.target=visibility;clear.clearTarget=true;clear.clearColor={{1.f,1.f,1.f,1.f}};
    clear.textures[0]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    clear.blend.colorWriteMask=0;
    if(!hostDraw(dev,cb,frame,clear,nlvk::Family::Shadows))return nullptr;
    bool any=false;
    for(unsigned src=0;src<2;++src){
        if(!sun.sources[src].mapsReady)continue;
        const VkColorComponentFlags channelMask=src==0?VK_COLOR_COMPONENT_R_BIT:VK_COLOR_COMPONENT_G_BIT;
        if(!drawSunStaticVisibility(dev,cb,frame,state,settings,water,src,sun.sources[src],sun.normals,*visibility,channelMask))return nullptr;
        if(sun.sources[src].detailMap&&!drawSunActorVisibility(dev,cb,frame,state,settings,water,src,sun.sources[src],sun.normals,*visibility,channelMask))
            return nullptr;
        any=true;
    }
    return any?visibility:nullptr;
}
