// Exercise the real frame, camera, projection and opaque-row selection with fake mapped draw buffers.
#define NOMINMAX
#define VK_USE_64_BIT_PTR_DEFINES 0
#include <vulkan/vulkan_core.h>
#include "frame_state.h"
#include "actor_shadow_spirv.h"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include "replay_mapped_read.h"
#include "projection_device.inc"
using nlvk::Projection;

struct Journal {
    bool active=true,broken=false;
    HazeDraw models[4]{};
    DrawBatch modelBatches[4]{};
    unsigned modelCount=0,modelBatchCount=0;
};
struct Device {
    nlvk::FrameState frameState;
    FrameStats frameStats;
    LiveProjection liveProjection;
    nlvk::SkyHold skyHold;
    nlvk::DrawCameraHold drawCamera;
    nlvk::SceneryCamera sceneryCamera;
    nlvk::HazeInputsHold hazeHold;
    std::atomic<VkDescriptorSet> lastSet3{1};
    std::atomic<uint32_t> recentInstances[16]{},recentInstanceAt{0};
    std::unordered_map<VkDescriptorSet,std::vector<SetBinding>> sets;
    std::unordered_map<VkCommandBuffer,Journal*> replayLists;
    unsigned char records[160*5]{};
    float registers[64*5][4]{};
    struct {std::vector<VkDescriptorSet> cullSets;} pointCubes;
    VkDrawIndexedIndirectCommand commands[4]{};
    uint32_t counts[4]{};
    uint32_t cullItems[4][16]{};
};
const unsigned char* bufferBytes(Device* dev,VkBuffer b,VkDeviceSize at,size_t size){
    const auto inside=[&](const auto& data)->const unsigned char*{
        return at<=sizeof data&&size<=sizeof data-at?reinterpret_cast<const unsigned char*>(&data)+at:nullptr;
    };
    switch(b){
        case 1:return inside(dev->records);
        case 2:return inside(dev->registers);
        case 3:return inside(dev->commands);
        case 4:return inside(dev->counts);
        case 5:return inside(dev->cullItems);
        default:return nullptr;
    }
}
namespace nlvk {
const char* currentMap="Azeroth";
WorldRead fakeWorld(FrameState& s,NorthlightWorldCamera::Reject*,bool){
    s.camera=s.sky=s.outdoorFog=true;
    std::strcpy(s.map,currentMap);
    s.view[1]=s.inverseView[4]=1;
    s.view[4]=s.inverseView[1]=-1;
    s.view[10]=s.view[15]=s.inverseView[10]=s.inverseView[15]=1;
    return WorldRead::Ok;
}
}
namespace NorthlightDiagnostics {bool enabled(){return false;}}
std::mutex frameLock,objectLock,replayLock;
void menuBackdropFrame(Device*,nlvk::WorldRead){}
void requireDryFogCamera(nlvk::FrameState&){}
unsigned fixtureClockMs(){return 1;}
void sceneryPlacements(Device*,nlvk::FrameState&){}
void readSceneryRows(Device*,const OpenPass&){}
unsigned readBuildingRows(Device*,const OpenPass&,nlvk::BuildingRows (&)[8]){return 0;}
void updateLiveFog(Device*,nlvk::Fog&){}
void logFrameStats(const Device*){}
void logViewDiagnostics(){}
#define logf(...) ((void)0)
#define readWorld fakeWorld
#include "projection_frame.inc"
#undef readWorld
#undef logf

void model(Device& d,uint32_t instance,float px,float py,bool fog){
    const uint32_t block=instance*64;
    std::memcpy(d.records+instance*160+152,&block,sizeof block);
    auto* rows=d.registers+block;
    rows[17][1]=py;rows[18][0]=-px;
    const float matrix[16]={px,0,0,0, 0,py,0,0, 0,0,1.0001f,-.2f, 0,0,1,0};
    std::memcpy(rows[ProjectionRow],matrix,sizeof matrix);
    if(fog){
        rows[FogRampRow][0]=-.01f;
        rows[FogRampRow][1]=rows[FogRampRow][2]=1;
        rows[FogColourRow][0]=.5f;
    }
}

