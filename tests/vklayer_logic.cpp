// Checks src/vklayer/vklayer_logic.h: the camera projection decode, the fallback projection, mapped
// sizes, northlight.debug.ini lines, the contact AO Regs rows, draw classes and the mask rules. Built and run by tests/test_vklayer_logic.py.
#include "vklayer_logic.h"
#include "dynamic_depth_key.h"
#include "wall_upload_barriers.h"
#include "ray_query_device.h"
#if defined(_M_X64)||defined(__x86_64__)
#include "gpu_probe_queue.h"
#include "gpu_static_world_data.h"
#include "gpu_static_world_scene.h"
#endif
#include "gi_solve_pool.h"
#include "effect_row_reuse.h"
#include "shared_quality.h"
#include "liquid_texture_identity.h"
#include "water_capture_plan.h"
#include "native_shadow_state.h"
#include "equipment_fog.h"
#include "mapped_blocks.h"
#include "held_light_crop.h"
#include "actor_selection.h"
#include "frame_state.h"
#include "frame_pacing.h"
#include "gpu_stage_window.h"
#include "gpu_timer_slots.h"
#include "hidden_water.h"
#include "sky_state.h"
#include "fog_state.h"
#include "sky_textures.h"
#include "../src/sky/native_sky_flash_sample.h"
#include "../src/sky/atmosphere_froxels.h"
#include "../src/sky/aurora_angular_integrate.h"
#include "probe_centre.h"
#include "probe_request.h"
#include "world_dynamic_probes.h"
#include "terrain_shadow_spirv.h"
#include "spell_fog_spirv.h"
#include "SpellFogDonor_frag.h"
#include "SpellFogDonor13_frag.h"
#include "SpellFoldFixture_frag.h"
#include "stock_material_frame.h"
#include "stock_scene_view.h"
#include "vulkan_hdr_surface.h"
#include "quest_marker_spirv.h"
#include "stock_quest_colour_frag.h"
#include "stock_material_spirv.h"
#include "stock_texture_record.h"
#include "MaterialFixture.h"
#include "SurfaceDonor.h"
#include "ModelDonor.h"
#include "blob_shadow.h"
#include "model_normal_spirv.h"
#include "weather_textures.h"
#include "../src/world/water_liquid_tiles.h"
#include "../src/water/tideglass_liquid_media.h"
#include "../src/core/key_edge.h"
#include "../src/lights/local_light_selection.h"
#include "../src/lights/local_light_batches.h"
#include "point_caster_library.h"
#include "tideglass_static_mirror_state.h"
#include "static_mirror_pair_tree.h"
#include "tideglass_ships_state.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>
#include "windows_timer_period.h"  // µs sleep_for on Windows

static int failures=0;
#define CHECK(cond) do{if(!(cond)){std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);++failures;}}while(0)
static bool nearly(float a,float b,float tolerance){return std::fabs(a-b)<=tolerance;}

// The projection the stock client wrote at 16:9 (captured 2026-11-29, docs/x64-vulkan-layer.md).
static const float Client[16]={1.10397f,0,0,0, 0,1.96261f,0,0, 0,0,1.00008f,-.200016f, 0,0,1,0};

static void build(float px,float py,float n,float f,float out[16]){
    const float m[16]={px,0,0,0, 0,py,0,0, 0,0,f/(f-n),-n*f/(f-n), 0,0,1,0};
    std::memcpy(out,m,sizeof m);
}

static void projection(){
    nlvk::Projection p;
    CHECK(nlvk::projectionAt(Client,p));
    CHECK(nearly(p.px,1.10397f,1e-6f)&&nearly(p.py,1.96261f,1e-6f));
    CHECK(nearly(p.nearZ,.2f,1e-4f));
    CHECK(p.farZ>2400.f&&p.farZ<2600.f);   // B/(1-A): these 6-digit values give ~2497, the exact bits 2478

    float m[16];
    build(1.5f,2.f,.5f,5000.f,m);
    CHECK(nlvk::projectionAt(m,p)&&nearly(p.nearZ,.5f,1e-4f)&&nearly(p.farZ,5000.f,25.f));

    // Every rejection leaves the output untouched.
    const nlvk::Projection keep{9,9,9,9};
    auto rejects=[&](const float* q){nlvk::Projection o=keep;return !nlvk::projectionAt(q,o)&&o.px==9.f&&o.farZ==9.f;};
    float t[16];
    for(int r=0;r<4;++r)for(int c=0;c<4;++c)t[c*4+r]=Client[r*4+c];
    CHECK(rejects(t));                                   // column-major copy
    std::memcpy(m,Client,sizeof m);m[10]=-m[10];m[14]=-1;
    CHECK(rejects(m));                                   // OpenGL-style w row
    std::memcpy(m,Client,sizeof m);m[10]=.99f;
    CHECK(rejects(m));                                   // reversed Z (A < 1)
    std::memcpy(m,Client,sizeof m);m[11]=.2f;
    CHECK(rejects(m));                                   // B >= 0
    std::memcpy(m,Client,sizeof m);m[2]=.01f;
    CHECK(rejects(m));                                   // skewed / off-centre
    std::memcpy(m,Client,sizeof m);m[0]=0;
    CHECK(rejects(m));                                   // no x scale
    std::memcpy(m,Client,sizeof m);m[10]=NAN;
    CHECK(rejects(m));
    build(1.1f,1.9f,1.f,5.f,m);
    CHECK(rejects(m));                                   // far < 10 near: not a camera
    const float identity[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    CHECK(rejects(identity));
    const float zero[16]={};
    CHECK(rejects(zero));
}

static void fallback(){
    // The default 92.2 degree diagonal matches the client's matrix at 16:9.
    const nlvk::Projection p=nlvk::fallbackProjection(92.2f,16.f/9.f,.2f,2500.f);
    CHECK(nearly(p.px,1.10397f,2e-3f)&&nearly(p.py,1.96261f,3e-3f));
    CHECK(p.nearZ==.2f&&p.farZ==2500.f);
    CHECK(nearly(p.py/p.px,16.f/9.f,1e-4f));               // square pixels
    const nlvk::Projection wide=nlvk::fallbackProjection(120.f,16.f/9.f,.2f,2500.f);
    CHECK(wide.px<p.px&&wide.py<p.py);                   // wider view, smaller scales
}

static void mapped(){
    const uint64_t whole=~uint64_t(0);
    CHECK(nlvk::mappedBytes(0,4096,8192)==4096);         // an explicit size wins
    CHECK(nlvk::mappedBytes(0,whole,8192)==8192);        // VK_WHOLE_SIZE: rest of the allocation
    CHECK(nlvk::mappedBytes(1024,whole,8192)==7168);
    CHECK(nlvk::mappedBytes(8192,whole,8192)==0);
    CHECK(nlvk::mappedBytes(9000,whole,8192)==0);        // never wraps
    CHECK(nlvk::mappedBytes(0,whole,0)==0);              // allocation unknown: nothing readable
}

static bool same(const nlvk::AoSettings& a,const nlvk::AoSettings& b){
    return a.nearZ==b.nearZ&&a.farZ==b.farZ&&a.fov==b.fov&&a.depthMax==b.depthMax&&a.radius==b.radius&&
           a.strength==b.strength&&a.debug==b.debug&&a.live==b.live&&a.hideClasses==b.hideClasses&&a.masks==b.masks&&a.fog==b.fog&&a.haze==b.haze&&
           a.rainLens==b.rainLens&&a.rainRivulets==b.rainRivulets&&a.rainLensSize==b.rainLensSize&&a.rainLensStrength==b.rainLensStrength;
}

static void aoLines(){
    nlvk::AoSettings s;
    CHECK(s.nearZ==.2f&&s.farZ==2500.f&&s.fov==92.2f&&s.depthMax==.94f&&s.radius==2.f&&s.strength==.6f&&s.debug==0&&s.live&&s.masks&&s.fog);
    CHECK(nlvk::applyAoLine(s,"near=0.5\n")&&s.nearZ==.5f);
    CHECK(nlvk::applyAoLine(s,"  far = 3000  \n")&&s.farZ==3000.f);
    CHECK(nlvk::applyAoLine(s,"fov=70")&&s.fov==70.f);
    CHECK(nlvk::applyAoLine(s,"depthmax=0.9")&&s.depthMax==.9f);
    CHECK(nlvk::applyAoLine(s,"debug=4")&&s.debug==4);
    CHECK(nlvk::applyAoLine(s,"live=0")&&!s.live);
    CHECK(nlvk::applyAoLine(s,"live=1")&&s.live);
    CHECK(nlvk::applyAoLine(s,"masks=0")&&!s.masks);
    CHECK(nlvk::applyAoLine(s,"masks = 1")&&s.masks);
    CHECK(nlvk::applyAoLine(s,"debug=6")&&s.debug==6);
    // Clamped to the same ranges as the environment variables (near allows .001).
    CHECK(nlvk::applyAoLine(s,"near=0")&&s.nearZ==.001f);
    CHECK(nlvk::applyAoLine(s,"far=1")&&s.farZ==50.f);
    CHECK(nlvk::applyAoLine(s,"fov=500")&&s.fov==160.f);
    CHECK(nlvk::applyAoLine(s,"depthmax=2")&&s.depthMax==1.f);
    CHECK(nlvk::applyAoLine(s,"debug=8")&&s.debug==nlvk::SceneCopyView);
    CHECK(nlvk::applyAoLine(s,"debug=9")&&s.debug==nlvk::ActorMaskView);
    CHECK(nlvk::applyAoLine(s,"debug=10")&&s.debug==nlvk::ActiveLightsView);
    CHECK(nlvk::applyAoLine(s,"debug=11")&&s.debug==nlvk::ActiveShadowsView);
    CHECK(nlvk::applyAoLine(s,"debug=12")&&s.debug==nlvk::DebugViews&&nlvk::DebugViews==nlvk::ActiveShadowsView);
    CHECK(nlvk::stockLiquidSurface(UINT64_C(0x5bb2e262dd748726),UINT64_C(0x484a65c5de9728c7))==nlvk::LiquidSurface::Magma);
    CHECK(nlvk::stockLiquidSurface(UINT64_C(0x5bb2e262dd748726),UINT64_C(0xa93f9a1a58f20e26))==nlvk::LiquidSurface::Unknown);
    // vsLiquidWater:0 to :3, the client picks one by its shadow quality
    for(const uint64_t vertex:{UINT64_C(0x23f463580601f21d),UINT64_C(0xc84b081848c50865),UINT64_C(0x0ea51784c6d86f73),UINT64_C(0x63bd9980ce641197)}){
        CHECK(nlvk::stockLiquidSurface(vertex,UINT64_C(0xa93f9a1a58f20e26))==nlvk::LiquidSurface::Water);
        CHECK(nlvk::stockLiquidSurface(vertex,UINT64_C(0x484a65c5de9728c7))==nlvk::LiquidSurface::Unknown);
    }
    const auto lavaVs=nlvk::liquidModule("vertex",{"vsLiquidMagma:0","vsLiquidMagma"});
    const auto lavaPs=nlvk::liquidModule("pixel",{"psLiquidMagma:0"});
    const auto waterPs=nlvk::liquidModule("pixel",{"psLiquidWater","psLiquidWater:0"});
    CHECK(nlvk::stockLiquidSurface(lavaVs,lavaPs)==nlvk::LiquidSurface::Magma);
    CHECK(nlvk::stockLiquidSurface(lavaVs,waterPs)==nlvk::LiquidSurface::Unknown);
    CHECK(nlvk::stockLiquidSurface(nlvk::liquidModule("vertex",{"vsLiquidWater:0","vsLiquidWater"}),waterPs)==nlvk::LiquidSurface::Water);
    CHECK(nlvk::liquidModule("vertex",{"vsLiquidWaterNoSpec:3"})==nlvk::LiquidSurface::Water);
    CHECK(nlvk::liquidModule("vertex",{"psLiquidWater:0"})==nlvk::LiquidSurface::Unknown);
    CHECK(nlvk::liquidModule("pixel",{"psLiquidWater","psLiquidMagma"})==nlvk::LiquidSurface::Unknown);
    CHECK(nlvk::liquidModule("vertex",{"vsLiquidWater:1","vsLiquidWater_Editor"})==nlvk::LiquidSurface::Unknown);
    CHECK(nlvk::liquidModule("pixel",{})==nlvk::LiquidSurface::Unknown);
    CHECK(nlvk::applyAoLine(s,"debug=-3")&&s.debug==0);
    CHECK(nlvk::applyAoLine(s,"equipmentfogtrace=1")&&s.equipmentFogTrace);
    CHECK(nlvk::applyAoLine(s,"tideglassmagmabracket=1")&&s.tideglassMagmaBracket&&!s.wantsLiquidSurface());
    CHECK(NorthlightLiquidTexture::identifyLiquidMip(UINT64_C(0x006885f655d4efb6))==NorthlightLiquidTexture::LiquidSurface::Fel);
    CHECK(NorthlightLiquidTexture::identifyLiquidMip(UINT64_C(0x009cd0ed06add046))==NorthlightLiquidTexture::LiquidSurface::Lava);
    CHECK(nlvk::applyAoLine(s,"tideglassmagmabracket=0")&&!s.tideglassMagmaBracket);
    // Feature keys are not northlight.debug.ini settings any more: rejected, and the settings stay as they were.
    for(const char* line:{"aomethod = 3","staticshadows = 125","radius=3","strength=50","haze=33","fog=0","tideglasssurface=1","bloom=0"})
        CHECK(!nlvk::applyAoLine(s,line)&&!nlvk::diagnosticAoKey(std::string(line,std::strcspn(line," ="))));
    CHECK(nlvk::diagnosticAoKey("near")&&nlvk::diagnosticAoKey("hide")&&nlvk::diagnosticAoKey("depthmax"));
    // Ignored lines change nothing.
    const nlvk::AoSettings before=s;
    for(const char* line:{"","# comment","radius","radius=","radius=abc","RADIUS=4","unknown=1","radius=nan","=3"})
        CHECK(!nlvk::applyAoLine(s,line));
    CHECK(same(before,s));
}

static void rows(){
    nlvk::AoSettings s;s.radius=3.f;s.debug=2;s.depthMax=.8f;s.strength=.45f;
    const nlvk::Projection p{1.25f,2.5f,.3f,4000.f};
    nlvk::Fog fog{-.002f,1.1f,1.f,.25f,.5f,.75f,true};
    float c[nlvk::AoRows][4];
    std::memset(c,0x7f,sizeof c);   // every component is written
    nlvk::aoRows(s,p,fog,1920,1080,0.f,c);
    // c0 ImageAndClip, c1 Lighting, c2 Options, c3 DepthRange, c4 WaterInfo, c5 LegacyFog, c6 LegacyFogColor (shaders/effects.hlsl)
    auto row=[&](int i,float x,float y,float z,float w){return c[i][0]==x&&c[i][1]==y&&c[i][2]==z&&c[i][3]==w;};
    CHECK(row(0,1.f/1920.f,1.f/1080.f,.3f,4000.f));
    CHECK(row(1,1.25f,2.5f,.45f,0.f));
    CHECK(row(2,0.f,3.f,2.f,0.f));
    CHECK(row(3,0.f,1.f/.8f,.8f,0.f));
    CHECK(row(4,1.f,0.f,0.f,0.f));
    CHECK(row(5,-.002f,1.1f,1.f,1.f));
    CHECK(row(6,.25f,.5f,.75f,0.f));
    // fog=0 in the settings, or no fog read, turns it off; masks=0 clears the water flag.
    s.fog=false;nlvk::aoRows(s,p,fog,1920,1080,0.f,c);CHECK(c[5][3]==0.f);
    s.fog=true;fog.on=false;nlvk::aoRows(s,p,fog,1920,1080,0.f,c);CHECK(c[5][3]==0.f);
    s.masks=false;nlvk::aoRows(s,p,fog,1920,1080,0.f,c);CHECK(c[4][0]==0.f);
}

// The fog rows of an M2 draw (vertex c30, pixel c2), as read in game: a linear ramp and the fog colour.
static void fog(){
    nlvk::Fog f;
    const float colour[4]={.2275f,.3059f,.3373f,0.f};
    const float ramp[4]={-1.f/400.f,1.25f,1.f,0.f};   // clear to 100 yards, fully fogged at 500
    CHECK(nlvk::fogFromRows(ramp,colour,f)&&f.on&&f.x==ramp[0]&&f.y==1.25f&&f.power==1.f&&f.r==.2275f&&f.b==.3373f);
    CHECK(nearly(nlvk::fogVisibility(f,50.f),1.f,1e-6f)&&nearly(nlvk::fogVisibility(f,300.f),.5f,1e-5f)&&nlvk::fogVisibility(f,600.f)==0.f);
    // A flat constant is the game's fog switched off: accepted, visibility 1 everywhere.
    const float flat[4]={0.f,1.f,1.f,0.f};
    CHECK(nlvk::fogFromRows(flat,colour,f)&&!f.on&&nlvk::fogVisibility(f,1e5f)==1.f);
    // Rising ramps, bad powers, non-finite values and colours outside [0, 1] are rejected and change nothing.
    const nlvk::Fog before=f;
    const float rising[4]={.01f,1.f,1.f,0.f},zeroPower[4]={-.01f,1.f,0.f,0.f},hugePower[4]={-.01f,1.f,100.f,0.f};
    const float nanRow[4]={NAN,1.f,1.f,0.f},bright[4]={1.5f,.2f,.2f,0.f},flatLow[4]={0.f,.5f,1.f,0.f};
    for(const float* r:{rising,zeroPower,hugePower,nanRow,flatLow})CHECK(!nlvk::fogFromRows(r,colour,f));
    CHECK(!nlvk::fogFromRows(ramp,bright,f));
    CHECK(f.on==before.on&&f.x==before.x&&f.y==before.y);
    // Draws that keep something else in c30 (log 2026-12-26): a camera position or a direction, never a fog ramp.
    const float black[4]={0.f,0.f,0.f,0.f},green[4]={0.f,1.f,0.f,0.f};
    const float position[4]={-9970.49f,-333.96f,25.82f,0.f},direction[4]={-.752589f,-.54786f,.3653f,0.f};
    const float northern[4]={-100.f,5000.f,30.f,0.f},upward[4]={-.75f,.55f,.37f,0.f};
    for(const float* r:{position,northern})CHECK(!nlvk::fogFromRows(r,black,f));
    for(const float* r:{direction,upward})CHECK(!nlvk::fogFromRows(r,green,f));
    CHECK(f.on==before.on&&f.x==before.x&&f.y==before.y);
    // Fog that starts behind the camera has y below 1, and dense fog a steep ramp. Both are real.
    const float behind[4]={-1.f/40.f,.75f,1.f,0.f},dense[4]={-.2f,1.2f,1.f,0.f};
    for(const float* r:{behind,dense})CHECK(nlvk::fogFromRows(r,colour,f)&&f.on);
}
// Additive models carry the world's ramp with a black colour. Such a reading must not replace the coloured one.
static void blackModelFog(){
    const nlvk::Fog world{-.002331f,1.2821f,1.f,.2863f,.4471f,.5333f,true};
    nlvk::Fog additive=world;additive.r=additive.g=additive.b=0.f;
    CHECK(nlvk::blackModelFog(additive,world));
    CHECK(!nlvk::blackModelFog(world,world)&&!nlvk::blackModelFog(additive,additive));
    CHECK(!nlvk::blackModelFog(additive,nlvk::Fog{}));       // nothing read yet
    nlvk::Fog cave=additive;cave.x=-.01f;
    CHECK(!nlvk::blackModelFog(cave,world));                 // another ramp: a place with black fog
}

using nlvk::DrawClass;
// The haze inputs come from the last model draws of a pass; a pass that draws none (noModels in the log, 2377 of 3600
// passes in Trade District) must not drop the static shadows and fog for that pass.
// The world framebuffer gets two render passes per frame: a clearing pass that draws terrain and WMOs inline, and,
// when the client does not split the work across worker secondaries, the models (player, signs) too; then the learned
// world pass, after which the effects run. The first pass's journal must reach that injection (log 2026-12-14: 220 of
// 400 frames had their models only in the clearing pass, and every layer shadow went out).
static void prepassInjects(){
    CHECK(nlvk::prepassInjects(0,3,0)&&nlvk::prepassInjects(0,0,2));  // models or actors drawn inline
    CHECK(!nlvk::prepassInjects(0,0,0));                    // terrain and WMOs only: the world pass follows with the models
    CHECK(!nlvk::prepassInjects(2,3,1));                    // a pass that executed secondaries is not a pre-pass
    CHECK(nlvk::scenePassInjects(2,true,1,true));           // two lists of the world in the pass that loads it
    CHECK(!nlvk::scenePassInjects(2,true,1,false));         // models alone: a menu scene
    CHECK(!nlvk::scenePassInjects(2,true,0,true)&&!nlvk::scenePassInjects(2,false,1,true)&&!nlvk::scenePassInjects(0,true,1,true));
    // Only passes on a learned world framebuffer are journaled; a portrait or minimap pass (64x64) is not.
    const std::vector<std::uintptr_t> world={0xf0};
    CHECK(nlvk::worldFramebuffer(world,0xf0));
    CHECK(!nlvk::worldFramebuffer(world,0xa0));
    CHECK(!nlvk::worldFramebuffer({},0xf0));
}
// What a pass shows about being the world decides whether it is learned. A guess from an inline WMO or terrain draw must
// give way to a pass with secondaries, or the real world pass would never be learned.
static void worldProof(){
    using P=nlvk::WorldProof;
    CHECK(nlvk::worldProof(4,false,0)==P::Proven);
    CHECK(nlvk::worldProof(1,true,0)==P::Secondaries);
    CHECK(nlvk::worldProof(1,false,0)==P::None);
    CHECK(nlvk::worldProof(0,true,3)==P::Surfaces);
    CHECK(nlvk::worldProof(0,true,0)==P::None);     // a menu scene: models only
    CHECK(nlvk::worldProof(0,false,3)==P::None);    // not a whole SDR colour + sampled depth framebuffer
    CHECK(nlvk::worldSurfaceClass(DrawClass::Terrain)&&nlvk::worldSurfaceClass(DrawClass::Wmo));
    CHECK(!nlvk::worldSurfaceClass(DrawClass::Model)&&!nlvk::worldSurfaceClass(DrawClass::Liquid));
    CHECK(nlvk::learnsWorldPass(P::Surfaces,P::None)&&nlvk::learnsWorldPass(P::Secondaries,P::None));
    CHECK(nlvk::learnsWorldPass(P::Secondaries,P::Surfaces));
    CHECK(!nlvk::learnsWorldPass(P::Surfaces,P::Surfaces)&&!nlvk::learnsWorldPass(P::Surfaces,P::Secondaries));
    CHECK(!nlvk::learnsWorldPass(P::Secondaries,P::Secondaries)&&!nlvk::learnsWorldPass(P::Secondaries,P::Proven));
    CHECK(nlvk::learnsWorldPass(P::Proven,P::Proven));   // a frame can have several proven pairs
    CHECK(!nlvk::learnsWorldPass(P::None,P::None));
}
// The world framebuffer gets several render passes a frame, all in one primary (log 2026-12-18): a clearing pass, world
// passes that execute worker secondaries, often a world tail drawn inline (models, particles, sometimes the sky), then the
// client's scene copy, glow passes and the UI pass. The layer's effects go in once per frame, after the last world pass,
// at the first command that cannot be world: a Begin on another framebuffer, a barrier or copy taking a world image out
// of its pass layout, the end of the primary, or an inline Begin on the world framebuffer that the last such pass showed
// to be an overlay (it drew no scene). end(primary,worldFb,world,inline,sceneDraws,skyDraws).
static void frameWorldPasses(){
    using A=nlvk::FrameWorldPasses::Action;
    const std::uintptr_t cb=0x8d0;
    {   // Collect before forwarding UI. The live journal stays open for the rest of the pass.
        using C=nlvk::DrawClass;
        const nlvk::WorldBoundary::Draw ui{C::UI,5,6,0,1,true,true,false,false,false};
        for(bool overlay:{false,true}){
            nlvk::FrameWorldPasses f;
            nlvk::FrameWorldPasses::Merge merge;
            struct Pass {std::vector<int> secondaries;};
            Pass lists,workers{{10,11}},earlier{{12}};
            CHECK(f.collect(cb,merge,lists,workers,false));
            CHECK(f.collect(cb,merge,lists,earlier,true));
            nlvk::WorldBoundary boundary;
            std::vector<int> ops,state{20};
            boundary.begin(true,true,ops,state,false);
            if(!overlay){
                boundary.beforeDraw({C::Model,1,2,0,.94f,true,true,true,true,false},ops.size());
                ops.push_back(21);
                boundary.beforeDraw({C::Unknown,3,4,1,1,true,true,false,false,false},ops.size());
                ops.push_back(22);
            }
            boundary.beforeDraw(ui,ops.size());
            CHECK(boundary.atUI(ops.size()));
            Pass current;
            if(boundary.worldDraws)current.secondaries=ops;
            CHECK(f.collect(cb,merge,lists,current,true,&boundary));
            ops.push_back(23);
            CHECK(!boundary.atUI(ops.size()));
            if(overlay){
                CHECK((lists.secondaries==std::vector<int>{10,11,12}));
                CHECK(merge.passes==2&&merge.copies==1);
            }else{
                CHECK((lists.secondaries==std::vector<int>{10,11,12,20,21,22}));
                CHECK(merge.passes==3&&merge.copies==2);
            }
        }
    }
    for(unsigned required:{3u,4u,2u}){
        nlvk::FrameWorldPasses f;
        nlvk::FrameWorldPasses::Merge merge;
        CHECK(f.end(cb,true,true,false,0,0)==A::Defer);
        CHECK(f.mergePass(cb,merge,false,false)); // Secondary lists need no inline slot.
        std::vector<unsigned> slots;
        for(unsigned i=1;i<=required;++i){
            const unsigned slot=merge.nextSlot();
            const bool copied=slot&&!(required==2&&i==2);
            if(copied)slots.push_back(slot);
            CHECK(f.mergePass(cb,merge,true,copied)==copied);
        }
        CHECK(merge.copies==slots.size()&&merge.passes==1+slots.size());
        if(required==3){
            CHECK((slots==std::vector<unsigned>{1,2,3}));
            CHECK(f.transfer(cb)==A::None);
        }else{
            CHECK(merge.copies==(required==4?3u:1u));
            CHECK(f.transfer(cb)==A::None);
            CHECK(f.end(cb,true,true,false,0,0)==A::None);
            CHECK(f.transfer(cb)==A::None);
        }
        CHECK(f.finish(cb)==A::None);
        CHECK(f.end(cb,true,true,false,0,0)==A::Defer);
        CHECK(f.finish(cb)==A::None);
    }
    {   // The same inline model, sky, UI sequence follows either an overlay or a scene tail.
        nlvk::FrameWorldPasses f;
        for(bool previousScene:{false,true,false,true}){
            f.end(cb,true,true,false,0,0);
            f.begin(cb,true);
            f.end(cb,true,false,true,previousScene?1:0,0);
            f.finish(cb);
            f.end(cb,true,true,false,0,0);
            f.begin(cb,true);
            using C=nlvk::DrawClass;
            nlvk::WorldBoundary probe;
            std::vector<int> ops,state{1,2,3,4};
            probe.begin(true,true,ops,state,false);
            CHECK(ops==state&&!probe.proposed);
            probe.beforeDraw({C::Model,1,2,0,.94f,true,true,true,true,false},ops.size());
            ops.push_back(5);
            probe.beforeDraw({C::Unknown,3,4,1,1,true,true,false,false,false},ops.size());
            ops.push_back(6);
            probe.beforeDraw({C::UI,5,6,0,1,true,true,false,false,false},ops.size());
            f.end(cb,true,false,true,1,1);
            probe.finish(ops,true,false);
            CHECK(probe.usable()&&probe.proposed&&probe.end==6);
            CHECK(ops.empty());
            const unsigned worldDraws=probe.worldDraws;
            CHECK(worldDraws==2); // include sky, exclude UI
            f.finish(cb);
        }
    }
    {
        using C=nlvk::DrawClass;
        nlvk::WorldBoundary probe;
        std::vector<int> ops,state{1};
        const nlvk::WorldBoundary::Draw scene{C::Terrain,1,2,0,.94f,true,true,true,true,false};
        const nlvk::WorldBoundary::Draw ui{C::UI,3,4,0,1,true,true,false,false,false};
        probe.begin(false,true,ops,state,false);
        probe.beforeDraw(ui,ops.size());
        probe.finish(ops,true,false);
        CHECK(!probe.usable()&&!probe.proposed&&ops.empty());
        probe.begin(false,true,ops,state,false);
        probe.beforeDraw(scene,ops.size());
        ops.push_back(2);
        probe.beforeDraw(ui,ops.size());
        CHECK(probe.proposed&&probe.usable());
        CHECK(probe.event==nlvk::WorldBoundary::Event::ClassUI);
        probe.beforeDraw(scene,ops.size());
        CHECK(probe.event==nlvk::WorldBoundary::Event::LaterScene);
        auto sky=scene;sky.cls=C::FixedFunction;sky.minDepth=sky.maxDepth=1;
        probe.beforeDraw(sky,ops.size());
        CHECK(probe.event==nlvk::WorldBoundary::Event::LaterSky);
        probe.finish(ops,true,false);
        CHECK(probe.uncertain&&!probe.usable()&&!probe.end);
        probe.begin(false,true,ops,state,false);
        probe.beforeDraw(scene,ops.size()); // the client draw was skipped instead of journalled
        probe.beforeDraw(ui,ops.size());
        probe.finish(ops,true,false);
        CHECK(probe.uncertain&&!probe.usable()&&!probe.end);
        // Intentionally skipped draws (e.g. hidden blob decals) must not trigger JournalGap.
        probe.begin(true,true,ops,state,false);
        probe.beforeDraw(scene,ops.size());
        probe.skipDraw(ops.size());
        probe.beforeDraw(ui,ops.size());
        CHECK(probe.atUI(ops.size())&&!probe.uncertain&&probe.worldDraws==0);
        probe.begin(true,true,ops,state,false);
        probe.beforeDraw(scene,ops.size());
        ops.push_back(2);
        probe.beforeDraw(scene,ops.size());
        probe.skipDraw(ops.size());
        probe.beforeDraw(ui,ops.size());
        CHECK(probe.atUI(ops.size())&&!probe.uncertain&&probe.worldDraws==1);
        // An earlier unrecorded draw still stays a JournalGap even if the next draw is skipped.
        probe.begin(true,true,ops,state,false);
        probe.beforeDraw(scene,ops.size());
        probe.beforeDraw(scene,ops.size());
        probe.skipDraw(ops.size());
        CHECK(probe.uncertain&&probe.event==nlvk::WorldBoundary::Event::JournalGap);
        probe.begin(true,false,ops,state,false);
        probe.beforeDraw(ui,ops.size());
        probe.finish(ops,true,false);
        CHECK(!probe.usable()&&!probe.end);
        ops=state;
        probe.begin(true,true,ops,state,true);
        auto unknown=ui;unknown.resolved=false;
        probe.beforeDraw(unknown,ops.size());
        CHECK(probe.event==nlvk::WorldBoundary::Event::MissedUI);
        probe.finish(ops,true,true);
        CHECK(!probe.usable()&&!probe.proposed&&ops==state);
    }
    {
        using C=nlvk::DrawClass;
        nlvk::WorldBoundary probe;
        std::vector<int> ops,state{1};
        const VkViewport full{0,0,1280,720,0,1};
        VkPipelineViewportStateCreateInfo vp{};
        vp.viewportCount=1;vp.pViewports=&full;
        VkPipelineDepthStencilStateCreateInfo ds{};
        VkGraphicsPipelineCreateInfo info{};
        info.pViewportState=&vp;info.pDepthStencilState=&ds;
        constexpr auto bits=nlvk::DepthTest|nlvk::DepthWrite|nlvk::StencilTest;
        nlvk::BoundaryPipeline fixed{1,2};
        fixed.capture(info,bits);
        const VkDynamicState viewport=VK_DYNAMIC_STATE_VIEWPORT;
        VkPipelineDynamicStateCreateInfo states{};
        states.dynamicStateCount=1;states.pDynamicStates=&viewport;
        info.pDynamicState=&states;
        nlvk::BoundaryPipeline dynamic{0xf79e2d00f771063bull,0xfa615b14d14ee601ull};
        dynamic.capture(info,0);
        using Command=nlvk::WorldBoundary::Command;
        for(unsigned flags=0;flags<8;++flags){
            nlvk::DynamicDepthValues values;
            values.valid=bits;values.depthTest=flags&1;values.depthWrite=(flags>>1)&1;values.stencilTest=flags>>2;
            probe.begin(true,true,ops,state,false);
            CHECK(!probe.proposed);
            dynamic.beforeDraw(probe,C::Unknown,values,full,{1280,720},ops.size(),Command::IndexedCount);
            CHECK(probe.proposed==(flags==0));
            CHECK(probe.event==(flags?nlvk::WorldBoundary::Event::RejectedPair:nlvk::WorldBoundary::Event::ShaderPair));
            probe.begin(true,true,ops,state,false);
            fixed.beforeDraw(probe,C::UI,values,{}, {1280,720},ops.size());
            CHECK(probe.proposed);
        }
        probe.begin(true,true,ops,state,false);
        dynamic.beforeDraw(probe,C::UI,{},full,{1280,720},ops.size());
        CHECK(probe.uncertain&&!probe.proposed);
        nlvk::DynamicDepthValues off;off.valid=bits;
        probe.begin(true,true,ops,state,false);
        dynamic.beforeDraw(probe,C::Unknown,off,full,{1920,1080},ops.size(),Command::IndexedCount);
        CHECK(!probe.proposed);
        // Combat capture 4740. A screen draw precedes the usual indirect UI batch.
        const VkViewport shifted{.4921875f,.4921875f,2560,1440,0,1};
        auto world=shifted;world.maxDepth=.94f;
        auto building=dynamic;building.vertex=1;building.pixel=2;
        auto combat=dynamic;combat.vertex=0xe120ca3e3ec4864aull;combat.pixel=0xdc13e2c02ff42debull;
        auto on=off;on.depthTest=on.depthWrite=VK_TRUE;
        probe.begin(false,true,ops,state,false);
        building.beforeDraw(probe,C::Wmo,on,world,{2560,1440},ops.size());
        CHECK(probe.world);
        ops.push_back(2);
        combat.beforeDraw(probe,C::FixedFunction,off,shifted,{2560,1440},ops.size(),Command::Indexed);
        CHECK(probe.atUI(ops.size()));
        ops.push_back(3);
        dynamic.beforeDraw(probe,C::FixedFunction,off,shifted,{2560,1440},ops.size(),Command::IndexedCount);
        CHECK(probe.end==2&&probe.usable());
        auto sky=shifted;sky.minDepth=.9990234375f;
        building.beforeDraw(probe,C::FixedFunction,on,sky,{2560,1440},ops.size());
        CHECK(probe.uncertain&&probe.event==nlvk::WorldBoundary::Event::LaterSky);
        // Empty secondary-contents pass (0 executes, e.g. camera inside a building) between two
        // inline world passes must not suppress pending world effects as an unverified inline pass.
        CHECK(!nlvk::suppressUnverifiedInlinePass(true,0,true,false,false,false));
        CHECK(!nlvk::suppressUnverifiedInlinePass(true,4,true,false,false,false));
        // Unverified / uncertain / proposed inline passes still suppress.
        CHECK(nlvk::suppressUnverifiedInlinePass(false,0,true,false,false,false));
        CHECK(nlvk::suppressUnverifiedInlinePass(false,0,true,true,true,false));
        CHECK(nlvk::suppressUnverifiedInlinePass(false,0,true,true,false,true));
        // Verified inline world pass and unrelated non-world inline pass do not suppress.
        CHECK(!nlvk::suppressUnverifiedInlinePass(false,0,true,true,false,false));
        CHECK(!nlvk::suppressUnverifiedInlinePass(false,0,false,false,false,false));
        probe.begin(true,true,ops,state,false);
        dynamic.beforeDraw(probe,C::FixedFunction,off,shifted,{2560,1440},ops.size(),Command::Indexed);
        CHECK(!probe.proposed&&probe.uncertain);
        dynamic.beforeDraw(probe,C::FixedFunction,off,shifted,{2560,1440},ops.size(),Command::IndexedCount);
        CHECK(!probe.atUI(ops.size()));
        probe.begin(true,true,ops,state,false);
        auto partial=shifted;partial.x=1;
        dynamic.beforeDraw(probe,C::FixedFunction,off,partial,{2560,1440},ops.size(),Command::IndexedCount);
        CHECK(!probe.proposed);
        dynamic.beforeDraw(probe,C::FixedFunction,off,shifted,{2560,1440},ops.size(),Command::IndexedCount);
        CHECK(probe.atUI(ops.size()));
    }
    {
        // SPIR-V OpDecorate DescriptorSet extraction: UI shaders bind sets 0, 2, 3 and omit unused set 1.
        const uint32_t spv[]={
            0x07230203u,0x00010000u,0u,10u,0u,
            (4u<<16)|71u, 1u, 34u, 0u, // OpDecorate %1 DescriptorSet 0
            (4u<<16)|71u, 2u, 34u, 2u, // OpDecorate %2 DescriptorSet 2
            (4u<<16)|71u, 3u, 34u, 3u, // OpDecorate %3 DescriptorSet 3
            (4u<<16)|71u, 4u, 33u, 1u, // OpDecorate %4 Binding 1 (not DescriptorSet)
        };
        CHECK(nlvk::spirvDescriptorSets(spv,std::size(spv))==0b1101u);
        const uint32_t emptySpv[]={0x07230203u,0x00010000u,0u,1u,0u};
        CHECK(nlvk::spirvDescriptorSets(emptySpv,std::size(emptySpv))==0u);
        const uint32_t badSpv[]={0u,0u,0u,0u,0u};
        CHECK(nlvk::spirvDescriptorSets(badSpv,std::size(badSpv))==~0u);
    }
    {
        // Verified glow downsample blit flushes once and closes the frame against later triggers.
        nlvk::FrameWorldPasses f;
        CHECK(f.end(cb,true,true,true,3,0)==A::Defer);
        CHECK(f.glow(cb)==A::Flush);
        CHECK(f.closed(cb));
        CHECK(f.glow(cb)==A::None&&f.ui(cb)==A::None&&f.transfer(cb)==A::None);
        nlvk::FrameWorldPasses rejected;
        CHECK(rejected.end(cb,true,true,true,3,0)==A::Defer);
        rejected.reject(cb);
        CHECK(rejected.glow(cb)==A::None);
        CHECK(nlvk::isGlowDownsampleBlit(2560,1440,640,360,true,0,0,2560,1440,0,0,640,360));
        CHECK(nlvk::isGlowDownsampleBlit(2560,1440,2560,1440,true,0,0,2560,1440,0,0,2560,1440));
        CHECK(!nlvk::isGlowDownsampleBlit(2560,1440,3840,2160,true,0,0,2560,1440,0,0,3840,2160));
        CHECK(!nlvk::isGlowDownsampleBlit(2560,1440,640,360,false,0,0,2560,1440,0,0,640,360));
        CHECK(!nlvk::isGlowDownsampleBlit(2560,1440,640,360,true,0,0,1280,720,0,0,640,360));
    }
    {
        // Login/menu UI boundary detection (prevents fog/haze painting over login UI when ffxGlow=0).
        using C=nlvk::DrawClass;
        nlvk::WorldBoundary::Draw d{};
        d.cls=C::FixedFunction;d.vertex=0xe120ca3e3ec4864aull;d.pixel=0xdc13e2c02ff42debull;
        d.minDepth=0;d.maxDepth=1;d.fullViewport=true;d.resolved=true;
        CHECK(nlvk::WorldBoundary::isMenuUiDraw(d));
        d.vertex=0xf79e2d00f771063bull;d.pixel=0xfa615b14d14ee601ull;
        CHECK(nlvk::WorldBoundary::isMenuUiDraw(d));
        auto uiClass=d;uiClass.cls=C::UI;uiClass.vertex=1;uiClass.pixel=2;
        CHECK(nlvk::WorldBoundary::isMenuUiDraw(uiClass));
        auto model=d;model.cls=C::Model;model.depthTest=true;
        CHECK(!nlvk::WorldBoundary::isMenuUiDraw(model));
        auto partial=d;partial.fullViewport=false;
        CHECK(!nlvk::WorldBoundary::isMenuUiDraw(partial));
        auto worldDepth=d;worldDepth.maxDepth=.94f;
        CHECK(!nlvk::WorldBoundary::isMenuUiDraw(worldDepth));
    }
    // Captures 2-4 (layout A): 750 inline (terrain) > 2d0 secondaries > 2d0 secondaries (models, sky) > 2d0 inline world
    // tail (models, particles) > barrier to transfer + blit > glow passes on other framebuffers > 2d0 inline (glow
    // composite + UI) > the swapchain pass. Count effect runs in one frame.
    const auto layoutA=[&](nlvk::FrameWorldPasses& f,unsigned& runs){
        runs=0;
        const auto count=[&](A a){if(a==A::Flush)++runs;return a;};
        count(f.begin(cb,true));count(f.end(cb,true,true,true,3,0));
        count(f.begin(cb,true));count(f.end(cb,true,true,false,0,0));
        count(f.begin(cb,true));count(f.end(cb,true,true,false,0,2));
        const A tailBegin=count(f.begin(cb,true));
        const A tailEnd=count(f.end(cb,true,false,true,90,0));
        count(f.transfer(cb));
        count(f.begin(cb,false));count(f.end(cb,false,false,true,0,0));
        count(f.begin(cb,true));count(f.end(cb,true,false,true,0,0));     // the UI pass: after the flush
        count(f.begin(cb,false));count(f.end(cb,false,false,true,0,0));
        count(f.finish(cb));
        return std::make_pair(tailBegin,tailEnd);
    };
    {
        nlvk::FrameWorldPasses f;
        unsigned runs;
        auto tail=layoutA(f,runs);
        CHECK(tail.first==A::None);CHECK(tail.second==A::Defer);CHECK(runs==0);
        tail=layoutA(f,runs);
        CHECK(tail.first==A::None);CHECK(tail.second==A::Defer);CHECK(runs==0);
        layoutA(f,runs);CHECK(runs==0);
    }
    {   // Layout B: 750 inline (not world) > 2d0 secondaries > the world tail inline with models and sky > barrier > UI.
        // Neither the old first-frame double run nor a late transfer is safe.
        nlvk::FrameWorldPasses f;
        for(int frame=0;frame<3;++frame){
            unsigned runs=0;
            const auto count=[&](A a){if(a==A::Flush)++runs;return a;};
            count(f.begin(cb,true));count(f.end(cb,true,false,true,0,0));
            count(f.begin(cb,true));CHECK(f.end(cb,true,true,false,0,0)==A::Defer);
            const A b=count(f.begin(cb,true));
            const A e=count(f.end(cb,true,false,true,40,2));
            count(f.transfer(cb));
            count(f.begin(cb,true));count(f.end(cb,true,false,true,0,0));
            count(f.finish(cb));
            CHECK(b==A::None);CHECK(e==A::Defer);CHECK(runs==0);
        }
    }
    {   // An empty overlay pass is not a confirmed UI draw.
        nlvk::FrameWorldPasses f;
        for(int frame=0;frame<3;++frame){
            f.begin(cb,true);f.end(cb,true,true,false,0,2);
            CHECK(f.begin(cb,true)==A::None);
            CHECK(f.end(cb,true,false,true,0,0)==A::None);
            CHECK(f.begin(cb,false)==A::None);
            CHECK(f.finish(cb)==A::None);
        }
    }
    {   // Changing the previous layout cannot authorize a flush.
        nlvk::FrameWorldPasses f;
        f.begin(cb,true);f.end(cb,true,true,false,0,0);
        f.begin(cb,true);f.end(cb,true,false,true,50,0);f.finish(cb);       // previous frame ended without a UI draw
        f.begin(cb,true);f.end(cb,true,true,false,0,0);
        CHECK(f.begin(cb,true)==A::None);
        CHECK(f.end(cb,true,false,true,0,0)==A::None);
        CHECK(f.finish(cb)==A::None);
        f.begin(cb,true);f.end(cb,true,true,false,0,0);
        CHECK(f.begin(cb,true)==A::None);
    }
    {   // A verified UI draw after the inline tail, on cold start and repeats.
        nlvk::FrameWorldPasses f;
        for(int frame=0;frame<6;++frame){
            unsigned runs=0;
            const auto count=[&](A a){if(a==A::Flush)++runs;return a;};
            count(f.begin(cb,true));count(f.end(cb,true,true,false,3,0));
            const A tailBegin=count(f.begin(cb,true)),tailEnd=count(f.end(cb,true,false,true,40,2));
            const A uiBegin=count(f.begin(cb,true));
            CHECK(count(f.ui(cb))==A::Flush);
            CHECK(count(f.ui(cb))==A::None);
            const A uiEnd=count(f.end(cb,true,false,true,0,0));
            count(f.finish(cb));
            CHECK(tailBegin==A::None);CHECK(tailEnd==A::Defer);
            CHECK(uiBegin==A::None);CHECK(uiEnd==A::None);
            CHECK(runs==1);
        }
    }
    {   // Layout C: 750 inline with models and sky > barrier to transfer + blit > small passes on other framebuffers >
        // 2d0 inline on the world framebuffer (glow composite + UI) > the swapchain pass.
        nlvk::FrameWorldPasses f;
        CHECK(f.begin(cb,true)==A::None);CHECK(f.end(cb,true,true,true,80,2)==A::Defer);
        CHECK(f.transfer(cb)==A::None);
        CHECK(f.transfer(cb)==A::None);                             // the blit after it: nothing pending
        CHECK(f.begin(cb,false)==A::None);CHECK(f.end(cb,false,false,true,0,0)==A::None);
        CHECK(f.begin(cb,true)==A::None);
        CHECK(f.end(cb,true,true,true,0,0)==A::None);               // the transfer already suppressed the recording
        CHECK(f.begin(cb,false)==A::None);CHECK(f.end(cb,false,false,true,0,0)==A::None);
        CHECK(f.finish(cb)==A::None);
    }
    {   // An unrelated pass cannot trigger effects.
        nlvk::FrameWorldPasses f;
        f.begin(cb,true);f.end(cb,true,true,true,80,2);
        CHECK(f.begin(cb,false)==A::None);
    }
    {   // A world-only frame ends without injecting.
        nlvk::FrameWorldPasses f;
        f.begin(cb,true);f.end(cb,true,true,false,0,0);
        CHECK(f.finish(cb)==A::None);CHECK(f.finish(cb)==A::None);
    }
    {   // Primaries are independent, and a primary recorded again starts clean.
        nlvk::FrameWorldPasses f;
        f.begin(1,true);f.end(1,true,true,false,0,0);
        CHECK(f.begin(2,false)==A::None);                      // another primary's pass does not flush the first
        CHECK(f.transfer(2)==A::None);
        f.forget(1);CHECK(f.finish(1)==A::None);                    // reset or begun again: its pending passes are gone
        f.begin(cb,true);f.end(cb,true,true,false,0,0);CHECK(f.begin(cb,true)==A::None);
        f.forget(cb);
        CHECK(f.begin(cb,true)==A::None);
        CHECK(f.end(cb,true,true,true,80,2)==A::Defer);             // the next frame's clearing pass is world again
    }
    {   // Unverified transfers (depth read, colour write, intermediate or glow copy)
        // and unsafe restarts suppress every late trigger until a fresh recording.
        nlvk::FrameWorldPasses f;
        for(bool glow:{false,true,false,true,false}){
            CHECK(f.end(cb,true,true,false,3,0)==A::Defer);
            if(glow)CHECK(f.transfer(cb)==A::None);
            CHECK(f.ui(cb)==(glow?A::None:A::Flush));
            CHECK(f.ui(cb)==A::None);
            CHECK(f.begin(cb,false)==A::None);
            CHECK(f.end(cb,true,true,true,4,1)==A::None);
            CHECK(f.transfer(cb)==A::None);
            CHECK(f.finish(cb)==A::None);
        }
        for(bool reset:{true,false}){
            f.end(cb,true,true,false,0,0);
            f.reject(cb);
            CHECK(f.ui(cb)==A::None);
            CHECK(f.transfer(cb)==A::None);
            CHECK(f.begin(cb,false)==A::None);
            CHECK(f.end(cb,true,true,true,2,1)==A::None);
            if(reset)f.forget(cb);
            else CHECK(f.finish(cb)==A::None);
            CHECK(f.end(cb,true,true,true,1,0)==A::Defer);
            CHECK(f.ui(cb)==A::Flush);
            f.forget(cb);
        }
    }
    {
        nlvk::FrameWorldPasses f;
        CHECK(f.claim(10,cb));
        CHECK(f.claim(10,cb));
        CHECK(!f.claim(10,cb+1)); // World commands split across primaries.
        CHECK(f.ui(cb)==A::None&&f.ui(cb+1)==A::None);
        f.finish(cb);f.finish(cb+1);
        CHECK(f.claim(11,cb+1));
        CHECK(f.ui(cb+1)==A::Flush);
        f.finish(cb+1);
        CHECK(!f.claim(11,cb));
        f.finish(cb);
        f.forget(cb+1);
        CHECK(f.claim(12,cb,42));
        f.destroyed(42);
        CHECK(f.claim(12,cb+1));
        f.forget(cb+1);
        CHECK(f.claim(12,cb));
        f.forget(cb);
        CHECK(f.claim(12,cb+1)); // An abandoned recording owns nothing.
    }
    // The scene classes: what makes an inline pass on the world framebuffer part of the world rather than an overlay.
    CHECK(nlvk::sceneDrawClass(nlvk::DrawClass::Model));CHECK(nlvk::sceneDrawClass(nlvk::DrawClass::Wmo));
    CHECK(nlvk::sceneDrawClass(nlvk::DrawClass::Terrain));CHECK(nlvk::sceneDrawClass(nlvk::DrawClass::Particle));
    CHECK(nlvk::sceneDrawClass(nlvk::DrawClass::Liquid));
    CHECK(!nlvk::sceneDrawClass(nlvk::DrawClass::PostFx));CHECK(!nlvk::sceneDrawClass(nlvk::DrawClass::UI));
    CHECK(!nlvk::sceneDrawClass(nlvk::DrawClass::FixedFunction));CHECK(!nlvk::sceneDrawClass(nlvk::DrawClass::Unknown));
    // The client moves the world colour 5->2 and back before every Begin on the world framebuffer, also between two
    // world passes. Only leaving the attachment layouts invalidates pending work.
    CHECK(!nlvk::leavesWorldLayout(2,5));CHECK(!nlvk::leavesWorldLayout(5,5));CHECK(!nlvk::leavesWorldLayout(3,3));
    CHECK(nlvk::leavesWorldLayout(6,5));CHECK(nlvk::leavesWorldLayout(7,5));CHECK(nlvk::leavesWorldLayout(1,5));
}
// Which draws the effect and water masks replay. The skybox models (clouds and stars, alpha and additive, drawn in
// the sky band: viewport depth 1..1) lie behind the whole world: marking them hid the moon wherever a skybox cloud
// crossed it (Dalaran at night).
static void maskDraws(){
    using C=nlvk::DrawClass;
    CHECK(nlvk::maskDraw(C::Particle,false,false));CHECK(nlvk::maskDraw(C::Liquid,false,false));
    CHECK(nlvk::maskDraw(C::FixedFunction,false,false));CHECK(nlvk::maskDraw(C::Model,true,false));
    CHECK(!nlvk::maskDraw(C::Model,false,false));CHECK(!nlvk::maskDraw(C::Terrain,false,false));
    CHECK(!nlvk::maskDraw(C::Model,true,true));CHECK(!nlvk::maskDraw(C::Particle,false,true));
    CHECK(!nlvk::maskDraw(C::FixedFunction,false,true));CHECK(!nlvk::maskDraw(C::Weather,false,true));
}
// The static sun mirror: past the rebuild distance the camera needs a new one, but the old one keeps serving (the sun shadows stay on)
// out to the serve distance while it builds.
static void staticMirrorRange(){
    using nlvk::StaticMirrorRange;
    CHECK(StaticMirrorRange::covers(0.f)&&StaticMirrorRange::covers(47.f*47.f));
    CHECK(!StaticMirrorRange::covers(49.f*49.f));
    CHECK(StaticMirrorRange::serves(0.f)&&StaticMirrorRange::serves(47.f*47.f));
    CHECK(StaticMirrorRange::serves(49.f*49.f));      // past the rebuild distance: still served
    CHECK(StaticMirrorRange::serves(95.f*95.f));
    CHECK(!StaticMirrorRange::serves(97.f*97.f));     // far outside the built area: dropped
    CHECK(StaticMirrorRange::Serve>StaticMirrorRange::Rebuild);
}

// Which placed models the reflected world shows.
static void mirrorModels(){
    using nlvk::static_mirror::reflects;
    const NorthlightGI::Vec3 eye{100,-50,20};
    // A box of the given size whose near side is this many yards ahead of the eye.
    const auto shown=[&](uint32_t category,float away,float size,bool details){
        const NorthlightGI::Vec3 low{eye.x+away,eye.y-size/2,eye.z-size/2};
        return reflects(category,low,low+NorthlightGI::Vec3{size,size,size},eye,details);
    };
    CHECK(!shown(3,10,2,false));CHECK(shown(3,10,2,true));
    CHECK(shown(3,224,2,true));CHECK(!shown(3,225,200,true));
    for(bool details:{false,true}){
        CHECK(shown(0,800,.1f,details));                                  // terrain always
        CHECK(shown(1,224,.1f,details)&&shown(2,224,.1f,details));        // close by, any size
        CHECK(!shown(1,800,2,details)&&!shown(2,800,2,details));          // 3.5 yards across, below 4
        CHECK(shown(1,800,2.5f,details)&&shown(2,800,2.5f,details));      // 4.3 yards across
    }
    CHECK(reflects(1,{0,-500,-500},{200,500,500},eye,false));             // around the eye
}

static void mirrorRequests(){
    using nlvk::static_mirror::Request;
    const Request base{{"Kalimdor",{0,0,0}},528.f,3,false};
    CHECK(base.covers(base));
    auto next=base;next.at.eye={47,0,0};CHECK(base.covers(next));
    next.at.eye={49,0,0};CHECK(!base.covers(next)&&base.sameSettings(next));
    next=base;next.at.map="Azeroth";CHECK(!base.covers(next));
    next=base;next.reach=480.f;CHECK(!base.covers(next));
    next=base;next.producer=1;CHECK(!base.covers(next));
    next=base;next.details=true;CHECK(!base.covers(next));
}

// A point carried into a ship's space by the shader rows and back by its pose.
static void shipRows(){
    using namespace nlvk::ship_reflections;
    ReflectionObject ship{1,7087,{0,2,0,0, -2,0,0,0, 0,0,2,0, 16000,-9000,12,1}};   // turned a quarter, twice the size
    float rows[4][4]{};
    CHECK(instanceRows(ship,16777216,rows)&&rows[3][0]==16777216.f);
    const auto toShip=[&](const float (&world)[3],float (&own)[3]){
        for(unsigned k=0;k<3;++k){own[k]=0;for(unsigned i=0;i<3;++i)own[k]+=rows[k][i]*(world[i]-ship.transform[12+i]);}
    };
    float own[3];
    toShip({16000-8,-9000+6,12+4},own);   // 3 ahead, 4 to its side and 2 up
    CHECK(own[0]==3&&own[1]==4&&own[2]==2);
    ship.transform[12]+=10;
    CHECK(instanceRows(ship,0,rows));
    toShip({16010-8,-9000+6,12+4},own);
    CHECK(own[0]==3&&own[1]==4&&own[2]==2);
    CHECK(!instanceRows(ship,NoModel,rows));
    ship.transform[0]=ship.transform[1]=0;
    CHECK(!instanceRows(ship,0,rows));
}

// Ship models with loads finished by hand. A model's first word is ten times its slot.
static void shipModels(){
    using namespace nlvk::ship_reflections;
    using nlvk::static_mirror::Arena;using nlvk::static_mirror::DeviceArena;
    struct Rig {
        Models models;
        std::vector<std::promise<Build>> loads;
        std::vector<DisplaySlots> asked;
        std::vector<ReflectionObject> ships;
        int uploads=0;
        bool uploadFails=false;
        void place(uint32_t display,float x){ships.push_back({ships.size()+1,display,{1,0,0,0, 0,1,0,0, 0,0,1,0, x,0,0,1}});}
        void frame(uint64_t now){
            const float camera[3]={};
            models.update(ships.data(),unsigned(ships.size()),camera,now,[&](const DisplaySlots& displays,std::shared_ptr<std::atomic<bool>>){
                asked.push_back(displays);loads.emplace_back();return loads.back().get_future();
            },[&](const Arena&)->std::shared_ptr<const DeviceArena>{
                if(uploadFails)return {};
                ++uploads;return std::make_shared<DeviceArena>();
            });
        }
        void finish(std::initializer_list<uint32_t> unavailable={}){
            Build build;build.displays=asked.back();
            for(unsigned i=0;i<Displays;++i)
                if(std::find(unavailable.begin(),unavailable.end(),build.displays[i])!=unavailable.end())build.unavailable[i]=true;
                else if(build.displays[i]){
                    build.first[i]=10*i;build.arena.words={1};
                }
            loads.back().set_value(std::move(build));
        }
    };
    {   // No ship loads nothing. Two of one display share a model, and it stays loaded while they sail, dock or leave.
        Rig r;r.frame(0);CHECK(r.loads.empty());
        r.place(7087,100);r.place(7087,200);
        r.frame(1);r.frame(2);CHECK(r.loads.size()==1&&r.models.find(7087)==NoModel);
        r.finish();r.frame(3);CHECK(r.models.find(7087)==0&&r.uploads==1);
        const auto loaded=r.models.active;
        for(uint64_t now=4;now<20;++now){r.ships[0].transform[12]+=now<10?1.f:0.f;r.frame(now);}
        r.ships.clear();r.frame(20);r.place(7087,900);r.frame(21);
        CHECK(r.models.active==loaded&&r.loads.size()==1&&r.uploads==1);
    }
    {   // A new display joins without hiding the loaded one. A missing one is dropped and asked for once.
        Rig r;r.place(1,100);r.frame(0);r.finish();r.frame(1);
        r.place(2,200);r.place(3,300);r.frame(2);
        CHECK(r.loads.size()==2&&r.models.find(1)!=NoModel);
        r.finish({2});r.frame(3);
        CHECK(r.models.find(1)!=NoModel&&r.models.find(2)==NoModel&&r.models.find(3)!=NoModel);
        for(uint64_t now=4;now<9000;now+=1000)r.frame(now);
        CHECK(r.loads.size()==2);
    }
    {   // A previous port's model must not consume the budget needed by the only ship here.
        Rig r;r.place(1,10);r.frame(0);r.finish();r.frame(1);
        r.ships.clear();r.place(2,10);r.frame(2);
        CHECK(r.asked.back()[0]==2&&r.asked.back()[1]==0);
    }
    {   // The second ship cannot fit alongside the first. Try it alone when the first leaves.
        Rig r;r.place(1,10);r.place(2,20);r.frame(0);
        Build partial;partial.displays=r.asked.back();partial.first[0]=0;partial.arena.words={1};
        r.loads.back().set_value(std::move(partial));r.frame(1);r.frame(2);
        CHECK(r.loads.size()==1);
        r.ships.erase(r.ships.begin());r.frame(3);
        CHECK(r.loads.size()==2&&r.asked.back()[0]==2);
    }
    {   // A load can fail under memory pressure. Retry after the cooldown even in the same port.
        Rig r;r.place(5,100);r.place(6,200);r.frame(0);r.finish({5});r.frame(1);
        CHECK(r.models.find(6)!=NoModel&&r.loads.size()==1);
        r.frame(60001);
        CHECK(r.loads.size()==2);
        if(r.loads.size()==2){r.finish();r.frame(60002);CHECK(r.models.find(5)!=NoModel);}
    }
    {   // Retrying an absent display must not evict the fourth usable ship.
        Rig r;for(unsigned display=1;display<=5;++display)r.place(display,10.f*display);
        r.frame(0);r.finish({1});r.frame(1);r.finish();r.frame(2);
        CHECK(r.models.find(5)!=NoModel);
        r.frame(60001);r.finish({1});r.frame(60002);
        CHECK(r.models.find(5)!=NoModel&&r.uploads==2&&r.loads.size()==3);
    }
    {   // No model at all: nothing to draw and no immediate retry.
        Rig r;r.place(5,100);r.frame(0);r.finish({5});r.frame(1);r.frame(10000);
        CHECK(!r.models.active&&r.loads.size()==1&&r.uploads==0);
    }
    {   // A failed upload or load tries again later, with the models it had.
        Rig r;r.place(1,100);r.frame(0);r.finish();r.uploadFails=true;r.frame(1);
        CHECK(!r.models.active&&r.loads.size()==1);
        r.uploadFails=false;r.frame(3002);CHECK(r.loads.size()==2);
        r.finish();r.frame(3003);CHECK(r.models.find(1)!=NoModel);
        r.place(2,50);r.frame(3004);r.loads.back().set_exception(std::make_exception_ptr(std::bad_alloc()));
        r.frame(3005);CHECK(r.models.find(1)!=NoModel&&r.models.find(2)==NoModel&&r.loads.size()==3);
        r.frame(6006);CHECK(r.loads.size()==4);r.finish();
    }
    {   // Released while a frame still draws: a new set waits until that frame is done.
        Rig r;r.place(1,100);r.frame(0);r.finish();r.frame(1);
        auto held=r.models.active;
        r.models.release();CHECK(!r.models.active&&r.models.find(1)==NoModel);
        r.frame(2);CHECK(r.loads.size()==1);
        held.reset();r.frame(3);CHECK(r.loads.size()==2);r.finish();r.frame(4);CHECK(r.models.find(1)==0);
    }
}

// Reflected scenes with builds finished by hand and device memory that only counts its frees.
static void mirrorBuilds(){
    using namespace nlvk::static_mirror;
    static int freed;
    struct Rig {
        State state;
        std::vector<std::promise<Arena>> builds;
        std::vector<std::shared_ptr<std::atomic<bool>>> flags;
        int uploads=0;
        bool uploadFails=false;
        Request want{{"Kalimdor",{0,0,0}},528.f,3,false};
        std::shared_ptr<const DeviceArena> scene(uint64_t now){
            return state.scene(want,now,[&](const Request&,std::shared_ptr<std::atomic<bool>> cancelled){
                flags.push_back(cancelled);builds.emplace_back();return builds.back().get_future();
            },[&](const Arena& source)->std::shared_ptr<const DeviceArena>{
                if(uploadFails)return {};
                ++uploads;
                auto next=std::make_shared<DeviceArena>();
                next->buffer=(VkBuffer)(uintptr_t)1;next->faceCount=source.nodes;
                next->destroyBuffer=[](VkDevice,VkBuffer,const VkAllocationCallbacks*){++freed;};
                return next;
            });
        }
        void finish(uint32_t id,bool good=true){Arena arena;if(good)arena.words={id};arena.nodes=id;builds.back().set_value(std::move(arena));}
    };
    {   // Filtering the only props out leaves nothing to upload. Never draw them after the build fails.
        Rig r;r.want.details=true;r.scene(0);r.finish(1);auto held=r.scene(1);
        r.want.details=false;r.scene(2);r.finish(2,false);
        CHECK(!r.scene(3)&&!r.scene(3004)&&held&&held->faceCount==1);
    }
    {   // One build at a time, and one per cell.
        freed=0;Rig r;
        CHECK(!r.scene(0)&&r.builds.size()==1);CHECK(!r.scene(1)&&r.builds.size()==1);
        r.finish(1);
        auto shown=r.scene(2);CHECK(shown&&shown->faceCount==1&&r.uploads==1);
        r.want.at.eye.x=47;CHECK(r.scene(3)==shown&&r.builds.size()==1);
        r.want.at.eye.x=60;CHECK(r.scene(4)==shown&&r.builds.size()==2);
        // The frame still holds the old scene when the new one is ready, and no third one starts meanwhile.
        r.finish(2);const auto next=r.scene(5);
        CHECK(next&&next->faceCount==2&&freed==0);
        r.want.at.eye.x=120;CHECK(r.scene(6)==next&&r.builds.size()==2);
        shown.reset();CHECK(freed==1);
        CHECK(r.scene(7)==next&&r.builds.size()==3);
        r.want.at.eye.x=300;CHECK(!r.scene(8)&&r.flags.back()->load());   // left the area being built
        r.finish(3);
    }
    {   // A reach or details change shows the old scene until the new one is ready, and never a result for older settings.
        freed=0;Rig r;
        r.scene(0);r.finish(1);const auto standard=r.scene(1);
        r.want.reach=816.f;CHECK(r.scene(2)==standard&&r.builds.size()==2);
        r.want.details=true;CHECK(r.scene(3)==standard&&r.builds.size()==2&&r.flags[1]->load());
        r.finish(2);
        CHECK(r.scene(4)==standard&&r.uploads==1&&r.builds.size()==3&&!r.flags[2]->load());
        r.finish(3);const auto detailed=r.scene(5);
        CHECK(detailed&&detailed->faceCount==3&&r.state.built.details&&r.state.built.reach==816.f);
    }
    {   // Changed and changed back while it builds: the cancelled build may be cut short, so it doesn't count.
        Rig r;r.scene(0);
        r.want.reach=480.f;r.scene(1);r.want.reach=528.f;r.scene(2);
        r.finish(1);CHECK(!r.scene(3)&&r.uploads==0&&r.builds.size()==2);
        r.finish(2);CHECK(r.scene(4));
    }
    {   // Switched off during a build and while a frame uses the scene.
        freed=0;Rig r;
        r.scene(0);r.finish(1);auto frame=r.scene(1);
        r.want.at.eye.x=60;r.scene(2);
        r.state.disable();
        CHECK(!r.state.active&&freed==0&&r.flags[1]->load());
        r.finish(2);r.state.disable();CHECK(!r.state.pending.valid());
        CHECK(!r.scene(3)&&r.uploads==1&&r.builds.size()==2);   // the frame's scene is still resident
        frame.reset();CHECK(freed==1);
        CHECK(!r.scene(4)&&r.builds.size()==3);
        r.finish(3);CHECK(r.scene(5)&&r.uploads==2);
        r.state.disable();CHECK(freed==2);
    }
    {   // Another map never shows the old one, and gives its memory back.
        freed=0;Rig r;r.scene(0);r.finish(1);r.scene(1);
        r.want.at.map="Azeroth";CHECK(!r.scene(2)&&freed==1&&r.builds.size()==2);
        r.finish(2);CHECK(r.scene(3));
    }
    {   // A failed build waits before the next try, unless other settings are asked for.
        Rig r;r.scene(0);r.finish(1,false);
        CHECK(!r.scene(10)&&r.builds.size()==1);r.scene(3009);CHECK(r.builds.size()==1);
        r.scene(3010);CHECK(r.builds.size()==2);
        r.uploadFails=true;r.finish(2);r.scene(3020);CHECK(r.builds.size()==2);
        r.uploadFails=false;r.want.details=true;r.scene(3021);CHECK(r.builds.size()==3);
        r.finish(3);CHECK(r.scene(3022));
    }
}

static void hazeHold(){
    nlvk::HazeInputs a,b;
    a.fog.on=true;a.fog.y=1.28f;a.fog.r=.3f;a.projection.nearZ=.2f;a.rows[3]=1.f;
    b.fog.on=true;b.fog.y=1.5f;b.fog.r=.1f;b.projection.nearZ=.3f;b.rows[3]=2.f;
    const auto Hold=nlvk::HazeInputsHold::HoldFrames;
    const float here[3]={-8821,617,95},nearby[3]={-8821,647,95},away[3]={-8821,667,95};
    {   // A pass with no candidate keeps the last reading (a camera angle that draws no usable model).
        nlvk::HazeInputsHold hold;
        const auto* got=hold.use(&a,true,"Azeroth",here,1);
        CHECK(got&&got->fog.y==1.28f&&got->rows[3]==1.f);
        got=hold.use(nullptr,true,"Azeroth",here,2);
        CHECK(got&&got->fog.on&&got->fog.y==1.28f&&got->fog.r==.3f&&got->projection.nearZ==.2f&&got->rows[3]==1.f);
        got=hold.use(nullptr,true,"Azeroth",here,1+Hold);
        CHECK(got&&got->fog.y==1.28f);                  // the last pass inside the hold
        CHECK(!hold.use(nullptr,true,"Azeroth",away,2+Hold));   // past it
        CHECK(!hold.use(nullptr,true,"Azeroth",here,3+Hold));   // and it stays gone
        CHECK(hold.use(&b,true,"Azeroth",here,4+Hold));         // until a new reading
    }
    {   // A camera left pointing at the sky draws no model for as long as it stays there.
        nlvk::HazeInputsHold hold;
        hold.use(&a,true,"Azeroth",here,1);
        const auto* got=hold.use(nullptr,true,"Azeroth",here,2+Hold);
        CHECK(got&&got->fog.y==1.28f);
        CHECK(hold.use(nullptr,true,"Azeroth",nearby,1+100*Hold));
        CHECK(!hold.use(nullptr,true,"Azeroth",away,2+100*Hold));   // the fog there can differ
        CHECK(!hold.use(nullptr,true,"Azeroth",here,3+100*Hold));
    }
    {   // Nothing was ever read: nothing to hold.
        nlvk::HazeInputsHold hold;
        CHECK(!hold.use(nullptr,true,"Azeroth",here,1));
    }
    {   // A fresh reading always replaces the held one, and restarts the hold.
        nlvk::HazeInputsHold hold;
        hold.use(&a,true,"Azeroth",here,1);
        const auto* got=hold.use(&b,true,"Azeroth",here,5);
        CHECK(got&&got->fog.y==1.5f&&got->rows[3]==2.f);
        got=hold.use(nullptr,true,"Azeroth",here,5+Hold);
        CHECK(got&&got->fog.y==1.5f);
        CHECK(!hold.use(nullptr,true,"Azeroth",away,6+Hold));
    }
    {   // A map change, or no camera/sky read, ends the hold at once.
        nlvk::HazeInputsHold hold;
        hold.use(&a,true,"Azeroth",here,1);
        CHECK(!hold.use(nullptr,true,"Kalimdor",here,2));
        CHECK(!hold.use(nullptr,true,"Azeroth",here,3));        // the old reading is gone, not parked
        hold.use(&a,true,"Azeroth",here,4);
        CHECK(!hold.use(nullptr,false,"Azeroth",here,5));
        CHECK(!hold.use(nullptr,true,"Azeroth",here,6));
        CHECK(!hold.use(&a,false,"Azeroth",here,7));            // no world read: even a fresh reading is not used
        hold.use(&a,true,"Azeroth",here,8);
        const auto* got=hold.use(&b,true,"Kalimdor",here,9);    // a reading on the new map is used at once
        CHECK(got&&got->fog.y==1.5f);
        CHECK(hold.use(nullptr,true,"Kalimdor",here,10));
        CHECK(!hold.use(nullptr,true,"Azeroth",here,11));
    }
}

static DrawClass record(std::initializer_list<const char*> names){
    std::vector<std::string> v(names.begin(),names.end());
    return nlvk::shaderRecordClass(v);
}

static void classes(){
    // Every family in the 26 November client's VulkanShaders/manifest.txt.
    struct Case {const char* name;DrawClass c;};
    const Case cases[]={
        {"Terrain:13",DrawClass::Terrain},{"Terrain3_pcf:40",DrawClass::Terrain},{"Terrain0_env:1",DrawClass::Terrain},{"TerrainSM:0",DrawClass::Terrain},
        {"MapObjDiffuse_T1:5",DrawClass::Wmo},{"MapObjUDiffuse_T1_Refl:2",DrawClass::Wmo},{"MapObjEnvMetal:3",DrawClass::Wmo},
        {"Diffuse_T1:7",DrawClass::Model},{"Diffuse_Env_Env:7",DrawClass::Model},{"Combiners_Mod_Mod2x:3",DrawClass::Model},
        {"CDiffuse_T1:4",DrawClass::Particle},{"Color_T1:4",DrawClass::ParticleUnlit},
        {"Diffuse_Proj_Proj:1",DrawClass::Projected},{"Color_Proj_Proj:1",DrawClass::Projected},
        {"vsLiquidWater:2",DrawClass::Liquid},{"psLiquidMagma:0",DrawClass::Liquid},{"vsLiquidProcWater_Editor:1",DrawClass::Liquid},
        {"WaterRipples:0",DrawClass::Ripples},{"DetailDoodad:3",DrawClass::Detail},
        {"rain",DrawClass::Weather},{"rain@ff",DrawClass::Weather},{"snowpoint@ff",DrawClass::Weather},{"sand:1",DrawClass::Weather},{"patter",DrawClass::Weather},
        {"ShadowMap:10",DrawClass::Shadow},{"ShadowMapSL:0",DrawClass::Shadow},
        {"FFXGauss4:0",DrawClass::PostFx},{"FFXNetherCombine:1",DrawClass::PostFx},{"Desaturate:0",DrawClass::PostFx},
        {"UI:0",DrawClass::UI},
        {"Unheard:0",DrawClass::Unknown},{"",DrawClass::Unknown},{"rainbow",DrawClass::Unknown},{"Diffuse",DrawClass::Unknown},
    };
    for(const auto& c:cases)
        if(nlvk::shaderNameClass(c.name)!=c.c){std::printf("FAIL class of %s: %s\n",c.name,nlvk::drawClassName(nlvk::shaderNameClass(c.name)));++failures;}
    // Shared records: particles win over unlit particles, as in the proxy; any other mix is unknown.
    CHECK(record({"CDiffuse_T1:2","Color_T1:2"})==DrawClass::Particle);
    CHECK(record({"Color_T1:2","CDiffuse_T1:2","Color_T1:3"})==DrawClass::Particle);
    CHECK(record({"Diffuse_T1:1","Diffuse_T2:1"})==DrawClass::Model);
    CHECK(record({"Diffuse_T1:1","MapObjDiffuse_T1:1"})==DrawClass::Unknown);
    CHECK(record({"Color_T1:1","Diffuse_T1:1"})==DrawClass::Unknown);
    CHECK(record({})==DrawClass::Unknown);
    // Pipelines: the vertex shader decides, then the pixel shader; unlisted shaders are fixed-function.
    CHECK(nlvk::pipelineClass(DrawClass::Particle,true,DrawClass::Model,true)==DrawClass::Particle);
    CHECK(nlvk::pipelineClass(DrawClass::Unknown,false,DrawClass::PostFx,true)==DrawClass::PostFx);
    CHECK(nlvk::pipelineClass(DrawClass::Unknown,false,DrawClass::Unknown,false)==DrawClass::FixedFunction);
    CHECK(nlvk::pipelineClass(DrawClass::Unknown,true,DrawClass::Unknown,false)==DrawClass::Unknown);
    // Names round-trip and are distinct.
    for(unsigned i=0;i<nlvk::DrawClassCount;++i){
        uint32_t m=0;
        CHECK(nlvk::parseDrawClasses(nlvk::drawClassName(DrawClass(i)),m)&&m==(1u<<i));
    }
}

static void hide(){
    uint32_t m=7;
    CHECK(nlvk::parseDrawClasses("",m)&&m==0);
    CHECK(nlvk::parseDrawClasses("none",m)&&m==0);
    CHECK(nlvk::parseDrawClasses("liquid, particle,Ripples",m)&&
          m==(nlvk::drawClassBit(DrawClass::Liquid)|nlvk::drawClassBit(DrawClass::Particle)|nlvk::drawClassBit(DrawClass::Ripples)));
    CHECK(nlvk::parseDrawClasses("terrain # comment\n",m)&&m==nlvk::drawClassBit(DrawClass::Terrain));
    m=5;
    CHECK(!nlvk::parseDrawClasses("liquid,lava",m)&&m==5);
    CHECK(!nlvk::parseDrawClasses("liquid;particle",m)&&m==5);
    nlvk::AoSettings s;
    CHECK(s.hideClasses==0);
    CHECK(nlvk::applyAoLine(s,"hide = wmo, model\n")&&s.hideClasses==(nlvk::drawClassBit(DrawClass::Wmo)|nlvk::drawClassBit(DrawClass::Model)));
    CHECK(!nlvk::applyAoLine(s,"hide = trees")&&s.hideClasses==(nlvk::drawClassBit(DrawClass::Wmo)|nlvk::drawClassBit(DrawClass::Model)));
    CHECK(nlvk::applyAoLine(s,"hide=")&&s.hideClasses==0);
    CHECK(nlvk::applyAoLine(s,"  hide =terrain")&&s.hideClasses==nlvk::drawClassBit(DrawClass::Terrain));
    CHECK(nlvk::applyAoLine(s,"near=3")&&s.hideClasses==nlvk::drawClassBit(DrawClass::Terrain));   // other keys leave it
}

// The mask classes and the effect mask's blend for each native blend (after the D3D9 proxy's classify).
static void masks(){
    using nlvk::Blend;namespace b=nlvk::blend;
    auto in=[](DrawClass c,uint32_t mask){return (mask&nlvk::drawClassBit(c))!=0;};
    CHECK(in(DrawClass::Liquid,nlvk::WaterMaskClasses)&&in(DrawClass::Ripples,nlvk::EffectMaskClasses));
    for(DrawClass c:{DrawClass::Particle,DrawClass::ParticleUnlit,DrawClass::Projected,DrawClass::Weather,DrawClass::FixedFunction})
        CHECK(in(c,nlvk::EffectMaskClasses)&&!in(c,nlvk::WaterMaskClasses));
    for(DrawClass c:{DrawClass::Terrain,DrawClass::Wmo,DrawClass::Model,DrawClass::Detail,DrawClass::Shadow,DrawClass::PostFx,DrawClass::UI,DrawClass::Unknown})
        CHECK(!in(c,nlvk::EffectMaskClasses|nlvk::WaterMaskClasses));
    CHECK(!(nlvk::EffectMaskClasses&nlvk::WaterMaskClasses));

    auto make=[](uint32_t src,uint32_t dst){Blend n;n.enable=true;n.srcColor=src;n.dstColor=dst;n.srcAlpha=src;n.dstAlpha=dst;return n;};
    auto is=[](const Blend& o,uint32_t sc,uint32_t dc,uint32_t sa,uint32_t da){
        return o.enable&&o.writeMask==0xf&&o.colorOp==b::Add&&o.alphaOp==b::Add&&o.srcColor==sc&&o.dstColor==dc&&o.srcAlpha==sa&&o.dstAlpha==da;};
    Blend o;
    Blend rain=make(b::DstColor,b::SrcColor);
    CHECK(nlvk::blendRain(rain)&&is(rain,b::SrcAlpha,b::OneMinusSrcAlpha,b::SrcAlpha,b::OneMinusSrcAlpha));
    CHECK(nlvk::effectBlend(rain,false,o)&&o.srcAlpha==b::One);
    CHECK(nlvk::modelOverlay(make(b::SrcAlpha,b::OneMinusSrcAlpha),false));
    CHECK(nlvk::modelOverlay(make(b::One,b::OneMinusSrcAlpha),false));
    CHECK(nlvk::modelOverlay(make(b::SrcAlpha,b::One),false));
    CHECK(!nlvk::modelOverlay(make(b::One,b::Zero),false));
    CHECK(!nlvk::modelOverlay(make(b::DstColor,b::SrcColor),false));
    for(auto src:{b::SrcAlpha,b::One}){
        auto faded=make(src,b::OneMinusSrcAlpha);
        CHECK(nlvk::modelOverlay(faded,true));
        CHECK(!nlvk::effectSurface(DrawClass::Model,faded,true));
        CHECK(nlvk::effectBlend(faded,nlvk::effectSurface(DrawClass::Model,faded,true),o)&&
              is(o,b::Zero,b::OneMinusSrcAlpha,b::One,b::OneMinusSrcAlpha));
        faded.writeMask=8;
        CHECK(!nlvk::modelOverlay(faded,true));
    }
    CHECK(!nlvk::modelOverlay(make(b::SrcAlpha,b::One),true));
    CHECK(!nlvk::modelOverlay(make(b::One,b::Zero),true));
    CHECK(nlvk::effectSurface(DrawClass::Model,Blend{},true));
    Blend separate=make(b::DstColor,b::SrcColor);separate.srcAlpha=b::One;separate.dstAlpha=b::Zero;
    CHECK(nlvk::blendRain(separate)&&is(separate,b::SrcAlpha,b::OneMinusSrcAlpha,b::One,b::Zero));
    Blend additive=make(b::SrcAlpha,b::One);
    CHECK(!nlvk::blendRain(additive)&&is(additive,b::SrcAlpha,b::One,b::SrcAlpha,b::One));
    // Alpha and premultiplied layers without depth writes: coverage a + (1 - a) A, earlier light attenuated.
    CHECK(nlvk::effectBlend(make(b::SrcAlpha,b::OneMinusSrcAlpha),false,o)&&is(o,b::Zero,b::OneMinusSrcAlpha,b::One,b::OneMinusSrcAlpha));
    CHECK(nlvk::effectBlend(make(b::One,b::OneMinusSrcAlpha),false,o)&&is(o,b::Zero,b::OneMinusSrcAlpha,b::One,b::OneMinusSrcAlpha));
    // With depth writes the layer hides what is under it and adds no coverage.
    CHECK(nlvk::effectBlend(make(b::SrcAlpha,b::OneMinusSrcAlpha),true,o)&&is(o,b::Zero,b::OneMinusSrcAlpha,b::Zero,b::OneMinusSrcAlpha));
    // Opaque: full coverage from the shader's alpha, or a clear when it writes depth.
    Blend opaque;
    CHECK(nlvk::effectBlend(opaque,false,o)&&is(o,b::Zero,b::Zero,b::One,b::Zero));
    CHECK(nlvk::effectBlend(opaque,true,o)&&is(o,b::Zero,b::Zero,b::Zero,b::Zero));
    CHECK(nlvk::effectBlend(make(b::One,b::Zero),false,o)&&is(o,b::Zero,b::Zero,b::One,b::Zero));
    // Additive light lands in rgb with the native factors; coverage stays.
    CHECK(nlvk::effectBlend(make(b::One,b::One),false,o)&&is(o,b::One,b::One,b::Zero,b::One));
    CHECK(nlvk::effectBlend(make(b::SrcAlpha,b::One),false,o)&&is(o,b::SrcAlpha,b::One,b::Zero,b::One));
    CHECK(!nlvk::effectBlend(make(b::One,b::One),true,o));
    // Modulation scales the light under it.
    CHECK(nlvk::effectBlend(make(b::DstColor,b::Zero),false,o)&&is(o,b::DstColor,b::Zero,b::Zero,b::One));
    CHECK(nlvk::effectBlend(make(b::Zero,b::SrcColor),true,o)&&is(o,b::Zero,b::SrcColor,b::Zero,b::One));
    CHECK(nlvk::effectBlend(make(b::DstColor,b::SrcColor),false,o)&&is(o,b::DstColor,b::SrcColor,b::Zero,b::One));
    // Anything else, or a draw without colour writes, leaves no mark.
    CHECK(!nlvk::effectBlend(make(b::OneMinusDstColor,b::One),false,o));
    CHECK(!nlvk::effectBlend(make(b::SrcAlpha,b::OneMinusSrcColor),false,o));
    Blend noColor=make(b::SrcAlpha,b::OneMinusSrcAlpha);noColor.writeMask=8;
    CHECK(!nlvk::effectBlend(noColor,false,o));
    Blend subtract=make(b::One,b::One);subtract.colorOp=2;   // VK_BLEND_OP_REVERSE_SUBTRACT
    CHECK(!nlvk::effectBlend(subtract,false,o));
    // A draw that writes neither colour nor depth (an occlusion query box) changes nothing a mask could hold:
    // the replay skips it instead of reporting the mask incomplete (which turned shadows and fog off).
    Blend silent;silent.writeMask=0;
    CHECK(nlvk::maskInert(silent,false));
    CHECK(!nlvk::maskInert(silent,true));
    CHECK(!nlvk::maskInert(noColor,false));
    CHECK(!nlvk::maskInert(subtract,false));
    // Blended built-in programs (plain NPC names) stay overlays despite depth writes; others are surfaces.
    const Blend text=make(b::SrcAlpha,b::OneMinusSrcAlpha);
    CHECK(!nlvk::effectSurface(DrawClass::FixedFunction,text,true));
    CHECK(nlvk::effectSurface(DrawClass::FixedFunction,opaque,true));
    CHECK(nlvk::effectSurface(DrawClass::Particle,text,true));
    CHECK(!nlvk::effectSurface(DrawClass::Particle,text,false));
    // The client's unlisted M2 programs (fragment hashes from the layer's `unmatched:` log lines) cannot be folded, so a cobweb
    // that alpha blends over depth without writing it must not leave coverage that hides it from world fog. Other
    // built-in programs, names, overlays and other blends keep their marks.
    const uint64_t modelFragment=UINT64_C(0xccbaf1a7aaafd4e0);
    CHECK(nlvk::unlistedModelProgram(modelFragment)&&nlvk::unlistedModelProgram(UINT64_C(0xadbf56eea6e0bccb)));
    CHECK(nlvk::worldAlphaUnfolded(DrawClass::FixedFunction,modelFragment,text,true,false,false));
    CHECK(!nlvk::worldAlphaUnfolded(DrawClass::FixedFunction,0,text,true,false,false));                       // another built-in program
    CHECK(!nlvk::worldAlphaUnfolded(DrawClass::FixedFunction,modelFragment,text,true,true,false));            // depth writes
    CHECK(!nlvk::worldAlphaUnfolded(DrawClass::FixedFunction,modelFragment,text,false,false,false));          // no depth test
    CHECK(!nlvk::worldAlphaUnfolded(DrawClass::FixedFunction,modelFragment,text,true,false,true));            // stencil
    CHECK(!nlvk::worldAlphaUnfolded(DrawClass::FixedFunction,modelFragment,make(b::SrcAlpha,b::One),true,false,false));
    CHECK(nlvk::worldAlphaUnfolded(DrawClass::FixedFunction,modelFragment,make(b::DstColor,b::Zero),true,false,false));   // modulate: fog cannot fold either
    CHECK(!nlvk::worldAlphaUnfolded(DrawClass::Particle,modelFragment,text,true,false,false));
    // World-name blend: the five D3D9 cases.
    // The stock world-name program, by the logged hashes of its vertex (3172 bytes) and fragment (7112 bytes) modules.
    CHECK(nlvk::stockNameProgram(UINT64_C(0xe120ca3e3ec4864a),UINT64_C(0xdc13e2c02ff42deb)));
    CHECK(!nlvk::stockNameProgram(UINT64_C(0xe120ca3e3ec4864a),UINT64_C(0xfa615b14d14ee601)));
    CHECK(!nlvk::stockNameProgram(0,0));
    CHECK(nlvk::nameBlend(make(b::SrcAlpha,b::OneMinusSrcAlpha)));
    CHECK(nlvk::nameBlend(make(b::SrcAlpha,b::One)));
    CHECK(!nlvk::nameBlend(make(b::SrcAlpha,b::Zero)));
    CHECK(!nlvk::nameBlend(make(b::SrcAlpha,b::SrcColor)));
    CHECK(!nlvk::nameBlend(make(b::One,b::OneMinusSrcAlpha)));
    CHECK(!nlvk::nameBlend(noColor));
    Blend off=make(b::SrcAlpha,b::OneMinusSrcAlpha);off.enable=false;
    CHECK(!nlvk::nameBlend(off));
}

// With a manifest path: every record of the client's VulkanShaders/manifest.txt must get a class, so a
// client build with new shader families fails here instead of drawing as "unknown".
static void manifest(const char* path){
    FILE* f=std::fopen(path,"r");
    if(!f){std::printf("FAIL cannot open %s\n",path);++failures;return;}
    std::vector<std::string> names;std::string record;
    unsigned records=0,unknown=0;
    unsigned perClass[nlvk::DrawClassCount]={};
    auto flush=[&]{
        if(record.empty())return;
        const DrawClass c=nlvk::shaderRecordClass(names);
        ++records;++perClass[unsigned(c)];
        if(c==DrawClass::Unknown&&++unknown<=10)std::printf("FAIL unclassified record %s (%s)\n",record.c_str(),names.empty()?"no names":names[0].c_str());
        names.clear();record.clear();
    };
    char line[1024];
    while(std::fgets(line,sizeof line,f)){
        char a[512]={};
        if(std::sscanf(line,"record %511s",a)==1){flush();record=a;}
        else if(std::sscanf(line,"name %511s",a)==1)names.push_back(a);
    }
    flush();
    std::fclose(f);
    failures+=unknown;
    CHECK(records>1000);
    std::printf("manifest: %u records:",records);
    for(unsigned i=0;i<nlvk::DrawClassCount;++i)if(perClass[i])std::printf(" %s=%u",nlvk::drawClassName(DrawClass(i)),perClass[i]);
    std::printf("\n");
}

static void waterCaptureOrder(){
    using nlvk::DrawClass;
    using nlvk::LiquidOrder;
    using nlvk::WaterCaptureStatus;
    auto plan=[](std::initializer_list<LiquidOrder> orders){
        return nlvk::planWaterCapture(orders.size(),[&](size_t i){return orders.begin()[i];});
    };
    LiquidOrder opaque=LiquidOrder::Empty, blend=LiquidOrder::Empty, liquid=LiquidOrder::Empty;
    nlvk::noteLiquidOrder(opaque,DrawClass::Terrain);
    nlvk::noteLiquidOrder(blend,DrawClass::Particle);
    nlvk::noteLiquidOrder(liquid,DrawClass::Liquid);
    nlvk::noteLiquidOrder(liquid,DrawClass::Model); // draws after the boundary stay in place
    nlvk::noteLiquidOrder(liquid,DrawClass::Ripples);
    const auto ready=plan({opaque,blend,LiquidOrder::Empty,liquid});
    CHECK(ready.status==WaterCaptureStatus::Ready&&ready.before==3);
    CHECK(plan({opaque,blend}).status==WaterCaptureStatus::NoLiquid);
    CHECK(plan({LiquidOrder::Empty,liquid}).status==WaterCaptureStatus::NoPrefix);
    CHECK(plan({opaque,liquid,LiquidOrder::Unclassified}).status==WaterCaptureStatus::Ready);

    nlvk::noteLiquidOrder(blend,DrawClass::Liquid);
    const auto mixed=plan({opaque,blend,liquid});
    CHECK(mixed.status==WaterCaptureStatus::MixedSecondary&&mixed.before==1);
    for(DrawClass draw:{DrawClass::Unknown,DrawClass::Ripples}){
        LiquidOrder unclassified=LiquidOrder::Empty;
        nlvk::noteLiquidOrder(unclassified,draw);
        nlvk::noteLiquidOrder(unclassified,DrawClass::Liquid);
        const auto rejected=plan({opaque,unclassified,liquid});
        CHECK(rejected.status==WaterCaptureStatus::Unclassified&&rejected.before==1);
    }
}

static void liquidArchive(const char* path,bool indoors){
    NorthlightLiquidArchive::LiquidTiles archive;
    CHECK(archive.open(path));
    float eye[]={-2,-2,3},depth=0;
    unsigned kind=0;
    for(unsigned attempt=0;attempt<1000&&!kind;++attempt){
        kind=archive.sample("Kalimdor",eye,depth);
        if(!kind)std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(kind==1&&depth==5);
    eye[2]=9;
    CHECK(!archive.sample("Kalimdor",eye,depth)&&depth==0);
    eye[2]=.5f;
    CHECK(!archive.sample("Kalimdor",eye,depth)&&depth==0);
    const float wmo[]={-11,-11,4};
    CHECK(archive.sample("Kalimdor",wmo,depth)==(indoors?3u:0u));
    CHECK(depth==(indoors?3.f:0.f));

    using NorthlightLiquidArchive::LiquidMedia;
    const auto media=LiquidMedia::build(*archive.window.cells);
    CHECK(media->startX==4096&&media->startY==4096&&media->slime==indoors&&!media->magma);
    const auto texel=[&](int x,int y){return media->texels[size_t(y)*LiquidMedia::Width+size_t(x)];};
    CHECK((texel(0,0)==std::array<float,4>{8,8,LiquidMedia::Empty,-LiquidMedia::Empty}));
    const auto slime=texel(2,2);
    CHECK(slime[2]==(indoors?5.f:LiquidMedia::Empty)&&slime[3]==(indoors?9.f:-LiquidMedia::Empty));
    CHECK(texel(4,4)[3]==-LiquidMedia::Empty&&texel(LiquidMedia::Side,0)[0]==LiquidMedia::Empty);
    CHECK(LiquidMedia::build({})->texels.empty());
}

static void gpuBudgetFogSteps(){
    for(unsigned level=0;level<=2;++level)CHECK(nlvk::fogStepsRegister(level)==48.f);
    CHECK(nlvk::fogStepsRegister(3)==40.f);
    CHECK(nlvk::fogStepsRegister(NorthlightGpuBudget::MaxLevel)==40.f);
    // The froxel atlas keeps its history until the budget reaches the level that cuts fog steps.
    for(unsigned level=0;level<=2;++level)CHECK(nlvk::fogFroxelHistory(level));
    CHECK(!nlvk::fogFroxelHistory(3)&&!nlvk::fogFroxelHistory(NorthlightGpuBudget::MaxLevel));
}

static void clientWeather(){
    using NorthlightWeather::Kind;
    // The draws saturate at a full storm, so the client's own strength wins.
    NorthlightWeatherMemory::Reading client;
    client.valid=true;client.kind=Kind::Rain;client.intensity=.8f;
    NorthlightWeather::Tracker read,drawn;
    for(int i=0;i<200;++i){
        read.frame(nlvk::weatherSample(1.f,0.f,client),.05f);
        drawn.frame(nlvk::weatherSample(0.f,1.f,{}),.05f);
    }
    CHECK(read.state().kind==Kind::Rain&&std::abs(NorthlightWeather::stormWeight(read.state(),true)-.8f)<1e-4f);
    CHECK(drawn.state().kind==Kind::Snow&&NorthlightWeather::stormWeight(drawn.state(),true)>.95f);
    CHECK(nlvk::weatherSample(0.f,0.f,{}).kind==Kind::None);
}

static void submergedWeather(){
    using NorthlightWeather::Kind;
    nlvk::SubmergedWeather weather;
    const NorthlightWeather::State drawn{Kind::Snow,.5f,1.f};
    NorthlightX64World::StockPrecipitationSample rain;
    rain.kind=Kind::Rain;rain.intensity=.75f;
    CHECK(weather.update(nullptr,drawn,1000).kind==Kind::Snow);
    const auto read=weather.update(&rain,{},1010);
    CHECK(read.kind==Kind::Rain&&read.intensity==.75f&&NorthlightWeather::stormWeight(read,true)==.75f);
    // The client can change its weather during a read. One failed read must not make the rings flicker.
    CHECK(weather.update(nullptr,{},1500).kind==Kind::Rain);
    CHECK(weather.update(nullptr,{},1011+nlvk::SubmergedWeather::HoldMs).kind==Kind::None);
}

static void framePacing(){
    using P=nlvk::FramePacing;
    constexpr uint64_t Ms=1000000;
    P pacing;
    uint64_t now=1000*Ms;
    unsigned long long frame=0;
    const auto step=[&](double ms,float gpu=-1.f){now+=uint64_t(ms*double(Ms));return pacing.present(now,++frame,gpu);};
    CHECK(step(16).spike.empty());   // the first present only starts the clock
    for(int i=0;i<100;++i)CHECK(step(16.7).spike.empty());
    pacing.add(P::SubmitHook,3*Ms);pacing.add(P::SubmitHook,Ms);pacing.add(P::SubmitDriver,Ms/2);
    pacing.add(P::PresentPrep,Ms/4);pacing.add(P::PresentCall,100*Ms);pacing.add(P::GiFrame,2*Ms);
    const auto spike=step(120,1.5f).spike;
    CHECK(spike.find("PACING spike present=102 interval=120.0 ms")==0);
    CHECK(spike.find("submit 4.00 ms (driver 0.50 ms, 2 calls)")!=std::string::npos);
    CHECK(spike.find("present prep 0.25 ms call 100.00 ms acquire 0.00 ms app fence waits 0.00 ms elsewhere 15.8 ms")!=std::string::npos);
    CHECK(spike.find("gi 2.00 ms")!=std::string::npos&&spike.find("layer gpu 1.50 ms")!=std::string::npos);
    CHECK(spike.find("since last spike first |")!=std::string::npos);
    CHECK(step(16.7).spike.empty());   // the parts were consumed by the spike
    CHECK(step(30).spike.empty());     // under 2.5x the average
    pacing.add(P::PresentCall,100*Ms);
    const auto second=step(200).spike;
    CHECK(second.find("layer gpu n/a")!=std::string::npos);
    CHECK(second.find("since last spike 3 presents, 247 ms")!=std::string::npos);
    // A lasting slowdown becomes the average instead of a line per frame.
    unsigned lines=0;
    for(int i=0;i<300;++i)lines+=!step(60).spike.empty();
    CHECK(lines>0&&lines<40);
    CHECK(step(60).spike.empty());
    // Time spent paused is not a spike, and hook time from the pause is dropped.
    pacing.pause();
    pacing.add(P::PresentCall,100*Ms);
    CHECK(step(5000).spike.empty());
    for(int i=0;i<10;++i)CHECK(step(16.7).spike.empty());
    const auto resumed=step(120).spike;
    CHECK(resumed.find("interval=120.0 ms")!=std::string::npos&&resumed.find("call 0.00 ms")!=std::string::npos);
    NorthlightDiagnostics::configure(false);
    {nlvk::PacingScope off(pacing,P::SubmitHook);}
    NorthlightDiagnostics::configure(true);
    CHECK(step(120).spike.find("0 calls")!=std::string::npos);

    P capped;
    uint64_t at=1000*Ms;
    unsigned logged=0,summaries=0;
    std::string summary;
    const auto tick=[&](uint64_t ms){
        at+=ms*Ms;
        const auto r=capped.present(at,0,-1.f);
        logged+=!r.spike.empty();
        if(!r.summary.empty()){++summaries;summary=r.summary;}
    };
    capped.present(at,0,-1.f);
    for(unsigned i=0;i<P::MaxSpikeLines+20;++i){
        for(int k=0;k<40;++k)tick(16);
        tick(200);
    }
    CHECK(logged==P::MaxSpikeLines&&summaries>0);
    CHECK(summary.find("PACING summary")==0&&summary.find("p99=")!=std::string::npos&&summary.find("max=200.00")!=std::string::npos);
}

// World recording is inside the interval and holds the point shadow time, which holds the lamp actor time.
static void framePacingWorldRecord(){
    using P=nlvk::FramePacing;
    constexpr uint64_t Ms=1000000;
    P pacing;
    uint64_t now=1000*Ms;
    unsigned long long frame=0;
    const auto step=[&](double ms){now+=uint64_t(ms*double(Ms));return pacing.present(now,++frame,-1.f);};
    const auto run=[&](P::Part part,uint64_t ms){pacing.begin(part);pacing.end(part,ms*Ms);};
    const auto has=[](const std::string& line,const char* text){return line.find(text)!=std::string::npos;};
    step(10);
    for(int i=0;i<50;++i)step(10);

    // Nested parts are reported but only the outer time leaves the residual.
    pacing.begin(P::WorldPassRecord);pacing.begin(P::PointShadowCpu);
    run(P::LampActorsCpu,10);
    pacing.end(P::PointShadowCpu,20*Ms);pacing.end(P::WorldPassRecord,30*Ms);
    run(P::SubmitHook,5);
    auto spike=step(100).spike;
    CHECK(has(spike,"elsewhere 95.0 ms"));
    CHECK(has(spike,"world record 30.00 ms (point shadows 20.00 ms, lamp actors 10.00 ms) unexplained 65.0 ms"));
    CHECK(!has(spike,"[overlap]")&&!has(spike,"[spans present]"));
    spike=step(100).spike;   // consumed
    CHECK(has(spike,"world record 0.00 ms (point shadows 0.00 ms, lamp actors 0.00 ms) unexplained 100.0 ms"));

    // Two outer parts open at once: more time than the interval holds, so the residuals stop at zero.
    pacing.begin(P::WorldPassRecord);pacing.begin(P::FenceWait);
    pacing.end(P::FenceWait,90*Ms);pacing.end(P::WorldPassRecord,90*Ms);
    spike=step(100).spike;
    CHECK(has(spike,"elsewhere 10.0 ms")&&has(spike,"unexplained 0.0 ms [overlap]")&&!has(spike,"[spans present]"));
    CHECK(!has(step(100).spike,"[overlap]"));

    // A world pass still recording at a present: that interval misses its time and the next gets all of it.
    pacing.begin(P::WorldPassRecord);
    CHECK(has(step(100).spike,"world record 0.00 ms (point shadows 0.00 ms, lamp actors 0.00 ms) unexplained 100.0 ms [spans present]"));
    pacing.end(P::WorldPassRecord,120*Ms);
    CHECK(has(step(100).spike,"world record 120.00 ms (point shadows 0.00 ms, lamp actors 0.00 ms) unexplained 0.0 ms [spans present]"));
    CHECK(!has(step(100).spike,"[spans present]"));

    // An overlap that goes on past the present is flagged on both sides of it.
    pacing.begin(P::WorldPassRecord);pacing.begin(P::SubmitHook);
    CHECK(has(step(100).spike,"[overlap] [spans present]"));
    pacing.end(P::SubmitHook,Ms);pacing.end(P::WorldPassRecord,Ms);
    CHECK(has(step(100).spike,"[overlap] [spans present]"));

    // Each summary covers its own window.
    pacing.pause();
    step(10);
    std::string summary;
    const auto window=[&](bool busy){
        for(unsigned i=0;i<P::SummaryFrames;++i){
            if(busy){
                if(i==2)pacing.end(P::FenceWait,0);
                run(P::WorldPassRecord,4);pacing.add(P::PointShadowCpu,2*Ms);pacing.add(P::LampActorsCpu,Ms);
                if(i==0){pacing.begin(P::WorldPassRecord);pacing.begin(P::Acquire);pacing.end(P::Acquire,0);pacing.end(P::WorldPassRecord,0);}
                if(i==1)pacing.begin(P::FenceWait);
            }
            summary=step(busy&&i<3?100:10).summary;
            CHECK(summary.empty()==(i+1<P::SummaryFrames));
        }
    };
    window(true);
    CHECK(has(summary,"world record 4.000 (point shadows 2.000 lamp actors 1.000) elsewhere 10.000 unexplained 6.000 | overlap frames=1 spanning frames=2"));
    CHECK(has(summary,"max=100.00 ms")&&has(summary,"residual frames=597"));
    window(false);
    CHECK(has(summary,"world record 0.000 (point shadows 0.000 lamp actors 0.000) elsewhere 10.000 unexplained 10.000 | overlap frames=0 spanning frames=0"));
    CHECK(has(summary,"residual frames=600"));
    pacing.begin(P::Acquire);
    window(false);
    CHECK(has(summary,"elsewhere n/a unexplained n/a")&&has(summary,"residual frames=0"));
    pacing.end(P::Acquire,0);

    // Diagnostics off measures nothing. A scope opened before the switch still closes.
    NorthlightDiagnostics::configure(false);
    {nlvk::PacingScope world(pacing,P::WorldPassRecord);nlvk::PacingScope wait(pacing,P::FenceWait);}
    NorthlightDiagnostics::configure(true);
    spike=step(100).spike;
    CHECK(has(spike,"world record 0.00 ms")&&!has(spike,"[overlap]"));
    {nlvk::PacingScope world(pacing,P::WorldPassRecord);NorthlightDiagnostics::configure(false);}
    NorthlightDiagnostics::configure(true);
    CHECK(!has(step(100).spike,"[spans present]"));
}

// Point shadow counts are totals for the same window as the summary.
static void framePacingPointShadowWork(){
    using P=nlvk::FramePacing;
    constexpr uint64_t Ms=1000000;
    P pacing;
    uint64_t now=1000*Ms;
    unsigned long long frame=0;
    const auto step=[&]{now+=10*Ms;return pacing.present(now,++frame,-1.f);};
    const auto has=[](const std::string& line,const char* text){return line.find(text)!=std::string::npos;};
    const auto window=[&](bool busy){
        std::string line;
        for(unsigned i=0;i<P::SummaryFrames;++i){
            if(busy){
                pacing.count(P::ShadowPasses);
                pacing.count(P::SlotsRecorded,2);pacing.count(P::FacesRecorded,7);pacing.count(P::FacesNotScheduled,5);
                if(i%2)pacing.count(P::SlotsHeld);
                if(i%3==0)pacing.count(P::SlotsNotDue);
                if(i<4)pacing.count(P::SlotsWithoutCasters);
                pacing.count(P::ActorFacesReached,4);pacing.count(P::ActorFacesMerged,2);
                if(i==0)pacing.count(P::ActorFacesOverLimit,2);
            }
            const auto report=step();
            CHECK(report.pointShadows.empty()==report.summary.empty());
            CHECK(report.pointShadows.empty()==(i+1<P::SummaryFrames));
            line=report.pointShadows;
        }
        return line;
    };
    const char* const busy="frames=600 passes=600 | recorded slots=1200 faces=4200"
        " | skipped slots: no casters=4 not due=200 held=300, faces not scheduled=3000"
        " | lamp actor faces: reached=2400 merged=1200 over limit=2";
    const char* const idle="frames=600 passes=0 | recorded slots=0 faces=0"
        " | skipped slots: no casters=0 not due=0 held=0, faces not scheduled=0"
        " | lamp actor faces: reached=0 merged=0 over limit=0";

    pacing.count(P::FacesRecorded,9);   // before the first present, which only starts the clock
    step();
    auto line=window(true);
    CHECK(line.find("PACING point shadows present=601 ")==0&&has(line,busy));
    CHECK(has(window(false),idle));

    // A pause drops the unfinished window.
    pacing.count(P::FacesRecorded,9);
    step();
    pacing.pause();
    step();
    CHECK(has(window(false),idle));

    NorthlightDiagnostics::configure(false);
    pacing.count(P::FacesRecorded,9);
    NorthlightDiagnostics::configure(true);
    CHECK(has(window(false),idle));
}

// The steps of the lamp actor work are means per frame, its counts are totals, both for the summary's window.
static void framePacingLampActorSteps(){
    using P=nlvk::FramePacing;
    constexpr uint64_t Ms=1000000;
    P pacing;
    uint64_t now=1000*Ms;
    unsigned long long frame=0;
    const auto step=[&]{now+=10*Ms;return pacing.present(now,++frame,-1.f);};
    const auto has=[](const std::string& line,const char* text){return line.find(text)!=std::string::npos;};
    const auto window=[&](bool busy){
        std::string line;
        for(unsigned i=0;i<P::SummaryFrames;++i){
            if(busy){
                pacing.add(P::LampActorsCpu,8*Ms);
                pacing.add(P::LampActorVisit,Ms);pacing.add(P::LampActorCulled,Ms/2);pacing.add(P::LampActorRoots,4*Ms);
                pacing.add(P::LampActorTests,2*Ms);
                if(i%2)pacing.add(P::LampActorDraw,Ms);
                pacing.count(P::ActorDraws,700);pacing.count(P::ActorInstances,900);
                pacing.count(P::ActorCulledItems,8192);pacing.count(P::ActorPlacementTests,4000000);
            }
            const auto report=step();
            CHECK(report.lampActors.empty()==report.summary.empty());
            line=report.lampActors;
        }
        return line;
    };
    const char* const busy="frames=600 | per frame: visit 1.000 culled list 0.500 roots 4.000 lamp tests 2.000 draw 0.500 of 8.000 ms"
        " | draws=420000 instances=540000 culled items=4915200 placed models tested=2400000000";
    const char* const idle="frames=600 | per frame: visit 0.000 culled list 0.000 roots 0.000 lamp tests 0.000 draw 0.000 of 0.000 ms"
        " | draws=0 instances=0 culled items=0 placed models tested=0";

    pacing.count(P::ActorDraws,9);   // before the first present, which only starts the clock
    step();
    const auto line=window(true);
    CHECK(line.find("PACING lamp actors present=601 ")==0&&has(line,busy));
    CHECK(has(window(false),idle));

    // The steps follow each other without a gap, so together they fill the scope around them.
    const auto spend=[](uint64_t ns){const auto from=P::nowNs();while(P::nowNs()-from<ns){}};
    {
        const nlvk::PacingScope whole(pacing,P::LampActorsCpu);
        nlvk::PacingSteps steps(pacing,P::LampActorVisit);
        spend(30*Ms);
        steps.next(P::LampActorRoots);
        spend(60*Ms);
    }
    const auto text=window(false);
    double visit=0,culled=0,roots=0,tests=0,draw=0,total=0;
    const auto from=text.find("visit ");
    CHECK(from!=std::string::npos&&std::sscanf(text.c_str()+from,"visit %lf culled list %lf roots %lf lamp tests %lf draw %lf of %lf ms",
                                               &visit,&culled,&roots,&tests,&draw,&total)==6);
    CHECK(visit>=.05&&roots>=.1&&culled==0&&tests==0&&draw==0&&std::fabs(visit+roots-total)<=.05*total);

    // Diagnostics off measures nothing, also for steps that go on after it is turned on.
    NorthlightDiagnostics::configure(false);
    {
        nlvk::PacingSteps steps(pacing,P::LampActorVisit);
        pacing.count(P::ActorDraws,9);
        NorthlightDiagnostics::configure(true);
        spend(6*Ms);
        steps.next(P::LampActorRoots);
        spend(6*Ms);
    }
    CHECK(has(window(false),idle));
}

// The GPU can still work on the last three frames while the next one is recorded, and a frame has three timed recordings.
static void gpuTimerSlots(){
    using nlvk::TimerSlot;
    nlvk::WorldTimerPrefix prefix;
    CHECK(!prefix.reuse(false,true)); // the first pre-water copy opens a slot
    CHECK(prefix.reuse(true,true));   // a second split shares it
    CHECK(prefix.reuse(true,false));  // the world consumes the prefix exactly once
    CHECK(!prefix.reuse(true,false));
    CHECK(prefix.reuse(true,true));   // an early spell pass already owns the slot
    CHECK(!prefix.reuse(true,false));
    CHECK(!prefix.reuse(false,true));
    CHECK(!prefix.reuse(false,false)); // another command buffer must never steal the slot
    constexpr unsigned PerFrame=3,InFlight=3;
    for(unsigned recording=nlvk::TimerSlots;recording<20*PerFrame;++recording){
        const unsigned returning=(recording-nlvk::TimerSlots)/PerFrame,frame=recording/PerFrame;
        const bool finished=returning+InFlight<frame;
        CHECK(nlvk::timerSlot(true,finished,false,false)==TimerSlot::Complete);
    }
    // A recording the GPU is still working on keeps its slot, or its remaining times would be lost.
    CHECK(nlvk::timerSlot(true,false,false,false)==TimerSlot::Busy);
    CHECK(nlvk::timerSlot(true,false,true,false)==TimerSlot::Partial&&nlvk::timerSlot(true,false,false,true)==TimerSlot::Partial);
    CHECK(nlvk::timerSlot(false,false,false,false)==TimerSlot::Busy&&nlvk::timerSlot(false,false,true,false)==TimerSlot::Abandoned);
}

// Tideglass is left out only after a run of hidden answers, and any sign of water draws it again.
static void hiddenWater(){
    using W=nlvk::HiddenWater;
    const auto hide=[](W& water,unsigned draws){for(unsigned i=0;i<W::Confirm;++i)water.answer(water.frame(draws),false);};
    W water;
    CHECK(!water.skip());
    for(unsigned i=1;i<W::Confirm;++i)water.answer(water.frame(4),false);
    CHECK(!water.skip());
    water.answer(water.frame(4),false);
    // One frame in between is drawn, then the skipping goes on.
    for(unsigned round=0;round<2;++round){
        for(unsigned i=0;i<W::Refresh;++i)CHECK(water.skip());
        CHECK(!water.skip());
    }
    CHECK(water.skip());
    water.answer(water.frame(4),true);
    CHECK(!water.skip());

    // More water in view: answers about the older frames do not hide it.
    hide(water,4);
    CHECK(water.skip());
    const unsigned old=water.frame(4);
    water.frame(5);
    CHECK(!water.skip());
    for(unsigned i=0;i<W::Confirm;++i)water.answer(old,false);
    CHECK(!water.skip());
    hide(water,5);
    CHECK(water.skip());
    water.frame(3);
    CHECK(water.skip());
    // A visible answer counts however old it is.
    water.answer(old,true);
    CHECK(!water.skip());
    hide(water,3);
    water.restart();
    CHECK(!water.skip());
}

// GPU stage times land in the window they were recorded in, whenever the results arrive.
static void gpuStageWindow(){
    using W=nlvk::GpuStageWindow;
    constexpr uint64_t Full=~0ull,Ms=1000;   // ticks per millisecond
    constexpr unsigned Frames=nlvk::FramePacing::SummaryFrames;
    const auto has=[](const std::string& line,const char* text){return line.find(text)!=std::string::npos;};
    struct Run{
        W window;
        unsigned long long frame=0;
        std::vector<std::string> lines;
        void present(bool ends=false){for(auto& line:window.present(++frame,ends))lines.push_back(line);}
        void idle(unsigned count){for(unsigned i=0;i<count;++i)present();}
        void resolve(W::Tag tag,const std::vector<W::Stage>& stages,bool complete=true,uint64_t mask=~0ull){
            window.resolve(tag,stages,complete,mask,1.0/double(Ms));
        }
        std::string take(){
            CHECK(lines.size()==1);
            std::string line=lines.empty()?"":lines[0];
            lines.clear();
            return line;
        }
    };

    {   // Intermittent and overlapping stages. The mean covers every measured frame, also those without the stage.
        Run run;
        run.resolve(run.window.begin(),{{"ao",0,900*Ms}});   // before the first present
        run.present();
        for(unsigned i=0;i<Frames;++i){
            const uint64_t t=uint64_t(i+1)*100*Ms;
            std::vector<W::Stage> stages{{"ao",t,t+4*Ms},{"point shadow lighting",t+3*Ms,t+5*Ms},{"point shadow lighting",t+4*Ms,t+6*Ms}};
            if(i%2)stages.push_back({"point shadow faces",t+10*Ms,t+12*Ms});
            if(i%4==0)stages.push_back({"point shadow actors",t+1*Ms,t+2*Ms});
            run.resolve(run.window.begin(),stages);
            run.present(i+1==Frames);
            CHECK(run.lines.empty()==(i+1<Frames));
        }
        const auto line=run.take();
        CHECK(line=="PACING gpu stages present=601 frames=600 measured=600 incomplete=0 missing=0 | ms per measured frame:"
                    " point shadow faces 1.000 (300), actors 0.250 (150), lighting 3.000 (1200), all stages 7.000 (2250)"
                    " | dropped recordings=0 untimed stages=0");
    }
    {   // Stages of two recordings and of neighbouring frames can overlap too, in any order of arrival.
        Run run;
        run.present();
        const auto first=run.window.begin(),second=run.window.begin();
        run.present();
        const auto third=run.window.begin();
        run.resolve(third,{{"ao",9*Ms,15*Ms}});
        run.resolve(second,{{"ao",2*Ms,4*Ms},{"ao",20*Ms,21*Ms}});
        run.resolve(first,{{"ao",0,10*Ms},{"ao",30*Ms,31*Ms}});
        run.present(true);
        CHECK(has(run.take(),"frames=2 measured=2 incomplete=0 missing=0 | ms per measured frame: point shadow faces 0.000 (0), actors 0.000 (0),"
                             " lighting 0.000 (0), all stages 8.500 (5)"));
    }
    {
        Run run;
        run.present();
        for(const auto& stages:std::vector<std::vector<W::Stage>>{{{"ao",0,10*Ms},{"ao",30*Ms,31*Ms}},{{"ao",9*Ms,15*Ms}},{{"ao",40*Ms,41*Ms}},{{"ao",12*Ms,40*Ms}}}){
            run.resolve(run.window.begin(),stages);
            if(run.frame<4)run.present();
        }
        run.present(true);
        CHECK(has(run.take(),"all stages 10.250 (5)"));   // 0 to 41 ms over four frames
    }
    {   // Results read after the 600th present still count for the window they were recorded in.
        Run run;
        run.present();
        std::vector<W::Tag> late;
        for(unsigned i=0;i<Frames;++i){
            const auto tag=run.window.begin();
            if(i+3>=Frames)late.push_back(tag);else run.resolve(tag,{{"point shadow faces",i*100*Ms,(i*100+1)*Ms}});
            run.present(i+1==Frames);
        }
        CHECK(run.lines.empty());
        run.resolve(run.window.begin(),{{"point shadow faces",900000*Ms,900050*Ms}});   // next window
        run.present();
        for(unsigned i=0;i<3;++i){
            CHECK(run.lines.empty());
            run.resolve(late[i],{{"point shadow faces",(800000+i*100)*Ms,(800001+i*100)*Ms}});
            run.present();
        }
        CHECK(has(run.take(),"present=601 frames=600 measured=600 incomplete=0 missing=0 | ms per measured frame: point shadow faces 1.000 (600)"));
        run.idle(Frames-5);
        run.present(true);
        CHECK(has(run.take(),"present=1201 frames=600 measured=1 incomplete=0 missing=599 | ms per measured frame: point shadow faces 50.000 (1)"));
    }
    {   // A result that is still missing when the next window ends closes the old one as incomplete, and arrives too late.
        Run run;
        run.present();
        const auto stuck=run.window.begin();
        run.present(true);
        CHECK(run.lines.empty());
        run.resolve(run.window.begin(),{{"ao",0,2*Ms}});
        run.present(true);
        CHECK(run.lines.size()==2);
        if(run.lines.size()==2){
            CHECK(has(run.lines[0],"present=2 frames=1 measured=0 incomplete=1 missing=0")&&has(run.lines[0],"point shadow faces n/a"));
            CHECK(has(run.lines[1],"present=3 frames=1 measured=1 incomplete=0")&&has(run.lines[1],"all stages 2.000 (1)"));
        }
        run.lines.clear();
        run.resolve(stuck,{{"ao",0,90*Ms}});
        run.present(true);
        CHECK(has(run.take(),"frames=1 measured=0 incomplete=0 missing=1"));
    }
    {   // Overflow, missing samples and untimed stages keep their frame out of the mean. A dropped recording cost nothing.
        Run run;
        run.present();
        const auto timed=[&](bool complete){run.resolve(run.window.begin(),{{"ao",run.frame*100*Ms,(run.frame*100+3)*Ms}},complete);};
        timed(true);run.present();
        timed(false);run.present();
        timed(true);run.window.untimed();run.present();
        run.window.abandon(run.window.begin());timed(true);run.present();
        run.window.abandon(run.window.begin());run.present();
        run.resolve(run.window.begin(),{});run.present();   // ran without any stage
        run.present(true);
        CHECK(has(run.take(),"frames=7 measured=3 incomplete=2 missing=2 | ms per measured frame: point shadow faces 0.000 (0), actors 0.000 (0),"
                             " lighting 0.000 (0), all stages 2.000 (2) | dropped recordings=2 untimed stages=1"));
        // A tag reports once, and only for its own recording.
        const auto old=run.window.begin();
        run.window.abandon(old);
        const auto reused=run.window.begin();
        run.resolve(old,{{"ao",0,50*Ms}});
        run.resolve(reused,{{"ao",0,Ms}});
        run.resolve(reused,{{"ao",0,50*Ms}});
        run.present(true);
        CHECK(has(run.take(),"measured=1 incomplete=0 missing=0 | ms per measured frame: point shadow faces 0.000 (0), actors 0.000 (0), lighting 0.000 (0), all stages 1.000 (1)"));
    }
    {   // Timestamps narrower than 64 bits wrap, inside a stage or between two. Bits above the mask are noise.
        Run run;
        constexpr uint64_t mask=(1ull<<36)-1;
        run.present();
        run.resolve(run.window.begin(),{{"ao",mask-5*Ms+1,mask-Ms+1},{"ao",mask-2*Ms+1,(Full^mask)|Ms},{"ao",0,2*Ms}},true,mask);
        run.present(true);
        CHECK(has(run.take(),"all stages 7.000 (3)"));
    }
    {   // The device goes with one closed window waiting and another one open.
        Run run;
        run.present();
        run.window.begin();
        run.present(true);
        run.resolve(run.window.begin(),{{"ao",0,Ms}});
        run.present();
        run.window.begin();
        const auto lines=run.window.finish(run.frame);
        CHECK(lines.size()==2);
        if(lines.size()==2){
            CHECK(has(lines[0],"present=2 frames=1 measured=0 incomplete=1"));
            CHECK(has(lines[1],"present=3 frames=2 measured=1 incomplete=1 missing=0 (device destroyed)"));
        }
        CHECK(run.window.finish(run.frame).empty());
    }
    {   // Diagnostics off and pauses leave nothing behind.
        Run run;
        NorthlightDiagnostics::configure(false);
        CHECK(run.window.begin().recording==0);
        run.window.untimed();
        NorthlightDiagnostics::configure(true);
        run.present();
        const auto before=run.window.begin();
        run.window.pause();
        run.present();
        run.resolve(before,{{"ao",0,50*Ms}});
        run.resolve(run.window.begin(),{{"ao",0,Ms}});
        run.present(true);
        CHECK(has(run.take(),"frames=1 measured=1 incomplete=0 missing=0"));
        // Switched off after the last present, so nothing paused the window before the device went.
        run.resolve(run.window.begin(),{{"ao",0,Ms}});
        run.present();
        NorthlightDiagnostics::configure(false);
        CHECK(run.window.finish(run.frame).empty());
        NorthlightDiagnostics::configure(true);
        CHECK(run.window.finish(run.frame).empty());
    }
}

// The imported-fog froxel atlas history (src/sky/atmosphere_froxels.h), shared with the Native Vulkan patch.
static void froxelHistory(){
    namespace F=NorthlightAtmosphereFroxels;
    CHECK(F::columns(1920)==120&&F::rows(1080)==68&&F::atlasWidth(1920)==960&&F::atlasHeight(1080)==544);
    CHECK(F::columns(1)==1&&F::columns(16)==1&&F::columns(17)==2);
    float camera[42][4]={};
    const auto place=[&](float x,float y,float z){camera[6][0]=x;camera[6][1]=y;camera[6][2]=z;};
    camera[3][0]=1.f;camera[4][1]=1.f;camera[5][2]=1.f;   // the camera basis
    camera[1][0]=1.5f;camera[1][1]=2.5f;camera[41][3]=1000.f;
    place(100.f,200.f,300.f);
    F::History h;
    float move[3];
    CHECK(!F::admit(h,camera,1,7,0x10,3,move));   // nothing recorded yet
    F::record(h,camera,10,7,0x10,3);
    CHECK(h.valid);
    // The next frame moved (3, 4, 0): admitted, and the move is reported.
    float next[42][4];std::memcpy(next,camera,sizeof next);
    next[6][0]=103.f;next[6][1]=204.f;
    CHECK(F::admit(h,next,11,7,0x10,3,move)&&move[0]==3.f&&move[1]==4.f&&move[2]==0.f);
    CHECK(!h.valid);   // admission consumes the history even when it succeeds
    // A rejection leaves nothing to admit until record() runs again.
    F::record(h,camera,10,7,0x10,3);
    CHECK(!F::admit(h,next,12,7,0x10,3,move));            // a gap frame
    F::record(h,camera,10,7,0x10,3);
    CHECK(!F::admit(h,next,10,7,0x10,3,move));            // the same frame again
    F::record(h,camera,10,7,0x10,3);
    CHECK(!F::admit(h,next,11,8,0x10,3,move));            // another map
    F::record(h,camera,10,7,0x10,3);
    CHECK(!F::admit(h,next,11,7,0x20,3,move));            // another region
    F::record(h,camera,10,7,0x10,3);
    CHECK(!F::admit(h,next,11,7,0x10,1,move));            // another lighting mode
    float distant[42][4];std::memcpy(distant,camera,sizeof distant);
    distant[6][0]=141.f;                                         // 41 yards: over the limit
    F::record(h,camera,10,7,0x10,3);
    CHECK(!F::admit(h,distant,11,7,0x10,3,move)&&move[0]==41.f);
    distant[6][0]=140.f;                                         // exactly 40 yards is still admitted
    F::record(h,camera,10,7,0x10,3);
    CHECK(F::admit(h,distant,11,7,0x10,3,move));
    // The reprojection rows: this frame's basis with projection and range in w, the move with last frame's range,
    // then last frame's basis with its projection.
    F::History old;
    float before[42][4]={};
    before[3][1]=1.f;before[4][2]=1.f;before[5][0]=1.f;before[1][0]=.5f;before[1][1]=.75f;before[41][3]=800.f;
    before[6][0]=100.f;before[6][1]=200.f;before[6][2]=300.f;
    F::record(old,before,10,7,0x10,3);
    camera[41][3]=1200.f;
    const float shift[3]={3.f,4.f,0.f};
    float rows[7][4];
    F::reprojectRows(old,camera,shift,rows);
    CHECK(rows[0][0]==1.f&&rows[0][3]==1.5f&&rows[1][1]==1.f&&rows[1][3]==2.5f&&rows[2][2]==1.f&&rows[2][3]==1200.f);
    CHECK(rows[3][0]==3.f&&rows[3][1]==4.f&&rows[3][2]==0.f&&rows[3][3]==800.f);
    CHECK(rows[4][1]==1.f&&rows[4][3]==.5f&&rows[5][2]==1.f&&rows[5][3]==.75f&&rows[6][0]==1.f&&rows[6][3]==0.f);
    CHECK(old.range==800.f&&old.camera[3][0]==100.f&&old.projection[1]==.75f);
}

static void liquidClock(){
    CHECK(nlvk::liquidSeconds(2.75f,90000000)==2.75f&&nlvk::liquidSeconds(-1.f,1500)==1.5f);
    // The fastest waves after 23 hours of uptime still advance by a whole frame each frame.
    const uint64_t uptime=23ull*3600*1000+3599000;
    for(unsigned frame=0;frame<20;++frame){
        const float now=nlvk::liquidSeconds(-1.f,uptime+frame*16)*10.f,next=nlvk::liquidSeconds(-1.f,uptime+frame*16+16)*10.f;
        CHECK(std::fabs(next-now-.16f)<.016f);
    }
}

static void evidenceFamilies();
static void shadowSettings();
static void lightsGiSettings();
static void equipmentLights();
static void heldLightCasters();
static void sharedQuality(){
    std::istringstream input("[Quality]\nPreset=Balanced\nAOMethod=GTAO\nAORadius=275\nAOStrength=150\n"
                             "HorizonHaze=20\nWorldFog=1\nWeather=0\n"
                             "WeatherWindDirection=127\nWeatherWindStrength=175\nWeatherCameraMotion=0\n"
                             "SnowLensSize=225\nSandLensSize=175\nAutoCavity=1\n");
    std::vector<std::string> problems;
    auto quality=NorthlightQuality::load(&input,nullptr,problems);
    CHECK(problems.empty());
    const nlvk::SharedWater water;
    nlvk::AoSettings settings;
    settings.debug=4;
    // (e) pre-set gated fields never survive the call: northlight.debug.ini opt-ins are ignored.
    settings.tideglassSurface=true;settings.wmoCavity=true;settings.staticShadows=125;settings.gi.on=true;
    nlvk::applySharedQuality(settings,quality,water,nlvk::Evidence{});
    CHECK(settings.method==quality.aoMethod&&settings.method==3);
    CHECK(nearly(settings.radius,2.75f,1e-6f)&&nearly(settings.strength,.9f,1e-6f));
    CHECK(settings.haze==20&&settings.worldFog&&settings.rainFog==0&&!settings.rainLens&&!settings.snowLens);
    CHECK(settings.weatherWindDirection==127&&settings.weatherWindStrength==175&&!settings.weatherCameraMotion);
    CHECK(nearly(settings.snowLensSize,2.25f,1e-6f)&&nearly(settings.sandLensSize,1.75f,1e-6f));
    // (a) running features on, gated off, diagnostics kept (d)
    CHECK(settings.debug==4&&settings.bloom&&settings.hazeEdge&&settings.fogTerrain);
    CHECK(settings.tideglassSurface&&!settings.materials&&!settings.wmoCavity&&settings.staticShadows==125&&settings.gi.on);
    CHECK(settings.lights.on&&settings.skyClouds==(quality.skyClouds!=0)&&settings.aurora==quality.auroraStrength&&settings.celestialEffects==(quality.celestialEffects!=0)&&settings.regionalFog==(quality.worldFog!=0));
    CHECK(settings.actorShadows&&settings.tideglassMagma&&settings.equipmentFog==(settings.lights.on&&quality.worldFog&&quality.equipmentLights));
    CHECK(nlvk::gatedExtras(quality,nlvk::Evidence{}).spellFog==bool(quality.spellLayer&&quality.spellFog)&&nlvk::gatedExtras(quality,nlvk::Evidence{}).regionalAppearance);
    CHECK(nlvk::gatedExtras(quality,nlvk::Evidence{}).terrainWeather==nlvk::TerrainSheen::None);
    // (b) evidence: gated features follow the keys (ScreenWeather is accepted, so RainDropSize/SnowFlakeSize run without evidence)
    quality.weather=1;quality.rainDropSize=250;quality.snowFlakeSize=175;
    nlvk::applySharedQuality(settings,quality,water,nlvk::Evidence{});
    CHECK(nearly(settings.rainDropSize,2.5f,1e-6f)&&nearly(settings.snowFlakeSize,1.75f,1e-6f)&&!settings.menuWeatherPerformance);
    nlvk::applySharedQuality(settings,quality,water,nlvk::Evidence::all());
    CHECK(nearly(settings.rainDropSize,2.5f,1e-6f)&&nearly(settings.snowFlakeSize,1.75f,1e-6f)&&!settings.menuWeatherPerformance);
    {auto perf=quality;perf.preset=NorthlightQuality::Preset::Performance;nlvk::AoSettings ps;
     nlvk::applySharedQuality(ps,perf,water,nlvk::Evidence{});CHECK(ps.menuWeatherPerformance);}
    // ScreenWeather step 11: weather alone (with Effects=1) drives AoSettings::weather even when Contact AO, haze and RainLens are off.
    {NorthlightQuality::Settings wOnly{};wOnly.effects=1;wOnly.weather=1;wOnly.contactAO=0;wOnly.horizonHaze=0;wOnly.rainLens=0;
     nlvk::AoSettings ws;nlvk::applySharedQuality(ws,wOnly,water,nlvk::Evidence{});
     CHECK(ws.weather&&ws.strength==0.f&&ws.haze==0&&!ws.rainLens);
     auto fxOff=wOnly;fxOff.effects=0;nlvk::applySharedQuality(ws,fxOff,water,nlvk::Evidence{});CHECK(!ws.weather);
     auto wOff=wOnly;wOff.weather=0;nlvk::applySharedQuality(ws,wOff,water,nlvk::Evidence{});CHECK(!ws.weather);}
    CHECK(settings.staticShadows==125&&settings.gi.on&&settings.tideglassSurface&&settings.wmoCavity&&settings.materials);
    CHECK(settings.lights.on&&settings.skyClouds==(quality.skyClouds!=0)&&settings.aurora==quality.auroraStrength);
    CHECK(settings.lights.limit==quality.localLightLimit);
    CHECK(settings.tideglassUnderwater&&settings.tideglassMagma&&settings.tideglassReflections);
    CHECK(nlvk::gatedExtras(quality,nlvk::Evidence::all()).terrainWeather==nlvk::TerrainSheen::Auto&&nlvk::gatedExtras(quality,nlvk::Evidence::all()).regionalAppearance);
    nlvk::SharedWater dry;dry.underwater=false;dry.lava=false;dry.screenReflections=false;
    nlvk::applySharedQuality(settings,quality,dry,nlvk::Evidence::all());
    CHECK(settings.tideglassSurface&&!settings.tideglassUnderwater&&!settings.tideglassMagma&&!settings.tideglassReflections&&!settings.tideglassStaticMirror);
    // ScreenReflections=0 leaves only the sky reflection, whatever the strength.
    nlvk::SharedWater skyOnly;skyOnly.screenReflections=false;
    nlvk::applySharedQuality(settings,quality,skyOnly,nlvk::Evidence::all());
    CHECK(settings.tideglassSurface&&settings.tideglassUnderwater&&settings.tideglassMagma);
    CHECK(!settings.tideglassReflections&&!settings.tideglassStaticMirror&&!settings.tideglassActorMirror);
    // Every combination must survive translation without borrowing another family's enable bit.
    for(unsigned mask=0;mask<1024;++mask){
        auto input=quality;
        input.worldFog=mask&1;input.celestialEffects=(mask>>1)&1;input.skyClouds=(mask>>2)&1;
        input.weatherMemory=bool(mask&512);
        input.weather=bool(mask&8);input.contactAO=bool(mask&16);input.worldShadows=bool(mask&32);
        input.localLights=bool(mask&64);input.gi=bool(mask&128);input.effects=bool(mask&256);
        input.rainLens=input.snowLens=input.snowFrost=input.sandLens=input.shadowProvider=1;
        auto isolated=settings;
        nlvk::applySharedQuality(isolated,input,dry,nlvk::Evidence::all());
        CHECK(isolated.worldFog==(input.effects&&input.worldFog));
        CHECK(isolated.celestialEffects==(input.effects&&input.celestialEffects));
        CHECK(!isolated.skyClouds&&!isolated.skyCloudVolume);
        CHECK(isolated.aurora==(input.effects?input.auroraStrength:0));
        CHECK(isolated.nightBrightness==(input.effects?input.nightBrightness:0));
        CHECK((isolated.strength>0)==(input.effects&&input.contactAO));
        CHECK((isolated.staticShadows>0)==(input.effects&&input.worldShadows));
        CHECK(isolated.lights.on==(input.effects&&input.localLights));
        CHECK(isolated.gi.on==(input.effects&&input.gi));
        const bool weather=input.effects&&input.weather;
        CHECK(isolated.weatherMemory==(weather&&input.weatherMemory));
        CHECK(isolated.weather==weather);
        CHECK(isolated.rainLens==weather&&isolated.snowLens==weather);
        CHECK(isolated.snowFrost==weather&&isolated.sandLens==weather);
    }
    // (c) Effects=0 turns everything off, evidence or not
    quality.effects=0;
    nlvk::applySharedQuality(settings,quality,water,nlvk::Evidence::all());
    CHECK(settings.strength==0&&settings.haze==0&&!settings.worldFog&&!settings.fogClouds&&!settings.bloom);
    CHECK(settings.aurora==0&&settings.nightBrightness==0&&!settings.wmoCavity&&settings.staticShadows==0&&!settings.gi.on&&!settings.tideglassSurface);
    CHECK(!nlvk::gatedExtras(quality,nlvk::Evidence::all()).spellFog&&!nlvk::gatedExtras(quality,nlvk::Evidence::all()).regionalAppearance);
    // Family gate
    CHECK(std::string(nlvk::familyName(nlvk::Family::Settings))=="Settings, overlay and diagnostics");
    CHECK(nlvk::familyOn(nlvk::Family::Sky,nlvk::Evidence{})&&nlvk::familyOn(nlvk::Family::Sky,nlvk::Evidence::all()));
    CHECK(nlvk::familyOn(nlvk::Family::Fog,nlvk::Evidence{})&&nlvk::familyOn(nlvk::Family::Fog,nlvk::Evidence::all()));
    // Tideglass is accepted: it follows water.ini without its own evidence, and Effects=0 still turns it off.
    {
        using nlvk::Family;using nlvk::Evidence;
        const Evidence aoBloom{1u<<unsigned(Family::AoBloom)},tideglass{1u<<unsigned(Family::Tideglass)};
        CHECK(nlvk::familyAccepted[unsigned(Family::Tideglass)]);
        CHECK(!nlvk::familyAccepted[unsigned(Family::Materials)]&&!nlvk::familyAccepted[unsigned(Family::Hdr)]&&!nlvk::familyAccepted[unsigned(Family::Settings)]);
        auto tq=quality;tq.effects=1;
        const auto of=[&](Evidence evidence,const nlvk::SharedWater& w){nlvk::AoSettings t;nlvk::applySharedQuality(t,tq,w,evidence);return t;};
        const auto drawn=[](const nlvk::AoSettings& t){return t.tideglassSurface||t.tideglassSlime||t.tideglassMagma||t.tideglassMagmaShade||t.tideglassMagmaGlow||
            t.tideglassUnderwater||t.tideglassUnderwaterScenery||t.tideglassGround||t.tideglassWetness||t.tideglassRipples||t.tideglassWakes||
            t.tideglassReflections||t.tideglassStaticMirror||t.tideglassActorMirror||t.tideglassSlimeReflections||t.tideglassSlimeMirror;};
        for(const Evidence evidence:{Evidence{},aoBloom,tideglass}){
            const auto t=of(evidence,water);
            CHECK(t.tideglassSurface&&t.tideglassSlime&&t.tideglassMagmaGlow&&t.tideglassUnderwater&&t.tideglassGround&&t.tideglassActorMirror);
            nlvk::SharedWater off;off.surface=off.slime=off.lava=off.underwater=off.ripples=false;off.puddles=0;
            auto stock=of(evidence,off);stock.tideglassWetness=false;
            CHECK(!drawn(stock));
        }
        const Evidence closed{aoBloom.families,tideglass.families};
        CHECK(!nlvk::familyOn(Family::Tideglass,closed)&&nlvk::familyOn(Family::Fog,closed)&&!drawn(of(closed,water)));
        CHECK(drawn(of(Evidence{tideglass.families,tideglass.families},water)));
        tq.effects=0;
        CHECK(!drawn(of(Evidence{},water))&&!drawn(of(Evidence::all(),water)));
    }
    // Fog is accepted: fogParity, SpellLayerClasses and SpellTrace apply without evidence; Effects=0 still turns them off
    {
        auto fq=quality;fq.effects=1;fq.spellLayerClasses=5;fq.spellTrace=3;
        const nlvk::Evidence fogOnly{1u<<unsigned(nlvk::Family::Fog)};
        nlvk::AoSettings f;
        nlvk::applySharedQuality(f,fq,water,nlvk::Evidence{});
        CHECK(f.fogParity&&f.spellClasses==5&&f.spellTrace==3);
        nlvk::applySharedQuality(f,fq,water,fogOnly);
        CHECK(f.fogParity&&f.spellClasses==5&&f.spellTrace==3);
        nlvk::applySharedQuality(f,fq,water,nlvk::Evidence::all());
        CHECK(f.fogParity);
        fq.effects=0;
        nlvk::applySharedQuality(f,fq,water,nlvk::Evidence::all());
        CHECK(!f.fogParity&&f.spellClasses==15&&f.spellTrace==0);
    }
    evidenceFamilies();
    liquidClock();
    shadowSettings();lightsGiSettings();equipmentLights();heldLightCasters();
}

static void lightsGiSettings(){
    using nlvk::Family;using nlvk::Evidence;
    const Evidence lightsOnly{1u<<unsigned(Family::Lights)},giOnly{1u<<unsigned(Family::Gi)};
    const nlvk::SharedWater w;
    std::istringstream input("[Quality]\nPreset=Quality\n");
    std::vector<std::string> problems;
    auto q=NorthlightQuality::load(&input,nullptr,problems);
    CHECK(problems.empty());
    // Both gates off: every field at its disabling value, pre-set values never survive.
    nlvk::AoSettings s;
    s.lights.on=true;s.lights.limit=9;s.gi.on=true;s.gi.rays=9;
    nlvk::applySharedQuality(s,q,w,Evidence{});
    CHECK(s.lights.on&&s.lights.limit==64&&s.lights.shadowLimit==64&&s.lights.pointShadows&&s.lights.equipment);   // accepted: on without evidence
    CHECK(s.gi.on&&s.gi.rays==64&&s.gi.bounces==3&&s.gi.distance==76&&s.gi.threads>=1&&s.catalogueFog==(q.worldFog!=0)&&s.equipmentFog==(q.worldFog!=0));
    const auto budget=NorthlightJobs::hostWorkerBudget(q);
    CHECK(s.gi.threads==budget.solverThreads&&s.gi.geometryBuildLanes==budget.geometryBuildLanes);
    CHECK(s.lights.casterWorkers==budget.replayWorkers&&s.lights.casterWorkers>0);
    {
        std::istringstream overrides("[Quality]\nPreset=Quality\nGIThreads=1\nReplayJobs=0\n");
        const auto serial=NorthlightQuality::load(&overrides,nullptr,problems);
        CHECK(problems.empty());
        nlvk::applySharedQuality(s,serial,w,Evidence{});
        CHECK(s.gi.threads==1&&!s.gi.geometryBuildLanes&&!s.lights.casterWorkers);
        auto off=q;off.effects=0;
        nlvk::applySharedQuality(s,off,w,Evidence{});
        CHECK(!s.gi.threads&&!s.gi.geometryBuildLanes&&!s.lights.casterWorkers);
    }
    // Evidence Lights adds nothing to the accepted Lights: fields at D3D9 Quality values.
    nlvk::applySharedQuality(s,q,w,lightsOnly);
    CHECK(s.lights.on&&s.lights.limit==64&&s.lights.equipment&&s.lights.pointShadows&&s.lights.shadowLimit==64&&s.lights.shadowDistance==48);
    CHECK(s.lights.facesPerFrame==6&&s.lights.refreshMs==0&&s.lights.refreshCpuMs==3&&s.lights.attachedInner==40&&!s.lights.attachedShadows);
    auto held=q;
    held.attachedLightShadows=1;
    nlvk::applySharedQuality(s,held,w,lightsOnly);
    CHECK(s.lights.equipment&&s.lights.pointShadows&&s.lights.attachedShadows);
    nlvk::applySharedQuality(s,q,w,lightsOnly);
    CHECK(s.lights.equipment&&s.lights.pointShadows&&!s.lights.attachedShadows);
    CHECK(s.gi.on&&s.gi.rays==64);
    CHECK(s.catalogueFog==(q.worldFog!=0)&&s.equipmentFog==(q.worldFog!=0));   // Fog is accepted: lamp fog follows WorldFog
    const Evidence lightsFog{lightsOnly.families|(1u<<unsigned(Family::Fog))};
    nlvk::applySharedQuality(s,q,w,lightsFog);
    CHECK(s.catalogueFog==(q.worldFog!=0)&&s.equipmentFog==(q.worldFog!=0));
    // Evidence Gi: the reverse.
    nlvk::applySharedQuality(s,q,w,giOnly);
    CHECK(s.gi.on&&s.gi.rays==64&&s.gi.bounces==3&&s.gi.distance==76&&s.gi.strength==120&&s.gi.fastBvh);
    CHECK(s.gi.prelitMix==100&&s.gi.brightness==0&&s.gi.dynamicProbes&&s.gi.moveStep==8&&s.gi.threads>=1);
    CHECK(s.lights.on&&s.lights.limit==64);
    // LocalLightLimit=128 is not capped; ColdLampBounds changes nothing.
    auto big=q;big.localLightLimit=128;
    nlvk::applySharedQuality(s,big,w,lightsOnly);
    CHECK(s.lights.limit==128);
    auto cold=q;cold.coldLampBounds=1;
    nlvk::AoSettings a,b;
    nlvk::applySharedQuality(a,q,w,Evidence::all());nlvk::applySharedQuality(b,cold,w,Evidence::all());
    CHECK(a.lights.limit==b.lights.limit&&a.lights.on==b.lights.on&&a.gi.on==b.gi.on&&a.lights.refreshCpuMs==b.lights.refreshCpuMs);
    // Every other family keeps its acceptance across the Lights/Gi split.
    CHECK(Family::Lights!=Family::Gi&&nlvk::familyAccepted[unsigned(Family::Lights)]&&nlvk::familyAccepted[unsigned(Family::Gi)]);
    CHECK(nlvk::familyAccepted[unsigned(Family::AoBloom)]&&nlvk::familyAccepted[unsigned(Family::Sky)]&&nlvk::familyAccepted[unsigned(Family::Shadows)]&&nlvk::familyAccepted[unsigned(Family::ScreenWeather)]&&nlvk::familyAccepted[unsigned(Family::Fog)]);
    CHECK(nlvk::parseEvidence("Lights",nullptr).families==lightsOnly.families&&nlvk::parseEvidence("gi",nullptr).families==giOnly.families);
    std::string unknown;
    CHECK(nlvk::parseEvidence("LightsGi",&unknown).families==0&&unknown=="LightsGi");
}

// A held light keeps its shadow casters while it walks, and asks for the next crop before it leaves them.
static void heldLightCasters(){
    using namespace nlvk::held_crop;
    nlvk::PointCasterKey light,none;light.map="Azeroth";light.source=7;light.pose={10.4f,-3.2f,5.f,9.5f};
    const auto first=follow(light,nullptr,none,none);
    CHECK(first.slack==Slack&&first.pose[0]==10.f&&first.pose[1]==-3.f&&first.pose[3]==14.f);
    light.pose[0]=11.9f;CHECK(follow(light,nullptr,first,none)==first&&follow(light,nullptr,none,first)==first);
    light.pose[0]=12.5f;
    const auto next=follow(light,nullptr,first,none);
    CHECK(!(next==first)&&holds(next,light,Follow)&&holds(first,light,Slack));
    light.pose[0]=15.5f;CHECK(follow(light,&next,first,none)==next&&!holds(first,light,Slack));   // one load at a time
    light.pose[3]=11.f;CHECK(!holds(next,light,Slack));
    light.source=8;CHECK(follow(light,&next,first,none).source==8);
    CHECK(!holds(light,light,Slack));   // the crop of a lamp fits one place only
    // Every face a light inside the crop needs must be listed.
    const float centre[3]={};
    unsigned state=1;
    const auto random=[&](float low,float high){state=state*1103515245u+12345u;return low+(high-low)*float(state>>16&0x7fff)/32767.f;};
    for(unsigned i=0;i<4000;++i){
        const float at[3]={random(-4,4),random(-4,4),random(-4,4)},point[3]={random(-15,15),random(-15,15),random(-15,15)};
        const float d[3]={point[0]-at[0],point[1]-at[1],point[2]-at[2]};
        unsigned axis=0;
        for(unsigned k=1;k<3;++k)if(std::fabs(d[k])>std::fabs(d[axis]))axis=k;
        CHECK((nlvk::held_crop::faces(centre,4.f,point,point)>>(2*axis+(d[axis]<0)))&1u);
    }
    const float low[3]={9,-1,-1},high[3]={10,1,1};
    CHECK(nlvk::held_crop::faces(centre,1.f,low,high)==1u);
}

// Instances name a block by index; every block is copied once, whatever the number of instances that use it.
static void mappedBlocks(){
    alignas(64) unsigned char records[64*8]={},blocks[4*256];
    for(size_t i=0;i<sizeof blocks;++i)blocks[i]=static_cast<unsigned char>(i*7+i/256);
    const std::uint32_t named[]={3,1,3,0,2,9};   // 0: no block, 9: outside the buffer
    std::vector<const unsigned char*> indices;
    for(size_t i=0;i<std::size(named);++i){
        std::memcpy(records+64*i+20,&named[i],4);
        indices.push_back(records+64*i+20);
    }
    indices.push_back(nullptr);
    unsigned located=0;
    const auto read=nlvk::readMappedBlocks<200>(indices,[&](size_t instance,std::uint32_t index)->const unsigned char*{
        CHECK(instance<std::size(named)&&index==named[instance]);
        ++located;
        return index<4?blocks+256*index+8:nullptr;
    });
    CHECK(located==5&&read.blocks.size()==3&&read.at(0)==read.at(2)&&read.at(0)!=read.at(1));
    for(const size_t i:{0,1,4})CHECK(read.at(i)&&!std::memcmp(read.at(i),blocks+256*named[i]+8,200));
    CHECK(!read.at(3)&&!read.at(5)&&!read.at(6));
    CHECK(nlvk::readMappedBlocks<200>({},[](size_t,std::uint32_t){return static_cast<const unsigned char*>(nullptr);}).blocks.empty());
    // The projection and the light bank of a draw come from one read.
    using namespace nlvk::equipment_fog;
    CHECK(FirstRow<BankRow&&BankSpan==(BankRow-FirstRow)*16+BankFloats*sizeof(float));
}

// Lights-gi step 10: a decoded draw bank becomes D3D9's equipment light, and AttachedLightShadows marks it through publish.
static void equipmentLights(){
    using namespace nlvk::equipment_fog;
    namespace L=NorthlightLocalLights;
    const float inverseView[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1},camera[3]={0,0,0};
    float bank[BankFloats]={};
    bank[0]=1;bank[1]=.25f;bank[2]=.1f;bank[3]=1;       // slot 0 colour
    bank[16]=-3;bank[17]=2;bank[18]=5;bank[19]=1;       // slot 0 view-space position
    bank[32]=.5f;bank[36]=.7f;bank[40]=.03f;            // the constant, linear and quadratic denominators
    NorthlightEquipmentLights::Native native;
    CHECK(decodeLight(bank,0,inverseView,camera,native)&&native.position[0]==-3.f&&native.position[1]==2.f&&native.position[2]==5.f);
    float invalid[BankFloats];std::memcpy(invalid,bank,sizeof bank);invalid[3]=0;
    CHECK(!decodeLight(invalid,0,inverseView,camera,native)&&!decodeLight(bank,1,inverseView,camera,native));
    CHECK(pointLights({"Diffuse_T1:13"})==1&&pointLights({"Diffuse_T1:15"})==2&&pointLights({"Diffuse_T1_Env:27"})==3&&pointLights({"Diffuse_Env:9"})==4);
    CHECK(!pointLights({"Diffuse_T1:11"})&&!pointLights({"Diffuse_T1:10","Diffuse_T1:20"})&&!pointLights({"Diffuse_T1:13","Diffuse_T1:15"}));
    CHECK(pointLights({"Diffuse_T1:13","Diffuse_T1_T1:13"})==1&&!pointLights({})&&!pointLights({"MapObjDiffuse_T1:13"})&&!pointLights({"Diffuse_T1:"}));
    static NorthlightEquipmentLights::Tracker equipment;
    static NorthlightParticleLights::Frame particles;
    static NorthlightLocalLightSelection::Tracker selection;
    std::vector<L::Light> fixed;
    for(const bool attached:{false,true}){
        equipment.reset();particles.reset();
        // The tracker fades a source in from its second publication on.
        publish(equipment,particles,selection,fixed,&native,1,camera,1000,0.f,attached);
        publish(equipment,particles,selection,fixed,&native,1,camera,1050,.05f,attached);
        CHECK(particles.outputCount==1);
        const auto& light=particles.output[0];
        CHECK(isEquipmentLight(light)&&light.kind==2&&light.position[0]==-3.f&&light.position[2]==5.f);
        CHECK(light.flags==(attached?L::CastShadow|L::Attached:0u));
        CHECK(particles.immediateCount==0);
    }
    {
        // A cap change can leave a lamp and a carried source in the selection's fading tail.
        // Turning off held shadows must not turn off either direct light or the lamp's shadow.
        NorthlightLocalLightSelection::Tracker history;
        auto lamp=particles.output[0];lamp.flags=L::CastShadow;lamp.sourceId=1;lamp.position[0]+=3;
        const auto before=history.update({lamp},camera,2,.05f,false,nullptr,particles.output.data(),particles.outputCount);
        CHECK(before.count==2);
        for(unsigned i=0;i<before.count;++i)CHECK(before.sources[i].flags&L::CastShadow);
        publish(equipment,particles,history,fixed,&native,1,camera,1060,.01f,false);
        auto other=lamp;other.sourceId=2;other.position[0]=0;
        const auto after=history.update({other},camera,1,.01f,true);
        CHECK(after.count==3&&history.fading==2);
        for(unsigned i=1;i<after.count;++i){
            const auto& light=after.sources[i];
            CHECK(light.diffuse[0]>0.f&&L::valid(light));
            CHECK(light.flags==(light.sourceId==lamp.sourceId?L::CastShadow:0u));
        }
    }
    // The light emitters panel lists the light as the game sends it and edits what is drawn.
    NorthlightLightOverrides::CarriedLights carried;
    NorthlightLightOverrides::Store edits;
    publish(equipment,particles,selection,fixed,&native,1,camera,1100,.05f,true,&carried,&edits);
    CHECK(carried.live.size()==1&&carried.types.known.size()==1);
    const float shown=particles.output[0].diffuse[0],reach=particles.output[0].attenuationEnd;
    NorthlightLightOverrides::Override edit;
    edit.hasIntensity=edit.hasDistance=true;edit.intensity=2.f;edit.distance=20.f;
    edits.setType(carried.types.known[0].id,edit);
    publish(equipment,particles,selection,fixed,&native,1,camera,1150,.05f,true,&carried,&edits);
    CHECK(particles.outputCount==1&&particles.output[0].diffuse[0]>shown*1.5f&&particles.output[0].attenuationEnd==20.f);
    CHECK(L::valid(particles.output[0])&&carried.live[0].light.attenuationEnd==reach);
    edit.intensity=0;edits.setType(carried.types.known[0].id,edit);
    publish(equipment,particles,selection,fixed,&native,1,camera,1200,.05f,true,&carried,&edits);
    CHECK(particles.outputCount==1&&!L::valid(particles.output[0])&&carried.live.size()==1);
    // An authored lamp at the same place and hue replaces the observation.
    L::Light authored{};std::copy_n(native.position,3,authored.position);std::copy_n(native.color,3,authored.diffuse);authored.kind=3;authored.attenuationEnd=8.f;
    fixed.push_back(authored);
    equipment.reset();particles.reset();
    publish(equipment,particles,selection,fixed,&native,1,camera,2000,0.f,false);
    publish(equipment,particles,selection,fixed,&native,1,camera,2050,.05f,false);
    CHECK(particles.outputCount==0);
    nlvk::AoSettings s;
    CHECK(!s.wantsEquipmentBanks());
    s.lights.on=true;CHECK(!s.wantsEquipmentBanks());
    s.lights.equipment=true;CHECK(s.wantsEquipmentBanks());
    s.lights.on=false;s.equipmentFog=true;CHECK(s.wantsEquipmentBanks());
}

static void shadowSettings(){
    using nlvk::Family;using nlvk::Evidence;
    const Evidence shadows{1u<<unsigned(Family::Shadows)};
    const nlvk::SharedWater w;
    std::istringstream input("[Quality]\nPreset=Quality\nGrassShadows=0\n");
    std::vector<std::string> problems;
    auto q=NorthlightQuality::load(&input,nullptr,problems);
    CHECK(problems.empty());
    // Effects=0: every shadow field stays disabled whatever the file says, pre-set values never survive
    nlvk::AoSettings s;
    s.shadow.provider=true;s.shadow.soft=true;s.shadow.actorRadius=40;s.shadow.blobShadows=true;s.shadow.disableOriginalTerrain=true;
    s.staticShadowSoftness=77;s.staticShadowContactRadius=88;
    auto effectsOff=q;effectsOff.effects=0;
    nlvk::applySharedQuality(s,effectsOff,w,Evidence{});
    const nlvk::AoSettings::ShadowSettings off;
    CHECK(!s.shadow.provider&&!s.shadow.soft&&s.shadow.directionSteps==0&&s.shadow.cacheSlices==0&&s.shadow.farInterval==0&&s.shadow.nearInterval==0);
    CHECK(!s.shadow.pivotCorrection&&!s.shadow.actorDetail&&s.shadow.actorRadius==0&&s.shadow.actorBudgetMiB==0&&s.shadow.actorCpuMs==0&&s.shadow.minSkinnedTriangles==0);
    CHECK(!s.shadow.blobShadows&&s.shadow.blobStrength==0&&!s.shadow.disableOriginalTerrain&&!off.provider);
    CHECK(s.staticShadowSoftness==50&&s.staticShadowContactRadius==100&&s.staticShadows==0&&!s.actorShadows);
    // Evidence Shadows with the Quality preset: D3D9 Quality values
    nlvk::applySharedQuality(s,q,w,shadows);
    CHECK(s.shadow.provider&&s.shadow.soft&&s.shadow.directionSteps==2048&&s.shadow.cacheSlices==1);
    CHECK(s.shadow.farInterval==4&&s.shadow.nearInterval==1&&s.shadow.pivotCorrection&&s.shadow.actorDetail);
    CHECK(s.shadow.actorRadius==40&&s.shadow.actorBudgetMiB==0&&s.shadow.actorCpuMs==3&&s.shadow.minSkinnedTriangles==0);
    CHECK(s.shadow.blobShadows&&s.shadow.blobStrength==50&&s.shadow.disableOriginalTerrain);
    CHECK(s.staticShadows==125&&s.actorShadows&&s.staticShadowSoftness==50&&s.staticShadowContactRadius==100);
    // ShadowProvider=0 keeps the client's directional shadows.
    auto p=q;p.shadowProvider=0;
    nlvk::applySharedQuality(s,p,w,shadows);
    CHECK(s.staticShadows==0&&!s.actorShadows&&!s.shadow.provider&&!s.shadow.disableOriginalTerrain);
    const Evidence both{(1u<<unsigned(Family::Shadows))|(1u<<unsigned(Family::Lights))};
    auto lampOnly=p;
    lampOnly.grassShadows=1;
    nlvk::applySharedQuality(s,lampOnly,w,both);
    CHECK(s.lights.pointShadows&&s.lampActorShadows&&s.grassShadows&&!s.actorShadows);
    lampOnly.shadowProvider=1;lampOnly.shadowStrength=0;
    nlvk::applySharedQuality(s,lampOnly,w,both);
    CHECK(!s.staticShadows&&!s.contactShadows&&s.actorShadows&&s.replayShadowCasters()&&s.grassShadows);
    lampOnly.localLights=0;
    nlvk::applySharedQuality(s,lampOnly,w,both);
    CHECK(s.actorShadows&&!s.replayShadowCasters()&&!s.grassShadows);
    lampOnly.localLights=1;
    lampOnly.worldShadows=0;
    nlvk::applySharedQuality(s,lampOnly,w,both);
    CHECK(!s.lights.pointShadows&&!s.replayShadowCasters()&&!s.grassShadows);
    // Effects=0 turns the family off
    auto n=q;n.effects=0;
    nlvk::applySharedQuality(s,n,w,shadows);
    CHECK(s.staticShadows==0&&!s.actorShadows&&!s.shadow.provider&&s.shadow.actorRadius==0);
    // Grass enables its own casters without changing the model-selection parameters.
    auto a=q,g=q;a.grassShadows=0;g.grassShadows=1;
    nlvk::AoSettings sa,sg;
    nlvk::applySharedQuality(sa,a,w,shadows);nlvk::applySharedQuality(sg,g,w,shadows);
    auto key=[](const nlvk::AoSettings& x){const auto& d=x.shadow;
        return std::make_tuple(x.staticShadows,x.staticShadowSoftness,x.staticShadowContactRadius,x.actorShadows,d.provider,d.soft,d.directionSteps,d.cacheSlices,
                               d.farInterval,d.nearInterval,d.pivotCorrection,d.actorDetail,d.actorRadius,d.actorBudgetMiB,d.actorCpuMs,d.minSkinnedTriangles,
                               d.blobShadows,d.blobStrength,d.disableOriginalTerrain);};
    CHECK(key(sa)==key(sg)&&!sa.grassShadows&&sg.grassShadows);
    g.actorShadows=0;
    nlvk::applySharedQuality(sg,g,w,shadows);
    CHECK(!sg.grassShadows);
    // DisableOriginalTerrainShadows: hidden only with provider && disable, and shown again when the client owns the sun
    nlvk::AoSettings t;
    nlvk::applySharedQuality(t,q,w,shadows);
    CHECK(nlvk::hideOriginalTerrainShadows(t,true)&&!nlvk::hideOriginalTerrainShadows(t,false));
    auto keep=q;keep.disableOriginalTerrainShadows=0;
    nlvk::applySharedQuality(t,keep,w,shadows);
    CHECK(!nlvk::hideOriginalTerrainShadows(t,true)&&!nlvk::hideOriginalTerrainShadows(t,false));
    nlvk::applySharedQuality(t,p,w,shadows);
    CHECK(!nlvk::hideOriginalTerrainShadows(t,true)&&!nlvk::hideOriginalTerrainShadows(t,false));
    auto none=q;none.worldShadows=0;   // WorldShadows=0 alone does not bring the stock term back
    nlvk::applySharedQuality(t,none,w,shadows);
    CHECK(nlvk::hideOriginalTerrainShadows(t,true)&&nlvk::hideOriginalTerrainShadows(t,false));
    auto fxOff=q;fxOff.effects=0;   // Effects=0 leaves the stock term
    nlvk::applySharedQuality(t,fxOff,w,Evidence{});
    CHECK(!nlvk::hideOriginalTerrainShadows(t,true));
}

static void evidenceFamilies(){
    using nlvk::Family;using nlvk::Evidence;
    auto only=[](Family f){return Evidence{1u<<unsigned(f)};};
    std::string u;
    auto e=nlvk::parseEvidence("1",&u);
    CHECK(e.families==Evidence::all().families&&u.empty());
    CHECK(nlvk::parseEvidence("AoBloom",&u).families==only(Family::AoBloom).families);
    CHECK(nlvk::parseEvidence("aobloom, fog",&u).families==(only(Family::AoBloom).families|only(Family::Fog).families)&&u.empty());
    CHECK(nlvk::parseEvidence("0",&u).families==0&&nlvk::parseEvidence("",&u).families==0&&nlvk::parseEvidence(nullptr,&u).families==0);
    CHECK(nlvk::parseEvidence("Bogus,Sky",&u).families==only(Family::Sky).families&&u=="Bogus");
    // AO and bloom are accepted: the name mask follows its keys and Effects, without evidence
    NorthlightQuality::Settings q;q.effects=1;q.nameMask=1;q.nameMaskDebug=1;
    const nlvk::SharedWater w;
    nlvk::AoSettings s;
    nlvk::applySharedQuality(s,q,w,Evidence{});
    CHECK(nlvk::familyAccepted[unsigned(Family::AoBloom)]&&s.nameMask&&s.nameMaskDebug&&s.skyClouds==(q.skyClouds!=0)&&s.regionalFog==(q.worldFog!=0));
    nlvk::applySharedQuality(s,q,w,Evidence::all());
    CHECK(s.nameMask&&s.nameMaskDebug);
    nlvk::applySharedQuality(s,q,w,only(Family::AoBloom));
    CHECK(s.nameMask&&s.nameMaskDebug&&s.skyClouds==(q.skyClouds!=0)&&s.aurora==q.auroraStrength&&s.celestialEffects==(q.celestialEffects!=0)&&s.regionalFog==(q.worldFog!=0));
    q.nameMaskDebug=0;
    nlvk::applySharedQuality(s,q,w,only(Family::AoBloom));
    CHECK(s.nameMask&&!s.nameMaskDebug);
    q.nameMask=0;q.nameMaskDebug=1;
    nlvk::applySharedQuality(s,q,w,only(Family::AoBloom));
    CHECK(!s.nameMask&&!s.nameMaskDebug);
    q.effects=0;
    nlvk::applySharedQuality(s,q,w,Evidence::all());
    CHECK(!s.nameMask);
    CHECK(nlvk::aoIndirect(s,true)==.12f&&nlvk::aoIndirect(s,false)==0.f);
    // Light history (lights-gi step 6): D3D9's accept rule and TemporalInfo c57.x.
    const float origin[3]={0,0,0},near40[3]={40,0,0},far41[3]={41,0,0};
    CHECK(nlvk::lightHistoryAccepts(true,true,true,true,origin,near40,0));
    CHECK(!nlvk::lightHistoryAccepts(true,true,true,true,origin,far41,0));
    CHECK(!nlvk::lightHistoryAccepts(false,true,true,true,origin,origin,0));
    CHECK(!nlvk::lightHistoryAccepts(true,false,true,true,origin,origin,0));
    CHECK(!nlvk::lightHistoryAccepts(true,true,true,false,origin,origin,0));
    CHECK(!nlvk::lightHistoryAccepts(true,true,true,true,origin,origin,2));
    CHECK(nlvk::lightHistoryWeight(true)==.75f&&nlvk::lightHistoryWeight(false)==0.f);
    // Fog temporal (fog step 8): accepted only for the consecutive frame, size, map, budget, no atlas and a previous distance.
    CHECK(nlvk::fogHistoryAccepts(true,6,7,true,true,true,false,true));
    CHECK(!nlvk::fogHistoryAccepts(false,6,7,true,true,true,false,true));
    CHECK(!nlvk::fogHistoryAccepts(true,5,7,true,true,true,false,true));
    CHECK(!nlvk::fogHistoryAccepts(true,6,7,false,true,true,false,true));
    CHECK(!nlvk::fogHistoryAccepts(true,6,7,true,false,true,false,true));
    CHECK(!nlvk::fogHistoryAccepts(true,6,7,true,true,false,false,true));
    CHECK(!nlvk::fogHistoryAccepts(true,6,7,true,true,true,true,true));
    CHECK(!nlvk::fogHistoryAccepts(true,6,7,true,true,true,false,false));
    CHECK(nlvk::fogHistoryWeight(true)==.85f&&nlvk::fogHistoryWeight(false)==0.f);
}

// Panel session rules: the Ctrl+Shift+F12 debug-view cycle (polled with or without the panel), when the panel exists, polled hotkeys.
static void panelLogic(){
    using namespace nlvk;
    CHECK(nextDebugView(0)==1);
    CHECK(nextDebugView(DebugViews-1)==DebugViews);
    CHECK(nextDebugView(DebugViews)==0);   // wraps back to off
    CHECK(nextDebugView(-3)==0&&nextDebugView(DebugViews+5)==0);
    int view=0;for(int i=0;i<DebugViews+1;++i)view=nextDebugView(view);
    CHECK(view==0);                        // a full cycle returns to the start
    {
        NorthlightLocalLights::Light lights[7]{};
        lights[0].kind=1;lights[0].flags=NorthlightLocalLights::Baked;
        lights[1].kind=2;lights[1].flags=0;
        lights[2].kind=3;lights[2].flags=NorthlightLocalLights::CastShadow|NorthlightLocalLights::NightOnly;
        lights[3].kind=3;lights[3].flags=NorthlightLocalLights::FirePulse;
        lights[4].kind=2;lights[4].flags=NorthlightLocalLights::CastShadow|NorthlightLocalLights::Attached;
        lights[5].kind=2;lights[5].flags=NorthlightLocalLights::NativeSceneEmitter;
        lights[6].kind=2;lights[6].flags=NorthlightLocalLights::Flash;
        const auto b=classifyActiveLights(lights,7);
        CHECK(b.total==7&&b.world==1&&b.m2==1&&b.authored==2&&b.attached==1&&b.particle==1&&b.flash==1);
        CHECK(b.nightOnly==1&&b.pulsing==1&&b.moonwell==0);
        const auto empty=classifyActiveLights(nullptr,0);
        CHECK(empty.total==0&&empty.world==0&&empty.m2==0&&empty.authored==0&&empty.attached==0&&empty.particle==0&&empty.flash==0);
    }
    {
        NorthlightLocalLights::Light all[6]{};
        all[0].kind=1;all[0].flags=NorthlightLocalLights::CastShadow;
        all[1].kind=2;all[1].flags=NorthlightLocalLights::CastShadow;
        all[2].kind=3;all[2].flags=NorthlightLocalLights::CastShadow;
        all[3].kind=2;all[3].flags=NorthlightLocalLights::CastShadow|NorthlightLocalLights::Attached;
        all[4].kind=1;all[4].flags=NorthlightLocalLights::CastShadow;
        all[5].kind=1;all[5].flags=0;   // non-shadow light
        NorthlightLocalLights::Light active[4]={all[0],all[1],all[2],all[3]};
        const auto s=classifyActiveShadows(true,false,true,true,active,4,all,6,8);
        CHECK(s.active==5&&s.total==7&&s.sun==1&&s.moon==0);
        CHECK(s.pointActive==4&&s.pointTotal==5&&s.pointLimit==8);
        CHECK(s.pointWorld==1&&s.pointM2==1&&s.pointAuthored==1&&s.pointAttached==1);
        const auto empty=classifyActiveShadows(false,false,false,false,nullptr,0,nullptr,0,0);
        CHECK(empty.active==0&&empty.total==0&&empty.sun==0&&empty.moon==0&&empty.pointActive==0&&empty.pointTotal==0);
    }
    CHECK(panelWanted(true,true));
    CHECK(!panelWanted(false,true));       // [Renderer] SettingsOverlay=0: no panel
    CHECK(!panelWanted(true,false));
    // A swapchain recreate (resize, fullscreen, vsync) creates the new swapchain before the old one is destroyed:
    // the panel's window is still shown by the survivor, so its session must stay.
    CHECK(windowStillShown({7,9},7));
    CHECK(!windowStillShown({9},7));
    CHECK(!windowStillShown({},7));
    CHECK(!windowStillShown({0},0));       // a swapchain without a window never keeps a session alive
    CHECK(freshGpuMs(3.2f,1000,1500)==3.2f);   // a reading is reported while it is under a second old
    CHECK(freshGpuMs(3.2f,1000,2000)<0);       // older (effects off, loading screen): no reading
    CHECK(freshGpuMs(3.2f,0,10)<0);            // never measured
    CHECK(freshGpuMs(-1.f,1000,1100)<0);
    KeyEdge key;                           // polled hotkeys (Ctrl+Shift+F10 / F12): one press per hold
    CHECK(!key.press(false));
    CHECK(key.press(true));
    CHECK(!key.press(true)&&!key.press(true));
    CHECK(!key.press(false));
    CHECK(key.press(true));                // released and pressed again
}

static void nativeShadow(){
    CHECK(!nlvk::nativeShadowOwned({true,false,0}));   // unreadable
    CHECK(!nlvk::nativeShadowOwned({false,true,0}));   // unverified build
    CHECK(nlvk::nativeShadowOwned({true,true,0}));
    CHECK(!nlvk::nativeShadowOwned({true,true,2}));
    nlvk::NativeShadowChange c;
    CHECK(c.update({true,true,0}));
    CHECK(!c.update({true,true,0}));
    CHECK(c.update({true,true,2}));
}
// GIProbeAhead: D3D9 passes projection[2] (its row element [11], +-1) to probeCentre; the layer's rows are the transpose.
static void probeClockKeepsRunning(){
    constexpr uint64_t Start=5000,Day=24ull*3600*1000;
    // A resident probe keeps its first upload time, so any step back hides it again.
    for(const uint64_t uptime:{1000000ull,2000000ull,uint64_t(Day),3*uint64_t(Day)}){
        const float born=nlvk::probeSeconds(Start+uptime-1000,Start),later=nlvk::probeSeconds(Start+uptime+1000,Start);
        CHECK(nearly(later-born,2.f,.04f));
    }
}
static void probeAheadHandedness(){
    float inverseView[16]={};inverseView[8]=.6f;inverseView[9]=.8f;   // the forward axis
    for(const float sign:{1.f,-1.f}){
        float d3d9[16];
        build(1.1f,1.9f,.2f,2500.f,d3d9);                // layer layout: [14]=+1
        float layer[16];std::memcpy(layer,d3d9,sizeof layer);layer[14]=sign;
        // D3D9's row-major matrix is the transpose: its [11] is the layer's [14].
        float d3d9Rows[16];for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)d3d9Rows[r*4+c]=layer[c*4+r];
        nlvk::FrameState state;state.hazeInputs=true;std::memcpy(state.projectionRows,layer,sizeof layer);
        const auto d=NorthlightGI::probeCentre(10,20,30,inverseView[8],inverseView[9],d3d9Rows[11],12);
        const auto l=NorthlightGI::probeCentre(10,20,30,inverseView[8],inverseView[9],state.handedness(),12);
        CHECK(nearly(d.x,l.x,1e-5f)&&nearly(d.y,l.y,1e-5f)&&nearly(d.z,l.z,1e-5f));
    }
    nlvk::FrameState none;CHECK(none.handedness()==1.f);   // no raw rows: +1
    // Stock data: the client's projection gives +1 in both.
    float stockD3d9[16];for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)stockD3d9[r*4+c]=Client[c*4+r];
    CHECK(stockD3d9[11]==1.f);
}
// Step 15: actor roots -> quantized set, hash, box scene, request staleness and the dynamic layer's weight.
static void dynamicProbeRoots(){
    using namespace nlvk;
    const NorthlightGI::Vec3 camera(0,0,0);
    // Quantize to a quarter yard, dedupe, sort; the hash is stable and nonzero.
    const float raw[]={10.01f,20.f,5.f, 10.1f,19.9f,5.f, 3.f,4.f,5.f, 3.f,4.f,5.f, NAN,0,0};
    const auto roots=quantizeActorRoots(raw,5,camera);
    CHECK(roots.size()==2&&roots[0].x==3.f&&roots[1].x==10.f&&roots[1].y==20.f);
    CHECK(actorRootsHash(roots)!=0&&actorRootsHash(roots)==actorRootsHash(quantizeActorRoots(raw,5,camera)));
    CHECK(actorRootsHash({})==0&&quantizeActorRoots(nullptr,0,camera).empty());
    // The cap keeps the roots nearest the camera.
    float many[3*200];for(unsigned i=0;i<200;++i){many[3*i]=float(i);many[3*i+1]=0;many[3*i+2]=0;}
    const auto capped=quantizeActorRoots(many,200,camera,128);
    CHECK(capped.size()==128&&capped.front().x==0.f&&capped.back().x==127.f);
    // Two roots: two boxes, two materials, outward faces, 1x1x2 yards standing on the root.
    const auto scene=actorBoxScene(roots);
    CHECK(scene.materials.size()==2&&scene.vertices.size()==48&&scene.triangles.size()==24);
    bool outward=true,perMaterial[2]={};
    for(size_t i=0;i<scene.triangles.size();++i){
        const auto& t=scene.triangles[i];
        const auto a=scene.vertices[t.v0],b=scene.vertices[t.v1],c=scene.vertices[t.v2];
        const auto n=NorthlightGI::cross(b.position-a.position,c.position-a.position);
        outward=outward&&NorthlightGI::dot(n,a.normal)>0.f&&t.material<2;
        if(t.material<2)perMaterial[t.material]=true;
    }
    CHECK(outward&&perMaterial[0]&&perMaterial[1]);
    float low[3]={1e9f,1e9f,1e9f},high[3]={-1e9f,-1e9f,-1e9f};
    for(size_t i=0;i<24;++i){const auto p=scene.vertices[i].position;const float v[3]={p.x,p.y,p.z};for(unsigned k=0;k<3;++k){low[k]=std::min(low[k],v[k]);high[k]=std::max(high[k],v[k]);}}
    CHECK(low[0]==2.5f&&high[0]==3.5f&&low[1]==3.5f&&high[1]==4.5f&&low[2]==5.f&&high[2]==7.f);
    // The BVH accepts it, and the dynamic layer weights a point 1 yard from a root, not one 100 yards away.
    auto copy=actorBoxScene(roots);
    NorthlightGI::BVH bvh;std::string error;
    CHECK(bvh.build(std::move(copy),error,true)&&error.empty());
    NorthlightGI::DynamicProbeLayer layer;
    layer.observe(&bvh.scene());
    CHECK(layer.weight({11.f,20.f,6.f})>0.f&&layer.weight({110.f,20.f,6.f})==0.f);
    layer.observe(nullptr);
    CHECK(layer.weight({11.f,20.f,6.f})==0.f);
    // Staleness: an actor change on a still camera re-pends; an unchanged request is redundant; the static solve stays actor-blind.
    CHECK(NorthlightGI::configureProbeLayout(NorthlightGI::probeLayoutFor(10)));
    ProbeRequest a;a.map="Eastern Kingdoms";a.actors=roots;a.actorHash=actorRootsHash(roots);
    ProbeRequest b=a;
    CHECK(b.redundantAfter(a,32.f));
    b.threads=4;CHECK(!b.redundantAfter(a,32.f)&&b.sameSolve(a));
    b=a;b.geometryBuildLanes=8;CHECK(!b.redundantAfter(a,32.f)&&b.sameSolve(a));
    b=a;
    b.actors.clear();b.actorHash=0;                      // the key switched off: empty roots, hash 0
    CHECK(!b.redundantAfter(a,32.f)&&b.sameSolve(a)&&!b.sameActors(a));
    b=a;b.geometryCentre.x=40.f;CHECK(!b.redundantAfter(a,32.f));
    b=a;b.geometryCentre.x=10.f;CHECK(b.redundantAfter(a,32.f));
    // Menu BVHs never reuse a world solve or a different mesh at the same camera.
    b=a;b.backdrop=std::make_shared<NorthlightGI::BVH>();
    CHECK(!b.sameSolve(a)&&!b.redundantAfter(a,32.f));
    a=b;CHECK(b.sameSolve(a)&&b.redundantAfter(a,32.f));
    b.backdrop=std::make_shared<NorthlightGI::BVH>();
    CHECK(!b.sameSolve(a));
}
static void actorSelection(){
    namespace A=nlvk::actor_selection;
    const float eye[3]={0,0,0};
    // Radius cap per CPU budget level: 0 (unlimited) becomes the level's cap, a smaller setting stays.
    A::Selector sel;A::Config c;c.radius=40;c.cpuMs=3;
    CHECK(sel.radius(c)==40&&sel.level()==0);
    unsigned seen[4]={40,0,0,0};bool reached[4]={true,false,false,false};
    for(unsigned i=0;i<4000&&sel.level()<3;++i){
        const unsigned level=sel.updateCpu(3,30.f,.1f);
        if(!reached[level]){reached[level]=true;seen[level]=sel.radius(c);}
    }
    CHECK(sel.level()==3&&reached[1]&&reached[2]&&reached[3]);
    CHECK(seen[1]==30&&seen[2]==20&&seen[3]==12);
    c.radius=0;CHECK(sel.radius(c)==12);                 // setting 0 is unlimited: the level's cap
    c.radius=8;CHECK(sel.radius(c)==8);                  // a smaller setting is kept
    c.cpuMs=0;CHECK(sel.radius(c)==8);                   // the budget off ignores the level
    A::Selector fresh;c.radius=0;CHECK(fresh.radius(c)==0);
    // Budget 0 is no cap: every caster stays, whatever its size.
    std::vector<A::Candidate> in;
    for(unsigned i=0;i<6;++i){A::Candidate d;d.group=i+1;d.key=i+1;d.triangles=5000;d.hasRoot=true;d.root[0]=float(10*(i+1));in.push_back(d);}
    std::vector<char> keep;
    auto report=fresh.select(in,keep,c,eye,nullptr);
    CHECK(report.selected==6&&report.mode==A::Mode::KeepAll&&report.small==0);
    // A budget keeps the nearest casters that fit and drops the rest.
    c.budgetMiB=1;
    for(unsigned frame=0;frame<20;++frame)report=fresh.select(in,keep,c,eye,nullptr); // the stable ranking admits over several frames
    CHECK(report.selected<6&&report.selected>=1&&keep[0]&&!keep[5]);
    // MinSkinnedTriangles drops the small draws and counts them.
    c.budgetMiB=0;c.minTriangles=500;in[1].triangles=100;in[2].triangles=499;in[3].triangles=500;
    report=fresh.select(in,keep,c,eye,nullptr);
    CHECK(report.small==2&&!keep[1]&&!keep[2]&&keep[3]&&report.selected==4);
    // Rigid (one-bone) draws are exempt from MinSkinnedTriangles, as D3D9's small() exempts them.
    in[1].rigid=true;in[2].rigid=false;in[3].triangles=500;c.minTriangles=500;
    report=fresh.select(in,keep,c,eye,nullptr);
    CHECK(report.small==1&&keep[1]&&!keep[2]&&keep[3]);
    in[1].rigid=false;
    // A rigid draw has bone indices and no blend weights among its vertex inputs (decisions log, task 4.3).
    {const uint32_t rigid[]={0,1,4,7},skinned[]={0,1,4,6,7},plain[]={0,4,7};
     const uint32_t noIndices[]={0,1,4};
     CHECK(nlvk::rigidVertexInputs(rigid,4)&&nlvk::rigidVertexInputs(plain,3));
     CHECK(!nlvk::rigidVertexInputs(skinned,5)&&!nlvk::rigidVertexInputs(noIndices,3)&&!nlvk::rigidVertexInputs(nullptr,0));}
    // An unknown position is kept even over a budget (the distance cannot rank it out).
    c.minTriangles=0;c.budgetMiB=1;in[4].hasRoot=false;
    for(unsigned frame=0;frame<20;++frame)fresh.select(in,keep,c,eye,nullptr);
    CHECK(keep[4]);
    // ActorShadowRadius: casters farther than the radius from the player's body (the self on the pivot ray) are dropped.
    A::Selector radiusSel;A::Config rc;rc.radius=40;
    const float origin[3]={12,0,0};
    std::vector<A::Candidate> crowd;
    for(const auto& at:{std::pair<float,float>{6,0},{30,5},{60,0},{200,0}}){
        A::Candidate d;d.group=unsigned(crowd.size())+1;d.key=d.group;d.triangles=2000;d.hasRoot=true;d.root[0]=at.first;d.root[1]=at.second;crowd.push_back(d);
    }
    for(unsigned frame=0;frame<60;++frame)radiusSel.select(crowd,keep,rc,eye,origin);
    CHECK(keep[0]&&keep[1]&&!keep[2]&&!keep[3]);
    rc.radius=0;
    for(unsigned frame=0;frame<60;++frame)radiusSel.select(crowd,keep,rc,eye,origin);
    CHECK(keep[0]&&keep[1]&&keep[2]&&keep[3]);   // radius 0 is no limit
    // The palette root: translation in the rows' w, through the inverse view.
    float rows[12]={1,0,0,2, 0,1,0,3, 0,0,1,5};unsigned char bytes[48];std::memcpy(bytes,rows,48);
    const float identity[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, 100,200,300,1};
    float world[3];
    CHECK(A::paletteRoot(bytes,identity,world)&&nearly(world[0],102,1e-4f)&&nearly(world[1],203,1e-4f)&&nearly(world[2],305,1e-4f));
    CHECK(!A::paletteRoot(nullptr,identity,world));
    // Each axis is a column of the rows, turned to the world by a view that looks along +X.
    const float axisRows[12]={1,2,3,0, 4,5,6,0, 7,8,9,0},alongX[16]={0,1,0,0, 0,0,1,0, 1,0,0,0, 0,0,0,1};
    const float expected[9]={7,1,4, 8,2,5, 9,3,6};
    float axes[9];std::memcpy(bytes,axisRows,48);A::paletteAxes(bytes,alongX,axes);
    CHECK(!std::memcmp(axes,expected,sizeof axes));
    {   // The batched read gives every instance what the single reads give.
        alignas(64) unsigned char palettes[4*48]={};
        const float second[12]={0,1,0,7, 1,0,0,8, 0,0,1,9};
        const float broken[12]={1,0,0,std::numeric_limits<float>::infinity(), 0,1,0,0, 0,0,1,0};
        std::memcpy(palettes+48,rows,48);std::memcpy(palettes+96,second,48);std::memcpy(palettes+144,broken,48);
        // Bone 0 has no palette, bone 9 is out of range.
        const std::uint32_t records[]={2,1,0,2,3,9,1};
        std::vector<const unsigned char*> bones;
        for(const auto& bone:records)bones.push_back(reinterpret_cast<const unsigned char*>(&bone));
        bones.push_back(nullptr);
        std::vector<size_t> asked;
        const auto reads=A::readPalettes(bones,identity,[&](size_t instance,std::uint32_t bone)->const unsigned char*{
            asked.push_back(instance);
            return bone<4?palettes+48*bone:nullptr;
        });
        CHECK((asked==std::vector<size_t>{0,1,3,4,5,6}));
        CHECK(reads.poses.size()==3&&reads.pose(0)==reads.pose(3)&&reads.pose(1)==reads.pose(6));   // each palette is read once
        for(const size_t i:{size_t(0),size_t(1)}){
            float root[3],directions[9];
            const auto* bytesOf=palettes+48*records[i];
            CHECK(A::paletteRoot(bytesOf,identity,root));A::paletteAxes(bytesOf,identity,directions);
            const auto* pose=reads.pose(i);
            CHECK(pose&&!std::memcmp(pose->root,root,sizeof root)&&!std::memcmp(pose->axes,directions,sizeof directions));
        }
        CHECK(!reads.pose(2)&&!reads.pose(4)&&!reads.pose(5)&&!reads.pose(7));
        CHECK(A::readPalettes({},identity,[](size_t,std::uint32_t){return static_cast<const unsigned char*>(nullptr);}).poses.empty());
    }
    const std::uint32_t t1[4]={1,2,3,4},t2[4]={1,2,3,5};
    CHECK(A::drawKey(7,100,t1)==A::drawKey(7,100,t1)&&A::drawKey(7,100,t1)!=A::drawKey(7,100,t2)&&A::drawKey(7,100,t1)!=A::drawKey(8,100,t1));
    // Indirect draw commands: instanceCount at +4; firstInstance at +16 (indexed, 20 bytes) or +12 (16 bytes).
    unsigned char command[20]={};
    const std::uint32_t indexed[5]={6,3,0,0,41},plain[4]={6,5,0,29};
    std::memcpy(command,indexed,sizeof indexed);
    auto cmd=A::indirectCommand(command,true);CHECK(cmd.instances==3&&cmd.firstInstance==41);
    std::memcpy(command,plain,sizeof plain);
    cmd=A::indirectCommand(command,false);CHECK(cmd.instances==5&&cmd.firstInstance==29);
    std::memset(command,0,4);
    CHECK(!A::indirectCommand(command,false).instances&&!A::indirectCommand(command,true).instances);
    // The detail test with clip == root (identity matrix): Inset-margin to enter, Stay-margin to remain, depth in (0,1).
    const float matrix[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const float margin=A::DetailRootMargin/NorthlightActorShadowMap::Radius,edge=NorthlightActorShadowMap::Inset-margin;
    const float inside[3]={edge-.001f,0,.5f},past[3]={edge+.001f,0,.5f},flat[3]={0,0,0},back[3]={0,0,1};
    CHECK(A::detailInside(inside,matrix,false)&&A::detailInside(inside,matrix,true));
    CHECK(!A::detailInside(past,matrix,false)&&A::detailInside(past,matrix,true));
    CHECK(!A::detailInside(flat,matrix,true)&&!A::detailInside(back,matrix,true));
    // SelfRayPick selects the actor root closest to the camera ray (within SelfRay and SelfMinT..SelfMaxT).
    {
        A::SelfRayPick pick;
        const float eye[3]={0,-4,1.5f},fwd[3]={0,1,0};
        const float offRay[3]={5,0,0},behind[3]={0,-6,0},player[3]={.1f,0,0},farther[3]={.2f,6,0};
        pick.consider(offRay,eye,fwd);
        pick.consider(behind,eye,fwd);
        CHECK(!pick.found);
        pick.consider(farther,eye,fwd);
        pick.consider(player,eye,fwd);
        CHECK(pick.found&&pick.at[0]==player[0]&&pick.at[1]==player[1]&&pick.at[2]==player[2]);
    }
}

// The stock terrain shadow rewrite (src/vklayer/terrain_shadow_spirv.h) on hand-built modules.
static std::vector<uint32_t> terrainModule(bool fma,float lit,bool twice,bool unsafeUse){
    using V=std::vector<uint32_t>;
    V c{0x07230203,0x10300,0,0,0};
    const auto emit=[&](uint32_t op,std::initializer_list<uint32_t> a){c.push_back((uint32_t(a.size()+1)<<16)|op);c.insert(c.end(),a);};
    const auto bits=[](float f){uint32_t b;std::memcpy(&b,&f,4);return b;};
    // ids: 1 void, 2 void(), 3 f32, 4 .3, 5 lit, 6 f32 void(), 7 main, 8 label, 9 S, 10 m, 11 r, 12 use, 13/14 second, 15 fma-set
    emit(19,{1});emit(33,{2,1});emit(22,{3,32});
    emit(43,{3,4,bits(.3f)});emit(43,{3,5,bits(lit)});
    emit(54,{1,7,0,2});emit(248,{8});
    emit(129,{3,9,4,4});                       // S: not a constant instruction
    if(fma)emit(12,{3,10,15,50,9,4,5});        // Fma(S,.3,lit)
    else{emit(133,{3,10,9,4});emit(129,{3,11,10,5});}
    emit(133,{3,12,9,fma?10u:11u});            // a later read of S
    if(twice){emit(133,{3,13,9,4});emit(129,{3,14,13,5});}
    if(unsafeUse)emit(110,{3,16,9});            // an instruction the rule does not know
    emit(253,{});emit(56,{});
    c[3]=17;
    return c;
}
static size_t countWord(const std::vector<uint32_t>& code,uint32_t id,uint32_t op){
    size_t n=0;
    for(size_t at=5;at<code.size();at+=code[at]>>16)if((code[at]&0xffff)==op)for(size_t w=1;w<(code[at]>>16);++w)n+=code[at+w]==id;
    return n;
}
static void terrainShadow(){
    namespace T=nlvk::terrain_shadow;
    for(const bool fma:{false,true}){
        const auto words=terrainModule(fma,.7f,false,false);
        const auto r=T::rewrite(nlvk::actor_spirv::Module(words.data(),words.size()));
        CHECK(r.status==T::Status::Rewritten&&r.shadow==9);
        const nlvk::actor_spirv::Module out(r.code.data(),r.code.size());
        CHECK(out.valid&&r.code[3]==18);
        CHECK(countWord(r.code,9,133)==0);       // no multiply reads S after its definition
        CHECK(countWord(r.code,9,12)==0);
        CHECK(r.code.size()==words.size()+4);    // one new 1.0 constant
    }
    {   const auto words=terrainModule(false,.6f,false,false);
        const auto r=T::rewrite(nlvk::actor_spirv::Module(words.data(),words.size()));
        CHECK(r.status==T::Status::NoMatch&&r.code.empty());}   // missing 0.7 constant
    {   const auto words=terrainModule(false,.7f,true,false);
        const auto r=T::rewrite(nlvk::actor_spirv::Module(words.data(),words.size()));
        CHECK(r.status==T::Status::Ambiguous&&r.code.empty());} // two candidates
    {   const auto words=terrainModule(false,.7f,false,true);
        const auto r=T::rewrite(nlvk::actor_spirv::Module(words.data(),words.size()));
        CHECK(r.status==T::Status::Unsafe&&r.code.empty());}    // S read by an unknown instruction
}

// Blob decal filter (plan step 13): the draw action, the content check on uncompressed and BC1 uploads, and the fade rewrite.
static std::vector<uint8_t> blobBc1(const std::vector<uint8_t>& rgba){
    std::vector<uint8_t> out;
    for(unsigned by=0;by<8;++by)for(unsigned bx=0;bx<8;++bx){
        unsigned sum=0,inside=0;uint32_t indices=0;
        for(unsigned i=0;i<16;++i){
            const uint8_t* p=&rgba[((by*4+i/4)*32+bx*4+i%4)*4];
            if(p[3]>=128){sum+=p[0];++inside;}else indices|=3u<<(2*i);
        }
        const unsigned grey=inside?sum/inside:255,v=(grey>>3)<<11|(grey>>2)<<5|(grey>>3);
        const uint8_t block[8]={uint8_t(v),uint8_t(v>>8),uint8_t(v),uint8_t(v>>8),uint8_t(indices),uint8_t(indices>>8),uint8_t(indices>>16),uint8_t(indices>>24)};
        out.insert(out.end(),block,block+8);
    }
    return out;
}
// Point-light caster uploads are kept per lamp: a lamp that leaves the screen and returns, in any cube slot,
// reuses its upload, and only uploads no slot still holds are evicted over the byte budget.
static void pointCasterLibrary(){
    struct Arena {int id;};
    nlvk::PointCasterLibrary<int,Arena> library{130};
    auto a=std::make_shared<const Arena>(Arena{1});
    library.keep(1,a,60);
    CHECK(library.find(1)==a);
    CHECK(!library.find(2));
    auto b=std::make_shared<const Arena>(Arena{2});
    library.keep(2,b,30);
    auto c=std::make_shared<const Arena>(Arena{3});
    library.keep(3,c,60);   // over budget, but every upload is still held by a slot
    CHECK(library.find(1)==a&&library.find(2)==b&&library.find(3)==c);
    a.reset();b.reset();
    library.find(2);        // 1 is now the least recently used unheld upload
    auto d=std::make_shared<const Arena>(Arena{4});
    library.keep(4,d,30);
    CHECK(!library.find(1));
    CHECK(library.find(2)&&library.find(3)==c&&library.find(4)==d);
    library.keep(4,d,30);   // keeping the same lamp again does not count it twice
    CHECK(library.find(2));
    library.clear();
    CHECK(!library.find(2)&&!library.find(3));
}
static void catalogueLamps(){
    using namespace NorthlightLocalLights;
    for(unsigned level=0;level<4;++level){
        CHECK(NorthlightLocalLightSelection::glintAllowed(level,true));
        CHECK(NorthlightLocalLightSelection::glintAllowed(level,false)==(level<2));
    }
    const auto make=[](uint64_t id,uint32_t kind,uint32_t flags,float x){
        Light l{};l.position[0]=x;l.diffuse[0]=l.diffuse[1]=l.diffuse[2]=1.f;l.attenuationStart=0.f;l.attenuationEnd=8.f;l.sourceId=id;l.kind=kind;l.flags=flags;return l;};
    std::vector<Light> lights{make(1,1,Baked,5.f),make(2,2,0,10.f),make(3,3,0,15.f),make(4,2,CastShadow|RequiresNative,20.f)};
    lights.pop_back();  // admit() drops the RequiresNative record (its header needs Vulkan types, so it is not built here)
    const float camera[3]={};
    NorthlightLocalLightSelection::Tracker two,all;
    CHECK(two.update(lights,camera,2,0.f,false).count==2);
    CHECK(all.update(lights,camera,128,0.f,false).count==3);
    auto sel=all.update(lights,camera,128,0.f,false);
    const auto before=sel.sources;
    NorthlightLocalLightScissor::View invalid;
    NorthlightLocalLightBatches::arrange(sel,invalid);
    CHECK(sel.count==3);
    for(unsigned i=0;i<3;++i)CHECK(sel.sources[i].sourceId==before[i].sourceId);
}
static void blobShadow(){
    namespace B=nlvk::blob;
    // D3D9's bands: strength 0 hides, 1..99 fades a modulate draw and hides any other, 100 and an inactive filter keep it.
    CHECK(B::action(0,true,true)==B::Action::Skip);
    CHECK(B::action(0,false,true)==B::Action::Skip);
    CHECK(B::action(50,true,true)==B::Action::Faint);
    CHECK(B::action(50,false,true)==B::Action::Skip);
    CHECK(B::action(99,true,true)==B::Action::Faint);
    CHECK(B::action(100,false,true)==B::Action::Draw);
    CHECK(B::action(0,true,false)==B::Action::Draw);
    CHECK(B::effectiveStrength(false,50)==0&&B::effectiveStrength(true,50)==50&&B::effectiveStrength(true,500)==100);
    // BlobShadows=0 acts alone (also without terrain shadows or ShadowProvider); otherwise the terrain shadow and ActorShadows are needed.
    CHECK(B::filterActive(true,false,false,false));
    CHECK(!B::filterActive(true,true,false,true)&&!B::filterActive(true,true,true,false)&&B::filterActive(true,true,true,true));
    CHECK(!B::filterActive(false,false,true,true));   // Shadows family off: the settings sit at their off-defaults
    CHECK(B::modulateBlend(true,0,4,0)&&B::modulateBlend(true,0,0,2)&&!B::modulateBlend(true,0,1,1)&&!B::modulateBlend(false,0,4,0)&&!B::modulateBlend(true,1,4,0));
    // Recognition: the reference as RGBA8 and as BC1 matches; a flat grey and a block of noise do not.
    const auto reference=NorthlightShadowBlobModel::referencePixels();
    auto bgra=reference;for(size_t i=0;i<bgra.size();i+=4)std::swap(bgra[i],bgra[i+2]);
    CHECK(B::isBlob(B::FormatB8G8R8A8,bgra.data(),bgra.size()));
    CHECK(B::isBlob(B::FormatR8G8B8A8,reference.data(),reference.size()));
    const auto bc1=blobBc1(reference);
    CHECK(bc1.size()==B::levelBytes(B::FormatBc1Rgba));
    CHECK(B::isBlob(B::FormatBc1Rgba,bc1.data(),bc1.size()));
    CHECK(!B::isBlob(B::FormatBc1Rgba,bc1.data(),bc1.size()-1));   // short data
    std::vector<uint8_t> flat(32*32*4,128);
    CHECK(!B::isBlob(B::FormatR8G8B8A8,flat.data(),flat.size()));
    std::vector<uint8_t> opaque=reference;for(size_t i=3;i<opaque.size();i+=4)opaque[i]=255;
    CHECK(!B::isBlob(B::FormatR8G8B8A8,opaque.data(),opaque.size()));
    // The fade: one vec4 colour output at location 0, stored once, becomes c*s+(1-s) (alpha unchanged).
    using namespace nlvk::actor_spirv;
    const auto word=[](uint32_t count,uint32_t op){return (count<<16)|op;};
    float half=.5f;uint32_t halfBits;std::memcpy(&halfBits,&half,4);
    std::vector<uint32_t> code{0x07230203,0x10000,0,11,0,
        word(2,17),1,word(3,14),0,1,word(6,15),4,9,0x6e69616d,0,8,word(3,16),9,7,word(4,71),8,30,0,
        word(2,19),1,word(3,33),2,1,word(3,22),3,32,word(4,23),4,3,4,word(4,32),5,3,4,word(4,43),3,6,halfBits,
        word(7,44),4,7,6,6,6,6,word(4,59),5,8,3,
        word(5,54),1,9,0,2,word(2,248),10,word(3,62),8,7,word(1,253),word(1,56)};
    const Module original(code.data(),code.size());
    CHECK(original.valid&&original.entry(4)==9);
    const auto faded=B::fade(original,50);
    CHECK(!faded.empty());
    if(!faded.empty()){
        const Module changed(faded.data(),faded.size());
        CHECK(changed.valid&&faded[3]==code[3]+8);
        const auto* store=changed.find(Store,3,[](const auto* op){return op[1]==8;});
        CHECK(store&&store[2]!=7);
        CHECK(changed.find(133,5,[&](const auto* op){return op[3]==7;})!=nullptr);   // FMul of the stored value
    }
    CHECK(B::fade(original,0).empty()&&B::fade(original,100).empty());
    auto twice=code;   // a second store to the output (the client's decal shader has several): each one is faded
    twice.insert(twice.end()-2,{word(3,62),8,7});
    const auto fadedTwice=B::fade(Module(twice.data(),twice.size()),50);
    CHECK(!fadedTwice.empty());
    if(!fadedTwice.empty()){
        const Module changed(fadedTwice.data(),fadedTwice.size());
        CHECK(changed.valid&&fadedTwice[3]==twice[3]+10);
        unsigned stores=0,raw=0;
        for(const auto* op:changed.instructions)if(opcode(op)==Store&&op[1]==8){++stores;if(op[2]==7)++raw;}
        CHECK(stores==2&&raw==0);
    }
    CHECK(std::string(B::fadeWhy(Module(twice.data(),twice.size())))=="ok");
    auto noOutput=code;noOutput[19]=1;   // location 1 is not the colour output
    CHECK(B::fade(Module(noOutput.data(),noOutput.size()),50).empty());
}

// screen-weather step 5: the pure part of the texture tags (weather_textures.h).
static void weatherTextures(){
    namespace W=nlvk::weathertex;
    namespace I=NorthlightTextureIdentity;
    unsigned code=0;bool bgra=false;
    CHECK(W::formatCode(44,code,bgra)&&code==I::A8R8G8B8&&bgra&&W::formatCode(50,code,bgra)&&code==I::A8R8G8B8&&bgra);   // B8G8R8A8 UNORM/SRGB
    CHECK(W::formatCode(37,code,bgra)&&code==I::A8R8G8B8&&!bgra&&W::formatCode(43,code,bgra)&&!bgra);                  // R8G8B8A8 hashes as BGRA
    CHECK(W::formatCode(131,code,bgra)&&code==I::DXT1&&W::formatCode(134,code,bgra)&&code==I::DXT1);
    CHECK(W::formatCode(135,code,bgra)&&code==I::DXT3&&W::formatCode(136,code,bgra)&&code==I::DXT3);
    CHECK(W::formatCode(137,code,bgra)&&code==I::DXT5&&W::formatCode(138,code,bgra)&&code==I::DXT5);
    CHECK(!W::formatCode(0,code,bgra)&&!W::formatCode(97,code,bgra)&&!W::formatCode(139,code,bgra)&&!W::formatCode(9,code,bgra));   // R16G16B16A16, BC4, R8_UNORM stay untagged
    CHECK(W::mistShape(I::A8R8G8B8,8,32)&&W::mistShape(I::A8R8G8B8,16,64)&&W::mistShape(I::A8R8G8B8,32,128));
    CHECK(!W::mistShape(I::A8R8G8B8,8,16)&&!W::mistShape(I::A8R8G8B8,4,16)&&!W::mistShape(I::A8R8G8B8,64,256)&&!W::mistShape(I::DXT5,8,32));
    CHECK(W::rowPitch(I::A8R8G8B8,0)==0&&W::rowPitch(I::A8R8G8B8,16)==64&&W::rowPitch(I::DXT1,16)==32&&W::rowPitch(I::DXT5,16)==64);
    CHECK(W::levelBytes(I::A8R8G8B8,8,32,0)==8*32*4);                         // packed
    CHECK(W::levelBytes(I::A8R8G8B8,8,32,16)==31*16*4+8*4);                   // padded rows: the last row is not padded
    CHECK(W::levelBytes(I::DXT1,16,16,0)==4*4*8&&W::levelBytes(I::DXT5,8,8,0)==2*16*2);
    // The bytes of a 8x32 BGRA mip: the same hash through a padded upload as packed.
    std::vector<std::uint8_t> packed(8*32*4),padded(31*16*4+8*4,0xEE);
    for(size_t i=0;i<packed.size();++i)packed[i]=std::uint8_t(i*7+3);
    for(unsigned y=0;y<32;++y)std::memcpy(&padded[size_t(y)*64],&packed[size_t(y)*32],32);
    const auto a=I::identify(packed.data(),packed.size(),I::A8R8G8B8,8,32,true);
    const auto b=I::identify(padded.data(),padded.size(),I::A8R8G8B8,8,32,true,W::rowPitch(I::A8R8G8B8,16));
    CHECK(a.hash&&a.hash==b.hash&&W::mistShape(a.format,a.w,a.h));
    CHECK(!I::identify(padded.data(),padded.size()-1,I::A8R8G8B8,8,32,true,W::rowPitch(I::A8R8G8B8,16)).format);   // too few bytes: untagged
}

// lights-gi step 9 Part B: the receiver classifier. The WMO values are real draws from the ratchet and inn probe runs
// (docs/plans/vulkan-layer-d3d9-parity/vulkan-layer-d3d9-parity.lights-gi.DECISIONS.md); the M2 bank is the layout of
// tests/prelit_receiver_gpu.cpp (c10 = direct, c11 = ambient).
static void receiverKinds(){
    using DC=nlvk::DrawClass;
    namespace R=NorthlightUnlitReceiver;
    const float ambient[3]={.2353f,.3686f,.3373f},direct[3]={.5f,.5f,.4f};
    // WMO bank = rows 27 (c10) and 28 (c11): ordinary draws repeat the frame ambient in row 27.
    const float ordinary[8]={.2353f,.3686f,.3373f,0,.0784f,.5725f,.6902f,0};
    CHECK(nlvk::receiverKind(DC::Wmo,ordinary,ambient,direct,false,false,true)==0);
    // 66 of 200 ratchet WMO draws differ only in the direct row, exactly (0,0,0,.5): not an override (user decision).
    const float directOnly[8]={.2353f,.3686f,.3373f,0,0,0,0,.5f};
    CHECK(nlvk::receiverKind(DC::Wmo,directOnly,ambient,direct,false,false,true)==0);
    // An inn room: row 27 differs from the frame ambient -> authored, prelit on the WMO path (mask kind 4).
    const float inn[8]={.3059f,.2902f,.3333f,0,.5f,.5f,.4f,0};
    CHECK(nlvk::receiverKind(DC::Wmo,inn,ambient,direct,false,false,true)==4);
    CHECK(nlvk::receiverKind(DC::Wmo,inn,ambient,direct,false,true,false)==4);   // skinned and the preserve setting never change a WMO
    const float nearRow[8]={.2353f+.015f,.3686f,.3373f,0,0,0,0,0};   // inside the .02 threshold
    CHECK(nlvk::receiverKind(DC::Wmo,nearRow,ambient,direct,false,false,true)==0);
    const float farRow[8]={.2353f+.03f,.3686f,.3373f,0,0,0,0,0};
    CHECK(nlvk::receiverKind(DC::Wmo,farRow,ambient,direct,false,false,true)==4);
    // No frame ambient (before the world loaded), a non-finite or out-of-range row: never a mark.
    const float none[3]={0,0,0};
    CHECK(nlvk::receiverKind(DC::Wmo,inn,none,direct,false,false,true)==0);
    float bad[8];std::memcpy(bad,inn,sizeof bad);bad[1]=std::nanf("");
    CHECK(nlvk::receiverKind(DC::Wmo,bad,ambient,direct,false,false,true)==0);
    bad[1]=9.f;
    CHECK(nlvk::receiverKind(DC::Wmo,bad,ambient,direct,false,false,true)==0);
    // Unlit-classified draws give the unlit mark kind 3 whatever their bank holds; other classes never mark.
    CHECK(nlvk::receiverKind(DC::Wmo,ordinary,ambient,direct,false,false,true,true)==3);
    CHECK(nlvk::receiverKind(DC::Model,ordinary,ambient,direct,false,false,true,true)==3);
    CHECK(nlvk::receiverKind(DC::Terrain,inn,ambient,direct,false,false,true)==0);
    CHECK(nlvk::receiverKind(DC::Terrain,inn,ambient,direct,false,false,true,true)==0);
    CHECK(nlvk::receiverKind(DC::Particle,inn,ambient,direct,false,false,true)==0);
    // M2: D3D9 override test and room level (cases of tests/prelit_receiver_gpu.cpp).
    const float forestAmbient[3]={.03922f,.20392f,.34510f},forestDirect[3]={.33725f,.44706f,.53333f};
    float outdoor[8]={};
    std::copy_n(forestDirect,3,outdoor);std::copy_n(forestAmbient,3,outdoor+4);
    CHECK(nlvk::receiverKind(DC::Model,outdoor,forestAmbient,forestDirect,false,false,false)==0);
    const float scaledDirect[8]={.16863f,.22353f,.26667f,0,.03922f,.20392f,.34510f,0};
    CHECK(nlvk::receiverKind(DC::Model,scaledDirect,forestAmbient,forestDirect,false,false,false)==0);
    const float playerRoom[8]={.50588214f,.53333312f,.65882325f,0,.28235301f,.29803929f,.36862752f,0};
    const float roomAmbient[3]={.2f,.2f,.2f},roomDirect[3]={.12f,.45f,.8f};
    R::OutdoorLightHistory history;
    history.update("Azeroth",forestAmbient,forestDirect,10);
    history.update("Azeroth",roomAmbient,roomDirect,26);
    CHECK(nlvk::receiverKind(DC::Model,scaledDirect,roomAmbient,roomDirect,false,true,true,false,&history)==0);
    CHECK(nlvk::receiverKind(DC::Model,scaledDirect,roomAmbient,roomDirect,true,true,true,false,&history)==5);
    CHECK(nlvk::receiverKind(DC::Model,playerRoom,roomAmbient,roomDirect,false,true,true,false,&history)==5+R::RoomSharedTint);
    CHECK(R::roomAmbientLevel(playerRoom)==R::RoomSharedTint);
    // A sampled room tint with a 168/255 directional peak uses the room's retention even on a posed model.
    // Other mixed banks still respect the rigid-prop setting and the skinning proof.
    const float mixed[8]={.4f,.35f,.2f,0,.24f,.21f,.21f,0};
    CHECK(nlvk::receiverKind(DC::Model,mixed,roomAmbient,roomDirect,false,false,false)==6);
    CHECK(nlvk::receiverKind(DC::Model,mixed,roomAmbient,roomDirect,false,false,true)==5);
    CHECK(nlvk::receiverKind(DC::Model,mixed,roomAmbient,roomDirect,false,true,false)==5);
    CHECK(nlvk::receiverKind(DC::Model,playerRoom,roomAmbient,roomDirect,false,false,false)==5+R::RoomSharedTint);
    CHECK(nlvk::receiverKind(DC::Model,playerRoom,roomAmbient,roomDirect,false,false,true)==5+R::RoomSharedTint);
    CHECK(nlvk::receiverKind(DC::Model,playerRoom,roomAmbient,roomDirect,false,true,false)==5+R::RoomSharedTint);
    CHECK(nlvk::receiverKind(DC::Model,playerRoom,roomAmbient,roomDirect,true,false,false)==5);   // a menu scene keeps the plain kind
    const float rugAmbient[3]={.23529f,.28627f,.33333f},rugDirect[3]={.15686f,.22353f,.29020f};
    const float rugRoom[8]={.68235f,.58039f,.50980f,0,.37647f,.31765f,.28235f,0};
    CHECK(nlvk::receiverKind(DC::Model,rugRoom,rugAmbient,rugDirect,false,true,true)==5+R::RoomSharedTint);
    CHECK(nlvk::receiverRoomLevel(DC::Wmo,4)==int(R::RoomSharedTint));
    CHECK(nlvk::receiverRoomLevel(DC::Model,4)==3);
    CHECK(nlvk::receiverRoomLevel(DC::Model,5+R::RoomSharedTint)==int(R::RoomSharedTint));
    CHECK(nlvk::receiverRoomLevel(DC::Model,0)==-1);
    using Mode=nlvk::ModelLighting;
    CHECK(nlvk::modelVertexLighting({"Diffuse_T1:1","Diffuse_T1:3"})==Mode::Lit);
    CHECK(nlvk::modelVertexLighting({"Diffuse_T1:0","Diffuse_T1","Diffuse_T1:2","Diffuse_T1:8"})==Mode::Unlit);
    CHECK(nlvk::modelVertexLighting({"Diffuse_T1:10","Diffuse_T1:18"})==Mode::Unlit);
    CHECK(nlvk::modelVertexLighting({"Diffuse_Env_T2:88"})==Mode::Unlit);
    CHECK(nlvk::modelVertexLighting({"Diffuse_Env_T2:89"})==Mode::Lit);
    CHECK(nlvk::modelVertexLighting({"Diffuse_T1:1","Diffuse_T1:0"})==Mode::Unknown);
    CHECK(nlvk::modelVertexLighting({"Diffuse_T1:1","Diffuse_T1"})==Mode::Unknown);
    CHECK(nlvk::modelVertexLighting({"Diffuse_T1:0","Diffuse_T2"})==Mode::Unknown);
    CHECK(nlvk::modelVertexLighting({})==Mode::Unknown);
    for(const char* alias:{"Diffuse_T1","Diffuse_T1:","Diffuse_T1:-1","Diffuse_T1:x0","Diffuse_T1:90","Diffuse_T1:00",
                           "Diffuse_unknown:0","Diffuse_Proj_Proj:0","Combiners_Mod:1","CDiffuse_T1:2"})
        CHECK(nlvk::modelVertexLighting({alias})==Mode::Unknown);
    const float actor[8]={.12f,.45f,.8f,0,.33f,.21f,.54f,0};
    const float rotated[12]={0,1,0,0,-1,0,0,0,0,0,1,0},sun[3]={0,1,0},ray[3]={-1,0,0};
    CHECK(nlvk::receiverKind(DC::Model,actor,roomAmbient,roomDirect,false,true,true,false,nullptr,ray,rotated,sun)==0);
    CHECK(nlvk::receiverKind(DC::Model,actor,roomAmbient,roomDirect,false,true,true,false,nullptr,sun,rotated,sun)==5);
    // The shared constants moved to src/world/receiver_light_bank.h.
    CHECK(R::Bit==0x40&&R::PrelitBit==0x20&&R::AuthoredBit==0x10&&R::roomStencilMask(1u<<3)==R::PrelitBit);
    CHECK(R::roomStencilMask(1u|(1u<<3))==(R::AuthoredBit|R::PrelitBit)&&R::RoomLevelCount==6);
}

static void fogFrameMedium(){
    using namespace nlvk;
    const auto bankFor=[](const SkyFrame& sky,const FogFrame& fog,const NorthlightForever::Frame& profile,unsigned source,float cloud,float (&bank)[38][4]){
        const auto scaled=scaledFogProfile(profile,fog);
        fogImportedBank(fog,sky,scaled,source,1000.f,0.f,0.f,1.f,true,true,1.f,cloud,bank);
    };
    NorthlightForever::Frame profile;
    profile.valid=true;
    for(auto& layer:profile.layer){layer.p[1]=2.f;layer.p[3]=4.f;layer.p[6]=8.f;layer.p[9]=1.f;layer.flag[3]=1.f;layer.flag[0]=1.f;}
    FrameState state;state.dayFraction=.5f;
    SkyFrame sky;sky.valid=true;sky.sourceWeights[0]=1.f;sky.sourceActive[0]=true;
    CHECK(!resolveFogFrame(SkyFrame{},state,0.f).valid);
    const auto base=resolveFogFrame(sky,state,0.f);
    CHECK(base.valid&&nearly(base.medium.airDensity,1.f,1e-5f)&&nearly(base.denseDamp,1.f,1e-5f));
    CHECK(nearly(base.transmission[0],1.f,1e-6f));
    // fog_strength doubles the profile air density and ground multiplier.
    sky.profile.fogStrength=2.f;
    const auto strong=resolveFogFrame(sky,state,0.f);
    CHECK(nearly(strong.medium.airDensity,2.f,1e-5f)&&nearly(strong.medium.fogStrength,2.f,1e-6f));
    sky.profile.fogStrength=1.f;
    // sun_fog_height_scale divides the layer heights (p[3], p[6]).
    sky.profile.fogHeightScale[0]=2.f;
    const auto tall=resolveFogFrame(sky,state,0.f);
    const auto scaled=scaledFogProfile(profile,tall);
    CHECK(nearly(scaled.layer[0].p[3],2.f,1e-5f)&&nearly(scaled.layer[0].p[6],4.f,1e-5f)&&nearly(profile.layer[0].p[3],4.f,1e-6f));
    sky.profile.fogHeightScale[0]=1.f;
    // A reduced sun weight scales authored density once. An unflagged
    // layer and the source profile must stay unchanged.
    auto twilight=strong;
    twilight.sourceWeights[0]=.25f;
    auto nightProfile=profile;
    nightProfile.layer[0].p[2]=3.f;
    nightProfile.layer[1].flag[0]=0.f;
    static_assert(NorthlightImportedFog::ownsWorldGlow(false,true,true));
    static_assert(!NorthlightImportedFog::ownsWorldGlow(true,true,true));
    static_assert(NorthlightImportedFog::ownsWorldGlow(true,true,false,1.f));
    static_assert(!NorthlightImportedFog::ownsWorldGlow(true,false,false,1.f));
    static_assert(!NorthlightImportedFog::ownsWorldGlow(false,true,false,1.f));
    static_assert(!NorthlightImportedFog::ownsWorldGlow(false,false,true));
    static_assert(!NorthlightImportedFog::ownsWorldGlow(false,true,false));
    const auto dusk=scaledFogProfile(nightProfile,twilight);
    CHECK(nearly(dusk.layer[0].p[1],10.f,1e-5f)&&nearly(dusk.layer[1].p[1],4.f,1e-5f));
    CHECK(nearly(nightProfile.layer[0].p[1],2.f,1e-6f));
    // moon_fog_gain scales only the moon's direct glow.
    sky.profile.fogGain[1]=3.f;sky.sourceWeights[1]=1.f;sky.sourceActive[1]=true;
    const auto both=resolveFogFrame(sky,state,0.f);
    float sunBank[38][4],moonBank[38][4];
    bankFor(sky,both,profile,0,1.f,sunBank);bankFor(sky,both,profile,1,1.f,moonBank);
    CHECK(nearly(moonBank[11][3],sunBank[11][3]*3.f,1e-5f));
    // A clock-only moon is drawn at .06 of the imported lobe.
    sky.orbit.clockOnly=true;
    const auto clock=resolveFogFrame(sky,state,0.f);
    CHECK(clock.clockOnly);
    float clockBank[38][4];
    bankFor(sky,clock,profile,1,1.f,clockBank);
    CHECK(nearly(clockBank[11][3],moonBank[11][3]*.06f,1e-5f));
    sky.orbit.clockOnly=false;
    // Native and procedural clouds attenuate incident light, never geometry.
    sky.nativeSkyVisibility[0]=.5f;
    const auto dim=resolveFogFrame(sky,state,0.f);
    float dimBank[38][4];
    bankFor(sky,dim,profile,0,1.f,dimBank);
    CHECK(nearly(dimBank[11][3],sunBank[11][3]*.5f,1e-5f));
    float cloudBank[38][4];
    bankFor(sky,base,profile,0,.25f,cloudBank);
    CHECK(nearly(cloudBank[11][3],sunBank[11][3]*.25f,1e-5f));
    for(unsigned layer=0;layer<3;++layer){
        CHECK(nearly(dimBank[9][layer],sunBank[9][layer],1e-5f));
        CHECK(nearly(cloudBank[9][layer],sunBank[9][layer],1e-5f));
    }
    auto regional=profile;
    regional.regional=true;regional.layer[0].p[10]=.72f;
    bankFor(sky,dim,regional,0,.25f,cloudBank);
    CHECK(nearly(cloudBank[11][3],sunBank[11][3]*.25f,1e-5f));
    CHECK(nearly(cloudBank[6][0],.68f,1e-5f));
    CHECK(nearly(NorthlightImportedFog::anisotropy(regional,0,1,true),.72f,1e-5f));
    CHECK(nearly(NorthlightImportedFog::skyTransmission(regional,0,.5f,.8f),.8f,1e-5f));
    CHECK(nearly(NorthlightImportedFog::skyTransmission(regional,1,.5f,.8f),.5f,1e-5f));
    // Dense zones damp the regional air.
    CHECK(resolveFogFrame(sky,state,1.f).denseDamp<1.f);
    // Shaft sources: the sun leads while active; the moon is the alternate only with both active and Godrays on.
    auto sources=resolveFogSources(both,true);
    CHECK(sources.primary==0&&sources.alternate);
    CHECK(!resolveFogSources(both,false).alternate);
    FogFrame night=both;night.sourceActive[0]=false;
    sources=resolveFogSources(night,true);
    CHECK(sources.primary==1&&!sources.alternate);
    FogFrame idle=both;idle.sourceActive[1]=false;
    CHECK(resolveFogSources(idle,true).primary==0&&!resolveFogSources(idle,true).alternate);
    idle.sourceActive[0]=false;
    CHECK(resolveFogSources(idle,true).primary==0);
    FogFrame faded=both;faded.sourceWeights[1]=0.f;
    CHECK(!resolveFogSources(faded,true).alternate);
    // Shaft colour: glow x visibility x cloud x profile gain x weather gain, per source, zero without Godrays.
    sky.sourceGlowColors[1][0]=.2f;sky.sourceGlowColors[1][1]=.4f;sky.sourceGlowColors[1][2]=.8f;
    sky.profile.fogGain[1]=3.f;
    float moon[3],moonDim[3],moonOff[3];
    const auto lit=resolveFogFrame(sky,state,0.f);
    fogShaftColour(sky,lit,1,true,1.f,1.f,.5f,moon);
    CHECK(nearly(moon[0],.2f*3.f*.5f,1e-5f)&&nearly(moon[2],.8f*3.f*.5f,1e-5f));
    fogShaftColour(sky,lit,1,true,1.f,.5f,.5f,moonDim);
    CHECK(nearly(moonDim[1],moon[1]*.5f,1e-5f));
    fogShaftColour(sky,lit,1,true,0.f,1.f,.5f,moonOff);
    CHECK(moonOff[0]==0.f&&moonOff[1]==0.f&&moonOff[2]==0.f);
    fogShaftColour(sky,lit,1,false,1.f,1.f,.5f,moonOff);
    CHECK(moonOff[0]==0.f&&moonOff[1]==0.f&&moonOff[2]==0.f);
}

static void skyFrameState(){
    using namespace nlvk;
    // applySharedQuality enables skyParity on accepted Family::Sky and gates it on Effects!=0.
    NorthlightQuality::Settings q;
    AoSettings s;
    q.celestialEffects=1;q.celestialStyle=1;
    applySharedQuality(s,q,SharedWater{},Evidence{});
    CHECK(s.skyParity&&s.celestialEffects&&s.foreverCelestial);
    const Evidence skyEv{1u<<unsigned(Family::Sky)};
    applySharedQuality(s,q,SharedWater{},skyEv);
    CHECK(s.skyParity&&s.celestialEffects&&s.foreverCelestial);
    q.effects=0;q.skyClouds=1;q.auroraStrength=100;q.horizonHaze=80;q.nightBrightness=80;
    applySharedQuality(s,q,SharedWater{},skyEv);
    CHECK(!s.skyParity&&!s.celestialEffects&&!s.foreverCelestial&&!s.skyClouds&&s.aurora==0&&s.haze==0&&s.nightBrightness==0);
    CHECK(!gatedExtras(q,skyEv).regionalAppearance);

    // Parse a synthetic celestial-profiles.ini with [Appearance] Palette, [default], and [Azeroth:12] (Elwynn Forest).
    NorthlightCelestialProfiles::Table table;
    std::string err;
    std::istringstream ini(
        "[Appearance]\nPalette=Vibrant\n"
        "[default]\nshadow_contrast=0.20\ntone_curve_strength=0.40\nday_curve=0.5,0.55\n"
        "sun_disc=1.0 0.90 0.70\nmoon_disc=0.60 0.80 1.00\nsun_disc_size=1.0\n"
        "[Azeroth:12]\nshadow_contrast=0.50\ntone_curve_strength=0.80\nday_curve=0.5,0.65\n"
        "sun_disc=1.0 0.80 0.50\nmoon_disc=0.50 0.75 1.00\nsun_disc_size=1.5\n"
        "sun_light_strength=1.2\nmoon_light_strength=1.3\n");
    CHECK(NorthlightCelestialProfiles::parse(ini,table,err)&&err.empty()&&table.palette=="Vibrant");

    // Synthetic regional area tile covering (100, 100) with zone 12.
    NorthlightRegionalFog::Region region;
    NorthlightRegionalFog::Tile tile;
    tile.x=int(std::floor((NorthlightRegionalFog::WorldZero-100.f)/NorthlightRegionalFog::TileSize));
    tile.y=int(std::floor((NorthlightRegionalFog::WorldZero-100.f)/NorthlightRegionalFog::TileSize));
    tile.zones.fill(12u);
    region.tiles.push_back(tile);

    FrameState state;
    state.camera=true;state.sky=true;state.outdoorFog=true;
    std::strcpy(state.map,"Azeroth");
    state.position[0]=100.f;state.position[1]=100.f;state.position[2]=10.f;
    state.lightDirection[0]=0.f;state.lightDirection[1]=0.f;state.lightDirection[2]=1.f;
    state.direct[0]=.8f;state.direct[1]=.75f;state.direct[2]=.65f;
    state.ambient[0]=.2f;state.ambient[1]=.25f;state.ambient[2]=.3f;
    state.dayFraction=.5f;   // noon

    AoSettings skyOn;
    skyOn.skyParity=true;skyOn.celestialEffects=true;skyOn.foreverCelestial=false;
    skyOn.shadow.directionSteps=2048;

    // Gated off -> invalid SkyFrame.
    SkyDeviceState dev;
    AoSettings skyOff=skyOn;skyOff.skyParity=false;
    CHECK(!resolveSkyFrame(dev,state,skyOff,&table,&region,0.f,10.0).valid);

    // Noon with zone 12: sun active, moon inactive, zone shadow_contrast & disc size applied.
    const SkyFrame noon=resolveSkyFrame(dev,state,skyOn,&table,&region,0.f,10.0);
    CHECK(noon.valid);
    CHECK(nearly(noon.profile.shadowContrast,.50f,1e-4f));
    CHECK(nearly(noon.appearance[3],.35f*.50f,1e-4f));
    CHECK(noon.gradeKeys[0].strength>0.f);
    CHECK(nearly(noon.orbit.sun.tint[1],.80f,1e-4f));
    CHECK(nearly(noon.orbit.moon.tint[0],.50f,1e-4f));
    CHECK(noon.sourceWeights[0]>.9f&&noon.sourceActive[0]);
    CHECK(noon.sourceWeights[1]<.05f&&!noon.sourceActive[1]);
    CHECK(nearly(noon.authoredFill,0.f,1e-5f));

    // Compare disc size: sun_disc_size=1.5 enlarges sun angularRadius over default 1.0.
    SkyDeviceState devDefault;
    const SkyFrame noonFallback=resolveSkyFrame(devDefault,state,skyOn,&table,nullptr,0.f,10.0);
    CHECK(noonFallback.valid&&nearly(noonFallback.profile.shadowContrast,.20f,1e-4f));
    CHECK(noon.orbit.sun.angularRadius>noonFallback.orbit.sun.angularRadius);

    // Midnight (dayFraction=0.05): moon active, sun inactive.
    state.dayFraction=.05f;
    const SkyFrame midnight=resolveSkyFrame(dev,state,skyOn,&table,&region,0.f,10.1);
    CHECK(midnight.valid);
    CHECK(midnight.sourceWeights[0]<.05f&&!midnight.sourceActive[0]);
    CHECK(midnight.sourceWeights[1]>.5f&&midnight.sourceActive[1]);

    // Forever sky active: renderDirect/renderAmbient come from Forever frame and glowHue uses sky.color[6].
    SkyDeviceState devForever;
    NorthlightForever::Light light{};
    light.id=1;light.map=0;light.start=0;light.end=0;light.params[0]=1;
    NorthlightForever::Key key{};
    key.param=1;key.time=1440;
    key.direct[0]=.9f;key.direct[1]=.6f;key.direct[2]=.3f;
    key.ambient[0]=.15f;key.ambient[1]=.20f;key.ambient[2]=.35f;
    NorthlightForever::SkyKey skyKey{};
    skyKey.color[6][0]=1.f;skyKey.color[6][1]=.5f;skyKey.color[6][2]=.25f;
    devForever.foreverTable.lights.push_back(light);
    devForever.foreverTable.keys.push_back(key);
    devForever.foreverTable.skies.push_back(skyKey);
    devForever.foreverLoaded=true;
    state.dayFraction=.5f;
    skyOn.foreverCelestial=true;
    const SkyFrame foreverFrame=resolveSkyFrame(devForever,state,skyOn,&table,&region,0.f,10.0);
    CHECK(foreverFrame.valid&&foreverFrame.foreverSkyActive);
    CHECK(nearly(foreverFrame.renderDirect[0],.9f,1e-4f)&&nearly(foreverFrame.renderAmbient[2],.35f,1e-4f));
    CHECK(foreverFrame.glowHue.nativeColors&&nearly(foreverFrame.glareHue.sun[1],.5f,1e-4f));

    // Step 3: Horizon Haze zone scaling (sun_horizon_haze / moon_horizon_haze).
    NorthlightCelestialProfiles::Profile hazeProfile;
    hazeProfile.horizonHaze[0]=1.6f;
    hazeProfile.horizonHaze[1]=0.4f;
    CHECK(nearly(NorthlightCelestialProfiles::horizonHaze(hazeProfile,0.f),1.6f,1e-5f));
    CHECK(nearly(NorthlightCelestialProfiles::horizonHaze(hazeProfile,1.f),0.4f,1e-5f));
    CHECK(nearly(NorthlightCelestialProfiles::horizonHaze(hazeProfile,0.5f),1.0f,1e-5f));

    // Step 3: Forever NightBrightness schedule & renderAmbient vs native.
    // At dayFraction=0.835, native sun is above +4 deg (weight=0) while Forever sun is below 0 deg (weight>0).
    state.dayFraction=.835f;
    AoSettings nightSettings=skyOn;
    nightSettings.nightBrightness=100;
    nightSettings.foreverCelestial=false;
    float nightNative[3]{},nightForever[3]{},nightParityOff[3]{};
    resolveNightAmbient(state,nightSettings,foreverFrame,nightNative);
    CHECK(nightNative[0]==0.f&&nightNative[1]==0.f&&nightNative[2]==0.f);
    nightSettings.foreverCelestial=true;
    resolveNightAmbient(state,nightSettings,foreverFrame,nightForever);
    CHECK(nightForever[0]>0.f&&nightForever[1]>0.f&&nightForever[2]>0.f);
    // Uses SkyFrame::renderAmbient (0.15, 0.20, 0.35) instead of state.ambient (0.20, 0.25, 0.30).
    SkyFrame stateAmbientSky=foreverFrame;
    std::copy_n(state.ambient,3,stateAmbientSky.renderAmbient);
    float nightFromState[3]{};
    resolveNightAmbient(state,nightSettings,stateAmbientSky,nightFromState);
    CHECK(nightForever[0]<nightFromState[0]&&nightForever[2]>nightFromState[2]);
    // With skyParity=false, Forever schedule is ignored so dayFraction=0.835 stays 0.
    AoSettings nightOffParity=nightSettings;
    nightOffParity.skyParity=false;
    resolveNightAmbient(state,nightOffParity,foreverFrame,nightParityOff);
    CHECK(nightParityOff[0]==0.f&&nightParityOff[1]==0.f&&nightParityOff[2]==0.f);

    // Step 3: c18.w twilight fill + rain ambient lift.
    state.dayFraction=.5f;   // noon: no twilight fill
    CHECK(nearly(resolveTwilightFill(state,skyOn,foreverFrame,0.f),0.f,1e-6f));
    CHECK(nearly(resolveTwilightFill(state,skyOn,foreverFrame,.25f),.25f,1e-6f));
    state.dayFraction=.86f;  // twilight gap between sunset and moonrise
    const float twilightDry=resolveTwilightFill(state,skyOn,foreverFrame,0.f);
    const float twilightWet=resolveTwilightFill(state,skyOn,foreverFrame,.25f);
    CHECK(twilightDry>.05f&&nearly(twilightWet,twilightDry+.25f,1e-5f));
    CHECK(nearly(resolveTwilightFill(state,skyOff,foreverFrame,.25f),0.f,1e-6f));

    // Step 4: updateLayerMoonClouds (coverage 0 vs 50, Northrend 1050 yd vs Azeroth 520 yd, skyParity gate, clockOnly).
    state.dayFraction=.5f;
    std::snprintf(state.map,sizeof state.map,"Azeroth");
    AoSettings cloudSettings=skyOn;
    cloudSettings.skyClouds=true;
    cloudSettings.skyCloudCoverage=50;
    const auto azeroth50=updateLayerMoonClouds(state,cloudSettings,noon,10.0);
    CHECK(azeroth50.active()&&nearly(azeroth50.layer[0],.5f,1e-5f)&&nearly(azeroth50.layer[1],520.f,1e-4f));
    CHECK(nearly(azeroth50.sun[3],noon.sourceWeights[0],1e-5f));
    std::snprintf(state.map,sizeof state.map,"Northrend");
    const auto northrend50=updateLayerMoonClouds(state,cloudSettings,noon,10.0);
    CHECK(northrend50.active()&&nearly(northrend50.layer[0],.5f,1e-5f)&&nearly(northrend50.layer[1],1050.f,1e-4f));
    cloudSettings.skyCloudCoverage=0;
    const auto cov0=updateLayerMoonClouds(state,cloudSettings,noon,10.0);
    CHECK(!cov0.active()&&nearly(cov0.layer[0],0.f,1e-6f));
    cloudSettings.skyCloudCoverage=50;
    cloudSettings.skyParity=false;
    const auto parityOffClouds=updateLayerMoonClouds(state,cloudSettings,noon,10.0);
    CHECK(!parityOffClouds.active()&&nearly(parityOffClouds.layer[0],0.f,1e-6f));
    // Clock-only twilight residual direct replacement in moon[3].
    SkyFrame twilightSky=noon;
    twilightSky.orbit.clockOnly=true;
    twilightSky.sourceWeights[0]=.2f;
    twilightSky.sourceWeights[1]=.3f;
    cloudSettings.skyParity=true;
    const auto twilightClouds=updateLayerMoonClouds(state,cloudSettings,twilightSky,10.0);
    CHECK(nearly(twilightClouds.moon[3],.5f,1e-5f));
    // Legacy opt-ins cannot enable visible clouds or suppress projected shadows.
    NorthlightQuality::Settings qSky;
    qSky.effects=1;qSky.skyClouds=1;qSky.skyCloudCoverage=50;
    AoSettings appliedSky;
    applySharedQuality(appliedSky,qSky,SharedWater{},Evidence{1u<<unsigned(Family::Sky)});
    CHECK(!appliedSky.skyClouds&&!appliedSky.skyCloudVolume&&appliedSky.skyCloudCoverage==50);

    // Step 5: Moon source activation, shadow_contrast clamping, rain/underwater shadow softening, and firstSource selection.
    CHECK(resolveFirstLightSource(noon)==0u);
    CHECK(resolveFirstLightSource(midnight)==1u);
    CHECK(midnight.sourceActive[1]&&!midnight.sourceActive[0]);
    state.dayFraction=.5f;
    CHECK(skySourceMayCast(state,skyOn,0u)&&!skySourceMayCast(state,skyOn,1u));
    state.dayFraction=.05f;
    CHECK(!skySourceMayCast(state,skyOn,0u)&&skySourceMayCast(state,skyOn,1u));
    CHECK(skySourceMayCast(state,skyOff,0u)&&!skySourceMayCast(state,skyOff,1u));   // skyParity=false uses state.lightDirection[2]>.15f
    // shadow_contrast increases receiverGain and clamps at 1.0; ignored when skyParity=false.
    const float baseGain=NorthlightDirectionalShadow::receiverGain(60);
    SkyFrame contrastSky=noon;
    contrastSky.appearance[3]=0.f;
    CHECK(nearly(resolveShadowReceiverGain(60,skyOn,contrastSky),baseGain,1e-5f));
    contrastSky.appearance[3]=.35f;
    const float boostedGain=resolveShadowReceiverGain(60,skyOn,contrastSky);
    CHECK(boostedGain>baseGain&&nearly(boostedGain,std::min(1.f,baseGain*1.35f),1e-5f));
    contrastSky.appearance[3]=5.f;
    CHECK(nearly(resolveShadowReceiverGain(60,skyOn,contrastSky),1.f,1e-5f));
    CHECK(nearly(resolveShadowReceiverGain(60,skyOff,contrastSky),baseGain,1e-5f));
    // Rain & underwater shadow softening: max(rainSoften, 1 - underwaterScale), 0 when skyParity=false.
    CHECK(nearly(resolveShadowSoften(skyOn,0.f,1.f),0.f,1e-6f));
    CHECK(nearly(resolveShadowSoften(skyOn,.45f,1.f),.45f,1e-5f));
    CHECK(nearly(resolveShadowSoften(skyOn,.20f,.25f),.75f,1e-5f));
    CHECK(nearly(resolveShadowSoften(skyOn,0.f,0.f),1.f,1e-5f));
    CHECK(nearly(resolveShadowSoften(skyOff,.45f,0.f),0.f,1e-6f));
}

// Sky parity Step 6: pure sky-band texture classification, dual-mip selection, 1-frame warm-up, and visibility smoother.
static void skyTextures(){
    using namespace nlvk::skytex;
    namespace I=NorthlightTextureIdentity;
    // Dual-mip selection: skyMip <= 128 vs emissionMip <= 32.
    CHECK(pickSkyMip(512,512,10)==2&&pickEmissionMip(512,512,10)==4);
    CHECK(pickSkyMip(128,128,8)==0&&pickEmissionMip(128,128,8)==2);
    CHECK(pickSkyMip(256,256,1)==0);   // single mip falls back to last mip (0)
    CHECK(pickSkyMip(0,128,1)==-1&&pickSkyMip(128,128,0)==-1);

    // Billboards 0..4 (sun, moon, clock glare).
    const auto b0=classifyUpload(0xa72208d5a9a4f876ull,861165636u,128,128);
    CHECK(b0.tag==Tag::SunBillboard&&b0.billboardIndex==0);
    const auto b1=classifyUpload(0x002e8353b53e83d8ull,861165636u,128,128);
    CHECK(b1.tag==Tag::MoonBillboard&&b1.billboardIndex==1);
    const auto b2=classifyUpload(0x9c1bda7f8c872325ull,21u,64,64);
    CHECK(b2.tag==Tag::ClockGlare&&b2.billboardIndex==2);
    const auto b3=classifyUpload(0x64ebee2a79819eddull,827611204u,128,128);
    CHECK(b3.tag==Tag::ClockGlare&&b3.billboardIndex==3);
    const auto b4=classifyUpload(0x2a0190ec0d6587a8ull,21u,64,64);
    CHECK(b4.tag==Tag::ClockGlare&&b4.billboardIndex==4);

    UploadTags uploads;
    uploads.beginSky(1);
    uploads.beginEmission(2);
    CHECK(uploads.finishEmission(2,Tag::SkyLightning)&&uploads.tag()==Tag::SkyLightning);
    CHECK(uploads.finishSky(1,b1)&&uploads.tag()==Tag::MoonBillboard&&uploads.billboardIdx==1);
    uploads.beginSky(3); // partial write, no new proof
    CHECK(uploads.tag()==Tag::SkyLightning&&uploads.billboardIdx==-1);
    CHECK(!uploads.finishSky(1,b0)&&uploads.tag()==Tag::SkyLightning);
    uploads.beginEmission(4);
    CHECK(!uploads.finishEmission(2,Tag::SkyLightning)&&uploads.tag()==Tag::None);
    uploads.beginSky(5);
    uploads.beginEmission(5);
    CHECK(uploads.finishSky(5,b0)&&uploads.finishEmission(5,Tag::SkyLightning));
    CHECK(uploads.tag()==Tag::SunBillboard&&uploads.billboardIdx==0);
    uploads.beginEmission(6);
    CHECK(uploads.tag()==Tag::SunBillboard);

    // Catalogued materialRole: Background, Foreground, Native.
    const auto bg=classifyUpload(0xffeae4d955db5822ull,827611204u,4,4,nullptr,0,nullptr,nullptr,nullptr,0,0,0,0,2u);
    CHECK(bg.tag==Tag::SkyBackground&&bg.role==NorthlightSkyComposition::Role::Background);
    const auto fg=classifyUpload(0xffeb004645ee7110ull,827611204u,4,4,nullptr,0,nullptr,nullptr,nullptr,0,0,0,0,512u);
    CHECK(fg.tag==Tag::SkyForeground&&fg.role==NorthlightSkyComposition::Role::Foreground);
    const auto nat=classifyUpload(0x02481bebbc79b94cull,827611204u,4,4,nullptr,0,nullptr,nullptr,nullptr,0,0,0,0,320u);
    CHECK(nat.tag==Tag::SkyNative&&nat.role==NorthlightSkyComposition::Role::Native);

    // Zul'Drak sky lightning hashes.
    CHECK(classifyUpload(0xf4227e1c77fc5837ull,I::DXT1,128,128).tag==Tag::SkyLightning);
    CHECK(classifyUpload(0x85274eb1582f9328ull,I::DXT1,64,64).tag==Tag::SkyLightning);
    CHECK(classifyUpload(0xa32ce8387f6b0f1eull,I::DXT1,32,32).tag==Tag::SkyLightning);
    CHECK(classifyUpload(0xf4227e1c77fc5837ull,I::DXT5,128,128).tag==Tag::None);

    using SkyRole = NorthlightSkyComposition::Role;
    for (int art : {0, 1, 2}) CHECK(nativeCelestial(art, SkyRole::Unknown));
    CHECK(nativeCelestial(-1, SkyRole::Celestial));
    CHECK(!nativeCelestial(-1, SkyRole::Background));

    // A draw's sky image: the first tagged image wins, but a stock sun/moon billboard outranks every other image the draw
    // sees (a star or cloud texture left in an earlier-bound set must not hide the moon in its per-draw record).
    {
        SkyImagePick pick;
        CHECK(!pick.offer(false,false)&&!pick.billboard());
        CHECK(pick.offer(false,true)&&!pick.billboard());   // first tagged sky image
        CHECK(!pick.offer(false,true));                      // later sky images keep the first one
        CHECK(pick.offer(true,true)&&pick.billboard());      // the billboard found afterwards still wins
        CHECK(!pick.offer(false,true)&&!pick.offer(true,true)&&pick.billboard());
    }

    // Sky dome detection & triangle counts.
    CHECK(isSkyDomeDraw(true,300,1,4)&&!isSkyDomeDraw(false,300,1,4)&&!isSkyDomeDraw(true,300,1,3)&&!isSkyDomeDraw(true,6,1,4));
    CHECK(triangleCount(6,3)==2&&triangleCount(300,4)==298&&triangleCount(4,5)==2&&triangleCount(2,4)==0);

    // Backend-neutral NativeSkyVisibilitySmoother: decays toward observed occlusion and holds/recovers after 1.5s.
    NativeSkyVisibilitySmoother vis;
    CHECK(nearly(vis.gain(),1.f,1e-6f)&&!vis.valid());
    vis.observeSample(0.25f,10.0);
    const float v1=vis.advance(10.05);
    CHECK(vis.valid()&&v1<0.95f&&v1>=0.25f);
    for(int i=1;i<=12;++i)vis.advance(10.05+i*0.05);
    CHECK(nearly(vis.gain(),0.25f,0.02f));
    // After 1.5s without new samples, measured expires and visibility smoothly recovers toward 1.0.
    const float vRecover=vis.advance(12.5);
    CHECK(!vis.valid()&&vRecover>0.25f);
    vis.observeSample(.002f,13.0);
    for(int i=0;i<50;++i)vis.advance(13.0+.1*i,1.f);
    CHECK(!vis.valid()&&vis.gain()<.005f);
    CHECK(vis.advance(18.0,0.f)>.4f);
    vis.reset();
    CHECK(nearly(vis.gain(),1.f,1e-6f)&&!vis.valid());
}

// Sky parity Step 8: shared 80x45 sky-flash peak-lobe centroid & view-ray extraction.
static void skyFlashSample(){
    using namespace NorthlightNativeSkyFlashSample;
    constexpr unsigned W=Width,H=Height;
    std::vector<std::uint8_t> buf(W*H*4u,0);
    const float proj[3]={1.5f,2.0f,1.0f};
    NorthlightParticleLights::Sample s{};

    // Black frame and invalid args return false.
    CHECK(!extract(buf.data(),W,H,W*4u,false,proj,s));
    CHECK(!extract(nullptr,W,H,W*4u,false,proj,s));
    CHECK(!extract(buf.data(),W,H,W*4u,false,nullptr,s));
    const float badProj[3]={0.f,2.f,1.f};
    CHECK(!extract(buf.data(),W,H,W*4u,false,badProj,s));

    // Single bright RGBA pixel at (20, 10): exact view ray and 0.22*(c/255)^2 RGB.
    auto setPx=[&](unsigned x,unsigned y,std::uint8_t c0,std::uint8_t c1,std::uint8_t c2){
        std::uint8_t* p=&buf[(y*W+x)*4u];
        p[0]=c0;p[1]=c1;p[2]=c2;p[3]=255;
    };
    setPx(20,10,204,102,255); // RGBA: R=0.8, G=0.4, B=1.0
    CHECK(extract(buf.data(),W,H,W*4u,false,proj,s));
    const float expectedX=(2.f*20.5f/float(W)-1.f)/proj[0];
    const float expectedY=(1.f-2.f*10.5f/float(H))/proj[1];
    CHECK(nearly(s.position[0],expectedX,1e-5f)&&nearly(s.position[1],expectedY,1e-5f)&&nearly(s.position[2],1.f,1e-6f));
    CHECK(nearly(s.rgb[0],0.22f*0.8f*0.8f,1e-4f)&&nearly(s.rgb[1],0.22f*0.4f*0.4f,1e-4f)&&nearly(s.rgb[2],0.22f,1e-4f));

    // Same buffer read as BGRA swaps R and B.
    CHECK(extract(buf.data(),W,H,W*4u,true,proj,s));
    CHECK(nearly(s.rgb[0],0.22f,1e-4f)&&nearly(s.rgb[1],0.22f*0.4f*0.4f,1e-4f)&&nearly(s.rgb[2],0.22f*0.8f*0.8f,1e-4f));

    // Overlapping bolts: distant weaker bolt at (70, 35) is ignored; brightest 7x7 lobe at (20..21, 10) drives centroid.
    setPx(70,35,180,180,180);
    setPx(21,10,255,255,255); // weight 255 alongside (20,10) weight 255 -> centroid x = 21.0
    CHECK(extract(buf.data(),W,H,W*4u,false,proj,s));
    const float lobeX=(2.f*21.0f/float(W)-1.f)/proj[0];
    CHECK(nearly(s.position[0],lobeX,1e-5f)&&nearly(s.position[1],expectedY,1e-5f));
}

// Static GI measurement: arrival events per request and the solver's first-hit totals.
static void probeGiMeasurement(){
    using nlvk::ProbeArrival;
    ProbeArrival a;
    nlvk::ProbeArrivalTag tag;
    CHECK(a.consume(tag)==0);                               // unmeasured
    tag.id=1;
    CHECK(a.consume(tag)==0);                               // cache reuse only
    tag.solved=3;
    CHECK(a.consume(tag)==ProbeArrival::First);
    CHECK(a.consume(tag)==0);
    tag.id=2;
    CHECK(a.consume(tag)==(ProbeArrival::Abandoned|ProbeArrival::First));
    tag.complete=true;
    CHECK(a.consume(tag)==ProbeArrival::Complete);
    tag.distant=true;
    CHECK(a.consume(tag)==ProbeArrival::Distant);
    CHECK(a.consume(tag)==0);
    tag={};tag.id=3;tag.solved=1;tag.complete=true;
    CHECK(a.consume(tag)==(ProbeArrival::First|ProbeArrival::Complete));

    // An actor-only successor finds every probe cached, so it must finish its predecessor's measurement.
    using nlvk::continueArrival;
    nlvk::ProbeArrivalTag unfinished;unfinished.id=4;unfinished.startNs=40;unfinished.solved=3;
    nlvk::ProbeArrivalTag next;next.id=5;next.startNs=50;
    CHECK(a.consume(unfinished)==ProbeArrival::First);
    tag=continueArrival(unfinished,next,true,true);
    CHECK(tag.id==4&&tag.startNs==40&&tag.solved==3);
    tag.complete=true;
    CHECK(a.consume(tag)==ProbeArrival::Complete);
    CHECK(continueArrival(unfinished,next,false,true).id==5);    // another window or lighting
    // Published complete but replaced before the upload: the successor still has to deliver it.
    ProbeArrival late;
    CHECK(late.consume(unfinished)==ProbeArrival::First);
    CHECK(late.consume(continueArrival(tag,next,true,true))==ProbeArrival::Complete);
    tag.distant=true;                                       // same for distant probes
    CHECK(late.consume(continueArrival(tag,next,true,true))==ProbeArrival::Distant);
    CHECK(continueArrival(tag,next,true,false).id==5);      // complete, but the probes have to be solved again
    CHECK(continueArrival(unfinished,next,true,false).id==4);
    // The cost line names its own solve and the arrival lines it belongs to.
    CHECK(nlvk::measureIds(next.id,continueArrival(unfinished,next,true,true))=="request=5 arrival=4");
    CHECK(nlvk::measureIds(next.id,next)=="request=5 arrival=5");

#if defined(NORTHLIGHT_PROBE_MEASURE)&&defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
    using namespace NorthlightGI;
    BVH bvh;std::string error;
    CHECK(bvh.buildActor(nlvk::actorBoxScene({{4,0,-1}}),error,true,nullptr));
    Lighting light;light.sunDirection={0,0,1};light.sunIrradiance={1,1,1};light.skyRadiance={1,1,1};
    const auto prepared=prepareLighting(light);
    ProbeSolveSample sample;sample.timed=true;
    {
        const ProbeSolveScope scope(sample);
        solveProbePrepared(bvh,{0,0,0},prepared,32,1);
    }
    CHECK(sample.traced);
    CHECK(probeSolveSample==nullptr);
    ProbeSolveSample many;
    {
        const ProbeSolveScope scope(many);
        solveProbePrepared(bvh,{0,0,0},prepared,128,1);
    }
    CHECK(many.traced);
    ProbeSolveTotals totals;
    totals.addCpu(ProbeSolveSample{},5);                    // answered by a cache
    totals.addCpu(sample,7);
    totals.addCpu(many,3);
    CHECK(totals.probes[1]==1&&totals.solveNs[1]==7&&totals.probes[0]==1&&totals.solveNs[0]==3);
#endif
}

static void auroraAngularAndProbeGi(){
    using namespace NorthlightAuroraAngular;
    // IEEE-754 half-to-float conversion checks.
    CHECK(halfToFloat(0x0000u)==0.f);
    CHECK(nearly(halfToFloat(0x3c00u),1.f,1e-6f));
    CHECK(nearly(halfToFloat(0x3800u),0.5f,1e-6f));
    CHECK(nearly(halfToFloat(0x4000u),2.f,1e-6f));
    CHECK(nearly(halfToFloat(0xbc00u),-1.f,1e-6f));
    CHECK(std::isnan(halfToFloat(0x7e00u)));
    CHECK(std::isinf(halfToFloat(0x7c00u)));

    constexpr unsigned N=8;
    std::vector<std::uint16_t> cube(6*N*N*4u,0);
    const std::uint16_t* faces[6];
    for(unsigned f=0;f<6;++f)faces[f]=cube.data()+f*N*N*4u;
    NorthlightAuroraSource::Snapshot snap;
    // Black faces and invalid arguments return false.
    CHECK(!integrateFaces(faces,N,N*8u,1,1,snap));
    CHECK(!integrateFaces(nullptr,N,N*8u,1,1,snap));
    CHECK(!integrateFaces(faces,0,N*8u,1,1,snap));
    CHECK(!integrateFaces(faces,N,N*4u,1,1,snap));

    // Constant radiance {0.5, 1.0, 0.25} across all 6 faces reproduces uniform sector radiance.
    const std::uint16_t hHalf=0x3800u,hOne=0x3c00u,hQuarter=0x3400u;
    for(size_t i=0;i<6*N*N;++i){
        cube[i*4+0]=hHalf;cube[i*4+1]=hOne;cube[i*4+2]=hQuarter;cube[i*4+3]=hOne;
    }
    CHECK(integrateFaces(faces,N,N*8u,7,3,snap));
    CHECK(snap.complete&&snap.selection==7&&snap.revision==3);
    for(unsigned s=0;s<NorthlightAuroraSource::SectorCount;++s){
        CHECK(nearly(snap.radiance[s][0],0.5f,1e-4f)&&
              nearly(snap.radiance[s][1],1.0f,1e-4f)&&
              nearly(snap.radiance[s][2],0.25f,1e-4f));
    }

    // Single bright zenith face (+Z = face 4) illuminates upper height ring, leaves horizon ring dark.
    std::fill(cube.begin(),cube.end(),0);
    for(unsigned i=0;i<N*N;++i){
        const size_t idx=(4*N*N+i)*4u;
        cube[idx+0]=0;cube[idx+1]=0x4000u;cube[idx+2]=0;cube[idx+3]=hOne; // G=2.0
    }
    CHECK(integrateFaces(faces,N,N*8u,9,4,snap));
    const int zenithSector=NorthlightAuroraSource::sector(0.f,0.f,1.f);
    CHECK(zenithSector>=0&&nearly(snap.radiance[unsigned(zenithSector)][1],2.f,1e-3f));
    const int horizonSector=NorthlightAuroraSource::sector(1.f,0.f,0.05f);
    CHECK(horizonSector>=0&&snap.radiance[unsigned(horizonSector)][1]<1e-5f);

    // ProbeRequest::sameLighting and deferAnimatedAuroraAfter.
    CHECK(NorthlightGI::configureProbeLayout(NorthlightGI::probeLayoutFor(10)));
    nlvk::ProbeRequest base;
    base.map="Northrend";
    base.sunDirection={0.f,0.f,1.f};base.sunIrradiance={1.f,1.f,1.f};
    base.moonDirection={0.f,1.f,0.5f};base.moonIrradiance={0.1f,0.15f,0.25f};
    base.sky={0.1f,0.2f,0.3f};
    nlvk::ProbeRequest next=base;
    CHECK(next.sameLighting(base));
    next.moonIrradiance.z=0.30f;CHECK(!next.sameLighting(base)); // > 0.02
    next.moonIrradiance.z=0.26f;CHECK(next.sameLighting(base));  // <= 0.02
    next.moonDirection.x=0.05f;CHECK(!next.sameLighting(base));  // > 0.02

    // Moon cloud invalidation: coverage toggle, >= 3 yd motion invalidates, < 3 yd stays same.
    next=base;
    NorthlightMoonClouds::layer(next.moonClouds.layer,0.5f,"Northrend",0.0);
    const float sunDir[3]={0.f,0.6f,0.8f},moonDir[3]={0.f,-0.6f,0.8f};
    NorthlightMoonClouds::sources(next.moonClouds.moon,next.moonClouds.sun,moonDir,sunDir,1.f);
    CHECK(!next.sameLighting(base));
    base.moonClouds=next.moonClouds;
    CHECK(next.sameLighting(base));
    next.moonClouds.layer[2]+=1.f/NorthlightMoonClouds::TileYards; // 1 yd < 3 yd
    CHECK(next.sameLighting(base));
    next.moonClouds.layer[2]+=4.f/NorthlightMoonClouds::TileYards; // 5 yd >= 3 yd
    CHECK(!next.sameLighting(base));

    // Aurora snapshot invalidation + animated refresh deferral.
    next=base;
    auto a1=std::make_shared<NorthlightAuroraSource::Snapshot>(snap);
    auto a2=std::make_shared<NorthlightAuroraSource::Snapshot>(snap);
    a2->revision=a1->revision+1;
    auto a3=std::make_shared<NorthlightAuroraSource::Snapshot>(snap);
    a3->selection=a1->selection+1;
    base.aurora=a1;next.aurora=a1;
    CHECK(next.sameLighting(base));
    next.aurora=a2;
    CHECK(!next.sameLighting(base));
    CHECK(next.deferAnimatedAuroraAfter(base,true,32.f));
    CHECK(!next.deferAnimatedAuroraAfter(base,false,32.f));
    next.aurora=a3;
    CHECK(!next.sameLighting(base));
    CHECK(!next.deferAnimatedAuroraAfter(base,true,32.f));
}

// The spell-fog fold (src/vklayer/spell_fog_spirv.h) on a stock-shaped fixture and the real donor module.
static std::vector<uint32_t> spellFixture(){return std::vector<uint32_t>(std::begin(SpellFoldFixture_frag_spv),std::end(SpellFoldFixture_frag_spv));}
static std::vector<uint32_t> spellDonor(){return std::vector<uint32_t>(std::begin(SpellFogDonor_frag_spv),std::end(SpellFogDonor_frag_spv));}
static bool foldFixture(const std::vector<uint32_t>& stock,unsigned blend,std::vector<uint32_t>& out){
    return nlvk::foldSpellFogForVersion(stock.data(),stock.size(),SpellFogDonor_frag_spv,SpellFogDonor13_frag_spv,blend,out);
}
// Every OpLoad and OpStore moves exactly the type its pointer points to.
static bool spellMemoryTyped(const std::vector<uint32_t>& code){
    namespace S=nlvk::spell_fog_spirv;
    std::vector<S::Inst> insts;
    if(!S::parse(code.data(),code.size(),insts))return false;
    std::map<uint32_t,uint32_t> typeOf,pointee;
    std::vector<uint8_t> ids;
    int result;
    for(const auto& i:insts){
        const uint32_t* w=code.data()+i.at;
        if(i.op==S::TypePointer&&i.len>=4)pointee[w[1]]=w[3];
        else if(S::describe(w,i.op,i.len,ids,result)&&result==2)typeOf[w[2]]=w[1];
    }
    for(const auto& i:insts){
        const uint32_t* w=code.data()+i.at;
        if(i.op==S::OpLoad&&pointee[typeOf[w[3]]]!=w[1])return false;
        if(i.op==S::OpStore&&pointee[typeOf[w[1]]]!=typeOf[w[2]])return false;
    }
    return true;
}
static void spellFogFold(){
    namespace S=nlvk::spell_fog_spirv;
    const auto stock=spellFixture();
    for(unsigned blend=2;blend<=5;++blend){
        std::vector<uint32_t> out;
        CHECK(foldFixture(stock,blend,out));
        std::vector<S::Inst> insts;
        CHECK(S::parse(out.data(),out.size(),insts));
        size_t entries=0,calls=0;
        std::set<uint32_t> results;
        std::map<uint32_t,uint32_t> stored,constants;
        std::vector<uint8_t> ids;
        int result;
        bool fragCoordListed=false,idsInRange=true,unique=true;
        std::set<uint32_t> fragCoords;
        for(const auto& i:insts){
            const uint32_t* w=out.data()+i.at;
            if(i.op==S::OpDecorate&&i.len>=4&&w[2]==S::DecorationBuiltIn&&w[3]==S::FragCoord)fragCoords.insert(w[1]);
            if(i.op==S::Constant&&i.len==4)constants[w[2]]=w[3];
            if(i.op==S::OpStore)stored[w[1]]=w[2];
            if(i.op==S::OpFunctionCall&&i.len==6){
                ++calls;
                float v=0;
                const auto c=constants.find(stored[w[5]]);
                if(c!=constants.end())std::memcpy(&v,&c->second,4);
                CHECK(c!=constants.end()&&v==float(blend));
            }
            if(!S::describe(w,i.op,i.len,ids,result))continue;
            if(result>=0){if(!results.insert(w[result]).second){std::printf("DUP op %u id %u\n",i.op,w[result]);unique=false;}}
            for(uint32_t k=1;k<i.len;++k)if(ids[k]&&w[k]>=out[3]){std::printf("RANGE op %u word %u\n",i.op,k);idsInRange=false;}
        }
        for(const auto& i:insts)if(i.op==S::OpEntryPoint){
            ++entries;
            const uint32_t* w=out.data()+i.at;
            for(uint32_t k=1;k<i.len;++k)fragCoordListed|=fragCoords.count(w[k])!=0&&k>4;
        }
        CHECK(entries==1);
        CHECK(calls==1);          // the one fold call: nlFogSpell(rgb, blend)
        CHECK(idsInRange&&unique);
        CHECK(fragCoordListed);   // the imported FragCoord input is in the interface
        CHECK(spellMemoryTyped(stock)&&spellMemoryTyped(out));
        CHECK(out[3]>stock[3]);
    }
    // SPIR-V 1.4 interfaces list every global: the Private shadow and the SpellMedium buffer join FragCoord.
    {
        const auto interfaceWords=[](const std::vector<uint32_t>& code){
            std::vector<S::Inst> insts;
            S::parse(code.data(),code.size(),insts);
            for(const auto& i:insts)if(i.op==S::OpEntryPoint)return i.len;
            return uint32_t(0);
        };
        auto newer=stock;
        newer[1]=0x00010400;
        std::vector<uint32_t> old,now;
        CHECK(foldFixture(stock,3,old)&&foldFixture(newer,3,now));
        CHECK(interfaceWords(now)==interfaceWords(old)+2);
        // A legacy buffer decoration must never leak across the SPIR-V 1.4 boundary.
        const auto legacy=spellDonor();
        CHECK(!nlvk::foldSpellFog(newer.data(),newer.size(),legacy.data(),legacy.size(),3,now));
        for(uint32_t version:{0x00010300u,0x00010400u,0x00010500u,0x00010600u}){
            newer[1]=version;
            for(unsigned blend=2;blend<=5;++blend){
                CHECK(foldFixture(newer,blend,now));
                CHECK(now.size()>=5&&now[1]==version);
                CHECK(interfaceWords(now)==interfaceWords(old)+(version>=S::Spirv14?2:0));
                std::vector<S::Inst> insts;
                CHECK(S::parse(now.data(),now.size(),insts));
                bool bufferBlock=false,storageBuffer=false;
                for(const auto& i:insts){
                    if(i.op==S::OpDecorate&&i.len>=3&&now[i.at+2]==S::DecorationBufferBlock)bufferBlock=true;
                    if(i.op==S::OpVariable&&i.len>=4&&now[i.at+3]==S::StorageBuffer)storageBuffer=true;
                }
                CHECK(bufferBlock==(version<S::Spirv14));
                CHECK(storageBuffer==(version>=S::Spirv14));
            }
        }
    }
    std::vector<uint32_t> out;
    CHECK(!foldFixture(stock,1,out)&&!foldFixture(stock,6,out));
    // A second Location 0 output cannot be redirected to one shadow.
    {
        auto bad=stock;
        size_t decorate=0,variable=0;
        const uint32_t* base=bad.data();
        std::vector<S::Inst> insts;
        S::parse(base,bad.size(),insts);
        uint32_t id=bad[3];
        for(const auto& i:insts){
            if(i.op==S::OpDecorate&&i.len==4&&bad[i.at+2]==S::DecorationLocation&&bad[i.at+3]==0&&!decorate)decorate=i.at+i.len;
            if(i.op==S::OpVariable&&bad[i.at+3]==S::Output&&!variable)variable=i.at+i.len;
        }
        CHECK(decorate&&variable&&variable>decorate);
        if(decorate&&variable){
            const uint32_t outType=bad[variable-4+1];
            bad.insert(bad.begin()+variable,{(4u<<16)|S::OpVariable,outType,id,uint32_t(S::Output)});
            bad.insert(bad.begin()+decorate,{(4u<<16)|S::OpDecorate,id,uint32_t(S::DecorationLocation),0u});
            bad[3]=id+1;
            CHECK(!foldFixture(bad,3,out));
        }
    }
    // No return to fold before.
    {
        auto bad=stock;
        std::vector<S::Inst> insts;
        S::parse(bad.data(),bad.size(),insts);
        for(const auto& i:insts)if(i.op==253)bad[i.at]=0x00010000u; // OpNop
        CHECK(!foldFixture(bad,3,out));
    }
    // The layer keeps the words of fragment modules only.
    CHECK(S::fragmentModule(stock.data(),stock.size()));
    CHECK(!S::fragmentModule(stock.data(),4));
    {
        auto vertex=stock;
        std::vector<S::Inst> insts;
        S::parse(vertex.data(),vertex.size(),insts);
        for(const auto& i:insts)if(i.op==S::OpEntryPoint)vertex[i.at+1]=0;   // Vertex execution model
        CHECK(!S::fragmentModule(vertex.data(),vertex.size()));
    }
    // A stock module older than the donor cannot take its functions.
    {
        auto newer=spellDonor();
        newer[1]=0x00010500;
        CHECK(!nlvk::foldSpellFog(stock.data(),stock.size(),newer.data(),newer.size(),3,out));
    }
}

// SpellFog admission by draw class and blend, and the SpellTrace window.
static void spellFogClasses(){
    using nlvk::DrawClass;
    for(const auto cls:{DrawClass::Particle,DrawClass::ParticleUnlit,DrawClass::Projected}){
        CHECK(nlvk::spellFogClassBit(cls,3)==1&&nlvk::spellFogClassBit(cls,2)==2);
        CHECK(nlvk::spellFogClassBit(cls,4)==4&&nlvk::spellFogClassBit(cls,5)==4);
    }
    CHECK(nlvk::spellFogClassBit(DrawClass::Model,3)==1&&nlvk::spellFogClassBit(DrawClass::Model,2)==2);
    CHECK(!nlvk::spellFogClassBit(DrawClass::Model,4)&&!nlvk::spellFogClassBit(DrawClass::Model,5));
    for(const auto cls:{DrawClass::Unknown,DrawClass::Terrain,DrawClass::Wmo,DrawClass::Liquid,DrawClass::Weather,
                        DrawClass::UI,DrawClass::FixedFunction})
        CHECK(!nlvk::spellFogClassBit(cls,3));
    CHECK(!nlvk::spellFogClassBit(DrawClass::Particle,1)&&!nlvk::spellFogClassBit(DrawClass::Particle,6));
    uint64_t first=0;
    CHECK(!nlvk::spellTraceActive(0,first,400)&&!nlvk::spellTraceActive(3,first,299)&&!first);
    CHECK(nlvk::spellTraceActive(3,first,300)&&first==300);
    CHECK(nlvk::spellTraceActive(3,first,302)&&!nlvk::spellTraceActive(3,first,303));
    uint64_t moved=0;   // the GPU fixture starts earlier than frame 300
    CHECK(!nlvk::spellTraceActive(2,moved,1,2)&&nlvk::spellTraceActive(2,moved,2,2)&&moved==2&&nlvk::spellTraceActive(2,moved,3,2)&&!nlvk::spellTraceActive(2,moved,4,2));
}

static void dynamicDepthKeys(){
    using namespace nlvk;
    const VkDynamicState states[]={VK_DYNAMIC_STATE_CULL_MODE,VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE,
        VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE,VK_DYNAMIC_STATE_STENCIL_OP,
        VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE,VK_DYNAMIC_STATE_VIEWPORT};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.dynamicStateCount=sizeof states/sizeof states[0];dynamic.pDynamicStates=states;
    const auto mask=dynamicDepthMask(&dynamic);
    CHECK(mask==(DepthTest|DepthCompare|DepthBoundsTest|StencilTest|StencilOps));
    CHECK(dynamicDepthMask(nullptr)==0);
    const auto remaining=withoutDepth(&dynamic);
    CHECK(remaining.size()==2&&remaining[0]==VK_DYNAMIC_STATE_CULL_MODE&&remaining[1]==VK_DYNAMIC_STATE_VIEWPORT);
    VkPipelineDepthStencilStateCreateInfo fixed{};
    fixed.depthWriteEnable=VK_TRUE;
    fixed.front.compareMask=17;fixed.front.writeMask=42;fixed.front.reference=3;
    fixed.back.compareMask=23;fixed.back.writeMask=9;fixed.back.reference=5;
    fixed.minDepthBounds=.2f;fixed.maxDepthBounds=.7f;
    DynamicDepthValues values{};
    CHECK(!resolveDepthKey(fixed,mask,values));
    values.valid=DepthTest|StencilTest|DepthBoundsTest;
    const auto disabled=resolveDepthKey(fixed,mask|DepthWrite,values);
    CHECK(disabled.has_value());
    values.depthWrite=VK_TRUE;values.compare=VK_COMPARE_OP_GREATER;
    const StencilOpsKey front{VK_STENCIL_OP_INVERT,VK_STENCIL_OP_REPLACE,VK_STENCIL_OP_ZERO,VK_COMPARE_OP_EQUAL};
    const StencilOpsKey back{VK_STENCIL_OP_ZERO,VK_STENCIL_OP_KEEP,VK_STENCIL_OP_INVERT,VK_COMPARE_OP_NOT_EQUAL};
    values.setStencil(VK_STENCIL_FACE_FRONT_BIT,front);
    CHECK(values.frontValid&&!values.backValid);
    const auto ignored=resolveDepthKey(fixed,mask|DepthWrite,values);
    CHECK(ignored==disabled);
    if(disabled&&ignored)CHECK(DepthKeyHash{}(*disabled)==DepthKeyHash{}(*ignored));
    values.depthTest=VK_TRUE;
    CHECK(!resolveDepthKey(fixed,mask,values));
    values.valid|=DepthCompare;
    CHECK(!resolveDepthKey(fixed,mask|DepthWrite,values));
    values.stencilTest=VK_TRUE;
    CHECK(!resolveDepthKey(fixed,mask,values));
    values.setStencil(VK_STENCIL_FACE_BACK_BIT,back);
    CHECK(values.frontValid&&values.backValid&&values.front==front&&values.back==back);
    const auto key=resolveDepthKey(fixed,mask,values);
    CHECK(key.has_value());
    if(!key)return;
    const auto baked=bakeDepthKey(fixed,*key);
    CHECK(baked.depthTestEnable&&baked.depthWriteEnable&&baked.depthCompareOp==VK_COMPARE_OP_GREATER);
    CHECK(baked.stencilTestEnable&&baked.front.failOp==front.fail&&baked.front.passOp==front.pass&&
          baked.front.depthFailOp==front.depthFail&&baked.front.compareOp==front.compare);
    CHECK(baked.back.compareOp==back.compare&&baked.back.depthFailOp==back.depthFail);
    CHECK(baked.front.compareMask==17&&baked.front.writeMask==42&&baked.front.reference==3);
    CHECK(baked.back.compareMask==23&&baked.back.writeMask==9&&baked.back.reference==5);
    CHECK(baked.minDepthBounds==.2f&&baked.maxDepthBounds==.7f);
    CHECK(!baked.depthBoundsTestEnable);
    values.depthBoundsTest=VK_TRUE;
    const auto bounds=resolveDepthKey(fixed,mask,values);
    CHECK(bounds&&!(bounds==key)&&bakeDepthKey(fixed,*bounds).depthBoundsTestEnable);
}

static void hdrSurfaceFormats(){
    namespace H=NorthlightVulkanHdr;
    const VkSurfaceFormatKHR surfaces[]{
        {VK_FORMAT_A2B10G10R10_UNORM_PACK32,VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
        {VK_FORMAT_R16G16B16A16_SFLOAT,VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT},
        {VK_FORMAT_A2B10G10R10_UNORM_PACK32,VK_COLOR_SPACE_HDR10_ST2084_EXT},
        {VK_FORMAT_A2R10G10B10_UNORM_PACK32,VK_COLOR_SPACE_HDR10_ST2084_EXT}};
    constexpr auto any=[](VkFormat){return true;};
    CHECK(!H::hdr10(surfaces[0]));
    CHECK(H::scRgb(H::select(surfaces,4,false,any)));
    CHECK(H::scRgb(H::select(surfaces,2,true,any)));
    CHECK(H::select(surfaces,4,true,any).format==surfaces[2].format);
    CHECK(H::select(surfaces,4,true,[](auto f){return f!=VK_FORMAT_A2B10G10R10_UNORM_PACK32;}).format==surfaces[3].format);
    CHECK(H::select(surfaces,1,true,any).format==VK_FORMAT_UNDEFINED);
    CHECK(H::select(surfaces,4,true,[](auto){return false;}).format==VK_FORMAT_UNDEFINED);
    CHECK(H::select(surfaces+2,2,false,any).format==VK_FORMAT_UNDEFINED);
}

static void stockQuestMarkers(){
    using namespace NorthlightQuestMarker;
    namespace Q=nlvk::quest_marker;
    namespace A=nlvk::actor_spirv;
    struct View {float x,y,width,height,minDepth,maxDepth;};
    View v{.4921875f,.4921875f,1920,1080,0,.98f};
    CHECK(nlvk::sceneViewport(v,1920,1080)&&!nlvk::sceneViewport(v,1280,720));
    v.x=.51f;CHECK(!nlvk::sceneViewport(v));
    v.x=0;v.height=-1080;v.y=1080;CHECK(nlvk::sceneViewport(v));
    v.minDepth=.9999f;v.maxDepth=1;CHECK(!nlvk::sceneViewport(v));
    const unsigned char original[]={5,0,1,0,10,0},rebased[]={4,2,0,2,9,2},changed[]={4,2,1,2,9,2};
    CHECK(hashIndices(original,3)==hashIndices(rebased,3));
    CHECK(hashIndices(original,3)!=hashIndices(changed,3));
    CHECK(!possibleCount(0)&&!possibleCount(~0u));
    CHECK(authoredTone("Interface/Buttons/TalkToMeGrey.mdx","interface/buttons/grad1c.blp",0,1452,2)==GrayBody);
    CHECK(authoredTone("Interface\\Buttons\\TalkToMeQuestion_Grey.M2",
        "Interface\\Buttons\\QuestBang_Journey_BWGlow.blp",3978,390,2)==GrayGlow);
    CHECK(authoredTone("interface/buttons/talktomegrey.m2","spells/grad1a.blp",0,1152,0)==Native);
    CHECK(authoredTone("interface/buttons/talktomegrey.m2","interface/buttons/grad1c.blp",0,1452,4)==None);
    CHECK(authoredTone("world/talktomegrey.m2","interface/buttons/grad1c.blp",0,1452,2)==None);
    CHECK(authoredTone("interface/buttons/talktomegrey.m2","spells/grad1a.blp",0,1452,2)==None);
    for(const auto& proof:proofs){
        CHECK(possibleCount(proof.count)&&proof.indices&&proof.tone>=Native&&proof.tone<=GrayGlow);
        CHECK(batch(proof,{proof.mesh,12,0,2},proof.first*2,proof.count));
        CHECK(!batch(proof,{proof.mesh,12,0,2},proof.first*2,proof.count-1));
    }
    const auto stock=spellFixture();
    const A::Module fixture(stock.data(),stock.size());
    bool translated=true;
    CHECK(Q::sampler(fixture,translated)&&!translated);
    const auto* fog=fixture.find(A::Variable,4,[&](const auto* op){return fixture.decorated(op[2],A::Location,10);});
    CHECK(fog);
    std::vector<uint32_t> result;
    for(unsigned tone=Native;tone<=GrayGlow;++tone){
        const bool ok=Q::fold(stock,stock_quest_colour_frag_spv,tone,result);
        CHECK(ok);
        if(!ok||!fog)continue;
        const A::Module marker(result.data(),result.size());
        CHECK(marker.entry(4)==fixture.entry(4)&&spellMemoryTyped(result));
        CHECK(marker.find(A::Kill,1,[](const auto*){return true;}));
        CHECK(!marker.find(A::Load,4,[&](const auto* op){return op[3]==fog[2];}));
    }
    CHECK(!Q::fold(stock,stock_quest_colour_frag_spv,None,result)&&result.empty());
    CHECK(!Q::fold(stock,stock_quest_colour_frag_spv,4,result)&&result.empty());
}

static void stockMaterialShaders(){
    namespace S=nlvk::stock_material;
    constexpr uint32_t pair=0xabcd0007;
    CHECK(nlStockTextureIndex(pair,1,0)==7&&nlStockTextureIndex(pair,4,4)==0xabcd);
    CHECK(!nlStockTextureIndex(pair,2,0)&&!nlStockTextureIndex(pair,0,4)&&!nlStockTextureIndex(pair,5,8));
    CHECK(!nlStockTextureIndex(0,5,0)&&!nlStockTextureIndex(0xabcd0000,1,0));
    namespace T=nlvk::stock_texture_spirv;
    namespace A=nlvk::actor_spirv;
    CHECK(S::manifest({"Terrain3:18"}).mask==3);
    CHECK(!S::manifest({"Terrain1:0","Terrain3:2"}));
    CHECK(!S::manifest({"Terrain2:99999999999999999"}));
    CHECK(!S::manifest({"Combiners_Add","Combiners_Mod"}));
    CHECK(S::manifest({"Combiners_Opaque_Mod","Combiners_Mod"}).mask==1);
    CHECK(S::manifest({"MapObjComposite:0"}).mask==3);
    const auto direct=T::analyze(A::Module(SpellFoldFixture_frag_spv,std::size(SpellFoldFixture_frag_spv)));
    CHECK(direct.direct==1&&direct.translated==0);
    const A::Module fixture(MaterialFixture_spv,std::size(MaterialFixture_spv));
    const auto reads=T::analyze(fixture);
    CHECK(reads.direct==0&&reads.translated==1&&reads.samples[1].index);
    std::vector<uint32_t> result;
    for(const auto* name:{"MapObjDiffuse","Terrain3:18","DetailDoodad","Combiners_Mod"}){
        const auto family=S::classify(name);
        CHECK(family);
        const bool ok=family.kind==S::Model?
            S::fold(fixture.code,fixture.words,ModelDonor_spv,family,result):
            S::fold(fixture.code,fixture.words,SurfaceDonor_spv,family,result);
        CHECK(ok);
        if(!ok)continue;
        const A::Module linked(result.data(),result.size());
        CHECK(linked.entry(4)==fixture.entry(4)&&linked.code[1]==fixture.code[1]);
        CHECK(linked.find(A::Kill,1,[](const auto*){return true;}));
        CHECK(linked.find(A::Variable,4,[&](const auto* v){return linked.decorated(v[2],A::DescriptorSet,4);}));
        CHECK(spellMemoryTyped(result));
        unsigned calls=0;
        for(const auto* op:linked.instructions)if(A::opcode(op)==A::FunctionCall&&A::length(op)==10&&
           (op[2]==reads.samples[0].instruction[2]||op[2]==reads.samples[1].instruction[2]))++calls;
        CHECK(calls==2);
    }
    CHECK(!S::fold(fixture.code,fixture.words,SurfaceDonor_spv,{},result)&&result.empty());
    CHECK(!S::fold(SpellFoldFixture_frag_spv,std::size(SpellFoldFixture_frag_spv),SurfaceDonor_spv,{S::Wall,1},result));
    auto bad=std::vector<uint32_t>(fixture.code,fixture.code+fixture.words);
    for(const auto* op:fixture.instructions)if(A::opcode(op)==A::Decorate&&A::length(op)==4&&
        op[2]==A::DescriptorSet&&op[3]==2)bad[op-fixture.code+3]=4;
    CHECK(!S::fold(bad.data(),bad.size(),SurfaceDonor_spv,{S::Wall,1},result));
    NorthlightQuality::Settings q;
    q.effects=1;q.autoBump=1;q.autoBumpTerrain=1;q.autoBumpWalls=2;q.autoBumpGrass=0;q.autoBumpModels=3;
    const float inv[]={0,1,0,0,0,0,1,0,1,0,0,0,0,0,0,1},eye[]={1,2,3},light[]={0,0,1};
    S::Frame frame{};
    frame.materialRows(q,inv,eye,2.f,1.f,100,50,light,.8f);
    CHECK(frame.materials[0].bump[2]==0&&frame.materials[0].light[1]==1.f);
    CHECK(frame.materials[1].bump[2]>0&&frame.materials[1].geometry[0]==0);
    CHECK(!frame.materials[2].viewport[2]&&frame.materials[3].geometry[0]>0);
    CHECK(frame.axes[2][0]==1.f&&frame.worldEye[3]==50.f);
    q.effects=0;
    S::Frame off{};
    off.materialRows(q,inv,eye,2.f,1.f,100,50,light,.8f);
    for(const auto& item:off.materials)CHECK(item.viewport[2]==0.f);
}

static void modelNormalSpirv(){
    using namespace nlvk::actor_spirv;
    namespace M=nlvk::model_normal_spirv;
    const auto word=[](uint32_t count,uint32_t op){return (count<<16)|op;};
    // Minimal stock-like vertex shader: ReadVertexReg(12) -> shuffle.xyz -> FNegate -> OpDot(neg, normal).
    // IDs: 1=void, 2=fn(void), 3=float, 4=v3float, 5=v4float, 6=int, 7=ptrFnInt, 8=fnRead(v4(ptrFnInt)),
    // 9=const12, 10=inNormal(loc1), 11=ptrInV3, 12=readFn, 13=readParam, 14=readLabel, 15=zeroF, 16=zeroV4,
    // 17=mainFn, 18=mainLabel, 19=paramVar, 20=reg12, 21=reg12xyz, 22=negReg12, 23=nrm, 24=dotVal.
    std::vector<uint32_t> vs{0x07230203,0x10000,0,25,0,
        word(2,17),1,word(3,14),0,1,word(6,15),0,17,0x6e69616d,0,10,
        word(4,71),10,30,1,
        word(2,19),1,word(3,33),2,1,word(3,22),3,32,word(4,23),4,3,3,word(4,23),5,3,4,
        word(4,21),6,32,1,word(4,32),7,7,6,word(4,33),8,5,7,
        word(4,43),6,9,12,word(4,32),11,1,4,word(4,59),11,10,1,
        word(4,43),3,15,0,word(7,44),5,16,15,15,15,15,
        word(5,54),5,12,0,8,word(3,55),7,13,word(2,248),14,word(2,254),16,word(1,56),
        word(5,54),1,17,0,2,word(2,248),18,word(4,59),7,19,7,
        word(3,62),19,9,word(5,57),5,20,12,19,
        word(8,79),4,21,20,20,0,1,2,word(4,127),4,22,21,
        word(4,61),4,23,10,word(5,148),3,24,22,23,
        word(1,253),word(1,56)};
    const auto outVs=M::vertex(Module(vs.data(),vs.size()));
    CHECK(!outVs.empty());
    if(!outVs.empty()){
        const Module m(outVs.data(),outVs.size());
        CHECK(m.valid&&m.entry(0)==17);
        const auto* outVar=m.find(Variable,4,[&](const auto* op){
            return op[3]==Output&&m.decorated(op[2],Location,M::NormalLocation);
        });
        CHECK(outVar!=nullptr);
        if(outVar){
            const auto* ep=m.find(EntryPoint,4,[](const auto* op){return op[1]==0;});
            CHECK(ep&&entryPointHasInterface(ep,outVar[2]));
            const auto* st=m.find(Store,3,[&](const auto* op){return op[1]==outVar[2]&&op[2]==23;});
            CHECK(st!=nullptr);
        }
    }
    // Reversed OpDot operand order: OpDot(nrm, negReg12) must also match.
    auto vsRev=vs;
    vsRev[vsRev.size()-4]=23;vsRev[vsRev.size()-3]=22;
    CHECK(!M::vertex(Module(vsRev.data(),vsRev.size())).empty());
    // Unlit vertex shader (const 11 instead of 12): must be rejected.
    auto vsUnlit=vs;
    for(size_t i=5;i<vsUnlit.size();){
        const uint32_t len=vsUnlit[i]>>16,oc=vsUnlit[i]&0xffff;
        if(oc==43&&len==4&&vsUnlit[i+2]==9)vsUnlit[i+3]=11;
        i+=len;
    }
    CHECK(M::vertex(Module(vsUnlit.data(),vsUnlit.size())).empty());

    // Minimal fragment shader with Location 0 vec4 output and GLSL.std.450 import.
    float half=.5f;uint32_t halfBits;std::memcpy(&halfBits,&half,4);
    std::vector<uint32_t> fs{0x07230203,0x10000,0,12,0,
        word(2,17),1,word(6,11),11,0x4c534c47,0x6474732e,0x3035342e,0,
        word(3,14),0,1,word(6,15),4,9,0x6e69616d,0,8,word(3,16),9,7,word(4,71),8,30,0,
        word(2,19),1,word(3,33),2,1,word(3,22),3,32,word(4,23),4,3,4,word(4,32),5,3,4,word(4,43),3,6,halfBits,
        word(7,44),4,7,6,6,6,6,word(4,59),5,8,3,
        word(5,54),1,9,0,2,word(2,248),10,word(3,62),8,7,word(1,253),word(1,56)};
    const auto outFs=M::fragment(Module(fs.data(),fs.size()));
    CHECK(!outFs.empty());
    if(!outFs.empty()){
        const Module m(outFs.data(),outFs.size());
        CHECK(m.valid&&m.entry(4)!=0&&m.entry(4)!=9);
        const auto* inVar=m.find(Variable,4,[&](const auto* op){
            return op[3]==Input&&m.decorated(op[2],Location,M::NormalLocation);
        });
        const auto* fcVar=m.find(Variable,4,[&](const auto* op){
            return op[3]==Input&&m.decorated(op[2],BuiltIn,15);
        });
        CHECK(inVar!=nullptr&&fcVar!=nullptr);
        if(inVar&&fcVar){
            const auto* ep=m.find(EntryPoint,4,[](const auto* op){return op[1]==4;});
            CHECK(ep&&entryPointHasInterface(ep,inVar[2])&&entryPointHasInterface(ep,fcVar[2]));
            CHECK(m.find(FunctionCall,4,[](const auto* op){return op[3]==9;})!=nullptr);
        }
    }
    // A native particle shader retains the original alpha/discard work, exports
    // reciprocal-W depth and never requests the M2-only normal varying.
    for(const auto capture:{M::Capture::Emission,M::Capture::EmissionAlpha}){
        const auto output=M::fragment(Module(fs.data(),fs.size()),capture,48.f,.003f);
        CHECK(!output.empty());
        const Module m(output.data(),output.size());
        CHECK(m.valid&&m.entry(4)&&m.entry(4)!=9);
        CHECK(m.find(FunctionCall,4,[](const auto* op){return op[3]==9;}));
        CHECK(m.find(Kill,1,[](const auto*){return true;}));
        CHECK(!m.find(Variable,4,[&](const auto* op){return op[3]==Input&&m.decorated(op[2],Location,M::NormalLocation);}));
        const auto* fc=m.find(Variable,4,[&](const auto* op){return op[3]==Input&&m.decorated(op[2],BuiltIn,15);});
        const auto* ep=m.find(EntryPoint,4,[](const auto* op){return op[1]==4;});
        CHECK(fc&&ep&&entryPointHasInterface(ep,fc[2]));
        CHECK(bool(m.find(M::detail::ExtInst,6,[](const auto* op){return op[4]==43;}))==(capture==M::Capture::EmissionAlpha));
    }
    CHECK(M::fragment(Module(fs.data(),fs.size()),M::Capture::Emission,0.f,.003f).empty());
    // Missing Location 0 output: must be rejected.
    auto fsNoOut=fs;
    for(size_t i=5;i<fsNoOut.size();){
        const uint32_t len=fsNoOut[i]>>16,oc=fsNoOut[i]&0xffff;
        if(oc==71&&len==4&&fsNoOut[i+1]==8&&fsNoOut[i+2]==30)fsNoOut[i+3]=1;
        i+=len;
    }
    CHECK(M::fragment(Module(fsNoOut.data(),fsNoOut.size())).empty());
    CHECK(M::fragment(Module(fsNoOut.data(),fsNoOut.size()),M::Capture::Emission,48.f,.003f).empty());
}

static void mixedDynamicDepthBatch(){
    using namespace nlvk;
    const VkDynamicState state=VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE;
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.dynamicStateCount=1;dynamic.pDynamicStates=&state;
    VkGraphicsPipelineCreateInfo infos[4]{};
    infos[0].pDynamicState=infos[1].pDynamicState=infos[3].pDynamicState=&dynamic;
    const auto pipeline=[](uintptr_t id){return reinterpret_cast<VkPipeline>(id);};
    VkPipeline outputs[]={pipeline(1),VK_NULL_HANDLE,pipeline(3),pipeline(4)};
    std::vector<VkPipeline> registered;
    const auto result=registerDynamicDepthBatch(VK_ERROR_OUT_OF_HOST_MEMORY,4,infos,outputs,
        [&](VkPipeline handle,const VkGraphicsPipelineCreateInfo&,uint32_t mask){
            CHECK(mask==DepthWrite);
            registered.push_back(handle);
        });
    CHECK(result==VK_ERROR_OUT_OF_HOST_MEMORY);
    CHECK(outputs[0]==pipeline(1)&&!outputs[1]&&outputs[2]==pipeline(3)&&outputs[3]==pipeline(4));
    CHECK(registered.size()==2&&registered[0]==pipeline(1)&&registered[1]==pipeline(4));
}

namespace pair_tree {
using NorthlightGI::Vec3;
using RayNode=NorthlightGI::BVH::RayNode;
using nlvk::static_mirror::PairChild;
using nlvk::static_mirror::PairTree;
struct Face {Vec3 a,b,c;};
struct Hit {bool hit=false,complete=false;float best=0;uint32_t found=0;unsigned waiting=0;};

static Vec3 minus(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
static Vec3 low(Vec3 a,Vec3 b){return {std::min(a.x,b.x),std::min(a.y,b.y),std::min(a.z,b.z)};}
static Vec3 high(Vec3 a,Vec3 b){return {std::max(a.x,b.x),std::max(a.y,b.y),std::max(a.z,b.z)};}
static float inner(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
static Vec3 outer(Vec3 a,Vec3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}

// Emits the preorder list the way BVH::exportRayTree does.
struct Scene {
    std::vector<RayNode> boxes;
    std::vector<Face> faces;
    void leaf(const std::vector<Face>& list){
        RayNode box{list[0].a,uint32_t(boxes.size()+1),list[0].a,uint32_t(faces.size()),uint32_t(list.size())};
        for(const auto& f:list){
            box.low=low(box.low,low(f.a,low(f.b,f.c)));
            box.high=high(box.high,high(f.a,high(f.b,f.c)));
            faces.push_back(f);
        }
        boxes.push_back(box);
    }
    template<class Children> void group(Children&& children){
        const size_t at=boxes.size();
        boxes.push_back({});
        children();
        boxes[at].end=uint32_t(boxes.size());
        boxes[at].low=boxes[at+1].low;boxes[at].high=boxes[at+1].high;
        for(size_t i=at+1;i<boxes.size();i=boxes[i].end){
            boxes[at].low=low(boxes[at].low,boxes[i].low);
            boxes[at].high=high(boxes[at].high,boxes[i].high);
        }
    }
    void split(std::vector<Face> list,unsigned axis=0){
        if(list.size()<=4)return leaf(list);
        const auto key=[&](const Face& f){return axis==0?f.a.x:axis==1?f.a.y:f.a.z;};
        std::stable_sort(list.begin(),list.end(),[&](const Face& a,const Face& b){return key(a)<key(b);});
        const auto middle=list.begin()+std::ptrdiff_t(list.size()/2);
        group([&]{split({list.begin(),middle},(axis+1)%3);split({middle,list.end()},(axis+1)%3);});
    }
};

struct Ray {
    Vec3 origin,direction,inverse;
    Ray(Vec3 o,Vec3 d):origin(o),direction(d){
        const auto invert=[](float v){return (v<0?-1.f:1.f)/std::max(std::fabs(v),1.e-8f);};
        inverse={invert(d.x),invert(d.y),invert(d.z)};
    }
    bool enters(Vec3 lo,Vec3 hi,float best,float& entry)const{
        const auto slab=[&](Vec3 v){const Vec3 r=minus(v,origin);return Vec3(r.x*inverse.x,r.y*inverse.y,r.z*inverse.z);};
        const Vec3 a=slab(lo),z=slab(hi),nearest=low(a,z),leave=high(a,z);
        entry=std::max(std::max(nearest.x,nearest.y),std::max(nearest.z,.02f));
        return entry<=std::min(std::min(leave.x,leave.y),std::min(leave.z,best));
    }
    void faces(const std::vector<Face>& list,uint32_t first,uint32_t count,Hit& result)const{
        for(uint32_t j=first;j<first+count;++j){
            const Face& f=list[j];
            const Vec3 e1=minus(f.b,f.a),e2=minus(f.c,f.a),p=outer(direction,e2),s=minus(origin,f.a);
            const float det=inner(e1,p);
            if(std::fabs(det)<1.e-7f)continue;
            const Vec3 q=outer(s,e1);
            const float u=inner(s,p)/det,v=inner(direction,q)/det,t=inner(e2,q)/det;
            if(std::min(u,v)<0||u+v>1||t<=.02f||t>result.best||(t==result.best&&(!result.hit||j>result.found)))continue;
            result.best=t;result.found=j;result.hit=true;
        }
    }
};
constexpr unsigned Stack=32;

// The box loop of traceMirror in water_mirror_trace.hlsli.
static Hit traceBoxes(const Scene& scene,const Ray& ray,float limit){
    Hit result;result.best=limit;
    uint32_t waiting[Stack];
    float entries[Stack];
    unsigned size=0,visited=0;
    uint32_t node=0,end=uint32_t(scene.boxes.size());
    for(;;){
        const unsigned bottom=size;
        while(node<end){
            if(++visited>2048||size==Stack)return {false,false,limit,0,0};
            const RayNode& box=scene.boxes[node];
            float entry;
            if(ray.enters(box.low,box.high,result.best,entry)){
                unsigned slot=size++;
                for(;slot>bottom&&entries[slot-1]<entry;--slot){waiting[slot]=waiting[slot-1];entries[slot]=entries[slot-1];}
                waiting[slot]=node;entries[slot]=entry;
            }
            node=box.end;
        }
        if(!size)break;
        --size;
        if(entries[size]>result.best)continue;
        const RayNode& box=scene.boxes[waiting[size]];
        end=box.end;
        node=box.count?end:waiting[size]+1;
        ray.faces(scene.faces,box.first,box.count,result);
    }
    result.complete=true;
    return result;
}

static Hit tracePairs(const PairTree& tree,const Scene& scene,const Ray& ray,float limit){
    Hit result;result.best=limit;
    if(tree.nodes.empty())return result;
    struct Waiting {uint32_t link,count;float entry;} waiting[Stack];
    unsigned size=0,visited=0,most=0;
    uint32_t link=0,count=0;
    for(;;){
        if(count)ray.faces(scene.faces,link,count,result);
        else{
            if(++visited>1024)return {false,false,limit,0,most};
            const auto& child=tree.nodes[link].child;
            float entry[2]={};
            bool in[2];
            for(unsigned i=0;i<2;++i)
                in[i]=(child[i].count||child[i].link!=PairChild::Absent)&&ray.enters(child[i].low,child[i].high,result.best,entry[i]);
            if(in[0]||in[1]){
                const unsigned nearer=in[1]&&(!in[0]||entry[1]<=entry[0]);
                if(in[0]&&in[1]){
                    if(size==Stack)return {false,false,limit,0,most};
                    waiting[size++]={child[!nearer].link,child[!nearer].count,entry[!nearer]};
                    most=std::max(most,size);
                }
                link=child[nearer].link;count=child[nearer].count;
                continue;
            }
        }
        while(size&&waiting[size-1].entry>result.best)--size;
        if(!size)break;
        --size;
        link=waiting[size].link;count=waiting[size].count;
    }
    result.complete=true;result.waiting=most;
    return result;
}

// Every leaf must be reachable once with its own box and range, and every link must lead to a box that holds what is below it.
static bool matches(const PairTree& tree,const Scene& scene){
    std::vector<const RayNode*> leaves;
    for(const auto& box:scene.boxes)if(box.count)leaves.push_back(&box);
    const auto same=[](Vec3 a,Vec3 b){return a.x==b.x&&a.y==b.y&&a.z==b.z;};
    const auto holds=[&](const PairChild& a,const PairChild& b){return same(low(a.low,b.low),a.low)&&same(high(a.high,b.high),a.high);};
    size_t next=0,visited=0;
    uint32_t deepest=0;
    bool ok=!tree.nodes.empty();
    const auto visit=[&](auto&& self,uint32_t at,uint32_t level)->void{
        if(at>=tree.nodes.size()||++visited>tree.nodes.size()){ok=false;return;}
        deepest=std::max(deepest,level);
        for(const auto& child:tree.nodes[at].child){
            if(child.count){
                if(next==leaves.size()){ok=false;return;}
                const RayNode& leaf=*leaves[next++];
                ok&=child.link==leaf.first&&child.count==leaf.count&&same(child.low,leaf.low)&&same(child.high,leaf.high);
            }else if(child.link!=PairChild::Absent){
                self(self,child.link,level+1);
                if(!ok)return;
                for(const auto& below:tree.nodes[child.link].child)
                    if(below.count||below.link!=PairChild::Absent)ok&=holds(child,below);
            }
        }
    };
    if(ok)visit(visit,0,1);
    return ok&&next==leaves.size()&&visited==tree.nodes.size()&&deepest==tree.depth;
}

struct Random {
    std::mt19937 bits{20261228};
    float in(float from,float to){return from+(to-from)*float(bits()>>8)/16777216.f;}
    Vec3 point(float extent){const float x=in(-extent,extent),y=in(-extent,extent),z=in(-extent,extent);return {x,y,z};}
    std::vector<Face> faces(size_t count,Vec3 centre,float extent){
        std::vector<Face> out;
        const auto shift=[](Vec3 a,Vec3 b){return Vec3(a.x+b.x,a.y+b.y,a.z+b.z);};
        while(out.size()<count){
            const Vec3 a=shift(centre,point(extent));
            out.push_back({a,shift(a,point(4)),shift(a,point(4))});
        }
        return out;
    }
};

static void shapes(){
    using nlvk::static_mirror::pairTree;
    Random random;
    const auto leaf=[&](Scene& scene,size_t count=2){scene.leaf(random.faces(count,{},20));};
    CHECK(pairTree({}).nodes.empty()&&pairTree({}).depth==0);
    {
        Scene one;leaf(one,3);
        const auto tree=pairTree(one.boxes);
        CHECK(matches(tree,one)&&tree.nodes.size()==1&&tree.depth==1);
        if(!tree.nodes.empty())CHECK(tree.nodes[0].child[1].count==0&&tree.nodes[0].child[1].link==PairChild::Absent);
    }
    {
        Scene two;two.group([&]{leaf(two);leaf(two);});
        const auto tree=pairTree(two.boxes);
        CHECK(matches(tree,two)&&tree.nodes.size()==1&&tree.depth==1);
    }
    {   // A region box around one piece adds no node.
        Scene wrapped;wrapped.group([&]{wrapped.group([&]{leaf(wrapped);leaf(wrapped);});});
        const auto tree=pairTree(wrapped.boxes);
        CHECK(matches(tree,wrapped)&&tree.nodes.size()==1);
        Scene single;single.group([&]{leaf(single);});
        CHECK(matches(pairTree(single.boxes),single));
    }
    {   // Shared pieces and leftover triangles come as two roots.
        Scene forest;forest.group([&]{leaf(forest);leaf(forest);});leaf(forest);
        const auto tree=pairTree(forest.boxes);
        CHECK(matches(tree,forest)&&tree.nodes.size()==2&&tree.depth==2);
    }
    {
        Scene seven;seven.group([&]{for(int i=0;i<7;++i)leaf(seven);});
        const auto tree=pairTree(seven.boxes);
        CHECK(matches(tree,seven)&&tree.nodes.size()==6&&tree.depth==3);
    }
    {
        Scene deep;
        const auto chain=[&](auto&& self,int levels)->void{
            if(!levels)return leaf(deep);
            deep.group([&]{leaf(deep);self(self,levels-1);});
        };
        chain(chain,80);
        const auto tree=pairTree(deep.boxes);
        CHECK(matches(tree,deep)&&tree.nodes.size()==80&&tree.depth==80);
    }
}

static void rays(){
    Random random;
    Scene scene;
    const auto shared=random.faces(120,{},30);
    const auto piece=[&](size_t count){
        auto faces=random.faces(count,random.point(40),25);
        // The same faces in several pieces put equal distances in different leaves.
        faces.insert(faces.end(),shared.begin(),shared.end());
        scene.split(std::move(faces));
    };
    scene.group([&]{
        scene.group([&]{piece(300);});
        scene.group([&]{
            scene.group([&]{for(int i=0;i<7;++i)piece(60);});
            scene.group([&]{for(int i=0;i<3;++i)piece(150);});
        });
    });
    piece(200);
    const auto tree=nlvk::static_mirror::pairTree(scene.boxes);
    CHECK(matches(tree,scene));
    unsigned hits=0,misses=0,different=0,unfinished=0,ties=0;
    for(int i=0;i<6000;++i){
        const Vec3 origin=random.point(80),target=random.point(40);
        Vec3 direction=minus(target,origin);
        const float scale=random.in(.01f,2.f)/std::sqrt(inner(direction,direction));
        direction={direction.x*scale,direction.y*scale,direction.z*scale};
        if(i%8==0)direction.z=0;
        if(i%16==0)direction.y=0;
        const Ray ray(origin,direction);
        const float limit=i%4==0?random.in(1,60)/scale/100:1.e6f;
        const Hit before=traceBoxes(scene,ray,limit),after=tracePairs(tree,scene,ray,limit);
        different+=before.hit!=after.hit||before.complete!=after.complete||before.best!=after.best||before.found!=after.found;
        CHECK(after.waiting<=tree.depth);
        unfinished+=!before.complete;
        ++(before.hit?hits:misses);
        if(before.hit){
            const auto same=[](Vec3 a,Vec3 b){return a.x==b.x&&a.y==b.y&&a.z==b.z;};
            const Face& struck=scene.faces[before.found];
            ties+=std::any_of(shared.begin(),shared.end(),[&](const Face& f){return same(f.a,struck.a)&&same(f.b,struck.b);});
        }
    }
    CHECK(different==0&&unfinished==0);
    CHECK(hits>1000&&misses>500&&ties>100);

    // Thousands of boxes on the ray and no face to hit: both searches give up and hand back the distance they got.
    Scene endless;
    endless.split(std::vector<Face>(16384,Face{{-1,-1,5},{1,-1,5},{-1,1,5}}));
    const Ray past({.9f,.9f,0},{0,0,1});
    for(const Hit& result:{traceBoxes(endless,past,100),tracePairs(nlvk::static_mirror::pairTree(endless.boxes),endless,past,100)})
        CHECK(!result.hit&&!result.complete&&result.best==100);
}
}

static void wallBarrierScopes(){
    constexpr VkPipelineStageFlags frag=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    constexpr VkPipelineStageFlags tes=VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT;
    constexpr VkPipelineStageFlags transfer=VK_PIPELINE_STAGE_TRANSFER_BIT;
    CHECK(nlvk::wallReaderStages(frag,frag)==frag);
    CHECK(nlvk::wallReaderStages(frag,transfer)==(frag|tes));
    CHECK(nlvk::wallReaderStages(transfer,frag)==transfer);
    VkMemoryBarrier2 memory[2]={};
    memory[0].srcStageMask=memory[0].dstStageMask=frag;
    VkDependencyInfo info={};
    info.memoryBarrierCount=2;info.pMemoryBarriers=memory;
    nlvk::wallUploadDependency(info,[&](const auto* dep){CHECK(dep==&info);});
    memory[1].srcStageMask=VK_PIPELINE_STAGE_2_COPY_BIT;
    memory[1].dstStageMask=frag;
    VkBufferMemoryBarrier2 buffer={};
    buffer.srcStageMask=VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT;
    buffer.dstStageMask=VK_PIPELINE_STAGE_2_HOST_BIT;
    info.bufferMemoryBarrierCount=1;info.pBufferMemoryBarriers=&buffer;
    nlvk::wallUploadDependency(info,[&](const auto* dep){
        CHECK(dep->pMemoryBarriers[0].dstStageMask==frag);
        CHECK(dep->pMemoryBarriers[1].dstStageMask==(frag|tes));
        CHECK(dep->pBufferMemoryBarriers[0].srcStageMask==(buffer.srcStageMask|tes));
    });
    CHECK(memory[1].dstStageMask==frag&&buffer.srcStageMask==VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT);
}

static nlvk::RayQuerySupport rayQueryDevice(){
    nlvk::RayQuerySupport s;
    s.requested=true;
    s.instanceApi=VK_API_VERSION_1_2;s.deviceApi=VK_API_VERSION_1_3;
    s.deferredHostExtension=s.accelerationExtension=s.rayQueryExtension=true;
    s.accelerationStructure=s.rayQuery=s.bufferDeviceAddress=s.vertexFormat=true;
    s.maxGeometry=s.maxInstance=(1u<<24)-1;s.maxPrimitive=(1u<<29)-1;
    s.stageIndexes=s.setIndexes=16;s.scratchAlignment=128;
#if defined(_M_X64)||defined(__x86_64__)
    s.limits.maxPerStageDescriptorStorageBuffers=s.limits.maxDescriptorSetStorageBuffers=7;
    s.limits.maxPerStageResources=8;
    s.limits.maxComputeWorkGroupInvocations=s.limits.maxComputeWorkGroupSize[0]=64;
    s.limits.maxComputeSharedMemorySize=16384;
#endif
    s.queueFamily=0;
    return s;
}

static void rayQueryOverride(){
    for(bool saved:{false,true}){
        CHECK(nlvk::rayQueryRequested("1",saved)&&!nlvk::rayQueryRequested("0",saved));
        for(const char* unset:{static_cast<const char*>(nullptr),"","2","01","10"," 1","1 ","true","off","-1"})
            CHECK(nlvk::rayQueryRequested(unset,saved)==saved);
    }
}

static void rayQueryDecision(){
    CHECK(!nlvk::rayQueryRefusal(rayQueryDevice()));
    CHECK(nlvk::rayQueryRefusal({}));
    using S=nlvk::RayQuerySupport;
    // Each gap alone refuses the device, with its own reason.
    void (*const gaps[])(S&)={
        [](S& s){s.requested=false;},[](S& s){s.instanceApi=VK_API_VERSION_1_1;},[](S& s){s.deviceApi=VK_API_VERSION_1_1;},
        [](S& s){s.deferredHostExtension=false;},[](S& s){s.accelerationExtension=false;},[](S& s){s.rayQueryExtension=false;},
        [](S& s){s.accelerationStructure=false;},[](S& s){s.rayQuery=false;},[](S& s){s.bufferDeviceAddress=false;},
        [](S& s){s.vertexFormat=false;},[](S& s){s.queueFamily=UINT32_MAX;},[](S& s){s.maxGeometry=1;}};
    std::vector<std::string> reasons;
    for(auto* gap:gaps){
        S s=rayQueryDevice();
        gap(s);
        const char* reason=nlvk::rayQueryRefusal(s);
        CHECK(reason);
        if(!reason)continue;
        CHECK(std::find(reasons.begin(),reasons.end(),reason)==reasons.end());
        reasons.push_back(reason);
    }
    void (*const limits[])(S&)={[](S& s){s.maxInstance=0;},[](S& s){s.maxPrimitive=0;},[](S& s){s.stageIndexes=0;},
        [](S& s){s.setIndexes=0;},[](S& s){s.scratchAlignment=0;}};
    for(auto* limit:limits){S s=rayQueryDevice();limit(s);CHECK(nlvk::rayQueryRefusal(s));}
#if defined(_M_X64)||defined(__x86_64__)
    S limited=rayQueryDevice();
    limited.limits.maxPerStageDescriptorStorageBuffers=6;
    const auto reason=nlvk::rayQueryRefusal(limited);
    CHECK(reason&&std::string_view(reason).find("probe")!=std::string_view::npos);
#endif
}

static void rayQueryQueues(){
    VkQueueFamilyProperties families[4]{};
    families[0].queueFlags=VK_QUEUE_GRAPHICS_BIT|VK_QUEUE_COMPUTE_BIT;
    families[1].queueFlags=VK_QUEUE_TRANSFER_BIT;
    families[2].queueFlags=VK_QUEUE_COMPUTE_BIT;
    families[3].queueFlags=VK_QUEUE_GRAPHICS_BIT;
    const auto choose=[&](std::vector<std::pair<uint32_t,VkDeviceQueueCreateFlags>> asked,uint32_t count=1){
        std::vector<VkDeviceQueueCreateInfo> queues(asked.size());
        for(size_t i=0;i<asked.size();++i){
            queues[i].queueFamilyIndex=asked[i].first;queues[i].flags=asked[i].second;queues[i].queueCount=count;
        }
        return nlvk::rayQueryQueueFamily(queues.data(),uint32_t(queues.size()),families,4);
    };
    CHECK(choose({{0,0}})==0);
    CHECK(choose({{2,0},{0,0}})==0);
    CHECK(choose({{1,0},{2,0}})==2);
    CHECK(choose({{1,0},{3,0}})==UINT32_MAX);
    CHECK(choose({{0,VK_DEVICE_QUEUE_CREATE_PROTECTED_BIT}})==UINT32_MAX);
    CHECK(choose({{0,VK_DEVICE_QUEUE_CREATE_PROTECTED_BIT},{2,0}})==2);
    CHECK(choose({{7,0}})==UINT32_MAX);
    CHECK(choose({{0,0}},0)==UINT32_MAX);
    CHECK(choose({})==UINT32_MAX);
}

template<class T> static T vkNode(VkStructureType type,const void* next=nullptr){
    T node{};node.sType=type;node.pNext=static_cast<decltype(node.pNext)>(const_cast<void*>(next));return node;
}
template<class T> static const T* onlyNode(const VkDeviceCreateInfo& info,VkStructureType type){
    const T* found=nullptr;
    for(auto* s=static_cast<const VkBaseInStructure*>(info.pNext);s;s=s->pNext)if(s->sType==type){CHECK(!found);found=reinterpret_cast<const T*>(s);}
    return found;
}
static int extensionCount(const VkDeviceCreateInfo& info,const char* name){
    int n=0;
    for(uint32_t i=0;i<info.enabledExtensionCount;++i)n+=!std::strcmp(info.ppEnabledExtensionNames[i],name);
    return n;
}

static void rayQueryRequest(){
    constexpr auto Index=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
    constexpr auto Query=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
    constexpr auto Address=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
    constexpr auto V12=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    using IndexNode=VkPhysicalDeviceAccelerationStructureFeaturesKHR;
    using QueryNode=VkPhysicalDeviceRayQueryFeaturesKHR;
    using AddressNode=VkPhysicalDeviceBufferDeviceAddressFeatures;
    using V12Node=VkPhysicalDeviceVulkan12Features;
    const auto check=[&](const nlvk::RayQueryRequest& request){
        const auto& info=request.info();
        for(const char* name:nlvk::RayQueryExtensions)CHECK(extensionCount(info,name)==1);
        const auto* index=onlyNode<IndexNode>(info,Index);
        const auto* query=onlyNode<QueryNode>(info,Query);
        const auto* address=onlyNode<AddressNode>(info,Address);
        const auto* v12=onlyNode<V12Node>(info,V12);
        CHECK(index&&index->accelerationStructure&&!index->accelerationStructureHostCommands);
        CHECK(query&&query->rayQuery);
        CHECK((address!=nullptr)!=(v12!=nullptr));
        CHECK(address?address->bufferDeviceAddress:v12&&v12->bufferDeviceAddress);
    };
    {   // nothing to begin with, and core features stay where they were
        VkPhysicalDeviceFeatures core{};
        VkDeviceCreateInfo base=vkNode<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
        base.pEnabledFeatures=&core;
        nlvk::RayQueryRequest request;
        CHECK(!request.extend(base));
        check(request);
        CHECK(request.info().pEnabledFeatures==&core&&!base.pNext&&!base.enabledExtensionCount);
    }
    {   // names given twice or already enabled
        const char* names[]={"VK_KHR_swapchain",VK_KHR_RAY_QUERY_EXTENSION_NAME,"VK_KHR_swapchain"};
        VkDeviceCreateInfo base=vkNode<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
        base.enabledExtensionCount=3;base.ppEnabledExtensionNames=names;
        nlvk::RayQueryRequest request;
        CHECK(!request.extend(base));
        check(request);
        CHECK(extensionCount(request.info(),"VK_KHR_swapchain")==1&&request.info().enabledExtensionCount==4);
    }
    {   // everything already on: the caller's own chain is used as it is
        auto query=vkNode<QueryNode>(Query);query.rayQuery=VK_TRUE;
        auto index=vkNode<IndexNode>(Index,&query);index.accelerationStructure=VK_TRUE;
        auto v12=vkNode<V12Node>(V12,&index);v12.bufferDeviceAddress=VK_TRUE;
        const auto base=vkNode<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,&v12);
        nlvk::RayQueryRequest request;
        CHECK(!request.extend(base));
        check(request);
        CHECK(request.info().pNext==&v12);
    }
    {   // the aggregate has the bit off: a copy turns it on, other bits and the rest of the chain stay
        auto tail=vkNode<VkBaseInStructure>(VkStructureType(0x7ffffff0));
        auto v12=vkNode<V12Node>(V12,&tail);v12.timelineSemaphore=VK_TRUE;
        auto loader=vkNode<VkLayerDeviceCreateInfo>(VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO,&v12);
        const auto base=vkNode<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,&loader);
        nlvk::RayQueryRequest request;
        CHECK(!request.extend(base));
        check(request);
        const auto* copy=onlyNode<V12Node>(request.info(),V12);
        CHECK(copy&&copy!=&v12&&copy->timelineSemaphore&&copy->pNext==&tail);
        CHECK(!v12.bufferDeviceAddress&&v12.pNext==&tail&&loader.pNext==&v12);
    }
    {   // the stock client's chain, with the ray structures present but off
        auto query=vkNode<QueryNode>(Query);
        auto index=vkNode<IndexNode>(Index,&query);
        auto address=vkNode<AddressNode>(Address,&index);
        auto timeline=vkNode<VkPhysicalDeviceTimelineSemaphoreFeatures>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES,&address);
        timeline.timelineSemaphore=VK_TRUE;
        auto fault=vkNode<VkPhysicalDeviceFaultFeaturesEXT>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT,&timeline);
        auto dynamic=vkNode<VkPhysicalDeviceExtendedDynamicStateFeaturesEXT>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT,&fault);
        const auto base=vkNode<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,&dynamic);
        nlvk::RayQueryRequest request;
        CHECK(!request.extend(base));
        check(request);
        const auto* copy=onlyNode<VkPhysicalDeviceTimelineSemaphoreFeatures>(request.info(),VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES);
        CHECK(copy&&copy->timelineSemaphore);
        CHECK(!address.bufferDeviceAddress&&!index.accelerationStructure&&!query.rayQuery);
    }
    const auto refused=[](const void* chain,const char* extension=nullptr){
        VkDeviceCreateInfo base=vkNode<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,chain);
        if(extension){base.enabledExtensionCount=1;base.ppEnabledExtensionNames=&extension;}
        nlvk::RayQueryRequest request;
        return request.extend(base)!=nullptr;
    };
    auto on=vkNode<QueryNode>(Query);on.rayQuery=VK_TRUE;
    auto twice=vkNode<QueryNode>(Query,&on);twice.rayQuery=VK_TRUE;
    CHECK(refused(&twice));
    auto address=vkNode<AddressNode>(Address);address.bufferDeviceAddress=VK_TRUE;
    auto both=vkNode<V12Node>(V12,&address);both.bufferDeviceAddress=VK_TRUE;
    CHECK(refused(&both));
    auto old=vkNode<VkPhysicalDeviceBufferDeviceAddressFeaturesEXT>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES_EXT);
    CHECK(refused(&old));
    CHECK(refused(nullptr,VK_EXT_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME));
    // An unknown structure only matters when it sits before one that has to change.
    auto off=vkNode<AddressNode>(Address);
    auto unknown=vkNode<VkBaseInStructure>(VkStructureType(0x7ffffff0),&off);
    CHECK(refused(&unknown));
    off.bufferDeviceAddress=VK_TRUE;
    CHECK(!refused(&unknown));
}

static void rayQueryCreation(){
    VkLayerDeviceLink below{},next{};
    next.pNext=&below;
    auto loader=vkNode<VkLayerDeviceCreateInfo>(VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
    loader.function=VK_LAYER_LINK_INFO;
    const auto base=vkNode<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,&loader);
    nlvk::RayQueryRequest request;
    CHECK(!request.extend(base));
    const auto entry=reinterpret_cast<VkDevice>(uintptr_t(0x10)),done=reinterpret_cast<VkDevice>(uintptr_t(0x20));
    std::vector<const VkDeviceCreateInfo*> calls;
    const auto attempt=[&](VkResult first,VkResult second,const VkDeviceCreateInfo* optional){
        calls.clear();
        loader.u.pLayerInfo=&next;
        VkDevice out=entry;
        const auto made=nlvk::createRayQueryDevice(base,optional,&out,[&](const VkDeviceCreateInfo* info,VkDevice* device){
            CHECK(loader.u.pLayerInfo==&next&&*device==entry);
            loader.u.pLayerInfo=loader.u.pLayerInfo->pNext;
            calls.push_back(info);
            const VkResult r=calls.size()==1?first:second;
            *device=r==VK_SUCCESS?done:VK_NULL_HANDLE;
            return r;
        });
        CHECK((out==done)==(made.result==VK_SUCCESS));
        return made;
    };
    auto made=attempt(VK_SUCCESS,VK_SUCCESS,&request.info());
    CHECK(made.result==VK_SUCCESS&&made.enabled&&made.refused==VK_SUCCESS&&calls.size()==1&&calls[0]==&request.info());
    made=attempt(VK_SUCCESS,VK_SUCCESS,nullptr);
    CHECK(made.result==VK_SUCCESS&&!made.enabled&&calls.size()==1&&calls[0]==&base);
    for(VkResult error:{VK_ERROR_FEATURE_NOT_PRESENT,VK_ERROR_EXTENSION_NOT_PRESENT}){
        made=attempt(error,VK_SUCCESS,&request.info());
        CHECK(made.result==VK_SUCCESS&&!made.enabled&&made.refused==error&&calls.size()==2&&calls[1]==&base);
        made=attempt(error,VK_ERROR_DEVICE_LOST,&request.info());
        CHECK(made.result==VK_ERROR_DEVICE_LOST&&!made.enabled&&calls.size()==2);
        made=attempt(error,error,nullptr);
        CHECK(made.result==error&&calls.size()==1);
    }
    for(VkResult error:{VK_ERROR_DEVICE_LOST,VK_ERROR_OUT_OF_DEVICE_MEMORY,VK_ERROR_OUT_OF_HOST_MEMORY,VK_ERROR_TOO_MANY_OBJECTS,VK_ERROR_INITIALIZATION_FAILED}){
        made=attempt(error,VK_SUCCESS,&request.info());
        CHECK(made.result==error&&!made.enabled&&calls.size()==1);
    }
}

static VKAPI_ATTR void VKAPI_CALL rayQueryStub(){}
static void rayQueryFunctions(){
    std::vector<std::string> names;
    nlvk::RayQueryDevice device;
    const auto support=rayQueryDevice();
    CHECK(!device.load(support,[&](const char* name)->PFN_vkVoidFunction{names.push_back(name);return &rayQueryStub;}));
    CHECK(device.ready&&device.queueFamily==0&&device.maxPrimitives==support.maxPrimitive&&device.scratchAlignment==128);
#if defined(_M_X64)||defined(__x86_64__)
    CHECK(names.size()==8&&device.maxGeometry==support.maxGeometry&&device.maxInstance==support.maxInstance);
#else
    CHECK(names.size()==6);
#endif
    for(const auto& absent:names){
        nlvk::RayQueryDevice partial;
        const char* missing=partial.load(support,[&](const char* name)->PFN_vkVoidFunction{return absent==name?nullptr:&rayQueryStub;});
        CHECK(missing&&absent==missing);
        CHECK(!partial.ready&&!partial.CreateAccelerationStructureKHR&&!partial.GetBufferDeviceAddress);
    }
}

#if defined(_M_X64)||defined(__x86_64__)
// A device that hands out real host memory and counts what is alive.
struct IndexDevice {
    static inline int buffers=0,memories=0,levels=0,allocations=0,failAllocation=-1;
    static inline VkDeviceSize scale=1;
    static inline uint32_t typeBits=3;
    static inline std::vector<uint8_t> mapped;
    static inline std::vector<VkDeviceSize> bufferBytes;
    VkDevice handle=VK_NULL_HANDLE;
    nlvk::RayQueryDevice rayQuery;
    VkPhysicalDeviceMemoryProperties memory{};
    static uint64_t next(){static uint64_t id=0;return ++id;}
    static VKAPI_ATTR VkResult VKAPI_CALL CreateBuffer(VkDevice,const VkBufferCreateInfo* info,const VkAllocationCallbacks*,VkBuffer* out){
        CHECK(info->size&&(info->usage&(VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)));
        ++buffers;bufferBytes.push_back(info->size);*out=reinterpret_cast<VkBuffer>(uintptr_t(bufferBytes.size()));return VK_SUCCESS;
    }
    static VKAPI_ATTR void VKAPI_CALL DestroyBuffer(VkDevice,VkBuffer,const VkAllocationCallbacks*){--buffers;}
    static VKAPI_ATTR void VKAPI_CALL GetBufferMemoryRequirements(VkDevice,VkBuffer b,VkMemoryRequirements* out){
        *out={bufferBytes[size_t(reinterpret_cast<uintptr_t>(b))-1],256,typeBits};
    }
    static VKAPI_ATTR VkResult VKAPI_CALL AllocateMemory(VkDevice,const VkMemoryAllocateInfo* info,const VkAllocationCallbacks*,VkDeviceMemory* out){
        if(allocations++==failAllocation)return VK_ERROR_OUT_OF_DEVICE_MEMORY;
        if(info->memoryTypeIndex==1)mapped.assign(size_t(info->allocationSize),0);
        ++memories;*out=reinterpret_cast<VkDeviceMemory>(uintptr_t(next()));return VK_SUCCESS;
    }
    static VKAPI_ATTR void VKAPI_CALL FreeMemory(VkDevice,VkDeviceMemory,const VkAllocationCallbacks*){--memories;}
    static VKAPI_ATTR VkResult VKAPI_CALL BindBufferMemory(VkDevice,VkBuffer,VkDeviceMemory,VkDeviceSize){return VK_SUCCESS;}
    static VKAPI_ATTR VkResult VKAPI_CALL MapMemory(VkDevice,VkDeviceMemory,VkDeviceSize,VkDeviceSize,VkMemoryMapFlags,void** out){*out=mapped.data();return VK_SUCCESS;}
    static VKAPI_ATTR void VKAPI_CALL UnmapMemory(VkDevice,VkDeviceMemory){}

    static VKAPI_ATTR VkResult VKAPI_CALL createLevel(VkDevice,const VkAccelerationStructureCreateInfoKHR* info,const VkAllocationCallbacks*,VkAccelerationStructureKHR* out){
        CHECK(info->offset%256==0&&info->offset+info->size<=bufferBytes[size_t(reinterpret_cast<uintptr_t>(info->buffer))-1]);
        ++levels;*out=reinterpret_cast<VkAccelerationStructureKHR>(uintptr_t(next()));return VK_SUCCESS;
    }
    static VKAPI_ATTR void VKAPI_CALL destroyLevel(VkDevice,VkAccelerationStructureKHR,const VkAllocationCallbacks*){--levels;}
    static VKAPI_ATTR void VKAPI_CALL levelSizes(VkDevice,VkAccelerationStructureBuildTypeKHR,const VkAccelerationStructureBuildGeometryInfoKHR* info,
                                                 const uint32_t* counts,VkAccelerationStructureBuildSizesInfoKHR* out){
        VkDeviceSize triangles=0;
        for(uint32_t i=0;i<info->geometryCount;++i)triangles+=counts[i];
        out->accelerationStructureSize=(triangles*100+1)*scale;out->buildScratchSize=triangles*50*scale;
    }
    static VKAPI_ATTR VkDeviceAddress VKAPI_CALL levelAddress(VkDevice,const VkAccelerationStructureDeviceAddressInfoKHR*){return 0x5000;}
    static VKAPI_ATTR VkDeviceAddress VKAPI_CALL bufferAddress(VkDevice,const VkBufferDeviceAddressInfo* info){
        return VkDeviceAddress(reinterpret_cast<uintptr_t>(info->buffer))*0x100000+16;
    }

    IndexDevice(){
        rayQuery.ready=true;rayQuery.maxPrimitives=1000;rayQuery.scratchAlignment=128;
        rayQuery.CreateAccelerationStructureKHR=createLevel;rayQuery.DestroyAccelerationStructureKHR=destroyLevel;
        rayQuery.GetAccelerationStructureBuildSizesKHR=levelSizes;rayQuery.GetAccelerationStructureDeviceAddressKHR=levelAddress;
        rayQuery.GetBufferDeviceAddress=bufferAddress;
        memory.memoryTypeCount=2;
        memory.memoryTypes[0].propertyFlags=VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        memory.memoryTypes[1].propertyFlags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        allocations=0;failAllocation=-1;scale=1;
    }
    static bool empty(){return !buffers&&!memories&&!levels;}
};

#endif

#if defined(_M_X64)||defined(__x86_64__)
static void staticMaterialMeans(){
    using namespace NorthlightGI;
    StaticMaterialSummary s{};
    WorldMaterial m;
    m.albedo={.25f,1,.5f};
    m.roomDiffuse={2,3,4};
    CHECK(summarizeStaticMaterial(m,s)&&!s.cutout&&s.reflectance.x==.25f&&s.roomDiffuse.y==3);
    m.width=2;m.height=1;
    CHECK(!summarizeStaticMaterial(m,s));
    m.rgba={0,0,0,255,255,255,255,255};
    CHECK(summarizeStaticMaterial(m,s)&&!s.cutout);
    CHECK(s.reflectance.x==.125f&&s.reflectance.y==.5f&&s.reflectance.z==.25f);
    auto bytes=std::make_shared<std::array<uint8_t,8>>();
    *bytes={255,255,255,127,128,255,0,128};
    m.rgba.clear();
    m.sharedTexels=std::shared_ptr<const uint8_t>(bytes,bytes->data());
    m.sharedTexelBytes=8;
    m.alphaCutoff=128.f/255.f;
    CHECK(summarizeStaticMaterial(m,s)&&s.cutout);
    CHECK(std::fabs(s.reflectance.x-.053965f)<.00001f&&s.reflectance.y==1&&s.reflectance.z==0);
    m.alphaCutoff=1;
    CHECK(summarizeStaticMaterial(m,s)&&s.cutout);
    CHECK(s.reflectance.x==0&&s.reflectance.y==0&&s.reflectance.z==0);
    m.sharedTexelBytes=7;
    CHECK(!summarizeStaticMaterial(m,s));
}

struct StaticDevice:IndexDevice {
    static inline VkBuffer instanceBuffer{};
    static inline VkDeviceSize instanceSource=VK_WHOLE_SIZE;
    static inline VkDeviceSize padding=0;
    static VKAPI_ATTR VkResult VKAPI_CALL CreateBuffer(VkDevice,const VkBufferCreateInfo* info,const VkAllocationCallbacks*,VkBuffer* out){
        CHECK(info->size&&info->usage);
        ++buffers;bufferBytes.push_back(info->size);
        *out=reinterpret_cast<VkBuffer>(uintptr_t(bufferBytes.size()));
        return VK_SUCCESS;
    }
    static VKAPI_ATTR void VKAPI_CALL GetBufferMemoryRequirements(VkDevice d,VkBuffer b,VkMemoryRequirements* out){
        IndexDevice::GetBufferMemoryRequirements(d,b,out);
        out->size+=padding;
    }
    static VKAPI_ATTR void VKAPI_CALL CmdPipelineBarrier(VkCommandBuffer,VkPipelineStageFlags,VkPipelineStageFlags,
                                                         VkDependencyFlags,uint32_t,const VkMemoryBarrier*,
                                                         uint32_t,const VkBufferMemoryBarrier*,
                                                         uint32_t,const VkImageMemoryBarrier*){}
    static VKAPI_ATTR void VKAPI_CALL copyBuffer(VkCommandBuffer,VkBuffer,VkBuffer dst,uint32_t count,const VkBufferCopy* regions){
        if(dst==instanceBuffer&&count==1)instanceSource=regions[0].srcOffset;
    }
    static VKAPI_ATTR VkResult VKAPI_CALL flushRanges(VkDevice,uint32_t,const VkMappedMemoryRange*){return VK_SUCCESS;}
    static VKAPI_ATTR void VKAPI_CALL buildLevels(VkCommandBuffer,uint32_t,const VkAccelerationStructureBuildGeometryInfoKHR*,
                                                  const VkAccelerationStructureBuildRangeInfoKHR* const*){}
    StaticDevice(){
        memory.memoryHeapCount=1;
        memory.memoryHeaps[0]={64*nlvk::static_world::MiB,VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
        rayQuery.maxInstance=100;
        rayQuery.maxGeometry=2;
        rayQuery.CmdCopyBuffer=copyBuffer;
        rayQuery.FlushMappedMemoryRanges=flushRanges;
        rayQuery.CmdBuildAccelerationStructuresKHR=buildLevels;
        auto& l=rayQuery.limits;
        l.maxMemoryAllocationCount=32;
        l.maxStorageBufferRange=4*1024*1024;
        l.maxBoundDescriptorSets=1;
        l.maxDescriptorSetStorageBuffers=l.maxPerStageDescriptorStorageBuffers=l.maxPerStageResources=8;
        l.maxComputeWorkGroupSize[0]=l.maxComputeWorkGroupInvocations=64;
        l.maxComputeWorkGroupCount[0]=512;
        l.nonCoherentAtomSize=64;
    }
};

static void staticWorldStorage(){
    namespace sw=nlvk::static_world;
    using namespace NorthlightGI;
    StaticDevice dev;
    using Scene=nlvk::GpuStaticWorldScene<StaticDevice>;
    const auto cb=reinterpret_cast<VkCommandBuffer>(uintptr_t(1));
    sw::Budget b(dev.memory,2);
    CHECK(b.cap==8*sw::MiB&&b.charge(b.cap-1)&&b.charge(1));
    CHECK(!b.charge(1)&&b.used==b.cap&&b.peak==b.cap);
    b.release(1);
    CHECK(!b.charge(UINT64_MAX)&&b.used==b.cap-1);
    b.release(b.cap-1);
    CHECK(b.charge(1)&&b.charge(1)&&!b.charge(1));
    auto large=dev.memory;
    large.memoryHeaps[0].size=UINT64_MAX;
    CHECK(sw::Budget(large,1).cap==256*sw::MiB);
    sw::Bytes offset=0;
    CHECK(!sw::alignSize(UINT64_MAX,256,offset)&&!sw::alignSize(1,0,offset));
    sw::Arena arena(1024);
    CHECK(arena.take(128,256,offset)&&offset==0);
    CHECK(arena.take(256,256,offset)&&offset==256);
    CHECK(arena.take(512,256,offset)&&offset==512);
    arena.release(0);arena.release(512);
    CHECK(!arena.take(513,1,offset));
    arena.release(256);
    CHECK(arena.take(1024,256,offset)&&offset==0);

    Scene scene(dev);
    auto data=std::make_shared<WorldScene>();
    data->vertices.push_back({{1,2,3},{}});
    data->vertices.push_back({{2,2,3},{}});
    data->vertices.push_back({{1,3,3},{}});
    data->materials.resize(2);
    data->triangles.push_back({0,1,2,1});
    data->triangles.push_back({2,1,0,0});
    StaticSelection selection{};
    auto& model=selection.models.emplace_back();
    model.hash=std::string(64,'a');model.path=model.hash+".fgs";
    model.placements.resize(2);
    for(size_t i=0;i<model.placements.size();++i){
        model.placements[i].uid=i+1;
        model.placements[i].matrix={1,0,0, 0,1,0, 0,0,1};
    }
    unsigned reads=0;
    sw::Sources sources{};
    sources.provider=[&](const std::string&,std::string&,const AllocationAdmission&){++reads;return data;};
    sources.revision=[&](const std::string&){return data->sourceIdentity;};
    data->sourceIdentity=1;
    const sw::Bounds bounds{{-672,-10,-1},{672,20,100}};
    sw::Request<StaticSelection> req{"Northrend",bounds,7,selection,true,sources};
    auto& budget=scene.budget();
    StaticDevice::padding=budget.cap;
    CHECK(!scene.prepare(req)&&dev.allocations==0&&budget.used==0);
    StaticDevice::padding=0;
    dev.failAllocation=2;
    CHECK(!scene.prepare(req)&&dev.empty()&&!budget.used);
    dev.failAllocation=-1;
    dev.rayQuery.maxInstance=1;
    CHECK(!scene.prepare(req)&&dev.empty());
    dev.rayQuery.maxInstance=100;
    auto first=scene.prepare(req);
    CHECK(first&&!scene.acquire()&&dev.levels==2&&budget.used<=budget.cap);
    if(!first){std::printf("%s\n",first.reason.c_str());return;}
    CHECK(first.pending->placements.range==64&&first.pending->geometry[0].range);
    // The two-triangle model stages 164 bytes, leaving the next offset four bytes short of alignment.
    StaticDevice::instanceBuffer=first.pending->placements.buffer;
    StaticDevice::instanceSource=VK_WHOLE_SIZE;
    CHECK(!scene.record(cb)&&!scene.complete(first,VK_TIMEOUT)&&!scene.acquire());
    CHECK(StaticDevice::instanceSource%alignof(sw::Instance)==0);
    CHECK(!scene.drain()&&dev.levels==2);
    CHECK(scene.complete(first,VK_SUCCESS));
    auto held=scene.acquire(first.generation);
    CHECK(held&&held->revision==7&&held->top&&scene.acquire("Northrend",bounds)==held);
    CHECK(!scene.acquire("Other",bounds)&&!scene.acquire("Northrend",{{-673,0,0},{0,0,0}}));
    CHECK(scene.acquire("Northrend",{{-2,0,0},{2,1,1}})==held);
    const unsigned cold=reads;
    req.complete=false;
    auto second=scene.prepare(req);
    CHECK(second&&second.generation!=first.generation&&reads==cold&&dev.levels==3);
    CHECK(!scene.record(cb)&&scene.complete(second,VK_SUCCESS));
    CHECK(!scene.acquire("Northrend",bounds)&&!scene.acquire(first.generation));
    CHECK(scene.acquire(second.generation)&&scene.acquire()->revision==7&&dev.levels==3);
    held.reset();
    CHECK(dev.levels==3); // Reader release does no Vulkan work.
    data->sourceIdentity=2;
    auto changed=scene.prepare(req);
    CHECK(changed&&reads==cold+1&&dev.levels==4);
    CHECK(!scene.complete(changed,VK_ERROR_DEVICE_LOST)&&dev.levels==2&&scene.acquire(second.generation));
    CHECK(budget.peak<=budget.cap);
    auto last=scene.acquire();
    CHECK(!scene.drain()&&dev.levels==2);
    last.reset();
    CHECK(scene.drain()&&dev.empty()&&!budget.used&&!budget.allocations);

    // One model per page. Hold the oldest generation while two others
    // become inactive, then consume the spare budget with a solve buffer.
    dev.rayQuery.limits.maxStorageBufferRange=192;
    model.placements.resize(1);
    auto publish=[&](uint64_t identity){
        data->sourceIdentity=identity;
        auto t=scene.prepare(req);
        return t&&!scene.record(cb)&&scene.complete(t,VK_SUCCESS);
    };
    CHECK(publish(10));
    auto oldest=scene.acquire();
    CHECK(publish(11)&&publish(12)&&publish(13));
    CHECK(dev.levels==6);
    StaticDevice::padding=16;
    // The staging buffer fits exactly before driver padding. Reclaim both
    // inactive pages to pay for padding and the new placement allocation.
    const auto solve=budget.cap-budget.used-sw::MiB-16;
    CHECK(budget.charge(solve));
    CHECK(publish(14));
    budget.release(solve);
    StaticDevice::padding=0;
    const auto afterPressure=reads;
    CHECK(publish(10)&&reads==afterPressure);
    CHECK(publish(11)&&reads==afterPressure+1);
    oldest.reset();
    CHECK(scene.drain()&&dev.empty()&&!budget.used);

    // Three readers and the current scene occupy all four geometry pages.
    // Retiring the obsolete crop must let a disjoint replacement use its page.
    std::vector<decltype(scene.acquire())> readers;
    for(unsigned i=0;i<3;++i){
        CHECK(publish(20+i));
        readers.push_back(scene.acquire());
    }
    CHECK(publish(23));
    auto current=scene.acquire();
    const auto generation=current->generation;
    scene.retire(readers.front()->generation);
    CHECK(scene.acquire()==current);
    scene.retire(generation);
    CHECK(!scene.acquire()&&!publish(24));
    current.reset();
    CHECK(publish(24));
    CHECK(dev.levels==8);
    readers.clear();
    CHECK(scene.drain()&&dev.empty()&&!budget.used);
}

// Independent mock device for step 4 incremental build, barrier, flush and instance layout checks.
struct StaticSceneMock {
    struct BarrierRec {VkPipelineStageFlags srcStage,dstStage;VkAccessFlags srcAccess,dstAccess;};
    struct BuildRec {
        VkAccelerationStructureTypeKHR type;
        VkBuildAccelerationStructureFlagsKHR flags;
        VkAccelerationStructureKHR dst;
        VkDeviceAddress scratch;
        uint32_t geometries;
        uint32_t counts[2];
        VkGeometryFlagsKHR geoFlags[2];
    };
    struct CopyRec {VkBuffer src,dst;VkDeviceSize srcOff,dstOff,size;};
    struct FlushRec {VkDeviceMemory memory;VkDeviceSize offset,size;};
    static inline StaticSceneMock* active=nullptr;
    VkDevice handle=reinterpret_cast<VkDevice>(uintptr_t(0x100));
    nlvk::RayQueryDevice rayQuery;
    VkPhysicalDeviceMemoryProperties memory{};
    uint64_t nextId=1;
    std::map<VkBuffer,VkDeviceSize> bufSizes;
    std::map<VkDeviceMemory,std::vector<uint8_t>> memData;
    std::map<VkBuffer,VkDeviceMemory> bufMem;
    std::map<VkAccelerationStructureKHR,VkDeviceAddress> asAddrs;
    std::vector<CopyRec> copies;
    std::vector<BarrierRec> barriers;
    std::vector<BuildRec> builds;
    std::vector<FlushRec> flushes;
    int liveBuffers=0,liveMemories=0,liveLevels=0;

    static VKAPI_ATTR VkResult VKAPI_CALL CreateBuffer(VkDevice,const VkBufferCreateInfo* info,const VkAllocationCallbacks*,VkBuffer* out){
        auto& m=*active;
        *out=reinterpret_cast<VkBuffer>(uintptr_t(m.nextId++));
        m.bufSizes[*out]=info->size;
        ++m.liveBuffers;
        return VK_SUCCESS;
    }
    static VKAPI_ATTR void VKAPI_CALL DestroyBuffer(VkDevice,VkBuffer b,const VkAllocationCallbacks*){
        auto& m=*active;
        m.bufSizes.erase(b);m.bufMem.erase(b);--m.liveBuffers;
    }
    static VKAPI_ATTR void VKAPI_CALL GetBufferMemoryRequirements(VkDevice,VkBuffer b,VkMemoryRequirements* out){
        *out={active->bufSizes.at(b),256,3};
    }
    static VKAPI_ATTR VkResult VKAPI_CALL AllocateMemory(VkDevice,const VkMemoryAllocateInfo* info,const VkAllocationCallbacks*,VkDeviceMemory* out){
        auto& m=*active;
        *out=reinterpret_cast<VkDeviceMemory>(uintptr_t(m.nextId++));
        m.memData[*out].assign(size_t(info->allocationSize),0);
        ++m.liveMemories;
        return VK_SUCCESS;
    }
    static VKAPI_ATTR void VKAPI_CALL FreeMemory(VkDevice,VkDeviceMemory mem,const VkAllocationCallbacks*){
        auto& m=*active;
        m.memData.erase(mem);--m.liveMemories;
    }
    static VKAPI_ATTR VkResult VKAPI_CALL BindBufferMemory(VkDevice,VkBuffer b,VkDeviceMemory mem,VkDeviceSize){
        active->bufMem[b]=mem;return VK_SUCCESS;
    }
    static VKAPI_ATTR VkResult VKAPI_CALL MapMemory(VkDevice,VkDeviceMemory mem,VkDeviceSize,VkDeviceSize,VkMemoryMapFlags,void** out){
        *out=active->memData.at(mem).data();return VK_SUCCESS;
    }
    static VKAPI_ATTR void VKAPI_CALL UnmapMemory(VkDevice,VkDeviceMemory){}
    static VKAPI_ATTR void VKAPI_CALL CmdPipelineBarrier(VkCommandBuffer,VkPipelineStageFlags ss,VkPipelineStageFlags ds,
                                                         VkDependencyFlags,uint32_t mn,const VkMemoryBarrier* mb,
                                                         uint32_t,const VkBufferMemoryBarrier*,uint32_t,const VkImageMemoryBarrier*){
        if(mn&&mb)active->barriers.push_back({ss,ds,mb[0].srcAccessMask,mb[0].dstAccessMask});
    }
    static VKAPI_ATTR void VKAPI_CALL copyBuffer(VkCommandBuffer,VkBuffer src,VkBuffer dst,uint32_t n,const VkBufferCopy* r){
        auto& m=*active;
        auto& sb=m.memData.at(m.bufMem.at(src));
        auto& db=m.memData.at(m.bufMem.at(dst));
        for(uint32_t i=0;i<n;++i){
            std::memcpy(db.data()+r[i].dstOffset,sb.data()+r[i].srcOffset,size_t(r[i].size));
            m.copies.push_back({src,dst,r[i].srcOffset,r[i].dstOffset,r[i].size});
        }
    }
    static VKAPI_ATTR VkResult VKAPI_CALL flushRanges(VkDevice,uint32_t n,const VkMappedMemoryRange* r){
        for(uint32_t i=0;i<n;++i)active->flushes.push_back({r[i].memory,r[i].offset,r[i].size});
        return VK_SUCCESS;
    }
    static VKAPI_ATTR VkResult VKAPI_CALL createAS(VkDevice,const VkAccelerationStructureCreateInfoKHR*,const VkAllocationCallbacks*,VkAccelerationStructureKHR* out){
        auto& m=*active;
        *out=reinterpret_cast<VkAccelerationStructureKHR>(uintptr_t(m.nextId++));
        m.asAddrs[*out]=0x100000+uintptr_t(*out)*0x100;
        ++m.liveLevels;
        return VK_SUCCESS;
    }
    static VKAPI_ATTR void VKAPI_CALL destroyAS(VkDevice,VkAccelerationStructureKHR h,const VkAllocationCallbacks*){
        auto& m=*active;
        m.asAddrs.erase(h);--m.liveLevels;
    }
    static VKAPI_ATTR void VKAPI_CALL buildSizes(VkDevice,VkAccelerationStructureBuildTypeKHR,const VkAccelerationStructureBuildGeometryInfoKHR* info,
                                                 const uint32_t* counts,VkAccelerationStructureBuildSizesInfoKHR* out){
        VkDeviceSize n=0;
        for(uint32_t i=0;i<info->geometryCount;++i)n+=counts[i];
        out->accelerationStructureSize=std::max<VkDeviceSize>(256,n*128);
        out->buildScratchSize=std::max<VkDeviceSize>(256,n*64);
    }
    static VKAPI_ATTR VkDeviceAddress VKAPI_CALL asAddress(VkDevice,const VkAccelerationStructureDeviceAddressInfoKHR* info){
        return active->asAddrs.at(info->accelerationStructure);
    }
    static VKAPI_ATTR VkDeviceAddress VKAPI_CALL bufAddress(VkDevice,const VkBufferDeviceAddressInfo* info){
        return VkDeviceAddress(uintptr_t(info->buffer))*0x1000000ull;
    }
    static VKAPI_ATTR void VKAPI_CALL buildAS(VkCommandBuffer,uint32_t n,const VkAccelerationStructureBuildGeometryInfoKHR* infos,
                                              const VkAccelerationStructureBuildRangeInfoKHR* const* ranges){
        for(uint32_t i=0;i<n;++i){
            BuildRec rec{};
            rec.type=infos[i].type;rec.flags=infos[i].flags;rec.dst=infos[i].dstAccelerationStructure;
            rec.scratch=infos[i].scratchData.deviceAddress;rec.geometries=infos[i].geometryCount;
            for(uint32_t g=0;g<rec.geometries&&g<2;++g){
                rec.counts[g]=ranges[i][g].primitiveCount;
                rec.geoFlags[g]=infos[i].pGeometries[g].flags;
            }
            active->builds.push_back(rec);
        }
    }
    void clearLog(){copies.clear();barriers.clear();builds.clear();flushes.clear();}
    explicit StaticSceneMock(bool coherentStaging=true){
        active=this;
        memory.memoryHeapCount=1;
        memory.memoryHeaps[0]={64*nlvk::static_world::MiB,VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
        memory.memoryTypeCount=2;
        memory.memoryTypes[0].propertyFlags=VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        memory.memoryTypes[1].propertyFlags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|(coherentStaging?VK_MEMORY_PROPERTY_HOST_COHERENT_BIT:0);
        rayQuery.ready=true;
        rayQuery.maxPrimitives=10000;rayQuery.maxGeometry=2;rayQuery.maxInstance=1024;rayQuery.scratchAlignment=128;
        rayQuery.CreateAccelerationStructureKHR=createAS;
        rayQuery.DestroyAccelerationStructureKHR=destroyAS;
        rayQuery.GetAccelerationStructureBuildSizesKHR=buildSizes;
        rayQuery.GetAccelerationStructureDeviceAddressKHR=asAddress;
        rayQuery.CmdBuildAccelerationStructuresKHR=buildAS;
        rayQuery.GetBufferDeviceAddress=bufAddress;
        rayQuery.CmdCopyBuffer=copyBuffer;
        rayQuery.FlushMappedMemoryRanges=flushRanges;
        auto& l=rayQuery.limits;
        l.maxMemoryAllocationCount=64;l.maxStorageBufferRange=4*1024*1024;
        l.maxBoundDescriptorSets=1;
        l.maxDescriptorSetStorageBuffers=l.maxPerStageDescriptorStorageBuffers=l.maxPerStageResources=8;
        l.maxComputeWorkGroupSize[0]=l.maxComputeWorkGroupInvocations=64;
        l.maxComputeWorkGroupCount[0]=512;
        l.nonCoherentAtomSize=64;
    }
};

static void staticWorldIncremental(){
    namespace sw=nlvk::static_world;
    using namespace NorthlightGI;
    const auto cb=reinterpret_cast<VkCommandBuffer>(uintptr_t(0x200));
    const std::array<float,9> id={1,0,0, 0,1,0, 0,0,1};

    auto makeScene=[](bool solid,bool cutout){
        auto s=std::make_shared<WorldScene>();
        s->sourceIdentity=1;
        s->vertices.push_back({{0,0,0},{0,0,1}});
        s->vertices.push_back({{1,0,0},{0,0,1}});
        s->vertices.push_back({{0,1,0},{0,0,1}});
        s->materials.resize(2);
        s->materials[1].width=s->materials[1].height=1;
        s->materials[1].rgba={255,255,255,0}; // Cutout
        if(solid)s->triangles.push_back({0,1,2,0});
        if(cutout)s->triangles.push_back({2,1,0,1});
        return s;
    };
    auto mixedModel=makeScene(true,true);
    auto terrainModel=makeScene(true,false);
    auto cutoutModel=makeScene(false,true);
    const std::string hMixed(64,'1'),hTerrain(64,'2'),hCutout(64,'3');
    std::map<std::string,std::shared_ptr<WorldScene>> store={
        {hMixed+".fgs",mixedModel},{hTerrain+".fgs",terrainModel},{hCutout+".fgs",cutoutModel}
    };
    unsigned reads=0;
    sw::Sources sources{};
    sources.provider=[&](const std::string& p,std::string&,const AllocationAdmission&){++reads;return store.at(p);};
    sources.revision=[&](const std::string& p){return store.at(p)->sourceIdentity;};

    // Non-coherent staging tests atom-aligned flush and full record() barrier ordering.
    StaticSceneMock mock(false);
    nlvk::GpuStaticWorldScene<StaticSceneMock> scene(mock);
    StaticSelection sel{};
    // Model 1: repeated transformed placements + duplicate (category, uid) that must deduplicate.
    auto& m1=sel.models.emplace_back();
    m1.hash=hMixed;m1.path=hMixed+".fgs";
    m1.placements.push_back({100,1,{},{},{10,20,30},{2,0,0, 0,3,0, 0,0,4}});
    m1.placements.push_back({100,1,{},{},{99,99,99},id}); // Duplicate (category=1, uid=100) ignored.
    m1.placements.push_back({101,1,{},{},{-5,6,-7},{0,-1,0, 1,0,0, 0,0,1}});
    // Duplicate model entry in selection coalesces to the same BLAS.
    auto& m1dup=sel.models.emplace_back();
    m1dup.hash=hMixed;m1dup.path=hMixed+".fgs";
    m1dup.placements.push_back({102,2,{},{},{1,2,3},id});
    // Terrain model (partial terrain placement).
    auto& m2=sel.models.emplace_back();
    m2.hash=hTerrain;m2.path=hTerrain+".fgs";
    m2.placements.push_back({200,0,{},{},{0,0,0},id});

    // Singular transform must be rejected cleanly before GPU allocations.
    sel.models[0].placements[0].matrix={1,0,0, 0,0,0, 0,0,1};
    const sw::Bounds b1{{-100,-100,-50},{100,100,100}};
    sw::Request<StaticSelection> req{"Northrend",b1,1,sel,true,sources};
    CHECK(!scene.prepare(req)&&mock.liveBuffers==0&&mock.liveLevels==0);
    sel.models[0].placements[0].matrix={2,0,0, 0,3,0, 0,0,4};

    auto t1=scene.prepare(req);
    CHECK(t1&&t1.blasBuilds==2&&t1.blasReuses==0&&t1.instances==4&&t1.topBuilt&&!t1.reused);
    CHECK(!scene.record(cb));
    // Verify non-coherent flushes were atom-aligned to 64 bytes.
    CHECK(!mock.flushes.empty());
    for(const auto& f:mock.flushes)CHECK(f.offset%64==0&&(f.size==VK_WHOLE_SIZE||f.size%64==0));
    // Verify 2 BLAS builds (mixed has 2 geometries: opaque + non-opaque; terrain has 1 opaque) + 1 fast-build TLAS.
    CHECK(mock.builds.size()==3);
    CHECK(mock.builds[0].type==VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR&&mock.builds[0].geometries==2);
    CHECK((mock.builds[0].geoFlags[0]&VK_GEOMETRY_OPAQUE_BIT_KHR)!=0&&mock.builds[0].geoFlags[1]==0);
    CHECK(mock.builds[1].type==VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR&&mock.builds[1].geometries==1);
    CHECK(mock.builds[2].type==VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR&&
          (mock.builds[2].flags&VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR)!=0&&
          mock.builds[2].counts[0]==4);
    // Barriers: transfer->build/compute, BLAS0->BLAS1 scratch, BLAS->TLAS, TLAS->compute.
    CHECK(mock.barriers.size()==4);
    CHECK(mock.barriers[0].srcStage==VK_PIPELINE_STAGE_TRANSFER_BIT);
    CHECK(mock.barriers[1].srcStage==VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR&&
          mock.barriers[1].dstStage==VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR);
    CHECK(mock.barriers[2].srcStage==VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR&&
          mock.barriers[2].dstStage==VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR);
    CHECK(mock.barriers[3].dstStage==VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    // Verify staged Placement and Instance records copied to device-local buffer.
    const auto& instBuf=mock.memData.at(mock.bufMem.at(t1.pending->placements.buffer));
    const auto* pls=reinterpret_cast<const sw::Placement*>(instBuf.data()+t1.pending->placements.offset);
    const auto* insts=reinterpret_cast<const sw::Instance*>(instBuf.data()+t1.pending->placements.offset+t1.pending->placements.range);
    CHECK(pls[0].solidCount==1&&pls[0].cutoutCount==1&&pls[0].categoryMask==(1u<<1)&&pls[0].page==0);
    CHECK(pls[3].solidCount==1&&pls[3].cutoutCount==0&&pls[3].categoryMask==(1u<<0));
    CHECK(insts[0].instanceCustomIndex==0&&insts[0].transform.matrix[0][0]==2&&insts[0].transform.matrix[0][3]==10&&
          insts[0].transform.matrix[1][1]==3&&insts[0].transform.matrix[1][3]==20&&insts[0].transform.matrix[2][3]==30);
    CHECK(insts[1].instanceCustomIndex==1&&insts[1].transform.matrix[0][1]==-1&&insts[1].transform.matrix[1][0]==1&&
          insts[1].transform.matrix[0][3]==-5);
    CHECK(insts[2].instanceCustomIndex==2&&insts[2].accelerationStructureReference==insts[0].accelerationStructureReference);
    CHECK(scene.complete(t1,VK_SUCCESS));
    auto lease1=scene.acquire(t1.generation);
    CHECK(lease1&&lease1->generation==t1.generation);

    // Unchanged scene must reuse published generation with zero allocations or GPU commands.
    mock.clearLog();
    const unsigned readsBeforeReuse=reads;
    auto tReuse=scene.prepare(req);
    CHECK(tReuse&&tReuse.reused&&tReuse.generation==t1.generation&&tReuse.blasBuilds==0&&tReuse.blasReuses==2&&!tReuse.topBuilt);
    CHECK(!scene.record(cb)&&mock.copies.empty()&&mock.builds.empty()&&mock.barriers.empty()&&mock.flushes.empty());
    CHECK(!scene.complete(t1,VK_SUCCESS));
    CHECK(scene.complete(tReuse,VK_SUCCESS)&&reads==readsBeforeReuse);

    // Changed transform on repeated model + new cutout-only model, completed as superseded (publish=false):
    // warms cache for cutoutModel without publishing stale bounds.
    mock.clearLog();
    StaticSelection sel2=sel;
    auto& m3=sel2.models.emplace_back();
    m3.hash=hCutout;m3.path=hCutout+".fgs";
    m3.placements.push_back({300,3,{},{},{4,5,6},id});
    sw::Request<StaticSelection> req2{"Northrend",{{-50,-50,-50},{150,150,100}},2,sel2,true,sources};
    auto tSup=scene.prepare(req2);
    CHECK(tSup&&tSup.blasBuilds==1&&tSup.blasReuses==2&&tSup.instances==5&&tSup.topBuilt&&!tSup.reused);
    CHECK(!scene.record(cb)&&mock.builds.size()==2);
    CHECK(mock.builds[0].type==VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR&&mock.builds[0].geometries==1&&mock.builds[0].geoFlags[0]==0);
    // Complete with publish=false (superseded while in flight).
    CHECK(!scene.complete(tSup,VK_SUCCESS,false));
    CHECK(scene.acquire()==lease1); // Published scene unchanged.

    // Next build using cutoutModel must reuse the warmed BLAS (0 BLAS builds, only TLAS).
    mock.clearLog();
    const unsigned readsBeforeWarm=reads;
    req2.revision=3;
    auto tWarm=scene.prepare(req2);
    CHECK(tWarm&&tWarm.blasBuilds==0&&tWarm.blasReuses==3&&tWarm.topBuilt&&!tWarm.reused);
    CHECK(!scene.record(cb)&&mock.builds.size()==1&&mock.builds[0].type==VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR);
    CHECK(scene.complete(tWarm,VK_SUCCESS)&&reads==readsBeforeWarm);
    CHECK(scene.acquire()->revision==3&&lease1->revision==1);

    lease1.reset();
    CHECK(scene.drain()&&!mock.liveBuffers&&!mock.liveMemories&&!mock.liveLevels&&!scene.budget().used);
}

struct ProbeQueueDevice:StaticDevice {
    static inline unsigned liveObjects=0,submits=0,waits=0,resets=0,idles=0;
    static inline VkResult submitStatus=VK_SUCCESS;
    static inline std::atomic<VkResult> waitStatus{VK_SUCCESS};
    static inline std::string_view failCall;             // the function that fails, by name
    static inline std::function<void()> duringSubmit;    // runs inside QueueSubmit
    static inline std::atomic<bool> outstanding{false};  // submitted work no fence or idle wait has confirmed
    static inline bool freedEarly=false;                 // something was destroyed while work was outstanding
    static inline std::vector<VkAccelerationStructureKHR> freedLevels;
    static inline float light=0;                         // what every answer holds, 0 leaves the readback empty
    static inline VkQueue lastSubmittedQueue=VK_NULL_HANDLE;
    static inline std::map<VkDeviceMemory,std::vector<std::byte>> storage;
    static inline std::map<VkBuffer,VkDeviceMemory> bound;
    static inline VkBuffer requests=VK_NULL_HANDLE,readback=VK_NULL_HANDLE;
    VkResult (*setDeviceLoaderData)(VkDevice,void*)=loaderData;

    static VkResult attempt(std::string_view call){return call==failCall?VK_ERROR_OUT_OF_HOST_MEMORY:VK_SUCCESS;}
    static void freeing(){freedEarly|=outstanding.load();}
    template<class Queue> static std::mutex& registration(Queue& queue){return queue.queueMutex_;}
    static VKAPI_ATTR VkResult VKAPI_CALL loaderData(VkDevice,void*){return attempt("loaderData");}
    static VKAPI_ATTR VkResult VKAPI_CALL CreateBuffer(VkDevice d,const VkBufferCreateInfo* info,const VkAllocationCallbacks* a,VkBuffer* out){
        const auto result=attempt("CreateBuffer");
        return result==VK_SUCCESS?StaticDevice::CreateBuffer(d,info,a,out):result;
    }
    static VKAPI_ATTR void VKAPI_CALL DestroyBuffer(VkDevice d,VkBuffer b,const VkAllocationCallbacks* a){
        freeing();bound.erase(b);StaticDevice::DestroyBuffer(d,b,a);
    }
    static VKAPI_ATTR VkResult VKAPI_CALL AllocateMemory(VkDevice d,const VkMemoryAllocateInfo* info,const VkAllocationCallbacks* a,VkDeviceMemory* out){
        auto result=attempt("AllocateMemory");
        if(result==VK_SUCCESS)result=StaticDevice::AllocateMemory(d,info,a,out);
        if(result==VK_SUCCESS)storage[*out].resize(size_t(info->allocationSize));
        return result;
    }
    static VKAPI_ATTR void VKAPI_CALL FreeMemory(VkDevice d,VkDeviceMemory m,const VkAllocationCallbacks* a){
        freeing();storage.erase(m);StaticDevice::FreeMemory(d,m,a);
    }
    static VKAPI_ATTR VkResult VKAPI_CALL BindBufferMemory(VkDevice,VkBuffer b,VkDeviceMemory m,VkDeviceSize){
        const auto result=attempt("BindBufferMemory");
        if(result==VK_SUCCESS)bound[b]=m;
        return result;
    }
    static VKAPI_ATTR VkResult VKAPI_CALL MapMemory(VkDevice,VkDeviceMemory m,VkDeviceSize,VkDeviceSize,VkMemoryMapFlags,void** out){
        *out=storage.at(m).data();return attempt("MapMemory");
    }
    static VKAPI_ATTR void VKAPI_CALL freeLevel(VkDevice d,VkAccelerationStructureKHR h,const VkAllocationCallbacks* a){
        freeing();freedLevels.push_back(h);destroyLevel(d,h,a);
    }
    static VKAPI_ATTR void VKAPI_CALL copyRecorded(VkCommandBuffer cb,VkBuffer src,VkBuffer dst,uint32_t count,const VkBufferCopy* regions){
        if(failCall=="SceneRecordAllocation")throw std::bad_alloc{};
        readback=dst;copyBuffer(cb,src,dst,count,regions);
    }
    // Answer every probe with the same light in all coefficients.
    static void solve(){
        namespace gp=nlvk::gpu_probe;
        if(!light||!bound.count(requests)||!bound.count(readback))return;
        const auto* in=storage.at(bound.at(requests)).data();
        auto& out=storage.at(bound.at(readback));
        gp::Header h{};std::memcpy(&h,in,sizeof h);
        in+=sizeof h+h.points*sizeof(gp::Point);
        const size_t step=gp::stride(h.sectors!=0);
        for(size_t at=0;at+step<=out.size();at+=step,in+=sizeof(gp::Request)){
            gp::Request request{};std::memcpy(&request,in,sizeof request);
            gp::Result result{};
            result.key=request.key;result.samples=h.rays;result.valid=1;result.sectors=h.sectors;
            for(auto& m:result.moments)m={h.upReach.w,h.upReach.w*h.upReach.w,0,0};
            for(auto& c:result.coefficients)c={light,light,light,0};
            std::memcpy(out.data()+at,&result,sizeof result);
        }
    }
    static VKAPI_ATTR VkResult VKAPI_CALL CreateDescriptorSetLayout(VkDevice,const VkDescriptorSetLayoutCreateInfo*,const VkAllocationCallbacks*,VkDescriptorSetLayout* out){
        if(const auto failed=attempt("CreateDescriptorSetLayout");failed!=VK_SUCCESS)return failed;
        ++liveObjects;*out=reinterpret_cast<VkDescriptorSetLayout>(uintptr_t(liveObjects));return VK_SUCCESS;
    }
    static VKAPI_ATTR void VKAPI_CALL DestroyDescriptorSetLayout(VkDevice,VkDescriptorSetLayout h,const VkAllocationCallbacks*){if(h){freeing();--liveObjects;}}
    static VKAPI_ATTR VkResult VKAPI_CALL CreateDescriptorPool(VkDevice,const VkDescriptorPoolCreateInfo*,const VkAllocationCallbacks*,VkDescriptorPool* out){
        if(const auto failed=attempt("CreateDescriptorPool");failed!=VK_SUCCESS)return failed;
        ++liveObjects;*out=reinterpret_cast<VkDescriptorPool>(uintptr_t(liveObjects));return VK_SUCCESS;
    }
    static VKAPI_ATTR void VKAPI_CALL DestroyDescriptorPool(VkDevice,VkDescriptorPool h,const VkAllocationCallbacks*){if(h){freeing();--liveObjects;}}
    static VKAPI_ATTR VkResult VKAPI_CALL AllocateDescriptorSets(VkDevice,const VkDescriptorSetAllocateInfo*,VkDescriptorSet* out){
        *out=reinterpret_cast<VkDescriptorSet>(uintptr_t(1));return attempt("AllocateDescriptorSets");
    }
    static VKAPI_ATTR void VKAPI_CALL UpdateDescriptorSets(VkDevice,uint32_t count,const VkWriteDescriptorSet* writes,uint32_t,const VkCopyDescriptorSet*){
        for(uint32_t i=0;i<count;++i)if(writes[i].dstBinding==6)requests=writes[i].pBufferInfo->buffer;
    }
    static VKAPI_ATTR VkResult VKAPI_CALL CreatePipelineLayout(VkDevice,const VkPipelineLayoutCreateInfo*,const VkAllocationCallbacks*,VkPipelineLayout* out){
        if(const auto failed=attempt("CreatePipelineLayout");failed!=VK_SUCCESS)return failed;
        ++liveObjects;*out=reinterpret_cast<VkPipelineLayout>(uintptr_t(liveObjects));return VK_SUCCESS;
    }
    static VKAPI_ATTR void VKAPI_CALL DestroyPipelineLayout(VkDevice,VkPipelineLayout h,const VkAllocationCallbacks*){if(h){freeing();--liveObjects;}}
    static VKAPI_ATTR VkResult VKAPI_CALL CreateShaderModule(VkDevice,const VkShaderModuleCreateInfo*,const VkAllocationCallbacks*,VkShaderModule* out){
        if(const auto failed=attempt("CreateShaderModule");failed!=VK_SUCCESS)return failed;
        ++liveObjects;*out=reinterpret_cast<VkShaderModule>(uintptr_t(liveObjects));return VK_SUCCESS;
    }
    static VKAPI_ATTR void VKAPI_CALL DestroyShaderModule(VkDevice,VkShaderModule h,const VkAllocationCallbacks*){if(h){freeing();--liveObjects;}}
    static VKAPI_ATTR VkResult VKAPI_CALL CreateComputePipelines(VkDevice,VkPipelineCache,uint32_t,const VkComputePipelineCreateInfo*,const VkAllocationCallbacks*,VkPipeline* out){
        *out=VK_NULL_HANDLE;
        if(const auto failed=attempt("CreateComputePipelines");failed!=VK_SUCCESS)return failed;
        ++liveObjects;*out=reinterpret_cast<VkPipeline>(uintptr_t(liveObjects));return VK_SUCCESS;
    }
    static VKAPI_ATTR void VKAPI_CALL DestroyPipeline(VkDevice,VkPipeline h,const VkAllocationCallbacks*){if(h){freeing();--liveObjects;}}
    static VKAPI_ATTR VkResult VKAPI_CALL CreateCommandPool(VkDevice,const VkCommandPoolCreateInfo*,const VkAllocationCallbacks*,VkCommandPool* out){
        if(const auto failed=attempt("CreateCommandPool");failed!=VK_SUCCESS)return failed;
        ++liveObjects;*out=reinterpret_cast<VkCommandPool>(uintptr_t(liveObjects));return VK_SUCCESS;
    }
    static VKAPI_ATTR void VKAPI_CALL DestroyCommandPool(VkDevice,VkCommandPool h,const VkAllocationCallbacks*){if(h){freeing();--liveObjects;}}
    static VKAPI_ATTR VkResult VKAPI_CALL AllocateCommandBuffers(VkDevice,const VkCommandBufferAllocateInfo*,VkCommandBuffer* out){
        *out=reinterpret_cast<VkCommandBuffer>(uintptr_t(1));return attempt("AllocateCommandBuffers");
    }
    static VKAPI_ATTR VkResult VKAPI_CALL BeginCommandBuffer(VkCommandBuffer,const VkCommandBufferBeginInfo*){return attempt("BeginCommandBuffer");}
    static VKAPI_ATTR VkResult VKAPI_CALL EndCommandBuffer(VkCommandBuffer){return attempt("EndCommandBuffer");}
    static VKAPI_ATTR void VKAPI_CALL CmdBindPipeline(VkCommandBuffer,VkPipelineBindPoint,VkPipeline){}
    static VKAPI_ATTR void VKAPI_CALL CmdBindDescriptorSets(VkCommandBuffer,VkPipelineBindPoint,VkPipelineLayout,uint32_t,uint32_t,const VkDescriptorSet*,uint32_t,const uint32_t*){}
    static VKAPI_ATTR void VKAPI_CALL CmdDispatch(VkCommandBuffer,uint32_t,uint32_t,uint32_t){}
    static VKAPI_ATTR VkResult VKAPI_CALL CreateFence(VkDevice,const VkFenceCreateInfo*,const VkAllocationCallbacks*,VkFence* out){
        if(const auto failed=attempt("CreateFence");failed!=VK_SUCCESS)return failed;
        ++liveObjects;*out=reinterpret_cast<VkFence>(uintptr_t(liveObjects));return VK_SUCCESS;
    }
    static VKAPI_ATTR void VKAPI_CALL DestroyFence(VkDevice,VkFence h,const VkAllocationCallbacks*){if(h){freeing();--liveObjects;}}
    static VKAPI_ATTR VkResult VKAPI_CALL WaitForFences(VkDevice,uint32_t,const VkFence*,VkBool32,uint64_t){
        ++waits;
        const VkResult result=waitStatus;
        if(result==VK_SUCCESS||result==VK_ERROR_DEVICE_LOST)outstanding=false;
        return result;
    }
    static VKAPI_ATTR VkResult VKAPI_CALL ResetFences(VkDevice,uint32_t,const VkFence*){++resets;return attempt("ResetFences");}
    static VKAPI_ATTR VkResult VKAPI_CALL QueueSubmit(VkQueue q,uint32_t,const VkSubmitInfo*,VkFence){
        ++submits;lastSubmittedQueue=q;
        if(duringSubmit)duringSubmit();
        if(submitStatus==VK_SUCCESS){outstanding=true;solve();}
        return submitStatus;
    }
    static VKAPI_ATTR VkResult VKAPI_CALL DeviceWaitIdle(VkDevice){++idles;outstanding=false;return VK_SUCCESS;}
    static VKAPI_ATTR VkResult VKAPI_CALL InvalidateMappedMemoryRanges(VkDevice,uint32_t,const VkMappedMemoryRange*){return attempt("InvalidateMappedMemoryRanges");}

    ProbeQueueDevice(){
        handle=reinterpret_cast<VkDevice>(uintptr_t(1));
        liveObjects=submits=waits=resets=idles=0;
        submitStatus=waitStatus=VK_SUCCESS;
        failCall={};duringSubmit={};freedLevels.clear();outstanding=freedEarly=false;light=0;
        requests=readback=VK_NULL_HANDLE;
        lastSubmittedQueue=VK_NULL_HANDLE;
        rayQuery.DestroyAccelerationStructureKHR=freeLevel;
        rayQuery.CmdCopyBuffer=copyRecorded;
        rayQuery.queueFamily=0;
        rayQuery.limits.minStorageBufferOffsetAlignment=16;
        rayQuery.limits.maxComputeSharedMemorySize=32768;
    }
};

static void gpuProbeDispatchAndQueue(){
    namespace sw=nlvk::static_world;
    using namespace NorthlightGI;
    using Scene=nlvk::GpuStaticWorldScene<ProbeQueueDevice>;
    using Dispatch=nlvk::GpuProbeDispatch<ProbeQueueDevice>;
    using Queue=nlvk::GpuProbeQueue<ProbeQueueDevice>;
    constexpr uint32_t kFakeSpv[4]={0x07230203u,0x00010400u,0,1};

    ProbeQueueDevice dev;
    Lighting light{};light.sunDirection={0,0,1};light.sunIrradiance={1,1,1};light.maxDistance=32.f;
    const auto prepared=prepareLighting(light);
    std::vector<nlvk::gpu_probe::Input> probes={
        {{0,0,1},1},{{4,0,1},2},{{8,0,1},3},{{12,0,1},4}
    };
    std::vector<ProbeGridKey> keys={{0,0,0},{1,0,0},{2,0,0},{3,0,0}};

    // 1. Allocation, budget cap, tail reduction and drain in GpuProbeDispatch.
    {
        Scene scene(dev);
        Dispatch dispatch(dev,scene);
        const VkDeviceSize savedCap=scene.budget().cap;
        scene.budget().cap=0;
        CHECK(dispatch.prepare(kFakeSpv,sizeof kFakeSpv,prepared,probes,32,false)==0);
        scene.budget().cap=savedCap;
        CHECK(dispatch.prepare(kFakeSpv,sizeof kFakeSpv,prepared,probes,5,false)==0);   // rays < 6 refused
        const uint32_t fit=dispatch.prepare(kFakeSpv,sizeof kFakeSpv,prepared,probes,32,false);
        CHECK(fit==4&&scene.budget().used>0);
        dispatch.discard();
        CHECK(scene.budget().used==0);
        // Tight budget reduces batch size to a smaller prefix rather than exceeding cap.
        const VkDeviceSize step=nlvk::gpu_probe::stride(false);
        const VkDeviceSize fixed=sizeof(nlvk::gpu_probe::Header);
        scene.budget().cap=fixed+2*(sizeof(nlvk::gpu_probe::Request)+2*step)+16;
        const uint32_t reduced=dispatch.prepare(kFakeSpv,sizeof kFakeSpv,prepared,probes,32,false);
        CHECK(reduced>=1&&reduced<=2&&scene.budget().used<=scene.budget().cap);
        dispatch.drain();
        CHECK(scene.budget().used==0);
    }
    CHECK(ProbeQueueDevice::liveObjects==0&&IndexDevice::empty());

    // Build a tiny static selection for GpuProbeQueue scheduling/cancellation/failure tests.
    auto quad=std::make_shared<WorldScene>();
    quad->materials.emplace_back();
    quad->vertices={{{-4,-4,0},{0,0,1},0,0},{{4,-4,0},{0,0,1},1,0},{{4,4,0},{0,0,1},1,1}};
    quad->triangles={{0,1,2,0}};
    sw::Sources sources{};
    sources.provider=[&](const std::string&,std::string&,const AllocationAdmission&){return quad;};
    sources.revision=[](const std::string&){return 1;};
    StaticSelection sel{};
    auto& m=sel.models.emplace_back();
    m.hash=std::string(64,'a');m.path=m.hash+".fgs";
    m.placements.push_back({1,1,{-4,-4,-1},{4,4,1},{},{1,0,0,0,1,0,0,0,1}});

    const auto makeReq=[&](Scene& scene,uint64_t rev,sw::Ticket& ticket){
        sw::Request<StaticSelection> sr{"QueueMap",{{-10,-10,-10},{10,10,10}},rev,sel,true,sources};
        ticket=scene.prepare(sr);
        CHECK(ticket);
        Queue::BatchRequest r{};
        r.deviceGeneration=1;r.map="QueueMap";r.geometryRevision=rev;r.pass=rev;
        r.lighting=&prepared;r.inputs=probes;r.keys=keys;r.rays=32;r.reach=32.f;
        r.hasBuild=true;r.sceneTicket=ticket;
        r.shaderCode=kFakeSpv;r.shaderBytes=sizeof kFakeSpv;
        return r;
    };

    // 2. Queue registration, cancellation before claim, cancellation after claim, and shutdown.
    {
        Scene scene(dev);
        Queue queue;
        const auto q0=reinterpret_cast<VkQueue>(uintptr_t(0x10));
        const auto q1=reinterpret_cast<VkQueue>(uintptr_t(0x20));
        CHECK(!queue.usable(&dev));
        queue.addQueue(&dev,q0,1);                 // wrong queue family ignored
        CHECK(!queue.usable(&dev));
        queue.addQueue(&dev,q0,0);
        CHECK(queue.usable(&dev));

        // Cancel before claim: immediately returns to Idle without submitting or publishing.
        sw::Ticket t1{};
        uint32_t accepted=0;std::string err;
        CHECK(queue.enqueue(&dev,scene,makeReq(scene,1,t1),accepted,err)&&accepted==4);
        CHECK(queue.state()==Queue::State::Ready);
        CHECK(queue.cancel(&dev,scene));
        CHECK(queue.state()==Queue::State::Idle&&!scene.acquire());
        CHECK(ProbeQueueDevice::submits==0);

        // Submit hook ignores failed game submit and unregistered queue, then claims on q0.
        sw::Ticket t2{};
        CHECK(queue.enqueue(&dev,scene,makeReq(scene,2,t2),accepted,err)&&accepted==4);
        queue.onSubmit(&dev,q0,VK_ERROR_OUT_OF_HOST_MEMORY);
        queue.onSubmit(&dev,q1,VK_SUCCESS);
        CHECK(queue.state()==Queue::State::Ready&&ProbeQueueDevice::submits==0);
        queue.onSubmit(&dev,q0,VK_SUCCESS);
        CHECK(queue.state()==Queue::State::Pending&&ProbeQueueDevice::submits==1&&ProbeQueueDevice::lastSubmittedQueue==q0);
        const auto beforeWait=std::chrono::steady_clock::now();
        queue.waitBriefly(std::chrono::milliseconds(5));
        CHECK(std::chrono::steady_clock::now()-beforeWait>=std::chrono::milliseconds(4));

        // Cancel after claim: detaches ticket, stays alive while fence returns VK_TIMEOUT, then frees on VK_SUCCESS without publishing.
        CHECK(!queue.cancel(&dev,scene));
        ProbeQueueDevice::waitStatus=VK_TIMEOUT;
        CHECK(queue.poll(&dev,scene,100).status==Queue::PollResult::Status::Waiting);
        ProbeQueueDevice::waitStatus=VK_SUCCESS;
        CHECK(queue.poll(&dev,scene,200).status==Queue::PollResult::Status::Detached);
        CHECK(queue.state()==Queue::State::Idle&&!scene.acquire());

        // Submit failure (device lost) permanently faults the queue and refuses further enqueues.
        sw::Ticket t3{};
        CHECK(queue.enqueue(&dev,scene,makeReq(scene,3,t3),accepted,err));
        ProbeQueueDevice::submitStatus=VK_ERROR_DEVICE_LOST;
        queue.onSubmit(&dev,q0,VK_SUCCESS);
        CHECK(queue.faulted()&&queue.deviceLost());
        auto failed=queue.poll(&dev,scene,300);
        CHECK(failed.status==Queue::PollResult::Status::Failed&&failed.permanentFault);
        sw::Ticket t4{};
        CHECK(!queue.enqueue(&dev,scene,makeReq(scene,4,t4),accepted,err));

        const auto totals=queue.drain(&dev,&scene);
        CHECK(totals.builds==1&&totals.submitted==1&&totals.answered==1&&totals.discarded==1);
        scene.drain();
    }
    CHECK(ProbeQueueDevice::liveObjects==0&&IndexDevice::empty());

    using Status=Queue::PollResult::Status;
    const auto q0=reinterpret_cast<VkQueue>(uintptr_t(0x10));
    const auto q1=reinterpret_cast<VkQueue>(uintptr_t(0x20));

    // 3. Every setup call that can fail. Nothing is submitted, leaked or left pending.
    struct SetupFailure {const char* call;bool permanent;};
    for(const auto& failure:{SetupFailure{"CreateCommandPool",true},{"AllocateCommandBuffers",true},{"loaderData",true},{"CreateFence",true},
                             {"BeginCommandBuffer",true},{"EndCommandBuffer",true},{"SceneRecordAllocation",false},
                             {"CreateDescriptorSetLayout",false},{"CreateDescriptorPool",false},{"AllocateDescriptorSets",false},
                             {"CreatePipelineLayout",false},{"CreateShaderModule",false},{"CreateComputePipelines",false},
                             {"CreateBuffer",false},{"AllocateMemory",false},{"BindBufferMemory",false},{"MapMemory",false}}){
        ProbeQueueDevice broken;
        Scene scene(broken);
        Queue queue;
        queue.addQueue(&broken,q0,0);
        sw::Ticket ticket{};
        uint32_t accepted=0;std::string err;
        auto request=makeReq(scene,1,ticket);
        ProbeQueueDevice::failCall=failure.call;
        bool queued=false;
        try{queued=queue.enqueue(&broken,scene,std::move(request),accepted,err);}
        catch(const std::bad_alloc&){CHECK(false);}
        ProbeQueueDevice::failCall={};
        if(queued||err.empty()||queue.faulted()!=failure.permanent){std::printf("setup failure: %s\n",failure.call);CHECK(false);}
        CHECK(queue.state()==Queue::State::Idle&&!scene.acquire());
        queue.onSubmit(&broken,q0,VK_SUCCESS);
        CHECK(!ProbeQueueDevice::submits);
        if(!failure.permanent){   // a later scene gets another chance
            CHECK(queue.enqueue(&broken,scene,makeReq(scene,2,ticket),accepted,err)&&accepted==4);
            CHECK(queue.cancel(&broken,scene));
        }
        queue.drain(&broken,&scene);
        CHECK(scene.drain()&&!scene.budget().used);
        CHECK(ProbeQueueDevice::liveObjects==0&&IndexDevice::empty());
    }

    // 4. Failures after the hook claimed the batch. Only confirmed or idle work is freed.
    enum class After {Submit,SubmitLost,Fence,FenceLost,Invalidate,Empty};
    for(const auto after:{After::Submit,After::SubmitLost,After::Fence,After::FenceLost,After::Invalidate,After::Empty}){
        ProbeQueueDevice broken;
        if(after==After::Invalidate)broken.memory.memoryTypes[1].propertyFlags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
        ProbeQueueDevice::light=after==After::Empty?0.f:7.f;
        Scene scene(broken);
        Queue queue;
        queue.addQueue(&broken,q0,0);
        sw::Ticket ticket{};
        uint32_t accepted=0;std::string err;
        CHECK(queue.enqueue(&broken,scene,makeReq(scene,1,ticket),accepted,err));
        if(after==After::Submit)ProbeQueueDevice::submitStatus=VK_ERROR_OUT_OF_DEVICE_MEMORY;
        if(after==After::SubmitLost)ProbeQueueDevice::submitStatus=VK_ERROR_DEVICE_LOST;
        if(after==After::Fence)ProbeQueueDevice::waitStatus=VK_ERROR_UNKNOWN;
        if(after==After::FenceLost)ProbeQueueDevice::waitStatus=VK_ERROR_DEVICE_LOST;
        if(after==After::Invalidate)ProbeQueueDevice::failCall="InvalidateMappedMemoryRanges";
        queue.onSubmit(&broken,q0,VK_SUCCESS);
        CHECK(!ProbeQueueDevice::waits&&!ProbeQueueDevice::idles);   // the game's thread never waits
        const auto result=queue.poll(&broken,scene,100);
        const bool permanent=after!=After::Invalidate&&after!=After::Empty;
        CHECK(result.status==Status::Failed&&!result.reason.empty()&&result.answers.empty());
        CHECK(result.permanentFault==permanent&&queue.faulted()==permanent&&!scene.acquire());
        CHECK(queue.deviceLost()==(after==After::SubmitLost||after==After::FenceLost));
        ProbeQueueDevice::failCall={};
        if(!permanent){
            ProbeQueueDevice::light=7;
            CHECK(queue.enqueue(&broken,scene,makeReq(scene,2,ticket),accepted,err));
            queue.onSubmit(&broken,q0,VK_SUCCESS);
            const auto good=queue.poll(&broken,scene,200);
            CHECK(good.status==Status::Ready&&good.answers.size()==4&&good.answers[3].response.fixed.sh[0].x==7);
            CHECK(scene.acquire()&&scene.acquire()->revision==2);
        }
        queue.drain(&broken,&scene);
        CHECK(ProbeQueueDevice::idles==unsigned(after==After::Submit||after==After::Fence));
        CHECK(scene.drain()&&!scene.budget().used&&!ProbeQueueDevice::freedEarly);
        CHECK(ProbeQueueDevice::liveObjects==0&&IndexDevice::empty());
    }

    // A failed reset must never let a second batch reuse a signaled fence.
    enum class ResetPath {Active,Detached,Reclaim};
    for(const auto path:{ResetPath::Active,ResetPath::Detached,ResetPath::Reclaim}){
        ProbeQueueDevice broken;
        ProbeQueueDevice::light=7;
        Scene scene(broken);
        Queue queue;
        queue.addQueue(&broken,q0,0);
        sw::Ticket ticket{};
        uint32_t accepted=0;std::string err;
        CHECK(queue.enqueue(&broken,scene,makeReq(scene,1,ticket),accepted,err));
        queue.onSubmit(&broken,q0,VK_SUCCESS);
        if(path!=ResetPath::Active)CHECK(!queue.cancel(&broken,scene));
        ProbeQueueDevice::failCall="ResetFences";
        if(path==ResetPath::Reclaim){
            CHECK(queue.reclaim(&broken,scene));
        }else{
            const auto result=queue.poll(&broken,scene,100);
            if(path==ResetPath::Active){
                CHECK(result.status==Status::Failed&&result.permanentFault&&!result.reason.empty()&&result.answers.empty());
            }else CHECK(result.status==Status::Detached);
        }
        CHECK(queue.faulted()&&!queue.usable(&broken)&&!scene.acquire());
        CHECK(!queue.enqueue(&broken,scene,makeReq(scene,2,ticket),accepted,err));
        queue.drain(&broken,&scene);
        CHECK(scene.drain()&&!scene.budget().used&&!ProbeQueueDevice::freedEarly);
        CHECK(ProbeQueueDevice::liveObjects==0&&IndexDevice::empty());
    }

    // enqueue itself can reclaim a detached batch after its initial usability check.
    {
        ProbeQueueDevice broken;
        ProbeQueueDevice::light=7;
        Scene scene(broken);
        Queue queue;
        queue.addQueue(&broken,q0,0);
        sw::Ticket ticket{};
        uint32_t accepted=0;std::string err;
        CHECK(queue.enqueue(&broken,scene,makeReq(scene,1,ticket),accepted,err));
        queue.onSubmit(&broken,q0,VK_SUCCESS);
        CHECK(queue.poll(&broken,scene,100).status==Status::Ready);
        Queue::BatchRequest reading{};
        reading.map="QueueMap";reading.geometryRevision=1;reading.lighting=&prepared;
        reading.inputs=probes;reading.keys=keys;reading.rays=32;reading.reach=32.f;
        reading.sceneLease=scene.acquire();reading.shaderCode=kFakeSpv;reading.shaderBytes=sizeof kFakeSpv;
        CHECK(queue.enqueue(&broken,scene,std::move(reading),accepted,err));
        queue.onSubmit(&broken,q0,VK_SUCCESS);
        CHECK(!queue.cancel(&broken,scene));
        ProbeQueueDevice::failCall="ResetFences";
        CHECK(!queue.enqueue(&broken,scene,makeReq(scene,2,ticket),accepted,err));
        CHECK(queue.faulted()&&err=="Probe fence reset failed"&&!accepted&&queue.state()==Queue::State::Idle);
        queue.drain(&broken,&scene);
        CHECK(scene.drain()&&!scene.budget().used&&!ProbeQueueDevice::freedEarly);
        CHECK(ProbeQueueDevice::liveObjects==0&&IndexDevice::empty());
    }

    // 5. A batch that outlives its pass: cancelled after its fence, replaced while pending, then stopped with work outstanding.
    {
        ProbeQueueDevice slow;
        ProbeQueueDevice::light=7;
        Scene scene(slow);
        Queue queue;
        queue.addQueue(&slow,q0,0);
        sw::Ticket ticket{};
        uint32_t accepted=0;std::string err;
        // Make the mock recording span a clock tick even on fast hosts.
        slow.rayQuery.CmdCopyBuffer=[](VkCommandBuffer cb,VkBuffer src,VkBuffer dst,uint32_t count,const VkBufferCopy* regions){
            const auto start=std::chrono::steady_clock::now();
            ProbeQueueDevice::copyRecorded(cb,src,dst,count,regions);
            while(std::chrono::steady_clock::now()==start)std::this_thread::yield();
        };
        double recordMs=0;
        CHECK(queue.enqueue(&slow,scene,makeReq(scene,1,ticket),accepted,err,&recordMs)&&recordMs>0);
        slow.rayQuery.CmdCopyBuffer=ProbeQueueDevice::copyRecorded;
        queue.onSubmit(&slow,q0,VK_SUCCESS);
        CHECK(!queue.cancel(&slow,scene));   // the fence has signalled but nobody polled it yet
        const auto late=queue.poll(&slow,scene,100);
        CHECK(late.status==Status::Detached&&late.answers.empty()&&!scene.acquire());

        // The completed build stays cached, so the next scene reuses its model.
        CHECK(queue.enqueue(&slow,scene,makeReq(scene,2,ticket),accepted,err)&&ticket.blasBuilds==0&&ticket.blasReuses==1);
        queue.onSubmit(&slow,q0,VK_SUCCESS);
        CHECK(queue.poll(&slow,scene,200).status==Status::Ready);
        CHECK(ProbeQueueDevice::waits==2); // One completion check per batch, including the cancelled one.
        auto lease=scene.acquire();
        CHECK(lease&&lease->revision==2);

        // A batch reading the published scene is still out while that scene is replaced.
        Queue::BatchRequest reading{};
        reading.map="QueueMap";reading.geometryRevision=2;reading.lighting=&prepared;
        reading.inputs=probes;reading.keys=keys;reading.rays=32;reading.reach=32.f;
        reading.sceneLease=lease;reading.shaderCode=kFakeSpv;reading.shaderBytes=sizeof kFakeSpv;
        CHECK(queue.enqueue(&slow,scene,std::move(reading),accepted,err,&recordMs)&&!recordMs);
        ProbeQueueDevice::waitStatus=VK_TIMEOUT;
        queue.onSubmit(&slow,q0,VK_SUCCESS);
        CHECK(!queue.cancel(&slow,scene)&&!queue.reclaim(&slow,scene,false));
        const auto oldTop=lease->top;
        const auto oldTopFreed=[&]{
            const auto& freed=ProbeQueueDevice::freedLevels;
            return std::find(freed.begin(),freed.end(),oldTop)!=freed.end();
        };
        lease.reset();
        sel.models[0].placements[0].translation={1,0,0};
        auto replacement=makeReq(scene,3,ticket);
        CHECK(!scene.record(reinterpret_cast<VkCommandBuffer>(uintptr_t(1)))&&scene.complete(ticket,VK_SUCCESS));
        CHECK(scene.acquire()->revision==3&&!oldTopFreed());
        // Nothing else can be queued until the old batch is done, and the refused scene is released.
        CHECK(!queue.enqueue(&slow,scene,makeReq(scene,4,ticket),accepted,err)&&err=="Previous GPU probe solve still in flight");
        CHECK(!oldTopFreed());
        sel.models[0].placements[0].translation={};

        const auto before=ProbeQueueDevice::waits;
        ProbeQueueDevice::waitStatus=VK_SUCCESS;
        const auto totals=queue.drain(&slow,&scene);
        CHECK(ProbeQueueDevice::waits==before+1);
        CHECK(totals.submitted==3&&totals.answered==3&&totals.discarded==2);
        queue.onSubmit(&slow,q0,VK_SUCCESS);
        CHECK(ProbeQueueDevice::submits==3);   // the hook ignores a closed queue
        CHECK(scene.drain()&&oldTopFreed()&&!scene.budget().used);
    }
    CHECK(ProbeQueueDevice::liveObjects==0&&IndexDevice::empty());

    {
        ProbeQueueDevice stopped;
        Scene scene(stopped);
        Queue queue;
        queue.addQueue(&stopped,q0,0);
        sw::Ticket ticket{};
        uint32_t accepted=0;std::string err;
        CHECK(queue.enqueue(&stopped,scene,makeReq(scene,1,ticket),accepted,err));
        queue.onSubmit(&stopped,q0,VK_SUCCESS);
        CHECK(ProbeQueueDevice::outstanding&&!ProbeQueueDevice::waits);
        queue.drain(&stopped,&scene);
        CHECK(scene.drain()&&!ProbeQueueDevice::freedEarly&&ProbeQueueDevice::waits&&!ProbeQueueDevice::outstanding);
    }
    CHECK(ProbeQueueDevice::liveObjects==0&&IndexDevice::empty());

    // 6. The hook gives up instead of waiting for the registration lock, and one device's failure stays its own.
    {
        ProbeQueueDevice first,second;
        Scene firstScene(first),secondScene(second);
        Queue firstQueue,secondQueue;
        firstQueue.addQueue(&first,q0,0);secondQueue.addQueue(&second,q1,0);
        sw::Ticket ticket{};
        uint32_t accepted=0;std::string err;
        ProbeQueueDevice::light=7;
        CHECK(firstQueue.enqueue(&first,firstScene,makeReq(firstScene,1,ticket),accepted,err));
        {
            std::lock_guard<std::mutex> held(ProbeQueueDevice::registration(firstQueue));
            std::thread([&]{firstQueue.onSubmit(&first,q0,VK_SUCCESS);}).join();
            CHECK(firstQueue.state()==Queue::State::Ready&&!ProbeQueueDevice::submits);
        }
        CHECK(secondQueue.enqueue(&second,secondScene,makeReq(secondScene,1,ticket),accepted,err));
        ProbeQueueDevice::submitStatus=VK_ERROR_OUT_OF_DEVICE_MEMORY;
        firstQueue.onSubmit(&first,q0,VK_SUCCESS);
        ProbeQueueDevice::submitStatus=VK_SUCCESS;
        secondQueue.onSubmit(&second,q0,VK_SUCCESS);   // the other device's queue
        CHECK(secondQueue.state()==Queue::State::Ready);
        secondQueue.onSubmit(&second,q1,VK_SUCCESS);
        CHECK(firstQueue.poll(&first,firstScene,1).status==Status::Failed&&!firstQueue.usable(&first)&&!firstScene.acquire());
        CHECK(secondQueue.poll(&second,secondScene,1).status==Status::Ready&&secondQueue.usable(&second)&&secondScene.acquire());
        firstQueue.drain(&first,&firstScene);secondQueue.drain(&second,&secondScene);
        CHECK(firstScene.drain()&&secondScene.drain());
    }
    CHECK(ProbeQueueDevice::liveObjects==0&&IndexDevice::empty());
}

static void staticModelPacking(){
    using namespace NorthlightGI;
    namespace sw=nlvk::static_world;
    auto scene=std::make_shared<WorldScene>();
    scene->sourceIdentity=17;
    scene->vertices.push_back({{1,2,3},{}});
    scene->vertices.push_back({{2,2,3},{0,0,1}});
    scene->vertices.push_back({{1,3,3},{0,0,-1}});
    scene->materials.resize(3);
    auto& masked=scene->materials[1];
    masked.width=masked.height=1;masked.rgba={255,255,255,0};
    scene->materials[2].pointOnly=true;
    scene->materials[2].roomDiffuse={1,2,3};
    scene->triangles.push_back({0,1,2,1});
    scene->triangles.push_back({2,1,0,2});
    scene->triangles.push_back({0,0,0,0}); // Keep primitive IDs stable even for zero area.
    StaticSelection::Model model{};
    model.hash=std::string(64,'a');model.path="cache/"+model.hash+".fgs";
    model.placements.resize(2);model.placements[1].category=2;
    model.placements[1].translation={5,6,7};
    unsigned reads=0;
    sw::Sources sources{};
    sources.revision=[](const std::string&){return 17;};
    sources.provider=[&](const std::string& path,std::string&,const AllocationAdmission& admit){
        CHECK(path==model.path&&admit);++reads;return scene;
    };
    sources.admit=[](uint64_t){return true;};
    sw::ModelKey key{};
    CHECK(sw::resolveKey(model,sources,key)&&key.revision==17&&reads==0);
    sw::PackedModel packed{};
    std::string error;
    if(!sw::packModel(model,sources,packed,error)){CHECK(false);return;}
    CHECK(reads==1&&packed.key==key&&scene.use_count()==1);
    CHECK(packed.vertices.size()==3&&packed.vertices[0].x==1&&packed.vertices[0].z==3);
    CHECK(packed.vertices[0].normal==sw::ZeroNormal&&packed.vertices[1].normal==0);
    CHECK(packed.vertices[2].normal==0x7fff7fffu);
    CHECK(sw::encodeNormal({-1,0,0})==0x8001u);
    CHECK(packed.solidCount==2&&packed.triangles.size()==3);
    CHECK(packed.triangles[0].material==2&&packed.triangles[0].v0==2);
    CHECK(packed.triangles[1].material==0&&packed.triangles[2].material==1);
    CHECK(packed.materials[1].flags==sw::Cutout&&packed.materials[2].flags==sw::PointOnly);
    CHECK(packed.materials[2].room[2]==3&&packed.materials[1].color[0]==0);
    sw::Placement lookup{};
    CHECK(sw::placementLookup(packed,model.placements[0].category,4,8,12,lookup));
    CHECK(lookup.categoryMask==1&&lookup.vertexBase==4&&lookup.materialBase==12);
    CHECK(sw::placementLookup(packed,model.placements[1].category,4,8,12,lookup));
    CHECK(lookup.categoryMask==4&&lookup.solidBase==8&&lookup.solidCount==2);
    CHECK(lookup.cutoutBase==10&&lookup.cutoutCount==1);
    CHECK(!sw::placementLookup(packed,0,0,UINT32_MAX-1,0,lookup));
    CHECK(!sw::placementLookup(packed,4,0,0,0,lookup));
    model.sourceIdentity=18;
    CHECK(!sw::packModel(model,sources,packed,error)&&reads==1);
    sources.revision={};
    CHECK(!sw::packModel(model,sources,packed,error)&&reads==2);
    model.sourceIdentity=17;
    sw::ModelKey other{};
    CHECK(sw::resolveKey(model,sources,other)&&other==key);
    model.path="other/"+model.hash+".fgs";
    CHECK(sw::resolveKey(model,sources,other)&&other!=key);
    sources.admit=[](uint64_t){return false;};
    CHECK(!sw::packModel(model,sources,packed,error));
    sources.admit=[](uint64_t){return true;};
    scene->triangles[0].v0=3;
    CHECK(!sw::packModel(model,sources,packed,error));
    scene->triangles[0].v0=0;
    masked.rgba.clear();
    CHECK(!sw::packModel(model,sources,packed,error));
    CHECK(packed.key==key); // Failed packs never publish partial replacements.
    model.sourceIdentity=0;
    scene->sourceIdentity=0;
    masked.rgba={255,255,255,255};
    CHECK(sw::packModel(model,sources,packed,error)&&packed.key.revision==0);
    CHECK(sw::placementLookup(packed,0,0,0,0,lookup)&&lookup.solidCount==3&&lookup.cutoutCount==0);
    masked.rgba[3]=0;
    for(auto& triangle:scene->triangles)triangle.material=1;
    CHECK(sw::packModel(model,sources,packed,error));
    CHECK(sw::placementLookup(packed,0,0,7,0,lookup)&&lookup.solidCount==0&&lookup.cutoutBase==7&&lookup.cutoutCount==3);
    model.path="cache/"+std::string(64,'b')+".fgs";
    CHECK(!sw::resolveKey(model,sources,other));
}

#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
static void probeSolveCacheAndMeasure(){
    using namespace NorthlightGI;
    // Unit check of ProbeSolveTotals: distinct CPU timed/control vs GPU counts and once-per-batch elapsed time.
    const uint64_t t0=probeMeasureNs();
    const uint64_t t1=probeMeasureNs();
    CHECK(t1>=t0);
    ProbeSolveTotals unit;
    ProbeSolveSample cpuHit{},cpuTimed{true,true},cpuCtrl{false,true};
    unit.addCpu(cpuHit,100);
    unit.addCpu(cpuTimed,11);
    unit.addCpu(cpuCtrl,7);
    unit.addGpuProbe();
    unit.addGpuProbe(2);
    unit.addGpuBatchOnce(42,12345);
    unit.addGpuBatchOnce(42,12345); // same batch id must not double-count
    unit.addGpuBatchOnce(43,67890);
    CHECK(unit.probes[1]==1&&unit.solveNs[1]==11&&unit.probes[0]==1&&unit.solveNs[0]==7);
    CHECK(unit.gpuProbes==3&&unit.gpuBatches==2&&unit.gpuNs==12345+67890&&unit.traced()==5);

    // End-to-end StaticProbeSolve + CompletedProbeBatch + ProbeSolveTotals across pool sizes 1 and 4.
    WorldScene scene;scene.materials.emplace_back();
    scene.vertices={{{-64,-64,0},{0,0,1}},{{64,-64,0},{0,0,1}},{{64,64,0},{0,0,1}},{{-64,64,0},{0,0,1}}};
    scene.triangles={{0,1,2,0},{0,2,3,0}};
    BVH bvh;std::string err;CHECK(bvh.build(std::move(scene),err));
    Lighting l;l.sunDirection={0,0,1};l.sunIrradiance={1,1,1};l.skyRadiance={.2f,.3f,.4f};l.maxDistance=32.f;
    const auto light=prepareLighting(l);CHECK(light.valid());
    const unsigned rays=16;
    const Vec3 origin{0,0,8};
    const auto fullOrder=probeSolveOrder(origin);
    std::vector<unsigned> order(fullOrder.begin(),fullOrder.begin()+16);
    SolvePool pool4(3,[]{});
    for(int poolSize:{1,4}){
        SolvePool* pool=poolSize==4?&pool4:nullptr;
        ProbeRelightCache relight;ProbeVisibilityCache vis;ProbeCache probes;
        relight.configure(light,rays);
        const auto epochs=relight.epochs();CHECK(epochs.valid());
        std::vector<CompletedProbe> half;
        for(unsigned i=0;i<8;++i){
            const Vec3 p=probeWindowPosition(origin,order[i]);
            ProbeGridKey k;CHECK(probeGridKey(p,k));
            CompletedProbe cp{};
            cp.key=k;cp.position=p;cp.seed=probeSeed(k);cp.rays=rays;cp.reach=light.values().maxDistance;cp.epochs=epochs;
            solveProbeResponse(bvh,p,light,rays,cp.seed,cp.response,nullptr);
            half.push_back(cp);
        }
        const CompletedProbeBatch batch(std::move(half),700+uint64_t(poolSize),900000);
        ProbeSolveTotals totals;
        StaticProbeSolve<ProbeRelightCache> solver{relight,vis,bvh,light,rays};
        solver.solveMeasure=&totals;
        solver.completed=&batch;
        CHECK(solveProbePass(pool,probes,origin,order,solver,[](unsigned){return true;},
                             [](Vec3){CHECK(false);},[](bool,bool){}));
        // 8 GPU probes counted once with batch time recorded exactly once; 8 CPU probes timed distinctly.
        CHECK(totals.gpuProbes==8&&totals.gpuBatches==1&&totals.gpuNs==900000);
        CHECK(totals.probes[1]==8&&totals.probes[0]==0&&totals.traced()==16);
        // Colour-only relight pass uses cache hits: zero new GPU or CPU solves.
        probes.clear();
        auto tinted=l;tinted.sunIrradiance={.4f,.7f,1.2f};
        const auto tintedLight=prepareLighting(tinted);
        relight.configure(tintedLight,rays);
        ProbeSolveTotals relightTotals;
        StaticProbeSolve<ProbeRelightCache> relightSolver{relight,vis,bvh,tintedLight,rays};
        relightSolver.solveMeasure=&relightTotals;
        CHECK(solveProbePass(pool,probes,origin,order,relightSolver,[](unsigned){return true;},
                             [](Vec3){CHECK(false);},[](bool,bool){}));
        CHECK(relightTotals.gpuProbes==0&&relightTotals.gpuBatches==0&&relightTotals.gpuNs==0);
        CHECK(relightTotals.probes[0]==0&&relightTotals.probes[1]==0&&relightTotals.traced()==0);
    }
}
#endif
#endif

int main(int argc,char** argv){
    rayQueryOverride();
    rayQueryDecision();
    rayQueryQueues();
    rayQueryRequest();
    rayQueryCreation();
    rayQueryFunctions();
#if defined(_M_X64)||defined(__x86_64__)
    staticMaterialMeans();
    staticModelPacking();
    staticWorldStorage();
    staticWorldIncremental();
    gpuProbeDispatchAndQueue();
#endif
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)&& (defined(_M_X64)||defined(__x86_64__))
    probeSolveCacheAndMeasure();
#endif
    wallBarrierScopes();
    mappedBlocks();
    gpuTimerSlots();
    hiddenWater();
    dynamicDepthKeys();
    mixedDynamicDepthBatch();
    NorthlightEffectRows::LastUpload<2> upload;
    unsigned words[8]={};
    CHECK(!upload.reuse(words,2));
    CHECK(upload.reuse(words,2));
    words[7]=0x80000000u;
    CHECK(!upload.reuse(words,2));
    CHECK(!upload.reuse(words,1));
    CHECK(!upload.reuse(words,2));
    upload.reset();
    CHECK(!upload.reuse(words,2));
    CHECK(!upload.reuse(nullptr,0));
    CHECK(upload.reuse(nullptr,0));
    CHECK(!upload.reuse(nullptr,1));
    CHECK(!upload.reuse(words,3));
    CHECK(!upload.reuse(words,2));
    actorSelection();
    hdrSurfaceFormats();
    stockQuestMarkers();
    stockMaterialShaders();
    modelNormalSpirv();
    probeClockKeepsRunning();
    probeAheadHandedness();
    dynamicProbeRoots();
    probeGiMeasurement();
    terrainShadow();
    spellFogFold();
    spellFogClasses();
    panelLogic();
    projection();fallback();mapped();aoLines();gpuBudgetFogSteps();submergedWeather();clientWeather();framePacing();framePacingWorldRecord();framePacingPointShadowWork();framePacingLampActorSteps();gpuStageWindow();froxelHistory();sharedQuality();rows();fog();blackModelFog();hazeHold();prepassInjects();worldProof();frameWorldPasses();maskDraws();staticMirrorRange();mirrorModels();mirrorRequests();mirrorBuilds();shipRows();shipModels();pair_tree::shapes();pair_tree::rays();classes();hide();masks();waterCaptureOrder();nativeShadow();blobShadow();weatherTextures();pointCasterLibrary();catalogueLamps();receiverKinds();skyFrameState();fogFrameMedium();skyTextures();skyFlashSample();auroraAngularAndProbeGi();
    if(argc==4&&std::strcmp(argv[1],"--liquids")==0){liquidArchive(argv[2],false);liquidArchive(argv[3],true);}
    else if(argc>1)manifest(argv[1]);
    std::printf(failures?"vklayer logic: %d failure(s)\n":"vklayer logic: all checks passed\n",failures);
    return failures?1:0;
}
