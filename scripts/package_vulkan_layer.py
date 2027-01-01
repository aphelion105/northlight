#!/usr/bin/env python3
"""Package, install or remove Northlight's Vulkan layer for the stock WowClient64.exe -vulkan.

The package holds the version.dll loader stub (src/vklayer/version_stub.cpp) and the layer:

    version.dll                        loader stub: enables the layer when the client starts
    northlight/northlight.vulkan.dll  the layer (scripts/build_vulkan_layer.py)
    northlight/northlight.vulkan.manifest.json its loader manifest
    northlight/northlight.debug.ini                  diagnostics only (effects live in northlight-quality.ini)

Extract the player ZIP and run Install.cmd to refresh a managed cache and install the layer.
Use Install.cmd "C:\\Games\\WoW" --cache-only to refresh an existing cache without installing Vulkan.
With the payload installed,
starting WowClient64.exe -vulkan in any way (the game's launcher, a
shortcut) runs Northlight. Cache tools use the package work directory. No registry key is set.
Removing version.dll (or setting NORTHLIGHT_DISABLE=1) turns it off.

    python scripts/package_vulkan_layer.py                     build <out>/vklayer-package and its zip inside it
    python scripts/package_vulkan_layer.py --install DIR       build <out>/vklayer-package (without its zip) and install into DIR
    python scripts/package_vulkan_layer.py --install DIR --package EXTRACTED_DIR
    python scripts/package_vulkan_layer.py --uninstall DIR     remove it from the client folder DIR

By default only the out folder is written. A game folder is touched only when it is named with --install
or --uninstall. Install refuses to replace a version.dll that is not Northlight's stub, and keeps an
existing northlight/northlight.debug.ini. It sets gxDxgiPresent to 0 in WTF/Config.wtf.
"""
import argparse
import codecs
from contextlib import ExitStack
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths  # noqa: E402
from renderer import aurora_mask_art  # noqa: E402
from renderer.northlight_install import INSTALL as windows, Failed, Installer, Package, Refusal, locked  # noqa: E402

