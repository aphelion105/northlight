#!/usr/bin/env python3
# northlight-test: requires=zig
"""Presentation history, percentile means, hitch accounting and consumer leases."""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

root = Path(__file__).resolve().parents[1]
panel = (root / 'src/overlay/performance_monitor_ui.h').read_text(encoding='utf-8')
settings = (root / 'src/overlay/settings_panel.cpp').read_text(encoding='utf-8')
reshade = (root / 'src/d3d11/d3d11_settings.h').read_text(encoding='utf-8')
addon = (root / 'src/d3d11/d3d11_addon.cpp').read_text(encoding='utf-8')
families = (root / 'src/overlay/performance_family_ui.h').read_text(encoding='utf-8')
monitor = (root / 'src/core/performance_monitor.h').read_text(encoding='utf-8')
host = (root / 'src/vklayer/effect_host.inl').read_text(encoding='utf-8')
water = (root / 'src/vklayer/water_scene_copy.inl').read_text(encoding='utf-8')
submit = (root / 'src/vklayer/stock_hdr_world.inl').read_text(encoding='utf-8').split('VkResult submit(', 1)[1]
sun = (root / 'src/vklayer/static_sun.inl').read_text(encoding='utf-8')
sky = (root / 'src/vklayer/sky_textures.inl').read_text(encoding='utf-8')
checks = {
    'D3D9, Vulkan and ReShade use the same presentation history, telemetry and reset':
        all('monitor.page(' in text and 'monitor.contents(true' in text for text in (settings, reshade)) and
        all(token in panel for token in ('store().read(', 'store().graph(', 'store().reset(',
                                        'familyPanel.reset()', 'timing.low1', 'timing.low01', 'hardwareSampler->read(')),
    'D3D11 excludes background and capture frames and reports the scene target':
        all(token in addon for token in ('GetForegroundWindow()==window', '!s->capture.active', 'sample.sceneWidth=',
                                        'sample.sceneHeight=', 'costs->present(sample,eligible)', 'monitor.publish(owner,')) and
        addon.index('monitor.publish(owner,') < addon.index('s->capture.advance()'),
    'Vulkan labels summed pass durations and explains overlap':
        'GPU pass time (sum)' in panel and 'Pass timings can overlap' in panel,
    'Overflow reaches the visible Vulkan sample':
        all(token in host for token in ('t.overflow[t.slot]=true', 't.pendingGpu.partial',
                                       'gpu?&t.lastGpu:nullptr')) and
        'frame.effectsGpuPartial=gpu&&gpu->partial' in monitor and
        'timing.frame.effectsGpuPartial' in panel and 'Partial' in panel,
    'Family frame times show n/a instead of hiding rows':
        'ms>0||i==unsigned(P::Family::Other)' not in panel and
        'if(!frameFresh||timing.frame.effectsGpuMs<0)ImGui::TextDisabled("No recent effect GPU timings.")' not in panel and
        '"n/a"' in families,
    'Family table has CPU, GPU MAX and CPU MAX columns':
        'drawFamilyPanel(' in panel and 'BeginTable("monitor-families",5' in families and
        all(f'column("{name}"' in families for name in ('GPU', 'CPU', 'GPU MAX', 'CPU MAX')) and
        'effectsCpuByFamilyMs' in families and 'panel.gpuMax' in families and 'panel.cpuMax' in families,
    'Cost by family header has a reset button for GPU MAX and CPU MAX':
        'BeginTable("monitor-family-header",2' in families and
        'CollapsingHeader("Cost by family",ImGuiTreeNodeFlags_DefaultOpen)' in families and
        'Button("Reset##family-max")' in families and 'panel.reset()' in families,
    'Pass rows use the same timed stages as the host':
        'TreeNodeEx(narrow?shortNames[i]:familyName(family)' in families and 'frame.details.find' in families and
        't.pendingPasses.add(t.families[slot][i],name,-1,ms)' in host and
        'sample.details.merge(t.lastPasses)' in host,
    'Every timed pass charges its CPU time to the family of its GPU time':
        't.cpuPasses.take(sample.details)' in host and
        all(re.search(re.escape(start) + r'[^;]*?\)\s*\{\s*const nlvk::CpuFamilyScope cpuFamily\(family,'
                      + re.escape(name) + r'\);', host)
            for start, name in (('bool hostDraw(', 'p.name'), ('bool hostDispatch(', 'c.name'),
                                ('const HostTarget* hostSceneCopy(', 'passName'), ('HostTexture hostImmutableTexture(', 'stage'))) and
        'nlvk::CpuFamilyScope cpuFamily;' in host,
    'Pre-water and magma colour and depth copies share CPU and GPU labels':
        all(f'HostStage stage(dev,cb,copy.{plane}.name,nlvk::Family::Tideglass' in water
            for plane in ('color', 'depth', 'pass')) and water.count('EffectCpuScope cpu(dev)') == 2,
    'The snapshot can continue an existing spell query slot on the same command buffer':
        't.prefix.reuse(t.open&&t.owner[t.slot]==cb,snapshot)' in host and
        'if(snapshot)hostBeginFrame(d,c,true);' in host,
    'HDR submission charges only the application work to the presentation family':
        'nlvk::Family::Hdr,"HDR world submission"' in submit and
        all(re.search(r'cpu\.pause\(\);\s*const VkResult \w+=' + operation + r'\([^;]+;\s*cpu\.resume\(\);', submit)
            for operation in ('driver', 'hdrWsiWait')),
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
