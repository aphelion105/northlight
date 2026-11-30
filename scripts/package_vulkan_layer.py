#!/usr/bin/env python3
"""Package, install or remove Northlight's Vulkan layer for the stock WowClient64.exe -vulkan.

The package holds the version.dll loader stub (src/vklayer/version_stub.cpp) and the layer:

    version.dll                        loader stub: enables the layer when the client starts
    northlight/VkLayer_northlight.dll  the layer (scripts/build_vulkan_layer.py)
    northlight/VkLayer_northlight.json its loader manifest
    northlight/ao.ini                  settings, re-read while the game runs

With these in the client folder, starting WowClient64.exe -vulkan in any way (the game's launcher, a
shortcut) runs Northlight. Nothing is written outside the client folder and no registry key is set.
Removing version.dll (or setting NORTHLIGHT_DISABLE=1) turns it off.

    python scripts/package_vulkan_layer.py                     build <out>/vklayer-package and its zip
    python scripts/package_vulkan_layer.py --install DIR       also install into the client folder DIR
    python scripts/package_vulkan_layer.py --uninstall DIR     remove it from the client folder DIR

By default only the out folder is written. A game folder is touched only when it is named with --install
or --uninstall. Install refuses to replace a version.dll that is not Northlight's stub, and keeps an
existing northlight/ao.ini.
"""
import argparse
import shutil
import struct
import subprocess
import sys
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths  # noqa: E402

STUB_SOURCE = northlight_paths.SRC / 'vklayer' / 'version_stub.cpp'
STUB_MARK = 'NorthlightLoaderVersion'
LAYER_FILES = ('VkLayer_northlight.dll', 'VkLayer_northlight.json')
DEFAULT_INI = """\
# Northlight contact AO. This file is re-read about twice a second while the game runs.
# strength: percent (0 turns the effect off, 100 is Northlight's default, up to 200)
# radius:   yards
# masks:    1 keeps AO off water and spell effects
# fog:      1 fades AO with the game's fog
strength = 100
radius = 2
masks = 1
fog = 1
"""


def pe_exports(path):
    """Names a PE file exports, or an empty set when it has no export table."""
    data = Path(path).read_bytes()
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    if data[pe:pe + 4] != b'PE\0\0':
        raise ValueError(f'{path} is not a PE file')
    sections = struct.unpack_from('<H', data, pe + 6)[0]
    optional_size = struct.unpack_from('<H', data, pe + 20)[0]
    optional = pe + 24
    magic = struct.unpack_from('<H', data, optional)[0]
    directories = optional + (112 if magic == 0x20b else 96)
    export_rva = struct.unpack_from('<I', data, directories)[0]
    if not export_rva:
        return set()
    table = optional + optional_size
    spans = [struct.unpack_from('<IIII', data, table + 40 * i + 8) for i in range(sections)]

    def offset(rva):
        for size, address, raw_size, raw in spans:
            if address <= rva < address + max(size, raw_size):
                return rva - address + raw
        raise ValueError(f'RVA {rva:#x} outside the sections of {path}')

    base = offset(export_rva)
    count, names = struct.unpack_from('<II', data, base + 24)[0], struct.unpack_from('<I', data, base + 32)[0]
    result = set()
    for i in range(count):
        at = offset(struct.unpack_from('<I', data, offset(names) + 4 * i)[0])
        result.add(data[at:data.index(b'\0', at)].decode('ascii'))
    return result


def build_stub(out):
    """Compiles the loader stub to out/version.dll and checks it forwards every system version.dll export."""
    out.mkdir(parents=True, exist_ok=True)
    dll = out / 'version.dll'
    subprocess.run([str(northlight_paths.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O2',
                    '-shared', '-Wall', '-Werror', str(STUB_SOURCE), '-o', str(dll)],
                   env=northlight_paths.zig_env(), check=True)
    exports = pe_exports(dll)
    system = Path(r'C:\Windows\System32\version.dll')
    if system.is_file():
        missing = pe_exports(system) - exports
        if missing:
            raise SystemExit(f'version.dll stub lacks exports of the system DLL: {sorted(missing)}')
    if STUB_MARK not in exports:
        raise SystemExit(f'version.dll stub lacks {STUB_MARK}')
    return dll


def build(out):
    """Builds the layer and the stub into out (the package folder); returns the zip path."""
    if out.exists():
        shutil.rmtree(out)
    layer_build = out.parent / 'vklayer-package-build'
    subprocess.run([sys.executable, str(northlight_paths.REPO / 'scripts' / 'build_vulkan_layer.py'),
                    '--out', str(layer_build)], check=True)
    out.mkdir(parents=True)
    shutil.copy2(build_stub(layer_build / 'stub'), out / 'version.dll')   # without the .lib and .pdb
    (out / 'northlight').mkdir()
    for name in LAYER_FILES:
        shutil.copy2(layer_build / name, out / 'northlight' / name)
    (out / 'northlight' / 'ao.ini').write_bytes(DEFAULT_INI.encode('ascii'))
    archive = out.with_suffix('.zip')
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as z:
        for path in sorted(out.rglob('*')):
            if path.is_file():
                z.write(path, path.relative_to(out).as_posix())
    return archive


def is_stub(path):
    try:
        return STUB_MARK in pe_exports(path)
    except (OSError, ValueError, struct.error):
        return False


def client_dir(path):
    folder = Path(path)
    if not (folder / 'WowClient64.exe').is_file():
        raise SystemExit(f'No WowClient64.exe in {folder}')
    return folder


def install(package, folder):
    target = folder / 'version.dll'
    if target.exists() and not is_stub(target):
        raise SystemExit(f'{target} exists and is not the Northlight loader stub; not replacing it.')
    layer = folder / 'northlight'
    layer.mkdir(exist_ok=True)
    for name in LAYER_FILES:
        shutil.copy2(package / 'northlight' / name, layer / name)
    if not (layer / 'ao.ini').exists():
        shutil.copy2(package / 'northlight' / 'ao.ini', layer / 'ao.ini')
    shutil.copy2(package / 'version.dll', target)
    print(f'Installed into {folder}: version.dll, northlight\\ ({", ".join(LAYER_FILES)}, ao.ini)')


def uninstall(folder):
    target = folder / 'version.dll'
    if target.exists():
        if not is_stub(target):
            raise SystemExit(f'{target} is not the Northlight loader stub; not removing it.')
        target.unlink()
    layer = folder / 'northlight'
    for name in LAYER_FILES + ('northlight-vklayer.log',):
        (layer / name).unlink(missing_ok=True)
    print(f'Removed Northlight from {folder} (kept {layer / "ao.ini"} if present).')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    group = ap.add_mutually_exclusive_group()
    group.add_argument('--install', metavar='DIR', help='also install the package into this client folder')
    group.add_argument('--uninstall', metavar='DIR', help='remove Northlight from this client folder')
    ap.add_argument('--out', type=Path, help='package folder (default <out>/vklayer-package)')
    args = ap.parse_args()
    if args.uninstall is not None:
        uninstall(client_dir(args.uninstall))
        return
    package = args.out or northlight_paths.out() / 'vklayer-package'
    archive = build(package)
    print(f'{package}\n{archive}')
    if args.install is not None:
        install(package, client_dir(args.install))


if __name__ == '__main__':
    main()
