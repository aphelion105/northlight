#!/usr/bin/env python3
# northlight-test: requires=zig
"""D3D11 probe acquisition, map identity and recovery without a GPU or a wall clock."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
source = fp.src('d3d11_probes.h').read_text(encoding='utf-8')


def section(start, end):
    a = source.index(start)
    return source[a:source.index(end, a)]


# Keep the production requests, render-side state, future polling and acquisition.
# Replace disk/solver work with a controlled completion and texture uploads with witnesses.
after_build = source.index('\n', source.index('return false;', source.index('if (!cache.build(')))
subject = '\n'.join([
    section('namespace nl11 {', '    std::filesystem::path root;'),
    '    NorthlightQuality::Settings settings;',
    section('    ProbeLights lights;', '    Bank staticBank;'),
    section('    unsigned residentMoving=', '    bool load('),
    section('    bool load(', '        float radius='),
    '        BVH next;',
    source[after_build:source.index('        const auto &stats=cache.stats();')],
    '        currentGeometryBuild.id=++geometrySerial; return true; }',
    '    Bank solve(const Request&,bool) { return {}; }',
    section('public:\n    float secondsAt(', '    Probes(std::filesystem::path'),
    source[source.index('    ~Probes()'):],
])
subject = subject.replace('private:', 'public:', 1).replace('std::async(', 'launch(')
subject = subject.replace('std::string geometryMap;', 'WorkerMap geometryMap;')
subject = subject.replace('std::string map;', 'MapName map;')
(out / 'probe_retry_subject.inc').write_text(subject, encoding='utf-8')
exe = out / ('probe-retry' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Werror', '-UNDEBUG',
                  '-I', out, '-I', fp.SRC / 'gi', fp.TESTS / 'd3d11_probe_retry.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
