#!/usr/bin/env python3
# northlight-test: requires=zig
"""Vulkan regional data arrival, stale completions and retry without a GPU."""
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
exe = out / ('region-refresh' + ('.exe' if sys.platform == 'win32' else ''))
fog = fp.src('atmosphere_terrain.h').read_text(encoding='utf-8')
lamps = fp.src('catalogue_lamps_state.h').read_text(encoding='utf-8')
path = fp.src('catalogue_lamps.inl').read_text(encoding='utf-8')
def section(data, start, end):
    a = data.index(start)
    return data[a:data.index(end, a)]

subject = '\n'.join([
    fog[fog.index('namespace nlvk {'):],
    'namespace nlvk {',
    section(lamps, 'struct CatalogueLamps {', '    NorthlightLocalLightSelection::Tracker tracker;'),
    '}; }',
    'struct Device {nlvk::CatalogueLamps catalogueLamps;};',
    'struct State {const char* map;float position[3]{};};',
    'bool refresh(Device* dev,State state){',
    '    constexpr float RefreshDistance=48.f,MaxDistance=64.f;',
    section(path, '    auto& lamps=dev->catalogueLamps;', '    const bool residentReady='),
    '    return !lamps.resident.missing&&lamps.resident.covers(state.map,state.position,MaxDistance);}',
])
# Schedule completions explicitly and count metadata reads using the real decoder.
subject = subject.replace('std::async(', 'launch(')
subject = subject.replace('NorthlightLightOverrides::readMetadata(', 'countedRead(')
(out / 'region_refresh_subject.inc').write_text(subject, encoding='utf-8')
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-UNDEBUG',
                  '-I', out, '-I', fp.SRC / 'vklayer', *fp.test_include_flags(),
                  fp.TESTS / 'vklayer_region_refresh.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=30, cwd=out)
