#!/usr/bin/env python3
# northlight-test: requires=cxx
"""Exercise replay diagnostics and profiled M2 admission on independent world and device clocks."""
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
import subprocess, tempfile

source=fp.src('world_shadow_bounds.inl').read_text()
start=source.index('    unsigned replayBoundsLogFrame=')
end=source.index('    void replayBoundsBegin(){',start)
sampler=source[start:end]
assert source.count('const bool diagnostics=replayBoundsDiagnosticSample();')==2
# Extract the device and world policies. Only state and platform services are fakes.
def section(text,first,last):
    i=text.index(first)
    return text[i:text.index(last,i)]
def line(text,prefix):
    return next(s for s in text.splitlines() if s.lstrip().startswith(prefix))

renderer=fp.src('renderer.cpp').read_text()
receiver=section(renderer,'    bool profiledReceiverFrame=', '    static bool resolveReceiver(')
sampled=section(renderer,'    bool sampled()const{', '    bool hdrBackTarget(){')
world=section(fp.src('world_renderer.h').read_text(),'    bool worldDiagnosticFrame()const{','    bool needsDiagnosticFallback()const{')
constant=line(fp.src('draw_capture_route.h').read_text(),'inline constexpr bool constantCheckFrame(')
trace=line(fp.src('local_light_trace.h').read_text(),'inline constexpr bool scheduled(')
latch=line(renderer,'profiledReceiverFrame=canProfileReceiver(')
observe=line(renderer,'if(mirrorState.vsFloatWriteObservation&&')
assert 'receiverShader(mirrorState.vertexShader)&&' in renderer

