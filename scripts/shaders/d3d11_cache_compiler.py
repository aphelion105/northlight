"""Compile player-cache shaders with the SDK or the bundled Windows translator."""
from pathlib import Path
import subprocess

import northlight_paths as fp


def prepare_headers(folder):
    # D3DCompileFromFile resolves includes relative to the generated source.
    for name in ('d3d11_material_variant.hlsl', 'd3d11_spell_fog.hlsl'):
        text = (fp.SRC / 'd3d11' / name).read_bytes()
        if name == 'd3d11_spell_fog.hlsl':
            text = text.replace(b'#include "../../shaders/world_effects_transfer.hlsl"',
                                (fp.SHADERS / 'world_effects_transfer.hlsl').read_bytes())
        (Path(folder) / name).write_bytes(text)


def compile_shader(fxc, translator, stage, source, output):
    if fxc == 'system':
        cmd = [translator, '--compile', stage, source, output]
    else:
        cmd = [fxc, '/nologo', '/O1', '/E', 'main', '/T', stage + '_5_0', '/Fo', output, source]
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)
