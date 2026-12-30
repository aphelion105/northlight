#!/usr/bin/env python3
# northlight-test: requires=zig
"""Exercise linked Vulkan submissions, effect timings, probe publication and shoreline capture."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

patch = (fp.SCRIPTS / 'integrations/wowdecomp/northlight-x64.patch').read_text(encoding='utf-8')
out = fp.output_dir()


def patched(path):
    body = patch.split('+++ b/' + path + '\n', 1)[1].split('diff --git ', 1)[0]
    return '\n'.join(line[1:] for line in body.splitlines() if line.startswith((' ', '+')))


def section(text, begin, end):
    start = text.index(begin)
    return text[start:text.index(end, start)]


frame = patched('Engine/Source/Gx/CGxDeviceVulkan/Vulkan/Frame.cpp')
world = patched('WoW/Source/WorldClient/Northlight/VulkanEffects.cpp')
(out / 'linked_frame_contract.inc').write_text('\n'.join([
    section(frame, '    void CollectEffectsTiming(', '\n#endif'),
    section(frame, '    void SetEffectsTiming(bool active)', '    uint64_t BeginEffectsTiming('),
    section(frame, '    EffectsTimingSample LatestEffectsTiming()', '\n#endif'),
    section(frame, '    void CollectSubmissions(uint64_t waitThrough)', '\n#endif'),
    # The unmodified closing brace is just outside the WaitSerial hunk.
    section(frame, '    bool WaitSerial(uint64_t serial)', '    void RetireImage(').rstrip() + '\n}',
]), encoding='utf-8')
apply = section(world, 'void NorthlightVulkan::ApplySettings()', 'void NorthlightVulkan::UpdateAtmosphere(')
update = world[world.index('void NorthlightVulkan::UpdateAtmosphere('):]
(out / 'linked_budget_contract.inc').write_text('\n'.join([
    'void apply(const NorthlightQuality::Settings& next){',
    section(apply, '    if (!next.replayJobs', '    GxEffects::ConfigureSpellTrace('),
    '}',
    'void update(bool gameplay){',
    section(update, '        const bool adapt = gameplay', '\n    }\n    if (!g_theGxDevicePtr'),
    '}',
]), encoding='utf-8')
probes = patched('WoW/Source/WorldClient/Northlight/VulkanProbes.cpp')
(out / 'linked_probe_types.inc').write_text(
    section(probes, 'struct Region {', '// Owned by the serial worker.'), encoding='utf-8')
# Leave request admission, immutable texture creation, publication and both
# completion paths intact. Supply the lighting input and deterministic workers.
near = section(probes, '    const uint64_t generation = GxEffects::DeviceGeneration();', '    auto coarseRequest = requested;')
setup = section(near, '        constexpr float pi = ', '        submitted = requested;')
driver = '\n'.join([
    section(probes, 'std::future<Bank> pending;', 'bool EnsureProbeGeometry('),
    section(probes, 'NorthlightVulkan::ProbeCascade UpdateCoarse(', '\n}\n}\n') + '\n}',
    'void acquire(GxEffects::Device& graphics, Region requested) {',
    '    const Settings quality{}; const auto map = requested.map.c_str();',
    near.replace(setup, '        const int lighting = 0;\n'),
    '}',
])
driver = driver.replace('std::future<Bank>', 'Future').replace('std::async(', 'launch(')
(out / 'linked_probe_driver.inc').write_text(driver.replace('std::chrono::steady_clock', 'Clock'), encoding='utf-8')
seabed = patched('WoW/Source/WorldClient/Northlight/VulkanSeabed.cpp')
seabed_types = patched('WoW/Source/WorldClient/Northlight/VulkanSeabed.h')
shore = (fp.SCRIPTS / 'integrations/wowdecomp/shaders/NativeShoreSwash.hlsl').read_text(encoding='utf-8')
model = (fp.SRC / 'water/tideglass_shore_swash.hlsli').read_text(encoding='utf-8')
(out / 'linked_shore_contract.inc').write_text('\n'.join([
    section(seabed_types, 'namespace NorthlightVulkan {', 'Seabed AcquireSeabed(') + '}',
    'namespace atlas {',
    section(seabed, 'using NorthlightVulkan::Seabed;', 'void Reset('),
    section(seabed, 'bool BuildStep(', 'Seabed NorthlightVulkan::AcquireSeabed('),
    section(model, 'static const float kShoreSwashMaxWetHeight', '\n'),
    section(shore, 'bool ShoreTerrain(', 'float4 main('),
    'struct World { NorthlightVulkan::Seabed seabed; LiquidCapture liquid; GxEffects::Texture* depth;',
    '    bool shoreDryDrawn, shoreReceivers; GxEffects::Texture *liquidNoise, *liquidFoam; float shoreTime; } state;',
    section(world, 'bool ShoreSwashEnabled()', 'bool LiquidPatterns('),
    'bool capture(GxEffects::Device* device, bool opaque, unsigned surfaces) {',
    section(world, '    state.liquid.shoreDepth = nullptr;', 'bool NorthlightVulkan::BeginLiquidMask('),
    section(world, 'void DrawShoreSwash(', '\n#endif'),
]), encoding='utf-8')
exe = out / ('linked-frame-contract' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Werror', '-UNDEBUG',
                  '-I', out, '-I', fp.REPO / 'tideglass/shaders', *fp.test_include_flags(), fp.TESTS / 'linked_frame_contract.cpp',
                  fp.TESTS / 'linked_probe_contract.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
