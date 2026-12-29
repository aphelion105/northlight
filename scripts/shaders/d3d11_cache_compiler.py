"""Compile player-cache shaders with the SDK or the bundled Windows translator."""
from pathlib import Path
import subprocess

import northlight_paths as fp


def prepare_headers(folder):
    # D3DCompileFromFile resolves includes relative to the generated source.
    for name in ('d3d11_material_variant.hlsl', 'd3d11_spell_fog.hlsl'):
        text = (fp.SRC / 'd3d11' / name).read_bytes()
        if name == 'd3d11_spell_fog.hlsl':
            for header in ('world_effects_transfer.hlsl', 'hdr_emission.hlsli', 'aurora_light_transfer.hlsli'):
                include = f'#include "../../shaders/{header}"'.encode()
                text = text.replace(include, (fp.SHADERS / header).read_bytes())
        (Path(folder) / name).write_bytes(text)


def compile_shader(fxc, translator, stage, source, output):
    if fxc == 'system':
        cmd = [translator, '--compile', stage, source, output]
    else:
        cmd = [fxc, '/nologo', '/O1', '/E', 'main', '/T', stage + '_5_0', '/Fo', output, source]
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)
