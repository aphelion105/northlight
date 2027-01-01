// D3D9-matched contact AO for the layer (AO and bloom family).
// Every shader is a D3D9 entry compiled from effects.hlsl, wide_bloom.hlsl and ao_actor.hlsl (ao_bloom_matched.h).
// Bindings: 0 depth, 1 AO nearest, 2 AO linear, 3 water mask, 4 effect mask, 5 actor mask, 6 scene (linear).
#include "ao_bloom_matched.h"
#include "../core/effect_registers.h"

namespace {
bool matchedPass(HostPass& p,const char* name,nlvk::MatchedShader shader,const HostTarget* target){
    if(!shader.code)return false;
    p.name=name;p.code=shader.code;p.bytes=shader.bytes;p.target=target;
    return true;
}
}

// Keep the successful layout with the texture. A failed wide pass falls
// through to the original half-resolution contact bloom and its composite.
struct BloomSample {
    const HostTarget* texture=nullptr;
    NorthlightBloom::Layout halo;
};

BloomSample sampleWideBloom(Device* dev,VkCommandBuffer cb,HostFrame& frame,const HostTarget& scene){
    const auto layout=NorthlightBloom::Layout::reduced(scene.w,scene.h);
    const HostTarget *horizontal,*vertical,*resolved;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        constexpr auto fp16=VK_FORMAT_R16G16B16A16_SFLOAT;
        horizontal=hostTarget(dev,frame,"wide bloom horizontal",layout.width,scene.h,fp16);
        vertical=hostTarget(dev,frame,"wide bloom vertical",layout.width,layout.height,fp16);
        resolved=hostTarget(dev,frame,"wide bloom resolve",layout.width,layout.height,fp16);
    }
    if(!horizontal||!vertical||!resolved)return {};
    float rows[3][4]{};
    HostPass pass;
    pass.rows=rows;pass.rowCount=3;
    layout.reduction(rows[2],scene.w,scene.h);
    pass.textures[6]={scene.view};
    if(!matchedPass(pass,"wide bloom horizontal",nlvk::matchedHdrBloomWideHorizontal(),horizontal)||
       !hostDraw(dev,cb,frame,pass,nlvk::Family::AoBloom))return {};
    pass.textures[6]={horizontal->view,true};
    if(!matchedPass(pass,"wide bloom vertical",nlvk::matchedHdrBloomWideVertical(),vertical)||
       !hostDraw(dev,cb,frame,pass,nlvk::Family::AoBloom))return {};
    layout.resolve(rows[2]);
    pass.textures[6]={vertical->view,true};
    if(!matchedPass(pass,"wide bloom resolve",nlvk::matchedHdrBloomWideResolve(),resolved)||
       !hostDraw(dev,cb,frame,pass,nlvk::Family::AoBloom))return {};
    return {resolved,layout};
}

// SDR keeps the contact bloom gain and white ceiling for either radius.
float contactBloomGain(const nlvk::AoSettings& s){return NorthlightEffectRegisters::ContactBloom*s.bloomStrength;}

BloomSample sampleContactBloom(Device* dev,VkCommandBuffer cb,HostFrame& frame,const HostTarget& scene,const nlvk::AoSettings& s){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::AoBloom);
    if(s.wideBloom){
        const auto wide=sampleWideBloom(dev,cb,frame,scene);
        if(wide.texture)return wide;
    }
    const auto& key=frame.world.key;
    const HostTarget* glow;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        glow=hostTarget(dev,frame,"contact bloom",std::max(1u,key.w/2),std::max(1u,key.h/2),VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    if(!glow)return {};
    float rows[nlvk::AoRows][4]{};
    rows[NorthlightEffectRegisters::ImageAndClip][0]=1.f/key.w;
    rows[NorthlightEffectRegisters::ImageAndClip][1]=1.f/key.h;
    rows[NorthlightEffectRegisters::Options][0]=contactBloomGain(s);
    HostPass sample;
    sample.rows=rows;sample.rowCount=nlvk::AoRows;
    if(!matchedPass(sample,"bloom sample",nlvk::matchedContactBloom(),glow))return {};
    sample.textures[6]={scene.view,true};
    return {hostDraw(dev,cb,frame,sample,nlvk::Family::AoBloom)?glow:nullptr,{}};
}

