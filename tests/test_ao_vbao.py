#!/usr/bin/env python3
# northlight-test: requires=glslang
"""Validate shared Visibility Bitmask AO (VBAO / SSAOVB) shader compilation, wiring, and math."""

from __future__ import annotations

import hashlib
import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'scripts'))
sys.path.insert(0, str(ROOT / 'tests'))

import build_vulkan_layer as bvl
from native_vbao_checks import check_native_vbao


def check_d3d9_baselines_unchanged() -> None:
    baselines = json.loads((ROOT / 'tests' / 'fixtures' / 'ao_baseline_sha256.json').read_text(encoding='utf-8'))
    compiled = ROOT / 'shaders' / 'compiled'
    for entry, digest in baselines.items():
        actual = hashlib.sha256((compiled / f'{entry}.bin').read_bytes()).hexdigest()
        assert actual == digest, f'D3D9 baseline {entry}.bin changed'


def check_wiring() -> None:
    qs = (ROOT / 'src' / 'core' / 'quality_settings.h').read_text(encoding='utf-8')
    assert '{"AOMethod",&Settings::aoMethod,0,5,{5,2,0}}' in qs
    assert '"VBAO"' in qs and 'value=="vbao"||value=="ssaovb"' in qs

    schema = (ROOT / 'src' / 'settings' / 'settings_schema.h').read_text(encoding='utf-8')
    assert 'SSAO,HDAO,HBAOPlus,GTAO,ASSAO,VBAO' in schema

    d3d9 = (ROOT / 'src' / 'proxy' / 'device_effect_resources.inl').read_text(encoding='utf-8')
    assert 'aoMethod<6?aoMethod:3' in d3d9
    shaders = ROOT / 'shaders'
    manifest = json.loads((shaders / 'shader-build.json').read_text(encoding='utf-8'))
    shared = (shaders / 'ao_vbao.hlsl').read_bytes()
    source_hash = hashlib.sha256((shaders / 'effects.hlsl').read_bytes() + b'\n' + shared).hexdigest()
    assert manifest['vbao_source_sha256'] == source_hash
    for mode in ('Only', 'ContactBloom'):
        digests = set()
        for tier in ('', 'Medium', 'Low'):
            name = 'VBAO' + mode + tier
            assert 'kVbao' + mode + tier + 'Shader' in d3d9
            entry = manifest['shaders'][name]
            assert entry['source_sha256'] == source_hash
            assert entry['static_instruction_slots'] <= 512 and entry['temporary_registers'] <= 32
            bytecode = (shaders / 'compiled' / f'{name}.bin').read_bytes()
            assert bytecode[:4] == bytes.fromhex('0003ffff'), name  # ps_3_0
            assert hashlib.sha256(bytecode).hexdigest() == entry['sha256']
            digests.add(entry['sha256'])
        assert len(digests) == 3, mode

    warmup = (ROOT / 'src' / 'vklayer' / 'pipeline_warmup_passes.inl').read_text(encoding='utf-8')
    assert 'for(unsigned method=0;method<6;++method)' in warmup

    d3d11_cmake = (ROOT / 'src' / 'd3d11' / 'CMakeLists.txt').read_text(encoding='utf-8')
    assert 'foreach(method IN ITEMS HDAO HBAOPlus GTAO ASSAO VBAO)' in d3d11_cmake
    assert 'ao_vbao.hlsl' in d3d11_cmake

    d3d11_addon = (ROOT / 'src' / 'd3d11' / 'd3d11_addon.cpp').read_text(encoding='utf-8')
    assert 'std::clamp(setting(L"AOMethod",0),0,5)' in d3d11_addon


def check_spirv_compilation() -> None:
    tool = bvl.glslang(None)
    with tempfile.TemporaryDirectory() as tmp:
        tmp_dir = Path(tmp)
        bvl.compile_ao_variants(tool, tmp_dir)
        check_native_vbao(tool, tmp_dir)
        for tier in ('', 'Medium', 'Low'):
            for prefix in ('matched_VBAOOnly', 'matched_AOBounce_VBAOOnly'):
                header = tmp_dir / f'{prefix}{tier}.h'
                assert header.is_file() and header.stat().st_size > 100, f'missing {header.name}'
        matched_h = (tmp_dir / 'ao_bloom_matched.h').read_text(encoding='utf-8')
        assert 'shaders[5][3]' in matched_h
        assert 'if (method > 5 || quality > 2) return {};' in matched_h
        assert 'matched_VBAOOnly_spv' in matched_h
        assert 'matched_AOBounce_VBAOOnly_spv' in matched_h


