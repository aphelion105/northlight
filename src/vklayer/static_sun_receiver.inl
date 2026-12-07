// D3D9's compiled directional shadow receiver for the layer's sun maps (included by static_sun.inl).
// Maps are converted into D3D9's depth form, then the compiled entry resolves a half-resolution visibility
// target (1 = lit, r = sun; the layer casts the sun only, so the receiver's moon channel is not read) that
// the apply composite reads in place of its own projection.

// One layer map -> D3D9 form (1 - depth, rows flipped, +.5 texel offset absorbed; see static_sun_convert.frag).
const HostTarget* convertSunMap(Device* dev,VkCommandBuffer cb,HostFrame& frame,const HostTarget& map,const char* targetName,const char* passName){
    const HostTarget* converted;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        converted=hostTarget(dev,frame,targetName,SunMapSize,SunMapSize,VK_FORMAT_R32_SFLOAT);
    }
    if(!converted)return nullptr;
    HostPass pass;
    pass.name=passName;pass.code=static_sun_convert_frag_spv;pass.bytes=sizeof static_sun_convert_frag_spv;
    pass.target=converted;pass.textures[0]={map.view};
    return hostDraw(dev,cb,frame,pass)?converted:nullptr;
}

// Visibility of the sun for every half-resolution cell; null when a pass could not be recorded.
const HostTarget* drawSunReceiver(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                                  const nlvk::AoSettings& settings,const HostTarget& water,const StaticSunFrame& sun){
    const uint32_t width=frame.world.key.w,height=frame.world.key.h;
    const HostTarget* nearMap=convertSunMap(dev,cb,frame,*sun.nearMap,"static sun map d3d9","static sun map convert");
    if(!nearMap)return nullptr;
    const HostTarget* farMap=sun.farMap?convertSunMap(dev,cb,frame,*sun.farMap,"static sun far map d3d9","static sun far map convert"):nullptr;
    const HostTarget* visibility;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        visibility=hostTarget(dev,frame,"static sun visibility",std::max(1u,width/2),std::max(1u,height/2),VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    if(!visibility)return nullptr;

    // D3D9's register rows (its numbers; see the decisions log for the resource list of each entry).
    float rows[116][4]{};
    const auto& projection=state.projection;
    NorthlightEffectRegisters::cameraRows({width,height,projection.px,projection.py,projection.nearZ,
                                          projection.farZ,0.f,settings.depthMax},state.inverseView,rows);
    // worldPosition() adds the inverse view's translation row: D3D9's light matrices are in absolute world space.
    std::copy_n(state.position,3,rows[6]);rows[6][3]=1.f;
    rows[2][1]=NorthlightShadowCascades::NearRadius;rows[2][2]=sun.farRadius;rows[2][3]=1.f/SunMapSize;
    std::memcpy(rows[7],sun.nearMatrix,sizeof sun.nearMatrix);
    // Without a far map the far matrix puts every point beyond the depth range, which the receiver treats as lit.
    if(farMap)std::memcpy(rows[11],sun.farMatrix,sizeof sun.farMatrix);
    else rows[14][2]=2.f;
    std::copy_n(sun.sunDirection,3,rows[16]);
    rows[24][0]=NorthlightWorldMath::ShadowBiasWorld*NorthlightWorldMath::InverseShadowDepth;rows[24][1]=2.f;
    rows[35][0]=NorthlightWorldMath::InverseShadowDepth;
    rows[115][0]=settings.staticShadows*.01f;rows[115][1]=settings.staticShadowSoftness*.01f;
    rows[115][2]=settings.staticShadowContactRadius*.01f;rows[115][3]=1.f;

    const auto entry=settings.shadow.soft?nlvk::directionalDirectionalShadow():nlvk::directionalHardDirectionalShadow();
    HostPass pass;
    pass.name="static sun visibility";pass.code=entry.code;pass.bytes=entry.bytes;pass.target=visibility;
    pass.rows=rows;pass.rowCount=std::size(rows);
    pass.textures[0]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[1]={sun.normals->view};
    pass.textures[2]={nearMap->view};pass.textures[3]={(farMap?farMap:nearMap)->view};
    pass.textures[4]={water.view};
    return hostDraw(dev,cb,frame,pass)?visibility:nullptr;
}