// Bloom #2 reads the scene after fog, sky and celestial. With no other
// effects the original scene copy is still current and can be reused.
bool compositeContactBloom(Device* dev,VkCommandBuffer cb,HostFrame& frame,const BloomSample& glow,
                           const nlvk::AoSettings& s,const HostTarget* scene=nullptr){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::AoBloom);
    if(!scene)scene=hostSceneCopy(dev,cb,frame,nlvk::Family::AoBloom,"bloom scene");
    if(!scene)return false;
    HostPass composite;
    float rows[3][4]{};
    if(glow.halo.width){
        if(!matchedPass(composite,"wide bloom composite",nlvk::matchedWideBloomComposite(),nullptr))return false;
        rows[2][0]=contactBloomGain(s);
        glow.halo.presentation(rows[2]);
        composite.rows=rows;composite.rowCount=3;
        composite.textures[6]={scene->view};
        composite.textures[2]={glow.texture->view,true};
    }else{
        composite.name="bloom composite";composite.code=BloomComposite_frag_spv;composite.bytes=sizeof BloomComposite_frag_spv;
        composite.textures[0]={scene->view};composite.textures[1]={glow.texture->view,true};
    }
    composite.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(hostDraw(dev,cb,frame,composite,nlvk::Family::AoBloom)){
        if(!dev->bloomActive.exchange(true))logf("CONTACTBLOOM active path=matched wide=%u",unsigned(glow.halo.width!=0));
        record(cb,"NORTHLIGHT_CONTACT_BLOOM_PASS");
        return true;
    }
    return false;
}

void drawContactBloomAlone(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::AoSettings& s){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::AoBloom);
    const auto* scene=hostSceneCopy(dev,cb,frame,nlvk::Family::AoBloom,"bloom scene");
    if(!scene)return;
    const auto glow=sampleContactBloom(dev,cb,frame,*scene,s);
    if(glow.texture)compositeContactBloom(dev,cb,frame,glow,s,scene);
}