harness='''#include <cassert>
#include "render_thread_probe.h"
#include "quality_settings.h"
#include "diagnostic_capture_request.h"
#include "mirror_audit_schedule.h"
namespace NorthlightDiagnostics {bool on=true;bool enabled(){return on;}}
namespace NorthlightDrawCapture {'''+constant+'''}
namespace NorthlightLocalLightTrace {'''+trace+'''}
struct World {unsigned frames=0,localSourceTraces=0;
    bool auditIndices=false,auditForeground=false,rotateIndices=false,rotateDrawBins=false,context=true;
    bool hasContext()const{return context;}
    bool needsDiagnosticFallback()const{return false;}
    NorthlightQuality::Settings settings;
    const auto& surfaceSettings()const{return settings;}
'''+sampler+world+'''};
namespace NorthlightBackend {bool isPackagedDxvk(bool v){return v;}}
namespace NorthlightEngine {bool accelerated(){return true;}}
namespace NorthlightM2Draw {bool verifiedClient=true,current=false;}
namespace NorthlightFrameParityClock {bool enabled(){return false;}bool auditLightHistoryInterval(){return false;}}
struct IDirect3DVertexShader9 {bool skinned=true,nativeShadow=false;};
struct Device {
    World scene,*world=&scene;
    unsigned frame=0;
    struct {bool active=true,dxvk=true,stream=true;} hdr;
    bool selectedBackend=true,backendX86Dxvk32=true,retainM2MaterialTargets=true;
    enum class ReceiverMode {On,Audit,Verify};ReceiverMode receiverMode=ReceiverMode::On;
    enum class ReplayWork {Off,On,Rotate};ReplayWork replayWork=ReplayWork::On,warmInputs=ReplayWork::Off,fusedUploads=ReplayWork::Off;
    bool replayWorkActive=true,directModels=true,physicalModels=false;
    bool gateFrame=false,hookTimer=false,spellTraceWindow=false,spellTraceFrame=false,qaScene=false,nativeCaptureDiagnostic=false;
    struct {bool auditPlan=false,rotatePlan=false;} particleCapture;
    struct {bool pending()const{return false;}} frameParity;
    struct {bool rawCounting=false,vsFloatWriteObservation=false;
            void setVsFloatWriteObservation(bool on){vsFloatWriteObservation=on;}} mirrorState;
    struct Profile {bool active=false;bool recording()const{return active;}bool deepSceneRequested()const{return false;}};
    Profile profile,*materialProfile=&profile,*gpuSceneProfile=nullptr,*gpuProfile=nullptr;
    struct {unsigned left=0;} uiDrawDiagnostic;
    bool gpuDiagnosticFrame=false,gpuFrameStarted=true,terrain=true,projectionValid=true,worldDepth=true,enabled=true;
    bool failed=false,debugMode=false,menuScene=false,spellQueryN=false,spellQueryUnknown=false;
    IDirect3DVertexShader9 shader;
    const auto& classifyVs(IDirect3DVertexShader9* vs)const{return *vs;}
    void latch(){'''+latch+'''}
    void observe(){'''+observe+'''}
    bool draw(){return receiverShader(&shader);}
'''+sampled+receiver+'''};
static void receiverAdmission(){
    Device d;
    auto& w=d.scene;
    w.settings.diagnostics=w.settings.renderProfile=1;
    NorthlightRenderThreadProbe::configure(true,false);
    // The device advances through the entire 120/127 cycle. The world starts
    // out of phase and every other frame fails to advance its composite count.
    for(d.frame=0;d.frame<2*120*127;++d.frame){
        w.frames=17+d.frame/2;
        w.localSourceTraces=d.frame<120*127?31:32;
        d.latch();
        const bool eligible=d.frame%120!=0&&d.frame%120!=60&&d.frame%127!=0&&
            w.frames%120!=0&&(w.localSourceTraces==32||w.frames%127!=0);
        assert(d.draw()==eligible);
    }
    d.frame=17;w.frames=7;
    // The native light observer remains armed until the first world draw.
    w.context=false;d.mirrorState.setVsFloatWriteObservation(true);d.latch();
    d.observe();assert(!d.draw()&&d.mirrorState.vsFloatWriteObservation);
    w.context=true;assert(!d.draw()&&d.mirrorState.vsFloatWriteObservation);
    d.observe();assert(d.draw()&&!d.mirrorState.vsFloatWriteObservation);
    d.worldDepth=false;assert(!d.draw());d.worldDepth=true;assert(d.draw());
    // A late capture belongs to the capture owner. Its consumption must not
    // reopen the receiver on the same frame.
    namespace C=NorthlightDiagnosticCapture;
    C::request(C::Materials);assert(!d.draw());assert(C::take()==C::Materials);assert(!d.draw());
    ++d.frame;++w.frames;d.latch();assert(d.draw());
    d.profile.active=true;assert(!d.draw());d.profile.active=false;assert(!d.draw());
    NorthlightRenderThreadProbe::configure(true,true);d.latch();assert(!d.draw());
    NorthlightRenderThreadProbe::configure(true,false);
    d.receiverMode=Device::ReceiverMode::Audit;d.latch();assert(!d.draw());
    d.receiverMode=Device::ReceiverMode::Verify;d.latch();assert(!d.draw());
    NorthlightDiagnostics::on=false;assert(d.draw());d.shader.skinned=false;assert(!d.draw());
    NorthlightDiagnostics::on=true;
}
int main(){
    receiverAdmission();
    World w;unsigned reports=0;
    for(unsigned i=0;i<100000;++i)reports+=w.replayBoundsDiagnosticSample();
    assert(reports==1); // no geometry, 100,000 game frames, one initial report
    w.frames=1;assert(!w.replayBoundsDiagnosticSample());
    w.frames=120;assert(w.replayBoundsDiagnosticSample());
    for(unsigned i=0;i<100000;++i)assert(!w.replayBoundsDiagnosticSample());
    NorthlightDiagnostics::on=false;w.frames=240;assert(!w.replayBoundsDiagnosticSample());
    NorthlightDiagnostics::on=true;assert(w.replayBoundsDiagnosticSample());
    World active;reports=0;
    for(active.frames=0;active.frames<=600;++active.frames){
        reports+=active.replayBoundsDiagnosticSample();
        assert(!active.replayBoundsDiagnosticSample()); // sync/async cannot double-log
    }
    assert(reports==6); // initial report and the same 120-rendered-frame cadence
}
'''
with tempfile.TemporaryDirectory(prefix='northlight-replay-diag-') as tmp:
    root=Path(tmp);(root/'test.cpp').write_text(harness)
    subprocess.run(['c++','-std=c++17','-O2','-UNDEBUG',*fp.test_include_flags(),str(root/'test.cpp'),'-o',str(root/'test')],check=True)
    subprocess.run([str(root/'test')],check=True)
print('PASS replay diagnostic cadence: frozen frames, live M2 admission, late captures and Diagnostics=0')
