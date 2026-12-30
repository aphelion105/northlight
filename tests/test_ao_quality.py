#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,zig,client
"""Production quality variants retain the existing AO and grazing contracts."""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import northlight_paths as fp


def main():
    assert os.name == 'nt', 'Requires Windows D3D9'
    from windows_gpu_guard import processes
    processes()
    output = Path(os.environ.get('NORTHLIGHT_TEST_OUTPUT_DIR', ROOT / 'out')) / 'ao-quality'
    output.mkdir(parents=True, exist_ok=True)
    backend = Path(os.environ['NORTHLIGHT_TEST_D3D9']) if os.environ.get('NORTHLIGHT_TEST_D3D9') else fp.client_root() / 'renderer-backends/dxvk2/dxvk2_d3d9.dll'
    baseline = json.loads((ROOT / 'tests/fixtures/ao_baseline_sha256.json').read_text())
    for entry, digest in baseline.items():
        assert hashlib.sha256((fp.COMPILED / (entry + '.bin')).read_bytes()).hexdigest() == digest, entry + ' High bytecode changed'
    # Count the loop trip counts in the actual Microsoft disassembly, rather
    # than checking source labels that could disagree with the compiled kernel.
    counts = {'HDAO': ([4, 4], [4, 2], [4, 2]), 'HBAOPlus': ([8, 4], [6, 3], [4, 4]), 'GTAO': ([4, 4], [3, 4], [2, 4]), 'ASSAO': ([12], [5], [3])}
    for method, expected in counts.items():
        for quality, trips in zip(('', 'Medium', 'Low'), expected):
            assembly = (fp.COMPILED / (method + 'ContactBloom' + quality + '.bin.asm')).read_text()
            constants = dict(re.findall(r'\bdefi\s+(i\d+),\s*(\d+),', assembly))
            actual = [int(constants[register]) for register in re.findall(r'\brep\s+(i\d+)\b', assembly)]
            assert actual == trips, (method, quality, actual, trips)
    # High reorders the complete progressive pattern for locality. Counts
    # alone cannot catch a duplicated pair replacing a different direction.
    source = (fp.SHADERS / 'effects.hlsl').read_text()
    high = source.split('AssaoHighPattern[12] = {', 1)[1].split('};', 1)[0]
    indices = [int(index) for index in re.findall(r'AssaoPattern\[(\d+)\]', high)]
    assert sorted(indices) == list(range(12)), indices
    # Two pattern lookups and four depth samples per iteration retain all
    # twelve pairs in the same order as the regular High implementation.
    for parity, name in enumerate(('Even', 'Odd')):
        pattern = source.split('Assao' + name + 'Pattern[6]={', 1)[1].split('};', 1)[0]
        taps = [int(index) for index in re.findall(r'AssaoHighPattern\[(\d+)\]', pattern)]
        assert taps == list(range(parity, 12, 2)), (name, taps)
    paired = (fp.COMPILED / 'ASSAOOnlyPaired.bin.asm').read_text()
    constants = dict(re.findall(r'\bdefi\s+(i\d+),\s*(\d+),', paired))
    [(register, body)] = re.findall(r'\brep\s+(i\d+)\b(.*?)\bendrep\b', paired, re.S)
    assert int(constants[register]) == 6 and len(re.findall(r'\btexldl\b.*?\bs1\b', body)) == 4
    executables = {}
    for stand in ('ao_methods_gpu', 'gtao_grazing_gpu', 'ao_grid_gpu'):
        exe = output / (stand + '.exe')
        subprocess.run([str(fp.zig()), 'c++', '-target', fp.zig_target(), '-std=c++17', '-O2', '-UNDEBUG',
                        '-Wno-return-type', *fp.include_flags(), str(ROOT / 'tests' / (stand + '.cpp')),
                        '-luser32', '-o', str(exe)], env=fp.zig_env(), check=True)
        executables[stand] = exe
    if backend.name.lower() == 'dxvk_d3d9.dll':
        with (output / 'ASSAO-High-paired-grid.log').open('w') as log:
            subprocess.run([str(executables['ao_grid_gpu']), str(fp.COMPILED / 'ASSAOOnly.bin'),
                            str(fp.COMPILED / 'ASSAOOnlyPaired.bin'), str(backend)],
                           cwd=output, stdout=log, check=True, timeout=120)
    vbao_images = {}
    for quality in ('', 'Medium', 'Low'):
        with (output / ('ASSAO-' + (quality or 'High') + '-grid.log')).open('w') as log:
            subprocess.run([str(executables['ao_grid_gpu']),
                str(fp.COMPILED / ('ASSAOContactBloom' + quality + '.bin')),
                str(fp.COMPILED / ('ASSAOOnly' + quality + '.bin')), str(backend), '--alpha-only'],
                cwd=output, stdout=log, check=True, timeout=120)
        methods = output / ((quality or 'High') + '-methods.json')
        subprocess.run([str(executables['ao_methods_gpu']), str(fp.COMPILED), str(backend), str(methods), quality], cwd=output, check=True, timeout=120)
        result = json.loads(methods.read_text())
        assert result['case_count'] == 219 and result['failures'] == 0, result
        # The PGM contains one groove per method, side by side in AOMethod order.
        # Compare actual pixels so duplicate quality bindings cannot pass on names alone.
        header, size, maximum, pixels = Path(str(methods) + '.pgm').read_bytes().split(b'\n', 3)
        width, height = map(int, size.split())
        assert header == b'P5' and maximum == b'255' and width % 6 == 0 and len(pixels) == width * height
        vbao = b''.join(pixels[i - width // 6:i] for i in range(width, len(pixels) + 1, width))
        tier = quality or 'High'
        for other, reference in vbao_images.items():
            assert sum(abs(a - b) > 1 for a, b in zip(vbao, reference)) > 10, ('VBAO tiers match', tier, other)
        vbao_images[tier] = vbao
        print(f'VBAO {tier}: minimum groove visibility {min(vbao)}/255')
        grazing = output / ((quality or 'High') + '-grazing.json')
        subprocess.run([str(executables['gtao_grazing_gpu']), str(fp.COMPILED / ('GTAOContactBloom' + quality + '.bin')), str(backend), str(grazing)], cwd=output, check=True, timeout=60)
        result = json.loads(grazing.read_text())
        assert result['case_count'] == 48 and result['failures'] == 0, result
        assert all(case['min'] < .99 and case['dark'] > 0 for case in result['cases'] if case['shape'] == 3), 'Real concave contact was lost'
        grazing = output / ('ASSAO-' + (quality or 'High') + '-grazing.json')
        subprocess.run([str(executables['gtao_grazing_gpu']), str(fp.COMPILED / ('ASSAOContactBloom' + quality + '.bin')), str(backend), str(grazing)], cwd=output, check=True, timeout=60)
        result = json.loads(grazing.read_text())
        assert result['case_count'] == 48 and result['failures'] == 0, result
        assert all(case['min'] < .99 and case['dark'] > 0 for case in result['cases'] if case['shape'] == 3), 'ASSAO lost real concave contact'
    print('PASS High/Medium/Low: 219 AO cases each, distinct VBAO tiers, exact HDR alpha/fallback RGB; GTAO and ASSAO: 48 grazing assertions per quality; ASSAO FP16/32/MSAA/odd-grid/partition parity; exact compiled loop counts and approved High bytecode')


if __name__ == '__main__':
    main()