int main(){
    Device d;
    model(d,1,1.125f,2.f,true);   // 16:9
    model(d,2,1.5f,2.f,true);     // 4:3
    model(d,3,3.f,4.f,false);     // 4:3 after zoom, no usable fog
    Journal journal;
    d.sets[1]={{0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,0,sizeof d.records},
               {1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,2,0,sizeof d.registers}};
    const auto cb=reinterpret_cast<VkCommandBuffer>(uintptr_t(8));
    d.replayLists[cb]=&journal;
    OpenPass pass;
    pass.secondaries={cb};pass.area.extent={1920,1080};
    const auto frame=[&](uint32_t opaque=0){
        journal.modelCount=opaque?1:0;
        journal.models[0]={1,opaque};
        return updateFrameState(&d,pass,true,false,false);
    };
    unsigned failed=0;
    const auto check=[&](bool ok,const char* why){if(!ok){std::printf("FAIL %s\n",why);++failed;}};
    const auto absent=[&](const nlvk::FrameState& f,const char* why){
        check(f.sky&&f.camera&&!f.projectionLive&&!f.hazeInputs&&!f.projectionRows[0],why);
    };
    const auto fresh=[&](const nlvk::FrameState& f,float px,const char* why){
        check(f.sky&&f.projectionLive&&f.hazeInputs&&f.projection.px==px&&f.projectionRows[0]==px,why);
    };
    d.recentInstanceAt=UINT32_MAX-1;
    noteDraw(&d,1);
    fresh(frame(1),1.125f,"first capture");
    d.frameState.serial+=nlvk::HazeInputsHold::HoldFrames;
    fresh(frame(),1.125f,"stationary sky");
    pass.area.extent={1024,768};
    absent(frame(),"old aspect");
    absent(frame(),"ring reread after resize");
    noteDraw(&d,4); // no projection, counter wraps, stale index one still in the ring
    absent(frame(),"walk past ring boundary");
    noteDraw(&d,2);
    auto recovered=frame();
    check(recovered.projectionLive&&recovered.projection.px==1.5f&&!recovered.hazeInputs,"fresh ring after wrap");
    fresh(frame(2),1.5f,"fresh opaque after resize");
    const auto zoom=frame(3);
    check(zoom.projectionLive&&zoom.projection.px==3.f&&!zoom.hazeInputs&&!zoom.projectionRows[0],"stale raw rows after zoom");
    const auto sky=frame();
    check(sky.projectionLive&&sky.projection.px==3.f&&!sky.hazeInputs,"old zoom resurrected");
    pass.area.extent={800,600};
    fresh(frame(2),1.5f,"fresh opaque on resize");
    pass.area.offset.x=2;
    d.lastSet3=0;
    absent(frame(),"area changed on ring miss");
    d.lastSet3=1;
    fresh(frame(2),1.5f,"fresh opaque after offset");
    nlvk::currentMap="Kalimdor";
    absent(frame(),"old map");
    nlvk::currentMap="Azeroth";
    absent(frame(),"old map resurrected");
    for(unsigned i=0;i<32;++i)noteDraw(&d,2);
    check(frame().projectionLive,"full ring after transfer");
    // Away from buildings and characters the client draws every model from batches, most of them culled on the GPU.
    const auto batched=[&](const ReplayIndirect& call){
        d.hazeHold={};
        journal.modelBatchCount=1;journal.modelBatches[0]={1,call};
        const auto state=frame();
        journal.modelBatchCount=0;
        return state;
    };
    const uint32_t stride=sizeof(VkDrawIndexedIndirectCommand);
    d.commands[1]={4,1,0,0,2};
    fresh(batched({3,VK_NULL_HANDLE,stride,0,1,stride,true}),1.5f,"batch written by the client");
    d.counts[1]=1;
    fresh(batched({3,4,stride,4,1,stride,true}),1.5f,"batch with a written count");
    d.commands[1]={};d.counts[1]=0;
    d.sets[2]={{0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,5,0,sizeof d.cullItems},
               {1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,3,0,sizeof d.commands},
               {2,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,4,0,sizeof d.counts}};
    const ReplayIndirect culled{3,4,stride,4,1,stride,true};
    check(!batched(culled).hazeInputs,"culled batch without draws");
    const uint32_t item[]={4,1,0,0,2,1,1};   // indices, instances, first index, vertex offset, instance, command, count slot
    std::memcpy(&d.cullItems[2][8],item,sizeof item);
    fresh(batched(culled),1.5f,"batch culled on the GPU");
    std::printf("Projection history failures: %u\n",failed);
    return failed?1:0;
}
