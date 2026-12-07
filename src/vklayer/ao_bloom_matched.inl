// D3D9-matched contact AO for the layer (AO and bloom family).
// Every shader is a D3D9 entry compiled from shaders/effects.hlsl and ao_actor.hlsl (ao_bloom_matched.h).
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

// D3D9's ContactBloom, sampled from the pre-AO scene copy into the half-resolution glow target. D3D9 bloom comes
// from the scene the AO pass sees, so this runs right after that copy; the composite follows at bloom #2.
const HostTarget* sampleContactBloom(Device* dev,VkCommandBuffer cb,HostFrame& frame,const HostTarget& scene){
    const auto& key=frame.world.key;
    const HostTarget* glow;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        glow=hostTarget(dev,frame,"contact bloom",std::max(1u,key.w/2),std::max(1u,key.h/2),VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    if(!glow)return nullptr;
    float rows[nlvk::AoRows][4]{};
    rows[NorthlightEffectRegisters::ImageAndClip][0]=1.f/key.w;
    rows[NorthlightEffectRegisters::ImageAndClip][1]=1.f/key.h;
    rows[NorthlightEffectRegisters::Options][0]=.08f;
    HostPass sample;
    sample.rows=rows;sample.rowCount=nlvk::AoRows;
    if(!matchedPass(sample,"bloom sample",nlvk::matchedContactBloom(),glow))return nullptr;
    sample.textures[6]={scene.view,true};
    return hostDraw(dev,cb,frame,sample)?glow:nullptr;
}

// Bloom #2: the shared composite reads the current scene (after fog, sky and celestial) in a fresh copy.
void compositeContactBloom(Device* dev,VkCommandBuffer cb,HostFrame& frame,const HostTarget& glow){
    const auto* scene=hostSceneCopy(dev,cb,frame,"bloom scene");
    if(!scene)return;
    HostPass composite;
    composite.name="bloom composite";composite.code=BloomComposite_frag_spv;composite.bytes=sizeof BloomComposite_frag_spv;
    composite.textures[0]={scene->view};composite.textures[1]={glow.view,true};
    composite.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(hostDraw(dev,cb,frame,composite)){
        if(!dev->bloomActive.exchange(true))logf("CONTACTBLOOM active path=matched");
        record(cb,"NORTHLIGHT_CONTACT_BLOOM_PASS");
    }
}

// No other effect runs: sample and composite from one fresh copy.
void drawContactBloomAlone(Device* dev,VkCommandBuffer cb,HostFrame& frame){
    const auto* scene=hostSceneCopy(dev,cb,frame,"bloom scene");
    if(!scene)return;
    const auto* glow=sampleContactBloom(dev,cb,frame,*scene);
    if(!glow)return;
    HostPass composite;
    composite.name="bloom composite";composite.code=BloomComposite_frag_spv;composite.bytes=sizeof BloomComposite_frag_spv;
    composite.textures[0]={scene->view};composite.textures[1]={glow->view,true};
    composite.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(hostDraw(dev,cb,frame,composite)){
        if(!dev->bloomActive.exchange(true))logf("CONTACTBLOOM active path=matched");
        record(cb,"NORTHLIGHT_CONTACT_BLOOM_PASS");
    }
}

// pre is the scene copy taken right before the AO passes; the apply reads it and writes the lit colour. Debug views
// 1 and 2 come from D3D9's Composite (Options.z), 3-7 from the DebugView entry; 8 puts the scene copy back after AO.
// Without the pre-AO copy (not a full SDR frame) there is no AO.
bool drawContactAo(VkCommandBuffer cb,Device* dev,HostFrame& f,const nlvk::FrameState& state,nlvk::AoSettings s,
                   const HostTarget& water,const HostTarget& effect,const HostTarget* actorMask,unsigned actorDraws,
                   float indirect,const HostTarget* pre,const HostTarget* composite=nullptr){
    if(s.debug==nlvk::ActorMaskView){
        if(!actorMask)return false;
        HostPass view;
        view.name="actor mask view";view.code=actor_mask_view_frag_spv;view.bytes=sizeof actor_mask_view_frag_spv;
        view.textures[5]={actorMask->view};
        return hostDraw(dev,cb,f,view);
    }
    if(!pre)return false;
    const auto w=f.world.key.w,h=f.world.key.h;
    const HostTarget *raw,*blur;
    {
        std::lock_guard<std::mutex> g(hostLock);
        const uint32_t halfW=std::max(1u,w/2),halfH=std::max(1u,h/2);
        raw=hostTarget(dev,f,"matched ao raw",halfW,halfH,VK_FORMAT_R16G16B16A16_SFLOAT);
        blur=hostTarget(dev,f,"matched ao filtered",halfW,halfH,VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    if(!raw||!blur)return false;
    const bool sceneCheck=s.debug==nlvk::SceneCopyView;
    if(sceneCheck)s.debug=0;
    const Projection proj=s.live&&state.projectionLive?state.projection:nlvk::fallbackProjection(s.fov,float(w)/float(h),s.nearZ,s.farZ);
    float rows[nlvk::AoRows][4];
    nlvk::aoRows(s,proj,state.fog,w,h,indirect,rows);
    HostPass p;
    p.rows=rows;p.rowCount=nlvk::AoRows;
    p.textures[0]={f.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    p.textures[3]={water.view};p.textures[4]={effect.view};p.textures[6]={pre->view,true};
    auto ambient=[&](const HostTarget* t){p.textures[1]={t->view,false};p.textures[2]={t->view,true};};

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
               hostDraw(dev,cb,f,prepare)){
                HostPass actor=p;
                actor.textures[5]={actorMask->view};
                actor.textures[1]={prepared->view,false};actor.textures[2]={prepared->view,true};
                const auto kernel=indirect>0.f?nlvk::matchedActorBounceKernel(s.method):nlvk::matchedActorKernel(s.method);
                actorApplied=matchedPass(actor,"actor ao",kernel,raw)&&hostDraw(dev,cb,f,actor);
            }
        }
    }
    // (2) The method kernel, with D3D9's colour bounce fused in when the bounce is on.
    bool ok=actorApplied;
    if(!ok){
        nlvk::MatchedShader kernel;
        if(indirect>0.f)kernel=s.method==0?nlvk::matchedAo():nlvk::matchedAoBounceKernel(s.method,s.quality);
        else kernel=nlvk::matchedAoKernel(s.method,s.quality);
        ok=matchedPass(p,"ao",kernel,raw)&&hostDraw(dev,cb,f,p);
    }
    // (3) Cross-bilateral filter; water is masked out when the masks run.
    ambient(raw);
    ok=ok&&matchedPass(p,"ao filter",s.masks?nlvk::matchedAoBlur():nlvk::matchedAoBlurNoWater(),blur)&&hostDraw(dev,cb,f,p);
    // (4) D3D9's Composite from the pre-AO copy; nothing was written since, so it replaces the colour.
    // Views 4 and 5 show the filtered and the raw AO texels; 3-7 replace Composite with DebugView.
    ambient(s.debug==5?raw:blur);
    if(composite)p.textures[6]={composite->view,true};
    p.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    ok=ok&&matchedPass(p,"ao composite",s.debug>=3&&s.debug<=7?nlvk::matchedDebugView():nlvk::matchedComposite(),nullptr)&&
        hostDraw(dev,cb,f,p);
    if(ok&&sceneCheck){
        HostPass back;
        back.name="scene copy back";back.code=effect_copy_frag_spv;back.bytes=sizeof effect_copy_frag_spv;back.textures[0]={pre->view};
        ok=hostDraw(dev,cb,f,back);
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
