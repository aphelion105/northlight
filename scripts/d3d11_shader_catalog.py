"""Print D3D11 instruction signatures from a stock client's WOW_D3D11_DUMPHLSL capture."""
import argparse
from contextlib import redirect_stdout
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import sys


def instructions(blob):
    count, = struct.unpack_from('<I', blob, 28)
    for offset in struct.unpack_from(f'<{count}I', blob, 32):
        if blob[offset:offset + 4] in (b'SHEX', b'SHDR'):
            size, = struct.unpack_from('<I', blob, offset + 4)
            return blob[offset + 8:offset + 8 + size]
    raise ValueError('Missing shader instructions')


def instruction_hash(blob):
    value = 14695981039346656037
    for byte in instructions(blob):
        value = ((value ^ byte) * 1099511628211) & 0xffffffffffffffff
    return value


def grass_variants(assets):
    from extract_signatures import variants, fnv1a64
    header = (Path(__file__).resolve().parents[1] / 'src/shadows/detail_doodad_shadow.h').read_text()
    for stage, folder, function in [('vs', 'vertex', 'shader'), ('ps', 'pixel', 'pixelShader')]:
        # Share the D3D9 coverage contract. Unknown permutations may route UVs or fade differently.
        body = header.split(f'inline bool {function}(', 1)[1].split('};', 1)[0]
        known = {int(word, 16) for word in re.findall(r'0x([0-9a-f]+)ULL', body)}
        seen = set()
        for version in (2, 3):
            archive = assets.read(f'shaders/{folder}/{stage}_{version}_0/DetailDoodad.bls')
            for index, _, data in variants(archive):
                digest = fnv1a64(data)
                if digest in known and digest not in seen:
                    seen.add(digest)
                    yield stage, f'DetailDoodad:{index}', data


def font_variants(assets):
    from extract_signatures import variants, fnv1a64
    header = (Path(__file__).resolve().parents[1] / 'src/gamedata/signatures.h').read_text()
    for stage, folder in [('vs', 'vertex'), ('ps', 'pixel')]:
        array = header.split(f'kUi{stage.upper()}[] = {{', 1)[1].split('};', 1)[0]
        known = {int(word, 16) for word in re.findall(r'0x([0-9a-f]+)', array)}
        for version in (2, 3):
            archive = assets.read(f'shaders/{folder}/{stage}_{version}_0/UI.bls')
            for index, _, data in variants(archive):
                if index == 0 and fnv1a64(data) in known:
                    yield stage, 'UI:0' if stage == 'vs' else 'UI', data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', nargs='+', type=Path)
    parser.add_argument('--fxc', default='fxc')
    parser.add_argument('--output', type=Path, help='Write the completed C++ switch to this file')
    parser.add_argument('--translator', type=Path, help='Also compile all stock SM3 terrain permutations from the configured client')
    args = parser.parse_args()
    signatures = {}
    with tempfile.TemporaryDirectory() as work:
        output = Path(work) / 'shader.cso'
        def signature(path, stage):
            subprocess.run([args.fxc, '/nologo', '/O1', '/E', 'main', '/T', stage + '_5_0', '/Fo',
                            output, path], check=True, stdout=subprocess.DEVNULL)
            return instruction_hash(output.read_bytes())

        if args.translator:
            sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
            import northlight_paths as fp
            fp.use_source_modules()
            from extract_signatures import variants
            from world_scene_builder import Assets
            with redirect_stdout(sys.stderr):
                assets = Assets(archives='stock')
            try:
                terrain = assets.read('shaders/vertex/vs_3_0/Terrain.bls')
                if not terrain:
                    raise ValueError('Missing Terrain.bls in the stock archive chain')
                binary, source = Path(work) / 'terrain.bin', Path(work) / 'terrain.hlsl'
                for stage, name, data in grass_variants(assets):
                    binary.write_bytes(data)
                    subprocess.run([args.translator, binary, source], check=True)
                    signatures[signature(source, stage)] = (name, 'Grass')
                for stage, name, data in font_variants(assets):
                    binary.write_bytes(data)
                    subprocess.run([args.translator, binary, source], check=True)
                    signatures[signature(source, stage)] = (name, 'UI')
                for index, _, data in variants(terrain):
                    binary.write_bytes(data)
                    subprocess.run([args.translator, binary, source], check=True)
                    signatures[signature(source, 'vs')] = (f'Terrain:{index}', 'Terrain')
                for version in (2, 3):
                    for family, kind in (('patter', 'RainSplash'), ('rain', 'RainStreak'), ('snowpoint', 'SnowPoint')):
                        name = f'shaders\\vertex\\vs_{version}_0\\{family}.bls'
                        archive = assets.read(name) if name in assets.providers else None
                        for _, _, data in variants(archive) if archive else ():
                            binary.write_bytes(data)
                            subprocess.run([args.translator, binary, source], check=True)
                            signatures[signature(source, 'vs')] = (family, kind)
                for stage, folder, names in [('ps', 'pixel', ('Water', 'WaterNoSpec', 'ProcWater', 'Magma')),
                                             ('vs', 'vertex', ('Magma',))]:
                    for name in names:
                        family = f'{stage}Liquid{name}'
                        for version in (2, 3):
                            archive = assets.read(f'shaders/{folder}/{stage}_{version}_0/{family}.bls')
                            for _, _, code in variants(archive) if archive else ():
                                binary.write_bytes(code)
                                subprocess.run([args.translator, binary, source], check=True)
                                signatures[signature(source, stage)] = (family, 'Magma' if name == 'Magma' else 'Water')
            finally:
                assets.close()
        seen = set()
        for folder in args.logs:
            for name, stage, key in re.findall(r"shader '([^']+)' \((ps|vs),[^\n]+? -> ([0-9a-f]+) ok",
                                               (folder / 'd3d11.log').read_text()):
                if key in seen:
                    continue
                if stage == 'vs' and name.startswith('Terrain:'):
                    kind = 'Terrain'
                elif stage == 'vs' and name.lower() == 'patter':
                    kind = 'RainSplash'
                elif stage == 'vs' and name.lower() == 'rain':
                    kind = 'RainStreak'
                elif stage == 'vs' and name.lower() == 'snowpoint':
                    kind = 'SnowPoint'
                elif stage == 'vs' and name.startswith('Diffuse_'):
                    kind = 'Actor'
                elif stage == 'vs' and name.startswith('MapObj'):
                    kind = 'Model'
                elif name in ('psLiquidMagma', 'vsLiquidMagma'):
                    kind = 'Magma'
                elif stage == 'ps' and name in ('psLiquidWater', 'psLiquidWaterNoSpec', 'psLiquidProcWater'):
                    kind = 'Water'
                elif stage == 'ps' and name == 'UI':
                    kind = 'UI'
                elif stage == 'ps' and name == 'FFXGlow:0':
                    kind = 'WorldGlow'
                elif stage == 'ps' and name.startswith(('psLiquid', 'Particle', 'UI', 'FFXBox4')):
                    kind = 'Boundary'
                else:
                    continue
                seen.add(key)
                signatures[signature(folder / f'd3d11_ok_{key}.hlsl', stage)] = (name, kind)
    lines = [f'case 0x{value:016x}ull: return Shader::{kind}; // {name}' for value, (name, kind) in sorted(signatures.items())]
    if not lines:
        raise ValueError('No stock shader signatures found')
    content = '\n'.join(lines) + '\n'
    if args.output:
        args.output.write_text(content, encoding='ascii')
    else:
        sys.stdout.write(content)


if __name__ == '__main__':
    main()
