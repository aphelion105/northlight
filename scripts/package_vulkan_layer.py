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

    python scripts/package_vulkan_layer.py                     build <out>/vklayer-package and its zip inside it
    python scripts/package_vulkan_layer.py --install DIR       also install into the client folder DIR
    python scripts/package_vulkan_layer.py --uninstall DIR     remove it from the client folder DIR

By default only the out folder is written. A game folder is touched only when it is named with --install
or --uninstall. Install refuses to replace a version.dll that is not Northlight's stub, and keeps an
existing northlight/ao.ini.
"""
import argparse
from contextlib import ExitStack
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths  # noqa: E402

STUB_SOURCE = northlight_paths.SRC / 'vklayer' / 'version_stub.cpp'
STUB_MARK = 'NorthlightLoaderVersion'
LAYER_FILES = ('VkLayer_northlight.dll', 'VkLayer_northlight.json')
DEFAULT_INI = """\
# Northlight Vulkan effects. Changes take effect while the game runs.
# strength: contact AO percent (0 to 200, default 100)
# radius:   yards
# masks:    1 keeps AO off water and spell effects
# fog:      1 fades AO with the game's fog
# haze:     horizon haze strength (0 to 100, default 50). Set to 0 to disable haze.
strength = 100
# AO method: 0 Contact, 1 HDAO, 2 HBAO+, 3 GTAO, 4 ASSAO. Quality: 0 High, 1 Medium, 2 Low.
aomethod = 0
aoquality = 0
# Preserve contact AO around skinned actors in High HBAO+ and GTAO.
aoactor = 1
radius = 2
masks = 1
fog = 1
haze = 50
# Start as a percentage of native fog distance, band in degrees.
hazestart = 75
hazeband = 6
hazeterrain = 1
hazeedge = 1
hazesolar = 1
# Rain and snow influence on horizon haze and regional fog (0 to 2).
rainfog = 1
bloom = 1
# Restore this share of the art layer's reduced nighttime ambient light.
nightbrightness = 50
# Imported outdoor atmosphere. Requires forever-atmosphere.bin beside the game executable.
worldfog = 1
# Use cached regional fog when the imported profile is inactive.
regionalfog = 0
# Use the local world-cache for terrain heights when available.
fogterrain = 1
# Animate the 3D noise in authored atmosphere profiles.
fognoise = 1
# Moving ground-level fog banks when the imported profile is inactive.
fogclouds = 1
fogclouddensity = 100
# Scatter one verified stock model point light through the active outdoor fog.
equipmentfog = 0
# Sky cloud artwork. Coverage is 0 to 100. Celestial style 1 uses the Forever orbit.
skyclouds = 0
skycloudvolume = 0
tideglassunderwater = 0
# Enables the Tideglass surface on supported ordinary-water draws. Restart after enabling.
tideglasssurface = 0
# Reflect visible scenery on the Tideglass surface.
tideglassreflections = 0
# Include nearby static world-cache scenery beyond the captured view.
staticmirror = 0
# Replay supported moving actors in full-resolution flat water reflections. Restart after enabling.
tideglassactormirror = 0
# Capture verified magma depth and prepare the Native halo. Restart after enabling.
tideglassmagma = 0
# Shade verified magma using the authored Tideglass patterns. Restart after enabling.
tideglassmagmashade = 0
# Apply the Native screen-space glow where typed magma coverage is available.
tideglassmagmaglow = 0
# Capture depth on both sides of a verified native magma draw block. Restart after enabling.
tideglassmagmabracket = 0
# Use the live routes of verified transports to draw analytic ship wakes.
tideglasswakes = 0
# Texture cavity for supported opaque WMO materials. Restart after changing this setting.
wmocavity = 0
# Terrain sheen for supported draws: none, auto, rain, or snow. Restart after changing this setting.
terrainweather = none
# Trace native precipitation on the supported terrain draw during a requested command capture. Restart after changing.
terrainweathertrace = 0
# Aurora strength, from 0 to 200 percent.
aurora = 0
skycloudcoverage = 32
celestialstyle = 0
# Supplemental SDR solar glare and veil, and lunar glare with verified local moon art.
celestialeffects = 0
rainlens = 1
rainlensstrength = 60
rainlenssize = 100
rainrivulets = 1
snowlens = 1
snowlensstrength = 60
snowlenssize = 100
snowfrost = 1
snowfroststrength = 70
sandlens = 1
sandlensstrength = 60
sandlenssize = 100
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