// pre is the scene copy taken right before the AO passes; the apply reads it and writes the lit colour. Debug views
// 1 and 2 come from D3D9's Composite (Options.z), 3-7 from the DebugView entry; 8 puts the scene copy back after AO.
// Without the pre-AO copy (not a full SDR frame) there is no AO.
bool drawContactAo(VkCommandBuffer cb,Device* dev,HostFrame& f,const nlvk::FrameState& state,nlvk::AoSettings s,
                   const HostTarget& water,const HostTarget& effect,const HostTarget* actorMask,unsigned actorDraws,
                   float indirect,const HostTarget* pre,const HostTarget* composite=nullptr,const HostTarget* depthOverride=nullptr,
                   bool waterDrawn=true){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::AoBloom);
    if(s.debug==nlvk::ActorMaskView){
        if(!actorMask)return false;
        HostPass view;
        view.name="actor mask view";view.code=actor_mask_view_frag_spv;view.bytes=sizeof actor_mask_view_frag_spv;
        view.textures[5]={actorMask->view};
        return hostDraw(dev,cb,f,view,nlvk::Family::AoBloom);
    }
    if(!pre)return false;
    const auto w=f.world.key.w,h=f.world.key.h;
    using NorthlightEffectRegisters::ContactInput;
    const auto input=NorthlightEffectRegisters::contactInput(s.strength>0.f||indirect>0.f,s.debug);
    const HostTarget *raw=nullptr,*blur=nullptr;
    if(input!=ContactInput::Neutral){
        std::lock_guard<std::mutex> g(hostLock);
        const uint32_t halfW=std::max(1u,w/2),halfH=std::max(1u,h/2);
        raw=hostTarget(dev,f,"matched ao raw",halfW,halfH,VK_FORMAT_R16G16B16A16_SFLOAT);
        if(input==ContactInput::Filtered)
            blur=hostTarget(dev,f,"matched ao filtered",halfW,halfH,VK_FORMAT_R16G16B16A16_SFLOAT);
        if(!raw||(input==ContactInput::Filtered&&!blur))return false;
    }
    const bool sceneCheck=s.debug==nlvk::SceneCopyView;
    if(sceneCheck)s.debug=0;
    const Projection proj=s.live&&state.projectionLive?state.projection:nlvk::fallbackProjection(s.fov,float(w)/float(h),s.nearZ,s.farZ);
    float rows[nlvk::AoRows][4];
    nlvk::aoRows(s,proj,state.fog,w,h,indirect,rows);
    NorthlightEffectRegisters::contactOutput(rows,hostFloatScene(f));
    HostPass p;
    p.rows=rows;p.rowCount=nlvk::AoRows;
    p.textures[0]={depthOverride?depthOverride->view:f.depth,false,
                   depthOverride?VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    p.textures[3]={water.view};p.textures[4]={effect.view};p.textures[6]={pre->view,true};
    auto ambient=[&](const HostTarget* t){p.textures[1]={t->view,false};p.textures[2]={t->view,true};};
    const auto rgb=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(input==ContactInput::Neutral){
        // DebugView declares the AO sampler even in its depth-derived views.
        ambient(pre);
        if(composite)p.textures[6]={composite->view,true};
        p.blend.colorWriteMask=rgb;
        const auto apply=s.debug>=3&&s.debug<=7?nlvk::matchedDebugView():nlvk::matchedCompositeNeutral();
        return matchedPass(p,"ao composite",apply,nullptr)&&hostDraw(dev,cb,f,p,nlvk::Family::AoBloom);
    }

    // (1) Actor correction: the actor kernel replaces the method kernel when its preparation succeeded.
    bool actorApplied=false;
    if(actorMask&&actorDraws&&nlvk::matchedActorKernel(s.method).code){
        const HostTarget* prepared;
        {
            std::lock_guard<std::mutex> g(hostLock);
            prepared=hostTarget(dev,f,"actor ao prepared",raw->w,raw->h,VK_FORMAT_R16G16B16A16_SFLOAT);
        }
        if(prepared){
            HostPass prepare=p;
            prepare.textures[5]={actorMask->view};
            if(matchedPass(prepare,"actor ao prepare",{actor_AOActorPrepare_spv,sizeof actor_AOActorPrepare_spv},prepared)&&
               hostDraw(dev,cb,f,prepare,nlvk::Family::AoBloom)){
                HostPass actor=p;
                actor.textures[5]={actorMask->view};
                actor.textures[1]={prepared->view,false};actor.textures[2]={prepared->view,true};
                const auto kernel=indirect>0.f?nlvk::matchedActorBounceKernel(s.method):nlvk::matchedActorKernel(s.method);
                actorApplied=matchedPass(actor,"actor ao",kernel,raw)&&hostDraw(dev,cb,f,actor,nlvk::Family::AoBloom);
            }
        }
    }
    // (2) The method kernel, with D3D9's colour bounce fused in when the bounce is on.
    bool ok=actorApplied;
    if(!ok){
        nlvk::MatchedShader kernel;
        if(indirect>0.f)kernel=s.method==0?nlvk::matchedAo():nlvk::matchedAoBounceKernel(s.method,s.quality);
        else kernel=nlvk::matchedAoKernel(s.method,s.quality);
        ok=matchedPass(p,"ao",kernel,raw)&&hostDraw(dev,cb,f,p,nlvk::Family::AoBloom);
    }
    // (3) Cross-bilateral filter; water is masked out when the masks run.
    ambient(raw);
    if(blur){
        const bool masked=s.masks&&(waterDrawn||depthOverride);
        ok=ok&&matchedPass(p,"ao filter",masked?nlvk::matchedAoBlur():nlvk::matchedAoBlurNoWater(),blur)&&hostDraw(dev,cb,f,p,nlvk::Family::AoBloom);
        ambient(blur);
    }
    // (4) Replace RGB using the latest lighting copy when the world changed after pre-AO.
    // Views 4 and 5 show the filtered and the raw AO texels; 3-7 replace Composite with DebugView.
    if(composite)p.textures[6]={composite->view,true};
    p.blend.colorWriteMask=rgb;
    const auto apply=s.debug>=3&&s.debug<=7?nlvk::matchedDebugView():
                     depthOverride?nlvk::matchedShoreComposite():nlvk::matchedComposite();
    ok=ok&&matchedPass(p,"ao composite",apply,nullptr)&&hostDraw(dev,cb,f,p,nlvk::Family::AoBloom);
    if(ok&&sceneCheck){
        HostPass back;
        back.name="scene copy back";back.code=effect_copy_frag_spv;back.bytes=sizeof effect_copy_frag_spv;back.textures[0]={pre->view};
        ok=hostDraw(dev,cb,f,back,nlvk::Family::AoBloom);
    }
    static std::atomic<bool> failed{false};
    if(!ok&&!failed.exchange(true))logf("CONTACTAO a pass could not be recorded path=matched (see EFFECTHOST lines)");
    if(ok&&!sceneCheck&&!s.debug){
        const unsigned key=1+s.method*3+s.quality+(indirect>0.f?100u:0u);
        if(dev->aoVariantActive.exchange(key)!=key)
            logf("CONTACTAO path=matched method=%u quality=%u bounce=%.2f",s.method,s.quality,indirect);
        if(dev->actorAoActive.exchange(actorApplied?s.method:0)!=s.method&&actorApplied)
            logf("AOACTOR active path=matched method=%u draws=%u",s.method,actorDraws);
        if(actorApplied)record(cb,"NORTHLIGHT_ACTOR_AO_PASS");
    }
    return ok;
}
