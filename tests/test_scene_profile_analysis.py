"""Deep GPU coverage, warm Present boundaries and cross-frame EVENT joins."""
import json
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from analyze_scene_profile import analyze, mesh_updates


with tempfile.TemporaryDirectory() as temp:
    directory = Path(temp)
    window = {'first_present': 10, 'last_present': 12, 'last_qpc': 9, 'qpc_deltas': [2, 3, 4]}
    (directory / 'validation.json').write_text(json.dumps({
        'status': 'PASS', 'frame_timing': {'device': 1, 'qpc_hz': 1000, 'windows': [window]}}))
    (directory / 'northlight-renderer.log').write_text('''GPU frame frame=9 GameScene=100ms
SCENE_GPU_COVERAGE frame=9 attempted=0 measured=0 complete=1 sumIntervalsMs=0
WORLD_UPDATE event=epoch device=1 epoch=1 rendererFrame=0 monotonicNs=100
WORLD_UPDATE event=frame device=1 epoch=1 rendererFrame=10 monotonicNs=10000 requests=2
WORLD_UPDATE event=epoch device=1 epoch=2 rendererFrame=11 monotonicNs=20000
GI_UPDATE event=complete rendererFrameKnown=0 rendererFrame=0 device=1 epoch=2 monotonicNs=5000001 requestId=8
GI_UPDATE event=request rendererFrameKnown=1 rendererFrame=10 device=1 epoch=1 monotonicNs=1000000 requestId=8
GI_UPDATE event=upload rendererFrameKnown=1 rendererFrame=12 device=1 epoch=2 monotonicNs=6000000 requestId=8 serial=0
GI_UPDATE event=first-use rendererFrameKnown=1 rendererFrame=12 device=1 epoch=2 monotonicNs=7500000 requestId=8 serial=0 partial=0
GI_ATLAS_CHANNEL rendererFrame=9 device=1 epoch=2 channel=keys comparable=1
GI_ATLAS_CHANNEL rendererFrame=12 device=2 epoch=2 channel=keys comparable=1
GI_ATLAS_CHANNEL rendererFrame=12 device=1 epoch=2 requestId=8 serial=0 partial=0 channel=keys available=1 comparable=0 writtenBytes=16 fineChangedTexelBytes=0 coarseChangedTexelBytes=0
GI_ATLAS_CHANNEL rendererFrame=12 device=1 epoch=2 requestId=8 serial=0 partial=0 channel=moments available=1 comparable=1 writtenBytes=96 fineChangedTexelBytes=16 coarseChangedTexelBytes=0
MATERIAL_PROFILE frame=12 queryCpuMs=0.25 newQueries=2
MESH_UPDATE event=stage rendererFrameKnown=1 rendererFrame=12 device=1 epoch=2 monotonicNs=8950000 buildId=19
WORLD_UPDATE event=frame device=1 epoch=2 rendererFrame=12 monotonicNs=9000000 pageBytes=32
SCENE_SHADER frame=12 vs=0000000000001234 ps=0000000000000000 calls=8 route=fused
GPU frame frame=12 GameScene=6ms
SCENE_GPU_COVERAGE frame=12 attempted=0 measured=0 complete=1 sumIntervalsMs=0
FRAME slow frame=12 totalMs=20.1
GPU frame frame=10 GameScene=9ms
SCENE_GPU frame=10 stage=nativeDraw domain=4 mode=0 ms=4
SCENE_GPU frame=10 stage=captureDraw domain=2 mode=0 ms=1
SCENE_GPU_COVERAGE frame=10 attempted=2 measured=2 complete=1 sumIntervalsMs=5
GPU frame frame=11 GameScene=2ms
SCENE_GPU_COVERAGE frame=11 attempted=2 measured=1 complete=0 sumIntervalsMs=1
SCENE_SUBMISSION frame=10 startNs=1000000 sceneEndNs=3000000 effectsEndNs=4000000 endNs=5000000
SCENE_SUBMISSION frame=11 startNs=6000000 sceneEndNs=7000000 effectsEndNs=8000000 endNs=9000000
EFFECT_SUBMISSION frame=10 pass=AO startNs=3000000 endNs=3400000
CSTREAM EVENT_QUEUE gameFrame=500 samples=2 queuedCommands=20 retiredCommands=17 longestDrainStartNs=2500000 longestDrainEndNs=6500000
''')
    report = analyze(directory)
    assert report['coverage_samples'] == 3 and [r['frame'] for r in report['scene_rows']] == [10, 12]
    last = report['slow_frames'][-1]
    assert last['renderer_frame'] == 12 and last['present_ms'] == 4 and last['game_scene_ms'] == 6
    assert last['update_history'][:2] == [None, None] and last['update_history'][2]['pageBytes'] == 32
    worker, = [e for e in report['updates'] if e['event'] == 'complete']
    assert worker['rendererFrame'] is None and worker['observed_interval'] == 12
    first, = report['gi_first_uses']
    assert first['from_request_ms'] is None and first['from_upload_ms'] == 1.5
    cold, moments = report['gi_atlas_channels']
    assert cold['fineChangedTexelBytes'] is None and cold['coarseChangedTexelBytes'] is None
    assert moments['channel'] == 'moments' and moments['fineChangedTexelBytes'] == 16 and moments['coarseChangedTexelBytes'] == 0
    totals = report['gi_atlas_channel_totals']['complete']
    assert totals['keys']['comparable'] == 0 and totals['keys']['fine_changed_texel_bytes'] is None
    assert totals['moments']['written_bytes'] == 96 and totals['moments']['coarse_changed_texel_bytes'] == 0
    assert report['material_instrumentation'][12]['queryCpuMs'] == .25
    assert report['shader_rows'][0]['vs'] == '0000000000001234'
    row = report['scene_rows'][0]
    assert [(b['domain'], b['mode']) for b in row['bins']] == [(4, 0), (2, 0)]
    assert (row['frame'], row['residual_ms'], row['native_ms'], row['material_ms']) == (
        10, 4, {'models': 4}, {'captureDraw': 1})
    drain, = report['event_drains']
    assert drain['game_frame'] == 500 and drain['uncovered_ms'] == 1
    assert [r['frame'] for r in drain['overlaps']] == [10, 10, 10, 11]
    assert drain['effect_pass_overlaps'] == [dict(frame=10, phase='AO', ms=.4)]
    (directory / 'validation.json').write_text('{"status":"PASS","mode":"smoke"}')
    (directory / 'northlight-renderer.log').write_text('''MESH_UPDATE event=worker-start device=1 epoch=1 buildId=2 monotonicNs=100 rendererFrameKnown=0 rendererFrame=0
MESH_UPDATE event=begin device=1 epoch=2 buildId=2 monotonicNs=110
MESH_UPDATE event=commit device=1 epoch=2 buildId=2 monotonicNs=1000110
WORLD_UPDATE event=window device=1 epoch=2 droppedEvents=3
''')
    mesh = mesh_updates(directory)
    first, second = mesh['builds']
    assert first['events'][0]['rendererFrame'] is None and first['publication_ms'] is None
    assert second['publication_ms'] == 1 and second['worker_ms'] is None
    assert mesh['window_losses'] == [dict(device=1, epoch=2, dropped_events=3)]
print('PASS scene coverage, Present alignment, partial samples and wall-clock pass overlap')