def _update_sectors(u0: float, u1: float, bitmask: int) -> int:
    u_min = max(0.0, min(1.0, min(u0, u1)))
    u_max = max(0.0, min(1.0, max(u0, u1)))
    start_bit = min(int(u_min * 32.0 + 0.5), 32)
    end_bit = min(int(u_max * 32.0 + 0.5), 32)
    if end_bit <= start_bit:
        return bitmask
    count = end_bit - start_bit
    span = 0xFFFFFFFF if count >= 32 else ((1 << count) - 1)
    return bitmask | ((span << start_bit) & 0xFFFFFFFF)


def check_sector_union() -> None:
    # ps_3_0 stores the 32 bits as eight 4-lane vectors. Exercise each interval
    # independently and over a non-empty mask, including repeated/overlapping spans.
    for a in range(33):
        for b in range(33):
            lanes = sum(1 << i for i in range(32) if abs(2 * i + 1 - (a + b)) < abs(a - b))
            for previous in (0, 0xA55A00FF, lanes):
                assert previous | lanes == _update_sectors(a / 32, b / 32, previous), (a, b)


def _cosine_sector_u(c: float, t: float, horizon_side: float) -> float:
    if c <= 0.0:
        return 1.0 if horizon_side > 0.0 else 0.0
    sin_theta = t / math.sqrt(max(c * c + t * t, 1e-12))
    return max(0.0, min(1.0, 0.5 * (1.0 + sin_theta)))


def check_cosine_bitmask_math() -> None:
    # 1. Flat surface: no samples above tangent plane -> 0 bits -> visibility 1.0.
    assert _update_sectors(1.0, 1.0, 0) == 0

    # 2. 90-degree vertical wall on +side (c > 0, t = 0 -> uFront = 0.5; back drops below horizon -> uBack = 1.0).
    # Exact cosine-weighted hemisphere integral for a 90-deg wall is 0.5 visibility (16/32 bits).
    u_front = _cosine_sector_u(1.0, 0.0, +1.0)
    u_back = _cosine_sector_u(-0.1, 1.0, +1.0)
    mask_wall = _update_sectors(u_front, u_back, 0)
    vis_wall = 1.0 - mask_wall.bit_count() / 32.0
    assert abs(vis_wall - 0.5) <= 1.0 / 32.0, f'90-deg wall vis={vis_wall}'

    # 3. Thin floating occluder on +side: front at 30 deg from normal, back at 45 deg (light passes underneath!).
    u_thin_front = _cosine_sector_u(math.cos(math.radians(30)), math.sin(math.radians(30)), +1.0)
    u_thin_back = _cosine_sector_u(math.cos(math.radians(45)), math.sin(math.radians(45)), +1.0)
    mask_thin = _update_sectors(u_thin_front, u_thin_back, 0)
    mask_infinite = _update_sectors(u_thin_front, 1.0, 0)
    vis_thin = 1.0 - mask_thin.bit_count() / 32.0
    vis_inf = 1.0 - mask_infinite.bit_count() / 32.0
    assert vis_thin > vis_inf + 0.1, f'thin occluder should leak light behind: thin={vis_thin}, inf={vis_inf}'

    # 4. Disjoint multi-occluder slice: thin slat [30..45 deg] + lower wall [70..90 deg] both accumulate.
    u_low_front = _cosine_sector_u(math.cos(math.radians(70)), math.sin(math.radians(70)), +1.0)
    mask_both = _update_sectors(u_low_front, 1.0, mask_thin)
    assert mask_both.bit_count() > mask_thin.bit_count()
    assert mask_both.bit_count() < mask_infinite.bit_count()


def main() -> None:
    check_d3d9_baselines_unchanged()
    check_wiring()
    check_cosine_bitmask_math()
    check_sector_union()
    check_spirv_compilation()
    print('PASS: test_ao_vbao')


if __name__ == '__main__':
    main()