STUB_SOURCE = northlight_paths.SRC / 'vklayer' / 'version_stub.cpp'
STUB_MARK = 'NorthlightLoaderVersion'
LAYER_FILES = ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json')
DEFAULT_INI = """# Diagnostics only. Northlight effects are set in northlight-quality.ini, northlight-renderer.ini and water.ini (or in game with Ctrl+Shift+F11).
# Changes take effect while the game runs. Any other key here is ignored.
# near, far: projection planes in yards. fov: diagonal field of view in degrees. depthmax: viewport depth range (0.1 to 1).
# live: 1 reads the projection from the game, 0 uses the fallback near/far/fov.
# debug: 0 off, 1 or more shows a layer debug view. masks: 1 replays the water and effect masks.
# hide: draw classes to drop, e.g. liquid,particle (none shows all).
near = 0.2
far = 2500
fov = 92.2
depthmax = 0.94
live = 1
debug = 0
masks = 1
hide = none
# Trace the equipment fog source.
equipmentfogtrace = 0
# Capture depth on both sides of a verified native magma draw block. Restart after enabling.
tideglassmagmabracket = 0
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
    subprocess.run([str(northlight_paths.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++23', '-O2',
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
LEGACY_PACKAGE_FILES = (Path('version.dll'), *(Path('northlight') / name for name in (*LAYER_FILES, 'northlight.debug.ini')))
PACKAGE_FILES = (*LEGACY_PACKAGE_FILES, Path('northlight') / MINIZ_NOTICE)


SHIMMER_FILE = 'northlight-heat-shimmer.json'
DEFAULT_FILES = windows.APPEARANCE_FILES
PLAYER_APP_FILES = (
    'scripts/package_vulkan_layer.py',
    'northlight_paths.py',
    'client_archives.py',
    'renderer/northlight_install.py',
    'renderer/aurora_mask_art.py',
    'renderer/instance_maps.py',
    'renderer/windows-package/install.py',
    *DEFAULT_FILES.values(),
)
PLAYER_LAUNCHER = (
    '@echo off\r\n'
    'setlocal\r\n'
    'chcp 65001 >nul\r\n'
    '"%~dp0runtime\\python.exe" -I -B -X utf8 "%~dp0app\\scripts\\package_vulkan_layer.py" '
    '--package "%~dp0payload" --install %*\r\n'
    'set "result=%errorlevel%"\r\n'
    'if "%~1"=="" pause\r\n'
    'exit /b %result%\r\n'
)


def player_runtime():
    # Keep compiler and dependency discovery outside the shipped installer.
    from renderer import build_packages as packages
    return packages.windows_cache_runtime('vk-stormlib', exclude=PLAYER_APP_FILES)


def write_player_archive(package, archive):
    """Write a player ZIP using a verified payload and the pinned Windows Python."""
    check_package_output(package.resolve(), f'{package.name}.zip')
    runtime = player_runtime()
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr('Install.cmd', PLAYER_LAUNCHER.encode('ascii'))
        for path in PACKAGE_FILES:
            z.write(package / path, f'payload/{path.as_posix()}')
        for path in PLAYER_APP_FILES:
            z.write(northlight_paths.REPO / path, f'app/{path}')
        for name, data in runtime.items():
            z.writestr(name, data)
    return {
        'Install.cmd', *(f'payload/{path.as_posix()}' for path in PACKAGE_FILES),
        *(f'app/{path}' for path in PLAYER_APP_FILES), *runtime,
    }


def check_package_output(folder, archive_name=None, *, allow_unrelated=False, archive_members=None):
    if not folder.exists():
        return
    if folder.resolve() != folder or not folder.is_dir():
        raise SystemExit(f'{folder} is not a Northlight package folder.')
    entries = {p.name for p in folder.iterdir()}
    layer = folder / 'northlight'
    if allow_unrelated:
        client_executable = folder / 'WowClient64.exe'
        if client_executable.exists() or client_executable.is_symlink():
            raise SystemExit(f'{folder} is not a Northlight package folder.')
        if layer.exists() or layer.is_symlink():
            if layer.resolve() != layer or not layer.is_dir():
                raise SystemExit(f'{folder} is not a Northlight package folder.')
            for path in layer.iterdir():
                if path.name in {p.name for p in PACKAGE_FILES if p.parent == Path('northlight')}:
                    if path.resolve() != path or not path.is_file():
                        raise SystemExit(f'{folder} is not a Northlight package folder.')
        stub = folder / 'version.dll'
        if stub.exists() or stub.is_symlink():
            if stub.resolve() != stub or not stub.is_file() or not is_stub(stub):
                raise SystemExit(f'{folder} is not a Northlight package folder.')
        if archive_name and archive_name in entries:
            archive_path = folder / archive_name
            if archive_path.resolve() != archive_path or not archive_path.is_file():
                raise SystemExit(f'{folder} is not a Northlight package folder.')
            try:
                with zipfile.ZipFile(archive_path) as existing:
                    prior_app = {f'app/{path}' for path in PLAYER_APP_FILES}
                    prior = {n for n in archive_members or () if n == 'Install.cmd' or n.startswith('payload/') or
                             (n.startswith('runtime/') and n != 'runtime/StormLib.dll') or
                             n in prior_app}
                    # Allow rebuilding a pre-discovery package in place.
                    # Its obsolete catalog is never copied into the new ZIP.
                    previous = set(existing.namelist())
                    previous.discard('payload/northlight/northlight-client-builds.json')
                    previous.discard('northlight/northlight-client-builds.json')
                    # Older player ZIPs shipped the installer without the appearance defaults.
                    defaults = {'app/' + name for name in windows.APPEARANCE_FILES.values()}
                    if 'Install.cmd' in previous and previous.isdisjoint(defaults):
                        previous.update(defaults)
                    if 'Install.cmd' in previous:
                        previous.add('app/' + DEFAULT_FILES[SHIMMER_FILE])
                        previous.add('app/renderer/aurora_mask_art.py')
                    owned = previous in (
                        archive_members,
                        prior or None,
                        archive_members | {f'app/renderer/windows-package/NorthlightSceneWarmup/{name}'
                                           for name in windows.LEGACY_SCENE_FILES} if archive_members else None,
                        {p.as_posix() for p in PACKAGE_FILES},
                        {p.as_posix() for p in LEGACY_PACKAGE_FILES},
                    )
            except zipfile.BadZipFile:
                owned = False
            if not owned:
                raise SystemExit(f'{archive_path} is not a Northlight package ZIP.')
        return
    if not entries:
        return
    allowed_entries = {'version.dll', 'northlight'}
    if archive_name and archive_name in entries:
        archive_path = folder / archive_name
        if archive_path.resolve() != archive_path or not archive_path.is_file():
            raise SystemExit(f'{folder} is not a Northlight package folder.')
        allowed_entries.add(archive_name)
    actual = {Path('version.dll'), *(Path('northlight') / p.name for p in layer.iterdir())} if layer.is_dir() else set()
    current = actual - {Path('northlight/northlight-client-builds.json')}
    if (entries != allowed_entries or layer.resolve() != layer
            or current not in (set(PACKAGE_FILES), set(LEGACY_PACKAGE_FILES))
            or any((folder / p).resolve() != folder / p or not (folder / p).is_file() for p in actual)
            or not is_stub(folder / 'version.dll')):
        raise SystemExit(f'{folder} is not a Northlight package folder.')


def build(out, *, create_archive=True):
    """Build privately, then replace Northlight's package files (and optional ZIP) in the output folder."""
    out = out.parent.resolve() / out.name
    out.parent.mkdir(parents=True, exist_ok=True)
    archive = out / f'{out.name}.zip' if create_archive else None
    check_package_output(out, allow_unrelated=True)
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
        (layer / 'northlight.debug.ini').write_bytes(DEFAULT_INI.encode('ascii'))
        shutil.copy2(northlight_paths.REPO / 'licenses' / 'miniz.txt', layer / MINIZ_NOTICE)
        staged_zip = None
        members = None
        if archive is not None:
            staged_zip = stage / archive.name
            members = write_player_archive(package, staged_zip)

        publish = out.with_name(out.name + '.publishing')
        publish.mkdir()
        backups = []
        try:
            check_package_output(out, archive.name if archive is not None else None,
                                 allow_unrelated=True, archive_members=members)
            destinations = [out / path for path in PACKAGE_FILES]
            sources = [package / path for path in PACKAGE_FILES]
            if archive is not None:
                destinations.append(archive)
                sources.append(staged_zip)
            with ExitStack() as rollback:
                if not out.exists():
                    out.mkdir()
                    rollback.callback(out.rmdir)
                layer = out / 'northlight'
                if not layer.exists():
                    layer.mkdir()
                    rollback.callback(layer.rmdir)
                for index, (source, destination) in enumerate(zip(sources, destinations)):
                    if destination.exists():
                        backup = publish / str(index)
                        destination.replace(backup)
                        backups.append(backup)
                        rollback.callback(backup.replace, destination)
                    source.replace(destination)
                    rollback.callback(destination.unlink, missing_ok=True)
                rollback.pop_all()
            for backup in backups:
                backup.unlink()
        finally:
            if publish.exists() and not any(publish.iterdir()):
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


