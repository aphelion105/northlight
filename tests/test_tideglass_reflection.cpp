#include "base/log.h"
#include "frame/frame_diagnostics.h"
#include "reflection/owned_reflection.h"
#include "reflection/owned_receiver_visibility.h"
#include "reflection/reflection_capture.h"
#include "screen_pass.h"
#include <cassert>
#include <chrono>
#include <cstdio>

IDirect3DDevice9* RecordingDevice();
IDirect3DTexture9* RecordingTexture();
IDirect3DVertexBuffer9* RecordingVertices();
bool DetachedDepthForCopy();
extern unsigned textureBinds,cullWrites,materialWrites,emissionWrites;
extern unsigned targetBinds,clears;

void LogWrite(LogLevel,const char*,...) {}
bool SetScreenPassState(IDirect3DDevice9*,IDirect3DVertexShader9*,IDirect3DVertexDeclaration9*) {return true;}
HRESULT DrawScreenTriangle(IDirect3DDevice9*) {return S_OK;}
bool EnsureScreenPassStateBlock(IDirect3DDevice9* d,IDirect3DStateBlock9*& state)
{return state || SUCCEEDED(d->CreateStateBlock(D3DSBT_ALL,&state));}
bool ScreenPassState::Capture(IDirect3DDevice9* d,IDirect3DStateBlock9*)
{m_device=d;return SUCCEEDED(d->GetDepthStencilSurface(&depth));}
bool ScreenPassState::Restore()
{
    if(!m_device)return true;
    m_device->SetDepthStencilSurface(depth);
    depth->Release();m_device=nullptr;
    return true;
}

namespace water {
// Publish a completed preparation slot synchronously and invalidate it on
// ownership transfer, without needing any archives, graphics driver or worker.
int FrameDiagnostics::Enter(Stage) {return 0;}
void FrameDiagnostics::Leave(int) {}
OwnedTerrainView::~OwnedTerrainView()=default;
const uint8_t* OwnedTerrainRenderData::Alpha(OwnedTerrainView&,std::size_t,std::size_t) const {std::abort();}
const uint8_t* OwnedTerrainRenderData::Vertices(OwnedTerrainView&,std::size_t,std::size_t) const {std::abort();}
OwnedScenePreparation::OwnedScenePreparation() : m_owner(std::this_thread::get_id()) {}
OwnedScenePreparation::~OwnedScenePreparation()=default;
void OwnedScenePreparation::SetContext(OwnedSceneIdentity identity,bool enabled)
{
    m_identity=identity;
    if(!enabled)m_result.reset();
}
uint64_t OwnedScenePreparation::Submit(const OwnedFixtureDescription&)
{
    m_result=std::make_unique<OwnedCpuScene>();
    m_result->vertices.resize(3);
    m_result->indices={0,1,2};
    m_result->draws.push_back({0,3,{0,0,1,1}});
    return ++m_sequence;
}
uint64_t OwnedScenePreparation::SubmitWorld(const OwnedWorldDescription&) {std::abort();}
OwnedPreparedScene OwnedScenePreparation::Read() const
{
    OwnedPreparedScene snapshot{};
    if(m_result){
        snapshot.state=OwnedPreparationState::Ready;
        snapshot.identity=m_identity;
        snapshot.request=m_sequence;
        snapshot.scene=m_result.get();
        snapshot.worldResult=&m_worldResult;
        snapshot.sourceBytes=123;
    }
    return snapshot;
}
bool OwnedScenePreparation::Retire() {m_result.reset();return true;}
std::unique_ptr<const OwnedCpuScene> OwnedScenePreparation::Accept(bool) {return std::move(m_result);}
void OwnedScenePreparation::FinishReplacement(std::shared_ptr<const OwnedCpuScene>) {std::abort();}
}

