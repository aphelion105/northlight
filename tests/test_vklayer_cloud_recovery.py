#!/usr/bin/env python3
# northlight-test: requires=zig
"""Vulkan cloud and celestial preparation with controlled futures and image failures."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
exe = out / ('cloud-recovery' + ('.exe' if sys.platform == 'win32' else ''))
source = fp.src('sky_clouds.inl').read_text(encoding='utf-8')
art = fp.src('celestial_veil.inl').read_text(encoding='utf-8')
state = fp.src('vklayer_device_state.inl').read_text(encoding='utf-8')
sky = fp.src('sky_textures.h').read_text(encoding='utf-8')
gate = sky[sky.index('inline bool canSuppressBillboard('):sky.index('// Stock sky dome:')]
warmup = state[state.index('    struct CelestialWarmup {'):state.index('    SkyVisReadback visReadback')]
volume = state[state.index('    struct SkyCloudVolume {'):state.index('    bool magmaPatternsSupported')]
inputs = source[source.index('bool skyCloudVolumeInputs('):source.index('bool drawSkyCloudVolume(')]
inputs += art[art.index('HostTexture loadCelestialArt('):art.index('struct CelestialBodiesResult')]
(out / 'cloud_volume_state.inc').write_text(volume, encoding='utf-8')
(out / 'celestial_warmup.inc').write_text('namespace nlvk::skytex {\n' + gate + '}\nstruct SkyTexturesState {\n' +
                                        warmup + '};\n', encoding='utf-8')
(out / 'cloud_volume_inputs.inc').write_text(inputs.replace('std::async(', 'launch('), encoding='utf-8')
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Wextra', '-Werror', '-UNDEBUG',
                  '-I', out, '-I', fp.SRC / 'vklayer', '-I', fp.SRC / 'core',
                  fp.TESTS / 'vklayer_cloud_recovery.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=30)
