"""Deep GPU coverage, warm Present boundaries and cross-frame EVENT joins."""
import json
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from analyze_scene_profile import analyze


with tempfile.TemporaryDirectory() as temp:
    directory = Path(temp)
    window = {'first_present': 11, 'last_present': 12}
    (directory / 'validation.json').write_text(json.dumps({
        'status': 'PASS', 'frame_timing': {'windows': [window]}}))
    (directory / 'northlight-renderer.log').write_text('''GPU frame frame=9 GameScene=100ms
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
    assert report['coverage_samples'] == 2 and len(report['scene_rows']) == 1
    row, = report['scene_rows']
    assert (row['frame'], row['residual_ms'], row['native_ms'], row['material_ms']) == (
        10, 4, {'models': 4}, {'captureDraw': 1})
    drain, = report['event_drains']
    assert drain['game_frame'] == 500 and drain['uncovered_ms'] == 1
    assert [r['frame'] for r in drain['overlaps']] == [10, 10, 10, 11]
    assert drain['effect_pass_overlaps'] == [dict(frame=10, phase='AO', ms=.4)]
print('PASS scene coverage, Present alignment, partial samples and wall-clock pass overlap')