namespace {
using namespace water;
unsigned failures=0;
void Check(bool ok,const char* message)
{
    if(!ok){std::fprintf(stderr,"FAIL: %s\n",message);++failures;}
}

FrameInputs Camera()
{
    FrameInputs frame{};
    frame.viewport={0,0,640,480,0,1};
    frame.cameraRelativeView[0]=frame.cameraRelativeView[6]=frame.cameraRelativeView[9]=1;
    frame.cameraRelativeView[15]=1;
    frame.glProjection[0]=frame.glProjection[5]=frame.glProjection[11]=1;
    frame.glProjection[10]=1.01f;frame.glProjection[14]=-.2f;
    return frame;
}

void Diagnostics(IDirect3DDevice9* device)
{
    for(const char* operation:{"Retire","Accept","Disable"}){
        OwnedReflection owner;
        auto input=Camera();
        input.cameraPosition[0]=-9400;input.cameraPosition[1]=-150;input.cameraPosition[2]=65;
        input.mapId=0;
        Config settings{};
        settings.enable=settings.screenReflections=true;
        settings.reflectionProducer=1;
        settings.reflectionOwnedFailDraw=operation[0]=='R';
        const FrameStamp frame{1,1,1};
        assert(owner.Begin(device,frame,input,settings));
        if(operation[0]=='D') owner.Disable();
        else {
            OwnedReflectionOutput output{};
            assert(owner.Draw(device,frame,input,output)==(operation[0]=='A'));
            assert((owner.ActiveRequest()!=0)==(operation[0]=='A'));
        }
        const auto& state=owner.DiagnosticState();
        assert(state.sourceBytes==123);
        if(state.scene || state.worldResult){
            std::fprintf(stderr,"FAIL: DiagnosticState retained borrowed data after %s\n",operation);
            ++failures;
        }
    }
}

void ModelAdmission(IDirect3DDevice9* device)
{
    world::WorldScene scene;
    auto& mesh=scene.models.emplace_back().geometry.Edit().mesh;
    mesh.vertices.resize(3);mesh.indices={0,1,2};
    // Fully blended WMO groups retain source geometry and lose all draws.
    // The rest of the region must still be admitted, even when this group
    // is in the reflected frustum and would reach the model batch loop.
    auto& instance=scene.region.Edit().instances.emplace_back();
    instance.model=0;
    instance.minimum={-1,10,0};instance.maximum={1,11,1};
    OwnedWorldRenderData data;
    data.instanceHeights.push_back(0);
    OwnedWorldGpu gpu;
    if(gpu.Upload(device,scene,data,4096)!=OwnedWorldUpload::Ready){
        Check(false,"empty WMO draw list disabled the whole scene");
        return;
    }
    assert(!gpu.m_models[0].indexCount && !gpu.m_models[0].vertexCount);
    assert(gpu.Draw(device,Camera(),scene,data,{}));
    assert(gpu.Stats().draws==0 && gpu.Stats().instances==0);

    // The optional horizon occupies a GPU slot after the scene models. A stale
    // placement must not address that slot. Keep it below the plane so an
    // unchecked implementation fails deterministically before it can read OOB.
    gpu.m_models.emplace_back();
    instance.model=unsigned(scene.models.size());
    instance.minimum[2]=-2;
    instance.maximum[2]=-1;
    Check(!gpu.Draw(device,Camera(),scene,data,{}),"horizon GPU slot was accepted as a scene model");
}

void ModelVisibility(IDirect3DDevice9* device)
{
    world::WorldScene scene;
    auto& model=scene.models.emplace_back();
    auto& geometry=model.geometry.Edit();
    geometry.motion.duration=500;
    auto& layer=geometry.mesh.scroll.emplace_back();
    layer.paletteSize=1;layer.vertices=3;
    auto& draw=geometry.mesh.draws.emplace_back();
    draw.blend=2;draw.uvTrack=0;draw.indexCount=3;
    auto& instance=scene.region.Edit().instances.emplace_back();
    instance.model=0;
    instance.minimum={-1,10,4};instance.maximum={1,11,5};
    OwnedWorldRenderData data;
    auto& receiver=data.views.emplace_back();
    receiver.horizontal=true;receiver.height=0;
    OwnedWorldGpu gpu;
    // Simulate a completed upload. The visible draw requests pose samples
    // before touching any physical vertex buffers.
    gpu.m_device=device;gpu.m_render=&data;gpu.m_scene=&scene;gpu.m_ready=true;
    gpu.m_models.resize(1);
    OwnedWorldDrawOptions options{};
    options.receiver=0;options.receiverAreaKnown=true;
    options.receiverArea={0,240,640,480};
    gpu.SetOptions(options);
    auto frame=Camera();
    WaterSceneryPoseRequests poses{};
    frame.sceneryPoses=&poses;
    assert(gpu.Draw(device,frame,scene,data,{}));
    assert(gpu.Stats().instances==1);
    Check(poses.waiting==1,"native cascade above the water crop did not request its pose");

    geometry.motion.duration=0;
    draw.blend=0;draw.uvTrack=UINT32_MAX;
    geometry.mesh.textures.emplace_back();
    model.textures.push_back(0);
    geometry.mesh.draws.resize(12,draw);
    gpu.m_textures.push_back(RecordingTexture());
    textureBinds=cullWrites=materialWrites=emissionWrites=0;
    assert(gpu.Draw(device,frame,scene,data,{}));
    assert(gpu.Stats().draws==12);
    std::printf("12 identical batches: texture=%u cull=%u material=%u emission=%u\n",
                textureBinds,cullWrites,materialWrites,emissionWrites);
    Check(textureBinds==1 && cullWrites<=2 && materialWrites<=2 && emissionWrites<=2,
          "identical model batches rebound material state");

    // Each change must also be restored on the following draw.
    auto& changed=geometry.mesh.draws[4];
    changed.materialFlags=4;changed.blend=1;changed.nightEmission=0x332211;
    changed.texture=1;geometry.mesh.textures.emplace_back();
    model.textures.push_back(1);gpu.m_textures.push_back(RecordingTexture());
    textureBinds=cullWrites=materialWrites=emissionWrites=0;
    assert(gpu.Draw(device,frame,scene,data,{}));
    assert(textureBinds==3 && cullWrites==4 && materialWrites==4 && emissionWrites==4);

    // From below the water plane, only the mirrored group falls in the frustum.
    frame.cameraInWater=frame.cameraWaterHeightKnown=true;
    frame.cameraWaterHeight=8;
    frame.cameraPosition[2]=6;
    instance.minimum={-1,10,-7};instance.maximum={1,11,-6};
    frame.cameraRelativeView[5]=.8f;frame.cameraRelativeView[6]=.6f;
    frame.cameraRelativeView[9]=-.6f;frame.cameraRelativeView[10]=.8f;
    data.instanceGroups.push_back({{-1,10,-7,1,11,-6},{0}});
    gpu.SetOptions({});
    assert(gpu.Draw(device,frame,scene,data,{}));
    assert(gpu.Stats().instances==1);
}

void ReceiverPass(IDirect3DDevice9* device)
{
    OwnedCpuScene scene;
    scene.worldScene=std::make_shared<world::WorldScene>();
    auto data=std::make_shared<OwnedWorldRenderData>();
    data->views.emplace_back();
    data->receiverVertices.resize(3);
    scene.worldRender=data;
    OwnedSceneRenderer renderer;
    renderer.m_worldReady=true;
    renderer.m_uploadedScene=&scene;
    auto& gpu=renderer.m_world;
    gpu.m_device=device;gpu.m_render=data.get();gpu.m_scene=scene.worldScene.get();gpu.m_ready=true;
    gpu.m_receiverBuffers.push_back(RecordingVertices());
    assert(renderer.EnsureTargets(device,320,240));
    targetBinds=clears=0;
    assert(renderer.Draw(device,Camera(),scene));
    Check(targetBinds==2 && clears==2,"expected one bind and clear for mask and colour respectively");
    targetBinds=clears=0;
    assert(renderer.Draw(device,Camera(),scene));
    assert(targetBinds==1 && clears==1);
}

void Receivers()
{
    std::vector<reflection::WaterSurface> surfaces;
    for(unsigned y=0;y<64;++y)for(unsigned x=0;x<64;++x){
        auto& tile=surfaces.emplace_back();
        const float u=8.f*x-256,v=8.f*y-256,z=.01f*x;
        tile.bounds={u,v,z,u+8,v+8,z};
        tile.anchor[2]=z;
    }
    OwnedWaterReceivers receivers;
    const std::atomic<bool> cancelled{false};
    assert(receivers.Build(surfaces,cancelled));
    assert(receivers.Body(4095)==0);
    float z=0;
    assert(receivers.HeightAt(surfaces,0,0,0,z) && z==.01f*31); // stable tie at a cell edge
    assert(receivers.HeightAt(surfaces,0,-257,0,z) && z==0); // neighbouring cell
    assert(receivers.HeightAt(surfaces,0,700,400,z) && z==.01f*63);
    assert(!receivers.HeightAt(surfaces,1,0,0,z));
    assert(!receivers.HeightAt(surfaces,0,std::numeric_limits<float>::quiet_NaN(),0,z));
    const auto start=std::chrono::steady_clock::now();
    for(unsigned i=0;i<8192;++i){
        const auto& tile=surfaces[i%surfaces.size()];
        assert(receivers.HeightAt(surfaces,0,tile.bounds[0]+1,tile.bounds[1]+1,z));
        assert(z==tile.anchor[2]);
    }
    const auto elapsed=std::chrono::steady_clock::now()-start;
    std::printf("8192 HeightAt calls over 4096 tiles: %.3f ms\n",std::chrono::duration<double,std::milli>(elapsed).count());

    FrameInputs frame=Camera();
    frame.viewport={8,12,640,480,0,1};
    frame.cameraPosition[0]=3000;
    surfaces.resize(2);
    surfaces[0].bounds={2995,10,-5,3000,10,0};
    surfaces[1].bounds={3000,10,0,3005,10,5};
    OwnedReceiverView view{};
    view.bounds={2995,10,-5,3005,10,5};view.surfaces={0,1};
    LiquidDrawCoverage observed;
    for(const auto& surface:surfaces)observed.Observe(surface.bounds.data(),true);
    RECT area{};
    const RECT expected{167,131,489,373};
    assert(ReceiverViewScreenArea(frame,view,surfaces,area) && EqualRect(&expected,&area));
    assert(ObservedReceiverScreenArea(frame,observed,{-5,5},area) && EqualRect(&expected,&area));
    frame.glProjection[11]=0;
    assert(!ReceiverViewScreenArea(frame,view,surfaces,area));
    assert(!ObservedReceiverScreenArea(frame,observed,{-5,5},area));
}
}

int main()
{
    auto* device=RecordingDevice();
    Diagnostics(device);
    ModelAdmission(device);
    ModelVisibility(device);
    ReceiverPass(device);
    Receivers();
    reflection::CaptureBurst burst;
    assert(burst.Queue(device,RecordingTexture(),"unused"));
    Check(DetachedDepthForCopy(),"CaptureBurst bound its target with a stale depth surface");
    return failures?1:0;
}
