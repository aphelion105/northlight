#!/usr/bin/env python3
"""Capture requests must survive disabled effects and never export a previous frame."""

from source_units import source_text
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
r=source_text(fp.src('renderer.cpp'));w=fp.src('world_renderer.h').read_text()
clear=r[r.index('    void clearFrame()'):r.index('    void captureEffectDiagnostics()')]
assert 'diagnosticAoRaw=diagnosticAo=diagnosticWorld=false;' in clear
capture=r[r.index('    void captureEffectDiagnostics()'):r.index('    void releaseResources(')]
assert capture.index('if(!scopes&&!fallback)return;')<capture.index('ExtensionDevice::RawScope')
assert capture.index('captureLimitedDiagnostic(')<capture.index('scopes&=~World;')<capture.index('ExtensionDevice::RawScope')
assert 'renderEffects(' not in capture and 'finishCaptures(' not in capture
assert 'diagnosticAoRaw' in capture and 'diagnosticAo' in capture and 'capturedThisFrame()' in capture
scene=capture[capture.index('if(scopes&(World|Materials|Fog))'):capture.index('if((scopes&Fog)')]
assert '"native-scene"' in scene and '"hdr-linear-scene"' in scene
assert 'requestNormalGpuDiagnosticCapture' not in scene
assert 'captureSkippedDiagnostic(frame,w,h)' in capture and 'fpsEligible=0' in capture
finish=r[r.index('    void finishFrameImpl()'):r.index('bool k12=')]
assert finish.index('captureEffectDiagnostics();')<finish.index('bool diagnosticFrame=')<finish.index('frameIntervals.sample(')
assert 'if(!diagnosticFrame&&frameIntervalsEnabled()' in finish
assert 'monitorFamilies->eligible=focus&&!diagnosticFrame;' in finish
publish=r[r.index('    void finishFrame(bool implicitChain'):r.index('    void finishFrameImpl()')]
assert publish.index('finishFrameImpl();')<publish.index('costs.finish();')<publish.index('costs.eligible,costs.sample)')
assert 'auto& costs=*monitorFamilies;' in publish
hotkey=r[r.index('bool k12='):r.index('key12=k12;')]
assert 'effects-off' not in hotkey and 'requestNormalGpuDiagnosticCapture()' in hotkey
assert hotkey.index('captureLimitedDiagnostic(')<hotkey.index('!limited&&world->requestNormalGpuDiagnosticCapture()')<hotkey.index('if(accepted)NorthlightDiagnosticCapture::request')
products=w[w.index('    void captureProducts('):w.index('    bool captureSkippedDiagnostic(')]
assert 'current&&composited&&lastRenderDebug==0' in products
assert 'shadowCurrent' in products and 'ready&&effects.fog&&(menuDomain||regionalFog.field())' in products
assert 'if(debug==1||debug==2)return emptyDiagnosticView(targetSurface,w,h,debug);' in w
assert 'world->emptyDiagnosticView(target,desc.Width,desc.Height,worldDebug)' in r
assert 'if(!owner.diagnosticWorld)owner.world->emptyDiagnosticView(target,desc.Width,desc.Height,owner.worldDebug)' in r
panel=fp.src('settings_panel.cpp').read_text()
assert 'case Page::Diagnostics:captureDiagnostics();' in panel
commands=panel.split('void captureDiagnostics(){',1)[1].split('\n    void ',1)[0]
assert 'targets[]={"World lighting","Ambient occlusion","Materials","Fog","Weather"}' in commands
assert 'scopes[]={World,AO,Materials,Fog,Weather}' in commands
assert 'ImGui::Combo("##target",&captureTarget,targets,' in commands
assert 'if(ImGui::Button("Capture"))request(scopes[captureTarget]);' in commands
assert commands.count('request(')==1
print('PASS effect diagnostics: independent requests, fresh frame flags, no forced producers, disabled fallback, empty skipped products, capture frame excluded from FPS')
