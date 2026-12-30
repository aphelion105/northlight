#!/usr/bin/env python3
# northlight-test: requires=zig,vulkan-headers
"""Exercise the production sun cascade recorder across discarded and reordered primaries."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer


def section(name, start, end):
    source = fp.src(name).read_text(encoding='utf-8')
    begin = source.index(start)
    return source[begin:source.index(end, begin)]


out = fp.output_dir()
state = 'vklayer_device_state.inl'
(out / 'sun_device.inc').write_text('\n'.join([
    'namespace NorthlightGI {',
    section('world_gi.cpp', 'Vec3 operator+(Vec3 a, Vec3 b)', 'static bool finite(Vec3 a)'),
    '}',
    'struct HostState {',
    section(state, '    nlvk::TemporalHistory temporal;', '    nlvk::WorldQueueWatch worldQueues;'),
    '    struct {bool shared()const{return enabled;}bool enabled=false;} worldQueues;',
    '    struct {float ground=0,reach=4096;} staticSunTerrain;',
    '};',
    'struct HostFrame : Frame {',
    section(state, '    std::vector<std::shared_ptr<const nlvk::static_mirror::DeviceArena>> staticMirrorPins;',
            '    struct LiquidMediaUpload {'),
    '};',
    section('static_sun.inl', 'constexpr uint32_t SunMapSize=', '// Rasters the selected actors'),
]), encoding='utf-8')
(out / 'sun_draw.inc').write_text('\n'.join([
    section('light_history.inl', 'nlvk::TemporalHistory::Snapshot* temporalRecording(', '// A bank has an allocation serial'),
    section('static_sun.inl', 'bool drawStaticSun(', '// The apply\'s rows and resolve pass'),
    # Keep the actual receiver's conversion results. The shader bindings and draw are simulated.
    section('static_sun_receiver.inl', 'bool drawSunStaticVisibility(', '    // D3D9\'s register rows'),
    '    (void)width;(void)height;(void)farMap;return true;',
    '}',
]), encoding='utf-8')
exe = out / ('sun-publication' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Werror', '-UNDEBUG',
                  '-I', out, '-I', fp.SRC / 'vklayer', '-I', layer.headers(None), *fp.test_include_flags(),
                  fp.TESTS / 'vklayer_sun_publication.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
