"""Build native SpellFog derivatives using the stock client shader archive."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
import northlight_paths as fp
fp.use_source_modules()
sys.path.insert(0, str(fp.REPO / 'scripts'))
from d3d11_shader_catalog import instruction_hash
from extract_signatures import fnv1a64, variants
from world_scene_builder import Assets


def build(client, translator, fxc, output):
    assets = Assets(client=client, archives='stock')
    programs = set()
    try:
        for path in sorted(assets.providers):
            if re.fullmatch(r'shaders\\pixel\\ps_[23]_0\\combiners_[^\\]+\.bls', path):
                stage = 'ps'
            elif re.fullmatch(r'shaders\\vertex\\vs_[23]_0\\(?:cdiffuse_t1|color_t1|color_proj_proj|diffuse_proj_proj)\.bls', path):
                stage = 'vs'
            else:
                continue
            programs.update((stage, code) for _, _, code in variants(assets.read(path)))
    finally:
        assets.close()
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        def compile_one(program):
            stage, code = program
            stem = Path(tmp) / f'{stage}-{fnv1a64(code):016x}'
            source, native, shader = (stem.with_suffix(ext) for ext in ('.hlsl', '.bin', '.cso'))
            native.write_bytes(code)
            if subprocess.run([translator, native, source], capture_output=True).returncode:
                return None
            text = source.read_text()
            if stage == 'ps' and ('SV_Target1' in text or 'SV_Depth' in text or 'register(b13)' in text or
                                  'float4 pos : SV_Position;' not in text or text.count('  return OUT;') != 1 or
                                  text.count('  float4 oC0 : SV_Target0;') != 1):
                return None

            def fxc_bytes():
                subprocess.run([fxc, '/nologo', '/O1', '/E', 'main', '/T', stage+'_5_0',
                                '/I', fp.SRC/'d3d11', '/Fo', shader, source],
                               check=True, stdout=subprocess.DEVNULL)
                return shader.read_bytes()

            key = instruction_hash(fxc_bytes())
            if stage == 'vs':
                return stage, key, b''
            source.write_text('#include "d3d11_spell_fog.hlsl"\n' + text.replace(
                '  float4 oC0 : SV_Target0;', '  float4 oC0 : SV_Target0;\n  float4 opacity : SV_Target1;').replace(
                '  return OUT;', '  OUT.oC0 = nlFogSpell(OUT.oC0, IN.pos);\n  OUT.opacity = OUT.oC0;\n  return OUT;'))
            return stage, key, fxc_bytes()

        vertices, pixels = set(), {}
        with ThreadPoolExecutor(max_workers=4) as pool:
            for record in pool.map(compile_one, sorted(programs)):
                if record:
                    stage, key, code = record
                    if stage == 'vs':
                        vertices.add(key)
                    else:
                        pixels.setdefault(key, code)
        if not vertices or not pixels:
            raise ValueError('Missing native SpellFog vertex or pixel programs')
        built = Path(tmp) / output.name
        with built.open('wb') as stream:
            stream.write(b'NLSPELL3' + struct.pack('<II', len(vertices), len(pixels)))
            for key in sorted(vertices):
                stream.write(struct.pack('<Q', key))
            for key, code in sorted(pixels.items()):
                stream.write(struct.pack('<QI', key, len(code)) + code)
        built.replace(output)
    print(f'{len(vertices)} native SpellFog vertex identities, {len(pixels)} pixel derivatives')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--client', required=True, type=Path)
    parser.add_argument('--translator', required=True, type=Path)
    parser.add_argument('--fxc', default='fxc')
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    build(args.client, args.translator, args.fxc, args.output)
