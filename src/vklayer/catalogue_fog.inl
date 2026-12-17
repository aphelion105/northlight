#include "LocalFog_frag.h"
#include "LocalFogComposite_frag.h"

bool drawCatalogueFog(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                      const nlvk::AoSettings& settings,const NorthlightLocalLightSelection::Selection& selected,
                      const NorthlightRegionalFog::Field& field,
                      const NorthlightForever::Frame* imported,const NorthlightSpellFog::March& medium,
                      const NorthlightWeatherEffects::Frame& climate,const HostTarget& water,const HostTarget& effect){
    namespace Scissor=NorthlightLocalLightScissor;
    if(!selected.count)return false;
    const auto [width,height]=std::pair{frame.world.key.w,frame.world.key.h};
    const auto& p=state.projection;
    float rows[NorthlightEffectRegisters::Rows][4]{};
    NorthlightEffectRegisters::cameraRows({width,height,p.px,p.py,p.nearZ,p.farZ,0.f,settings.depthMax},state.inverseView,rows);
    std::copy_n(state.position,3,rows[6]);
    float inverseView[16];
    std::copy_n(state.inverseView,16,inverseView);
    std::copy_n(state.position,3,inverseView+12);

    NorthlightForever::Frame profile;
    if(imported){
        profile=*imported;
        for(auto& layer:profile.layer)
            layer.p[1]*=1.f+(std::max(layer.p[2],0.f)-1.f)*layer.flag[0]*medium.night;
    }
    const float gain=.9f*NorthlightLocalLightSelection::nightGain(medium.night)*climate.lampFogGain();
    const auto view=Scissor::view(inverseView,rows[1],rows[0][2],medium.nearStart,width,height);
    const auto now=uint32_t(GetTickCount64());
    unsigned count=0;
    bool equipmentContributed=false;
    Scissor::Bounds bounds;
    for(unsigned i=0;i<selected.count;++i){
        const auto& position=selected.position[i];
        NorthlightSpellFog::FieldSample sample;
        float sigma=0.f;
        if(imported){
            sample=NorthlightSpellFog::fieldAt(field,position[0],position[1]);
            if(sample.coverage>0.f&&position[2]>=sample.ground)
                sigma=NorthlightForever::sigma(profile,128.f,position[2],sample.ground)*sample.coverage;
        }else sigma=NorthlightSpellFog::sigma(field,medium,position[0],position[1],position[2],sample);
        if(!(sigma>0.f)||!std::isfinite(sigma))continue;
        Scissor::Bounds lamp;
        Scissor::add(view,position.data(),lamp);
        if(!Scissor::rect(view,lamp).area())continue;
        Scissor::add(view,position.data(),bounds);
        std::copy_n(position.data(),4,rows[128+count]);
        const float pulse=sigma*NorthlightAtmosphere::LampScatter*gain*NorthlightLocalLights::pulseGain(selected.sources[i],now);
        for(unsigned c=0;c<3;++c)rows[192+count][c]=selected.color[i][c]*pulse;
        equipmentContributed|=nlvk::equipment_fog::isEquipmentLight(selected.sources[i]);
        ++count;
    }
    if(!count)return false;
    const auto rect=Scissor::rect(view,bounds);
    if(!rect.area())return false;
    rows[7][0]=float(count);
    rows[7][1]=NorthlightAtmosphere::LampAbsorption*gain;

    const HostTarget* scatter;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        scatter=hostTarget(dev,frame,"catalogue fog scatter",std::max(1u,width/2),std::max(1u,height/2),VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    if(!scatter)return false;
    HostPass pass;
    pass.name="catalogue fog scatter";pass.code=LocalFog_frag_spv;pass.bytes=sizeof LocalFog_frag_spv;
    pass.target=scatter;pass.clearTarget=true;pass.rows=rows;pass.rowCount=192+count;
    pass.viewport={{int32_t(rect.left),int32_t(rect.top)},
                   {uint32_t(rect.right-rect.left),uint32_t(rect.bottom-rect.top)}};
    pass.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    if(!hostDraw(dev,cb,frame,pass))return false;

    const auto* scene=hostSceneCopy(dev,cb,frame);
    if(!scene)return false;
    // Include the upsample's neighboring texels at the scattering rectangle edge.
    const long left=std::max(0L,2*rect.left-2),top=std::max(0L,2*rect.top-2);
    const long right=std::min(long(width),2*rect.right+3),bottom=std::min(long(height),2*rect.bottom+3);
    pass.name="catalogue fog composite";pass.code=LocalFogComposite_frag_spv;pass.bytes=sizeof LocalFogComposite_frag_spv;
    pass.target=nullptr;pass.clearTarget=false;pass.rowCount=33;
    pass.viewport={{int32_t(left),int32_t(top)},{uint32_t(right-left),uint32_t(bottom-top)}};
    pass.textures[0]={scene->view};pass.textures[3]={water.view};pass.textures[4]={scatter->view};pass.textures[5]={effect.view};
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(!hostDraw(dev,cb,frame,pass))return false;
    if(equipmentContributed){
        static std::atomic<bool> logged{false};
        if(!logged.exchange(true))logf("STOCKM2FOGLIGHT active map=%s medium=%s",state.map,imported?"imported":"regional");
    }
    return true;
}
