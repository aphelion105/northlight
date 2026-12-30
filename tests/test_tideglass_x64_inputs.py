#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Exercise Tideglass material, wake and transport inputs on x86 and AMD64."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

ripples = (fp.SRC / 'vklayer' / 'tideglass_ripples.inl').read_text(encoding='utf-8')
layer = (fp.SRC / 'vklayer' / 'vk_layer_northlight.cpp').read_text(encoding='utf-8')
# Keep the standalone architecture check independent of Vulkan headers.
# vklayer_temporal_publication.cpp exercises the reset results and pool isolation.
for reset in ('ResetCommandBuffer', 'ResetCommandPool'):
    body = layer.split('VKAPI_CALL ' + reset + '(', 1)[1].split('\n}', 1)[0]
    _, guard, success = body.partition('if(result==VK_SUCCESS)')
    assert guard, f'{reset} must preserve pins when the driver rejects the reset'
    if reset == 'ResetCommandBuffer':
        assert 'discardCommandRecording(dev,cb)' in success, 'the reset must discard the previous recording'
        success = layer.split('void discardCommandRecording(', 1)[1].split('\n}', 1)[0]
    assert 'hostResetStaticMirrorPins(dev,cb)' in success, f'{reset} leaves old reflection models pinned'
    if reset == 'ResetCommandPool':
        assert 'staticMirror.used' in success and 'ownerPool==pool' in success, 'pool cleanup must also run without magma'

clear = ripples[ripples.index('clear.name="Tideglass ripple clear"'):]
clear = clear[:clear.index('hostDraw(')]
# A driver that zeroes the channels the shader leaves out hides this from the GPU cases.
assert 'clear.clearTarget=true;' in clear and 'clear.blend.colorWriteMask=0;' in clear, \
    'the ripple clear draws over its zeros with a shader that writes one channel of four'
for cause, source in (('no filtered 32-bit float targets', layer), ('more than one graphics queue family', layer),
                      ('its textures could not be created', ripples), ('world passes use more than one queue', ripples)):
    assert cause in source, f'the contact ripples log never names this cause: {cause}'

for architecture in ('x86', 'x86_64'):
    exe = fp.output_dir() / f'tideglass-{architecture}-inputs.exe'
    command = [fp.zig(), 'c++', '-target', f'{architecture}-windows-gnu', '-std=c++17', '-O2', '-UNDEBUG',
               '-I', fp.REPO / 'src/water', '-I', fp.REPO / 'tideglass/src',
               fp.TESTS / 'test_tideglass_x64_inputs.cpp', '-o', exe]
    subprocess.run(list(map(str, command)), env=fp.zig_env(), check=True)
    subprocess.run([str(exe)], check=True, timeout=30)
