"""Compile the Northlight and Tideglass shader inventories to D3D11 DXBC.

The manifest records shader compilation separately from runtime integration.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
import northlight_paths as fp
from d3d11_shader_sources import materialize
from shader_sources import VBAO_ENTRIES

SOURCES = {
    'aurora': 'aurora_emission', 'auto-bump': 'auto_bump_capture', 'celestial-disc': 'celestial_disc_effects',
    'fog-volume': 'fog_volume', 'hdr': 'hdr_effects', 'local-light': 'local_light_effects',
    'shadow-transition': 'shadow_transition', 'static-shadow': 'static_shadow_effects',
    'surface': 'surface_effects', 'world': 'world_effects', '': 'effects',
}


def programs():
    for manifest in sorted(fp.SHADERS.glob('*shader-build.json')):
        group = manifest.name.removesuffix('shader-build.json').rstrip('-')
        for name, metadata in json.loads(manifest.read_text())['shaders'].items():
            source = SOURCES[group]
            entry = name.split('-')[0]
            defines = []
            if group == 'world' and entry in ('WorldNormals', 'WorldNormalsNoDistance', 'WorldNormalsView'):
                source = 'world_normals'
            elif group == 'auto-bump':
                if entry.startswith('AutoNormal'):
                    source = 'auto_normal_generate'
                elif entry.startswith('Parallax'):
                    source = 'auto_parallax_prefix'
                elif entry.startswith('BumpShared'):
                    source, entry = 'auto_bump_shared', entry.replace('BumpShared', 'Bump', 1)
            elif group == 'fog-volume' and entry.endswith('Transition'):
                entry = entry.removesuffix('Transition')
                defines = ['/DVOLUME_TRANSITION=1']
            elif not group:
                if 'Actor' in entry:
                    source = 'ao_actor'
                elif entry in VBAO_ENTRIES:
                    source = 'ao_vbao'
                elif entry.startswith(('Rain', 'Tideglass')):
                    source = 'rain_mask'
                elif entry.startswith('Water'):
                    source = 'water_distance'
            binary = (fp.COMPILED / (name + '.bin')).read_bytes()
            if hashlib.sha256(binary).hexdigest() != metadata['sha256']:
                raise ValueError(f'Stale D3D9 input: {name}')
            stage = {b'\xff\xff': 'ps', b'\xfe\xff': 'vs'}[binary[2:4]]
            yield (name, 'northlight', source + '.hlsl', entry, stage, defines)
    for source in sorted((fp.REPO / 'tideglass/shaders').glob('*.hlsl')):
        name, stage = source.stem.rsplit('_', 1)
        if stage not in ('ps', 'vs'):
            raise ValueError(f'Unknown Tideglass shader stage: {source}')
        yield (stage + '_' + name, 'tideglass', source.name, 'main', stage, [])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--fxc', default='fxc')
    parser.add_argument('--translator', type=Path, help='Stock translator for legacy binary-only light helpers')
    parser.add_argument('--output', type=Path, required=True, help='New output directory')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory(dir=args.output) as work:
        root = Path(work)
        materialize(fp.SHADERS.glob('*.hlsl*'), root / 'northlight')
        materialize((fp.REPO / 'tideglass/shaders').glob('*.hlsl*'), root / 'tideglass')

        def compile_one(program):
            name, family, source, entry, stage, defines = program
            target = args.output / family / (name + '.cso')
            target.parent.mkdir(exist_ok=True)
            profile = stage + '_5_0'
            if name.startswith('NativeLocalLightingLegacy'):
                if not args.translator:
                    return dict(name=name, family=family, errors=['The binary-only light helper requires --translator'])
                source = name + '.hlsl'
                subprocess.run([args.translator, fp.COMPILED / (name + '.bin'), root / family / source], check=True)
                entry = 'main'
            result = subprocess.run([args.fxc, '/nologo', '/Gec', '/T', profile, '/E', entry,
                                     *defines, '/Fo', target, root / family / source], capture_output=True)
            record = dict(family=family, name=name, source=source, entry=entry, profile=profile)
            if result.returncode:
                errors = (result.stdout + result.stderr).decode(errors='replace')
                record['errors'] = [re.sub(r'^.*?([^\\/]+\(\d+,.*)$', r'\1', line) for line in
                                    errors.splitlines() if 'error X' in line]
                if not record['errors']:
                    record['errors'] = [errors.strip()]
            else:
                record['sha256'] = hashlib.sha256(target.read_bytes()).hexdigest()
            return record

        with ThreadPoolExecutor(max_workers=4) as pool:
            records = list(pool.map(compile_one, programs()))
    failed = [r for r in records if 'errors' in r]
    (args.output / 'manifest.json').write_text(json.dumps(records, indent=2) + '\n', encoding='utf-8')
    print(f'{len(records)-len(failed)}/{len(records)} shader programs compiled; {len(failed)} failed.')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
