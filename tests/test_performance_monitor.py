#!/usr/bin/env python3
# northlight-test: requires=zig
"""Presentation history, percentile means, hitch accounting and consumer leases."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

root = Path(__file__).resolve().parents[1]
panel = (root / 'src/overlay/settings_panel.cpp').read_text(encoding='utf-8')
host = (root / 'src/vklayer/effect_host.inl').read_text(encoding='utf-8')
sun = (root / 'src/vklayer/static_sun.inl').read_text(encoding='utf-8')
sky = (root / 'src/vklayer/sky_textures.inl').read_text(encoding='utf-8')
checks = {
    'Vulkan labels summed pass durations and explains overlap':
        'GPU pass time (sum)' in panel and 'Pass timings can overlap' in panel,
    'Overflow reaches the visible Vulkan sample':
        all(token in host for token in ('t.overflow[t.slot]=true', 't.pendingGpu.partial',
                                       'sample.effectsGpuPartial=t.lastGpu.partial')) and
        'timing.frame.effectsGpuPartial' in panel and 'Partial' in panel,
    'Family frame times show n/a instead of hiding rows':
        'ms>0||i==unsigned(P::Family::Other)' not in panel and
        'if(!frameFresh||timing.frame.effectsGpuMs<0)ImGui::TextDisabled("No recent effect GPU timings.")' not in panel and
        '"n/a"' in panel,
    'Family table has CPU, GPU MAX and CPU MAX columns':
        'BeginTable("monitor-families",5' in panel and
        all(f'column("{name}"' in panel for name in ('GPU', 'CPU', 'GPU MAX', 'CPU MAX')) and
        'effectsCpuByFamilyMs' in panel and 'familyGpuMaxMs' in panel and 'familyCpuMaxMs' in panel,
    'Cost by family header has a reset button for GPU MAX and CPU MAX':
        'BeginTable("monitor-family-header",2' in panel and
        'CollapsingHeader("Cost by family")' in panel and
        'Button("Reset##family-max")' in panel and
        'familyGpuMaxMs={};familyCpuMaxMs={};' in panel,
    'Every timed pass charges its CPU time to the family of its GPU time':
        'sample.effectsCpuByFamilyMs=cpu.byFamilyMs' in host and
        all('CpuFamilyScope cpuFamily(family);' in host[host.index(start):host.index(start) + 260]
            for start in ('bool hostDraw(', 'bool hostDispatch(', 'const HostTarget* hostSceneCopy(',
                          'HostTexture hostImmutableTexture(')) and
        'nlvk::CpuFamilyScope cpuFamily;' in host,
    'Static sun and sky copies pass their family through to the timer':
        'Family::Shadows,"scene","static sun copy"' in sun and
        'Family::Sky, "sky scene", "sky scene copy"' in sky and
        'hostDraw(dev,cb,f,p,family)' in host,
}
failures = [name for name, passed in checks.items() if not passed]
assert not failures, '\n'.join(failures)

with tempfile.TemporaryDirectory(prefix='northlight-monitor-', dir=fp.output_dir()) as tmp:
    compiler = [str(fp.zig()), 'c++', *(['-target', 'x86-windows-gnu'] if os.name == 'nt' else [])]
    exe = Path(tmp) / ('monitor.exe' if os.name == 'nt' else 'monitor')
    subprocess.run([*compiler, '-std=c++17', '-O2', '-UNDEBUG', '-Wall', '-Wextra', '-Werror',
                    *fp.test_include_flags(), str(Path(__file__).with_suffix('.cpp')), '-o', str(exe)],
                   env=fp.zig_env(), check=True)
    subprocess.run([str(exe)], check=True)