def vulkan_config(data):
    """Set only the DXGI presentation CVar, preserving encoding and line endings."""
    for bom, encoding in ((codecs.BOM_UTF16_LE, 'utf-16-le'),
                          (codecs.BOM_UTF16_BE, 'utf-16-be'), (codecs.BOM_UTF8, 'latin-1')):
        if data.startswith(bom):
            break
    else:
        bom, encoding = b'', 'latin-1'
    # Latin-1 maps arbitrary legacy or UTF-8 bytes back to their original values.
    text = data[len(bom):].decode(encoding, errors='surrogatepass')
    assignment = re.compile(r'(?:\A|(?<=[\r\n]))([ \t]*SET[ \t]+gxDxgiPresent[ \t]+)'
                            r'(?:"[^"\r\n]*"|[^" \t\r\n]+)', re.IGNORECASE | re.ASCII)
    text, count = assignment.subn(lambda match: match[1] + '"0"', text)
    if not count:
        first_ending = re.search(r'\r\n|\n|\r', text)
        newline = first_ending[0] if first_ending else '\r\n'
        if text and not text.endswith(('\r', '\n')):
            text += newline
        text += 'SET gxDxgiPresent "0"' + newline
    return bom + text.encode(encoding, errors='surrogatepass')


def install(package, folder, *, cache_only=False):
    folder = folder.resolve()
    with locked(folder):
        if os.name == 'nt' and windows.windows_running(folder):
            raise SystemExit(f'Close the game in {folder} before installing Northlight Vulkan.')
        if cache_only:
            refresh_cache(folder)
            return
        target = windows.safe_path(folder, 'version.dll')
        if target.exists() and not is_stub(target):
            raise SystemExit(f'{target} exists and is not the Northlight loader stub; not replacing it.')
        config = windows.safe_path(folder, 'WTF/Config.wtf')
        original = config.read_bytes() if config.exists() else None
        updated = vulkan_config(original or b'')
        paths = [f'northlight/{name}' for name in LAYER_FILES]
        notice = f'northlight/{MINIZ_NOTICE}'
        if (package / notice).is_file():
            paths.append(notice)
        if not windows.safe_path(folder, 'northlight/northlight.debug.ini').exists():
            paths.append('northlight/northlight.debug.ini')
        files = [(package / name, windows.safe_path(folder, name)) for name in (*paths, 'version.dll')]
        refresh_cache(folder)
        for name, path in DEFAULT_FILES.items():
            dest = windows.safe_path(folder, name)
            if not dest.exists():
                files.append((windows.safe_path(northlight_paths.REPO, path), dest))

        # Each replacement is atomic. Revert earlier copies if configuring the
        # game or replacing any file fails.
        with tempfile.TemporaryDirectory(dir=folder) as temp, ExitStack() as rollback:
            scratch = Path(temp)
            # Some clients reject the original incomplete BC3 chain. Keep a verified
            # copy in the local install transaction, outside the distributable ZIP.
            mask = windows.safe_path(folder, aurora_mask_art.MASK.as_posix())
            if not mask.exists():
                blob, error = aurora_mask_art.optional(folder)
                if blob is None:
                    print(f'Optional Aurora mask unavailable ({error}). Using client textures.')
                else:
                    staged = scratch / mask.name
                    staged.write_bytes(blob)
                    files.append((staged, mask))
            for index, (name, _) in enumerate(windows.legacy_scene_files(folder)):
                dest = windows.safe_path(folder, name)
                previous = scratch / f'retired-{index}'
                dest.replace(previous)
                rollback.callback(previous.replace, dest)
            if updated != original:
                staged = scratch / 'Config.wtf'
                staged.write_bytes(updated)
                files.append((staged, config))
            for index, (source, dest) in enumerate(files):
                if dest == config and (dest.read_bytes() if dest.exists() else None) != original:
                    raise SystemExit(f'{config} changed during installation. Close the game and retry.')
                previous = scratch / str(index)
                existed = dest.exists()
                if existed:
                    shutil.copy2(dest, previous)
                windows.replace_file(source, dest)
                if existed:
                    rollback.callback(windows.replace_file, previous, dest)
                else:
                    rollback.callback(dest.unlink, missing_ok=True)
            rollback.pop_all()
    print(f'Installed Northlight Vulkan into {folder}. gxDxgiPresent is 0 in WTF/Config.wtf.')


