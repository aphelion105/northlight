#!/usr/bin/env python3
"""Build the Northlight Vulkan layer (src/vklayer) into <out>/vklayer.

Compiles src/vklayer/*.vert and *.frag to SPIR-V headers, then writes VkLayer_northlight.dll and its
loader manifest VkLayer_northlight.json. Load it into the stock client with
scripts/launch_vulkan_layer.ps1 (development), or package it for players with scripts/package_vulkan_layer.py.
Vulkan headers: --vulkan-headers, VULKAN_SDK, or tools/Vulkan-Headers-*/ (KhronosGroup/Vulkan-Headers).
glslang: --glslang, VULKAN_SDK, or tools/glslang-*/bin (KhronosGroup/glslang release).
"""
import argparse
import json
import os
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths  # noqa: E402

LAYER = 'VK_LAYER_NORTHLIGHT'
SOURCE = northlight_paths.SRC / 'vklayer' / 'vk_layer_northlight.cpp'


def headers(explicit):
    candidates = [Path(explicit)] if explicit else []
    if os.environ.get('VULKAN_SDK'):
        candidates.append(Path(os.environ['VULKAN_SDK']) / 'Include')
    candidates += [p / 'include' for p in sorted(northlight_paths.tools().glob('Vulkan-Headers-*'), reverse=True)]
    for c in candidates:
        if (c / 'vulkan' / 'vk_layer.h').is_file():
            return c
    raise SystemExit('build_vulkan_layer.py: Vulkan headers not found (pass --vulkan-headers, set VULKAN_SDK, '
                     'or place KhronosGroup/Vulkan-Headers in tools/Vulkan-Headers-<tag>).')


def glslang(explicit):
    candidates = [Path(explicit)] if explicit else []
    if os.environ.get('VULKAN_SDK'):
        candidates.append(Path(os.environ['VULKAN_SDK']) / 'Bin' / 'glslang.exe')
    candidates += sorted(northlight_paths.tools().glob('glslang-*/bin/glslang*'), reverse=True)
    for c in candidates:
        if c.is_file():
            return c
    raise SystemExit('build_vulkan_layer.py: glslang not found (pass --glslang, set VULKAN_SDK, '
                     'or extract a KhronosGroup/glslang release to tools/glslang-<version>).')


def compile_shaders(tool, generated):
    """src/vklayer/*.vert|*.frag -> <generated>/<name>_<stage>.h, a uint32_t array named like the file."""
    generated.mkdir(parents=True, exist_ok=True)
    layer = northlight_paths.SRC / 'vklayer'
    lens = Path(__file__).resolve().parent / 'integrations/wowdecomp/shaders/WeatherLens.vert'
    for source in [*sorted(layer.glob('*.vert')), *sorted(layer.glob('*.frag')), lens]:
        name = source.stem + '_' + source.suffix[1:]
        flags = ['-DNORTHLIGHT_LAYER_RAIN=1'] if source == lens else []
        if source.name in ('lens_rain.frag', 'lens_deposit.frag', 'lens_grit.frag'):
            flags.append('-I' + str(northlight_paths.SHADERS))
        result = subprocess.run([str(tool), '-V', '--target-env', 'vulkan1.2', *flags, '--vn', name + '_spv',
                                 '-o', str(generated / (name + '.h')), str(source)], capture_output=True, text=True)
        if result.returncode:
            raise SystemExit(f'glslang failed on {source.name}: {result.stdout}{result.stderr}')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--vulkan-headers', help='directory that contains vulkan/vk_layer.h')
    ap.add_argument('--glslang', help='glslang executable')
    ap.add_argument('--out', type=Path, help='output directory (default <out>/vklayer)')
    args = ap.parse_args()
    include = headers(args.vulkan_headers)
    out = args.out or northlight_paths.out() / 'vklayer'
    out.mkdir(parents=True, exist_ok=True)
    generated = out / 'generated'
    compile_shaders(glslang(args.glslang), generated)
    dll = out / 'VkLayer_northlight.dll'
    command = [str(northlight_paths.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O2', '-shared',
               '-Wall', '-Wno-unused-function', '-Wno-dll-attribute-on-redeclaration', '-I', str(include), '-I', str(generated), '-I', str(northlight_paths.SRC / 'water'), '-I', str(northlight_paths.SRC / 'lights'),
               '-I', str(northlight_paths.SRC / 'core'), str(SOURCE), '-o', str(dll), '-luser32']
    result = subprocess.run(command, env=northlight_paths.zig_env())
    if result.returncode:
        raise SystemExit(result.returncode)
    manifest = {
        'file_format_version': '1.2.0',
        'layer': {
            'name': LAYER,
            'type': 'GLOBAL',
            'library_path': '.\\' + dll.name,
            'api_version': '1.4.0',
            'implementation_version': '1',
            'description': 'Northlight effects for the stock WowClient64.exe -vulkan',
        },
    }
    (out / 'VkLayer_northlight.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    print(f'{dll}\n{out / "VkLayer_northlight.json"}')


if __name__ == '__main__':
    main()
