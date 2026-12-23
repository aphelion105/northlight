#!/usr/bin/env python3
# northlight-test:
"""0.3.141 capture skip wiring (source audit; the decision/schedule itself is exercised in
test_quality_settings.cpp and the snapshot slice in test_capture_skip_revalidation.py).
Every per-frame replay consumer is gated on freshReplays, so a skipped frame neither advances
nor clears their frame-counted state, and nothing is committed from a frame without replays.
0.3.158: consumers use replayShadows (freshReplays&&ActorShadows) and schedules replaysComplete
(freshReplays||!ActorShadows); both are freshReplays at ActorShadows=1 (test_actor_shadows_wiring.py)."""
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp
from source_units import source_text, world_render_path
from pathlib import Path
import re
HERE=Path(__file__).resolve().parent
w=source_text(fp.src('world_renderer.h'));pt=fp.src('world_point_rendering.inl').read_text();ex=fp.src('world_shadow_experiment.inl').read_text();r=fp.src('renderer.cpp').read_text()
def once(text,needle,what):assert text.count(needle)==1,f'{what}: expected exactly one {needle!r}'
render=world_render_path(w)
# Skip only model capture, inside WorldRenderer: terrain branch, water mask and mirror audit untouched.
once(w,'        if(modelCaptureSkipped())return; /* previous replays/actor packets are not needed this frame */\n        const CaptureShader* found=lookupShader(current).capture;if(!found){if(sample)++unknownCaptureCalls;return;}','model skip at captureModel entry')
cap=w[w.index('    void capture(D3DPRIMITIVETYPE type'):w.index('    void releaseReplayGPU()')]
assert cap.index('if(isTerrain)')<cap.index('captureModel('),'terrain capture precedes (and is independent of) the model skip'
assert 'modelCaptureSkipped' not in r,'capture skip stays inside WorldRenderer'
dip=fp.src('draw_capture_route.h').read_text()
once(dip,'auto captureWorld=', 'one shared world publisher')
once(dip,'if(sharedTerrain)captureWorld(&positions);', 'shared terrain captured before materials')
once(dip,'if(!sharedTerrain)captureWorld();', 'all other draws retain world capture')
once(dip,'captureWater();', 'water capture retained after world')
once(r,'captureWater(vs,UserPointer,draw);', 'Device retains the wrapped water draw adapter')
assert '!userMemory&&args.indexed&&autoBump&&autoBump->active()' in dip
assert dip.index('if(sharedTerrain)captureWorld(&positions);')<dip.index('autoBump->capture(')<dip.index('if(!sharedTerrain)captureWorld();')<dip.index('captureWater('),'DIP shares fresh terrain bounds without moving water before world capture'
assert r.count('captureGameDraw<NorthlightWaterRenderer::')==4,'all four adapters use the same route'
once(r,'NorthlightDrawCapture::capture<userMemory>', 'all production adapters reach the extracted owner')
# test_shared_terrain_bounds compiles this production route and exercises every
# material/terrain/ready combination, including failed capture and exact arguments.
# Consumers of fresh replays on the render path.
for needle,what in [('if(replayShadows)selectShadowReplays();','selection history + fate frame'),
                    ('if(directionalReplayBounds&&!timedReplay())','upload before an active directional replay pass'),
                    ('if(directionalShadows&&replayShadows){auto proofs','static dedup proofs require the selected directional provider'),
                    ('if(directionalReplayBounds)pointCalculateReplayBounds();','directional bounds cache resume cursors'),
                    ('renderPointShadows(atmosphere.lights,replaysComplete,actorShadows,rendererFrame,directionalResult.directionalShadowTime,profile)','point cube schedule'),
                    ('if(!environmentReuse){if(splitNear||captureMode==CaptureFresh||!actorShadows)reuse.commit(interval,shadowPasses,matrices[cascade]);else captureDemand=true;}','cascade commit')]:
    once(render,needle,what)