def refresh_cache(folder):
    """Use the same cache and art transactions as the D3D9 installer."""
    app = northlight_paths.REPO
    root = app.parent if app.name == 'app' else northlight_paths.out() / 'vk-cache-installer'
    package = Package(root, 'windows')
    package.x64, package.game_exe = True, 'WowClient64.exe'
    try:
        Installer(package, yes=True).refresh_managed_cache(folder)
    except (Failed, Refusal, ValueError, OSError) as exc:
        raise SystemExit(f'Northlight cache refresh failed: {exc}') from exc


def uninstall(folder):
    target = folder / 'version.dll'
    if target.exists():
        if not is_stub(target):
            raise SystemExit(f'{target} is not the Northlight loader stub; not removing it.')
        target.unlink()
    layer = folder / 'northlight'
    for name, _ in windows.legacy_scene_files(folder):
        windows.safe_path(folder, name).unlink()
    for name in LAYER_FILES + (MINIZ_NOTICE, 'northlight.vulkan.log'):
        (layer / name).unlink(missing_ok=True)
    print(f'Removed Northlight from {folder} (kept {layer / "northlight.debug.ini"} if present).')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    group = ap.add_mutually_exclusive_group()
    group.add_argument('--install', metavar='DIR', nargs='?', const='', help='install into DIR or prompt for the game folder')
    group.add_argument('--uninstall', metavar='DIR', help='remove Northlight from this client folder')
    source = ap.add_mutually_exclusive_group()
    source.add_argument('--out', type=Path, help='package folder (default <out>/vklayer-package)')
    source.add_argument('--package', type=Path, help='install from an extracted Vulkan package without rebuilding')
    ap.add_argument('--cache-only', action='store_true', help='refresh an existing Northlight cache without installing Vulkan')
    args = ap.parse_args()
    if args.cache_only and args.install is None:
        ap.error('--cache-only requires --install')
    if args.install == '':
        try:
            args.install = input('Game folder containing WowClient64.exe: ').strip().strip('"')
        except EOFError:
            ap.error('Supply the game folder with --install DIR.')
        if not args.install:
            ap.error('Supply the game folder with --install DIR.')
    if args.package is not None:
        if args.install is None:
            ap.error('--package requires --install')
        package = args.package.resolve(strict=True)
        check_package_output(package, f'{package.name}.zip')
        if not (package / 'version.dll').is_file():
            ap.error(f'{package} is missing the Northlight Vulkan package files.')
        install(package, client_dir(args.install), cache_only=args.cache_only)
        return
    if args.uninstall is not None:
        uninstall(client_dir(args.uninstall))
        return
    package = args.out or northlight_paths.out() / 'vklayer-package'
    archive = build(package, create_archive=args.install is None)
    print(f'{package}\n{archive}' if archive is not None else package)
    if args.install is not None:
        install(package, client_dir(args.install), cache_only=args.cache_only)


if __name__ == '__main__':
    main()