MINIZ_NOTICE = 'miniz-license.txt'
LEGACY_PACKAGE_FILES = (Path('version.dll'), *(Path('northlight') / name for name in (*LAYER_FILES, 'ao.ini')))
PACKAGE_FILES = (*LEGACY_PACKAGE_FILES, Path('northlight') / MINIZ_NOTICE)


def check_package_output(folder, archive_name=None):
    if not folder.exists():
        return
    if folder.resolve() != folder or not folder.is_dir():
        raise SystemExit(f'{folder} is not a Northlight package folder.')
    entries = {p.name for p in folder.iterdir()}
    if not entries:
        return
    allowed_entries = {'version.dll', 'northlight'}
    if archive_name and archive_name in entries:
        archive_path = folder / archive_name
        if archive_path.resolve() != archive_path or not archive_path.is_file():
            raise SystemExit(f'{folder} is not a Northlight package folder.')
        allowed_entries.add(archive_name)
    layer = folder / 'northlight'
    actual = {Path('version.dll'), *(Path('northlight') / p.name for p in layer.iterdir())} if layer.is_dir() else set()
    if (entries != allowed_entries or layer.resolve() != layer
            or actual not in (set(PACKAGE_FILES), set(LEGACY_PACKAGE_FILES))
            or any((folder / p).resolve() != folder / p or not (folder / p).is_file() for p in actual)
            or not is_stub(folder / 'version.dll')):
        raise SystemExit(f'{folder} is not a Northlight package folder.')


def build(out):
    """Build both outputs privately, then publish the package directory and its ZIP together."""
    out = out.parent.resolve() / out.name
    out.parent.mkdir(parents=True, exist_ok=True)
    archive = out / f'{out.name}.zip'
    check_package_output(out, archive.name)
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        stage = Path(tmp)
        compiled = stage / 'compiled'
        subprocess.run([sys.executable, str(northlight_paths.REPO / 'scripts' / 'build_vulkan_layer.py'),
                        '--out', str(compiled)], check=True)
        package = stage / 'package'
        layer = package / 'northlight'
        layer.mkdir(parents=True)
        shutil.copy2(build_stub(compiled), package / 'version.dll')
        for name in LAYER_FILES:
            shutil.copy2(compiled / name, layer / name)
        (layer / 'ao.ini').write_bytes(DEFAULT_INI.encode('ascii'))
        shutil.copy2(northlight_paths.REPO / 'licenses' / 'miniz.txt', layer / MINIZ_NOTICE)
        staged_zip = stage / archive.name
        with zipfile.ZipFile(staged_zip, 'w', zipfile.ZIP_DEFLATED) as z:
            for path in PACKAGE_FILES:
                z.write(package / path, path.as_posix())

        # Reserve the archive name across publishers. Keep the original folder here until both renames succeed.
        publish = out.with_name(out.name + '.publishing')
        publish.mkdir()
        previous = publish / 'previous'
        try:
            check_package_output(out, archive.name)
            if archive.exists():
                try:
                    with zipfile.ZipFile(archive) as existing:
                        owned = set(existing.namelist()) in ({p.as_posix() for p in PACKAGE_FILES},
                                                            {p.as_posix() for p in LEGACY_PACKAGE_FILES})
                except zipfile.BadZipFile:
                    owned = False
                if not owned:
                    raise SystemExit(f'{archive} is not a Northlight package ZIP.')
            with ExitStack() as rollback:
                if out.exists():
                    out.rename(previous)
                    rollback.callback(previous.rename, out)
                package.rename(out)
                rollback.callback(out.rename, package)
                staged_zip.replace(archive)
                rollback.pop_all()
            if previous.exists():
                (previous / archive.name).unlink(missing_ok=True)
                for path in PACKAGE_FILES:
                    (previous / path).unlink(missing_ok=True)
                if (previous / 'northlight').exists():
                    (previous / 'northlight').rmdir()
                previous.rmdir()
        finally:
            if not previous.exists():
                publish.rmdir()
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
    notice = package / 'northlight' / MINIZ_NOTICE
    if notice.is_file():
        shutil.copy2(notice, layer / MINIZ_NOTICE)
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
    for name in LAYER_FILES + (MINIZ_NOTICE, 'northlight-vklayer.log'):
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