assert render.count('selectShadowReplays(')==1 and w.count('selectShadowReplays()')==1,'selection runs only from render'
assert ex.count('finishShadowFate();')==1 and 'finishShadowFate' not in w,'fate frame closes only inside the (gated) selection'
assert render.count('uploadReplay(')==1 and render.count('timedReplay()')==2,'directional and local replay use the same upload'
local=render[render.index('bool localReplayUpload=false;'):render.index('renderPointShadows(atmosphere.lights,')]
assert local.index('if(geometryReady&&replayShadows&&!directionalReplayBounds&&debug==0)')<local.index('if(localReplayUpload)')<local.index('timedReplay()')
assert local.index('lights.sources.begin()+lights.count')<local.index('NorthlightLocalLights::Flash')<local.index('NorthlightPointShadow::eligible(light)')<local.index('timedReplay()')
assert 'NorthlightPointShadow::visible(light,&localScissorView)' in local
assert render.index('replayJobs_.wait(atmosphereDone);else atmosphereWork(')<render.index('bool localReplayUpload=false;')<render.index('renderFlashShadows(atmosphere.lights,')
# Point: a frame without replays never commits the schedule.
body=pt[pt.index('    bool renderPointShadow('):pt.index('    bool renderPointLighting(')]
assert body.index('if(!fresh){')<body.index('pointSlot().schedule.commit('),'no point commit from a skipped frame'
assert body.index('if(!fresh){')<body.index('if(withReplays)replayBoundsRequest();')<body.index('replayBoundsJoin();'),'point bounds belong to actual fresh cube refreshes'
assert 'const bool directionalReplayBounds=directionalShadows&&replayShadows&&(sourceActive[0]||sourceActive[1]);' in render
assert 'if(directionalReplayBounds)replayBoundsKick();' in render
flash=fp.src('world_flash_rendering.inl').read_text()
flash=flash[flash.index('    void renderFlashShadows('):]
flash_owner=fp.src('world_flash_shadows.h').read_text()
assert flash.index('if(!fresh)')<flash.index('flashShadows.render(')<flash.index('if(withReplays)replayBoundsRequest();')
assert flash_owner.index('if(!flashResources(d,s,pipeline))return;')<flash_owner.index('prepare();')<flash_owner.index('s.ready=renderFlashMap('),'flash bounds follow fresh/resource guards'
assert body.index('pointSlot().schedule.due(')<body.index('if(!fresh){')<body.index('for(unsigned face=0;face<6;++face)'), 'retain the refresh interval and return before cube writes'
assert 'if(!pointSlot().schedule.usable||lightChanged)return false;' in body, 'only a compatible usable cube may be published without capture'
assert 'pointSlot().schedule.due(updateAt,pointSlot().selected,meshGeneration,pointReplayCount' in body and 'if(fresh)pointReplayCount=withReplays?replays.size():0;' in body
# 0.3.151 face cycles: an incomplete cycle leaves the schedule stale, so the prediction stays due
# and the next frame captures; a frame without replays neither advances nor commits it.
pred=pt[pt.index('    bool pointRefreshPredicted()const{'):pt.index('    bool renderPointShadow(')]
assert 'NorthlightPointShadow::selectMany(' in pred and '.count!=0;' in pred
assert 'void stale(){complete=false;}' in fp.src('point_light_shadow.h').read_text() and 'if(invalidated||!complete||' in fp.src('point_light_shadow.h').read_text()
assert body.index('if(!fresh){')<body.index('pointSlot().faceCycle.advance()'),'no cycle progress from a skipped frame'
# Snapshot frame, GI and diagnostics.
once(w,'if(captureMode!=CaptureSkipped)replaySnapshots.clearFrame();','snapshot frame on capture frames only')
once(w,'captureSkipped=%u','sampled capture log marks skipped frames');assert 'captureSkipped=%u' in r and 'world->captureSkippedLastFrame()' in r,'CPU profile marks skipped frames'
fin=w[w.index('    void finishActorScene(){'):w.index('    std::shared_ptr<const NorthlightActorGeometry::ActorJob> completedActorJob()')]
assert fin.index('if(!actorCaptureEnabled())return;')<fin.index('lastActorCapture='),'no GI stamp without a capture'
dec=w[w.index('    bool modelCaptureSkipped(){'):w.index('    void captureModel(')]
assert 'in.actorDue=actorCaptureEnabled();' in dec and 'const bool shadows=shadowCaptureDemand();' in dec
assert 'captureSkipPossible(quality,shadows)' in dec and 'in.shadows=shadows;' in dec and 'in.pointDue=in.shadows&&!in.actorDue&&!in.demand&&pointRefreshPredicted();' in dec
print('capture-skip wiring: model-only skip inside WorldRenderer; selection/fate, GPU cache, proofs, bounds, point schedule, snapshot frame gated; commits only from capture frames')
