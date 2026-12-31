#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""The version.dll loader stub (src/vklayer/version_stub.cpp) and the installer
(scripts/package_vulkan_layer.py), without a GPU: the stub forwards every system version.dll export,
sets the loader settings only when the layer is installed beside it, extends existing settings, and
honours NORTHLIGHT_DISABLE. Install refuses a foreign version.dll, keeps the player's northlight.debug.ini
and changes only the presentation CVar in Config.wtf.
See tests/version_stub_check.cpp."""
from pathlib import Path
import codecs
from contextlib import redirect_stdout
import hashlib
import io
import os
import shutil
import subprocess
import sys
import zipfile
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import package_vulkan_layer as package  # noqa: E402

out = fp.output_dir()
folder = out / 'loader'
if folder.exists():
    shutil.rmtree(folder)
stub = package.build_stub(folder)
exe = folder / 'version-stub-check.exe'
subprocess.run([str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++23', '-O1', '-Wall', '-Werror',
                str(fp.TESTS / 'version_stub_check.cpp'), '-o', str(exe), '-lversion'], env=fp.zig_env(), check=True)


def run(**settings):
    """Runs the check exe beside the stub; returns the loader settings it printed."""
    env = {k: v for k, v in os.environ.items() if not k.startswith(('NORTHLIGHT_', 'VK_'))}
    env.update(settings)
    result = subprocess.run([str(exe)], env=env, capture_output=True, text=True, timeout=60)
    assert result.returncode == 0, f'check failed: {result.stdout}{result.stderr}'
    return dict(line.split('=', 1) for line in result.stdout.splitlines())


# Without the layer beside it the stub only forwards.
assert run() == {'VK_ADD_LAYER_PATH': '', 'VK_LOADER_LAYERS_ENABLE': '', 'VK_INSTANCE_LAYERS': ''}

# With the layer installed it enables it.
layer = folder / 'northlight'
layer.mkdir()
(layer / 'northlight.vulkan.manifest.json').write_text('{}', encoding='ascii')
got = run()
print(got)
assert got == {'VK_ADD_LAYER_PATH': str(layer), 'VK_LOADER_LAYERS_ENABLE': 'VK_LAYER_NORTHLIGHT',
               'VK_INSTANCE_LAYERS': 'VK_LAYER_NORTHLIGHT'}, got

# Existing settings are extended, not replaced, and not repeated.
got = run(VK_ADD_LAYER_PATH=r'C:\other', VK_LOADER_LAYERS_ENABLE='VK_LAYER_other,vk_layer_northlight')
assert got['VK_ADD_LAYER_PATH'] == r'C:\other;' + str(layer), got
assert got['VK_LOADER_LAYERS_ENABLE'] == 'VK_LAYER_other,vk_layer_northlight', got

# The switch turns it off.
assert run(NORTHLIGHT_DISABLE='1')['VK_LOADER_LAYERS_ENABLE'] == ''

# Install and uninstall into a stand-in client folder, from a stand-in package.
pkg = folder / 'package'
(pkg / 'northlight').mkdir(parents=True)
shutil.copy2(stub, pkg / 'version.dll')
for name in package.LAYER_FILES:
    (pkg / 'northlight' / name).write_text(name, encoding='ascii')
(pkg / 'northlight' / 'northlight.debug.ini').write_text('strength = 100\n', encoding='ascii')
notice = package.MINIZ_NOTICE
shutil.copy2(fp.REPO / 'licenses' / 'miniz.txt', pkg / 'northlight' / notice)
client = folder / 'client'
client.mkdir()
(client / 'WowClient64.exe').write_bytes(b'')
# A build must refuse an unrelated output directory before running a compiler.
sentinel = client / 'player-data.txt'
sentinel.write_text('keep', encoding='ascii')
try:
    package.build(client)
    raise AssertionError('package build accepted a client as its output')
except SystemExit as error:
    assert 'not a Northlight package' in str(error)
assert sentinel.read_text(encoding='ascii') == 'keep'
# Exercise publication with the real stub and small stand-in layer files.
def stage_layer(command, check):
    target = Path(command[-1])
    target.mkdir()
    for name in package.LAYER_FILES:
        (target / name).write_bytes((pkg / 'northlight' / name).read_bytes())


published = folder / 'output'
runtime = {'runtime/python.exe': b'Embedded Python fixture'}
with patch.object(package.subprocess, 'run', stage_layer), patch.object(package, 'build_stub', return_value=stub), \
        patch.object(package, 'player_runtime', return_value=runtime):
    archive = package.build(published)
    with zipfile.ZipFile(archive) as built:
        assert not any('NorthlightSceneWarmup' in name for name in built.namelist())
        previous = {name: built.read(name) for name in built.namelist() if not name.startswith('app/client-config/') and name != 'app/renderer/aurora_mask_art.py'}
    with zipfile.ZipFile(archive, 'w') as old:
        for name, data in previous.items():
            old.writestr(name, data)
    with zipfile.ZipFile(archive, 'a') as old:
        old.writestr('payload/northlight/northlight-client-builds.json', b'legacy')
    package.build(published)
    with zipfile.ZipFile(archive) as built:
        assert not any(name.endswith('northlight-client-builds.json') for name in built.namelist())
    # The previous player archive had two extra files. Rebuilding in place must retire them.
    with zipfile.ZipFile(archive, 'a') as old:
        for name in package.windows.LEGACY_SCENE_FILES:
            old.writestr('app/renderer/windows-package/NorthlightSceneWarmup/' + name, b'legacy')
    package.build(published)
    old_zip = archive.read_bytes()
    old_dll = (published / 'northlight' / package.LAYER_FILES[0]).read_bytes()
    unrelated = published / 'player-notes.txt'
    unrelated.write_text('keep', encoding='ascii')
    nested_unrelated = published / 'northlight' / 'player-extra.txt'
    nested_unrelated.write_text('keep', encoding='ascii')
    (pkg / 'northlight' / package.LAYER_FILES[0]).write_bytes(b'updated layer')
    replace = Path.replace
    failed = [False]

    def refuse_archive(source, target):
        if target == archive and not failed[0]:
            failed[0] = True
            raise PermissionError('locked ZIP')
        return replace(source, target)

    with patch.object(Path, 'replace', side_effect=refuse_archive, autospec=True):
        try:
            package.build(published)
            raise AssertionError('package publication ignored a locked ZIP')
        except PermissionError:
            pass
    assert archive.read_bytes() == old_zip
    assert (published / 'northlight' / package.LAYER_FILES[0]).read_bytes() == old_dll
    assert unrelated.read_text(encoding='ascii') == nested_unrelated.read_text(encoding='ascii') == 'keep'
    (published / 'northlight' / notice).unlink()
    with zipfile.ZipFile(archive, 'w') as legacy:
        for path in package.LEGACY_PACKAGE_FILES:
            legacy.write(published / path, path.as_posix())
    package.build(published)
    with zipfile.ZipFile(archive) as built:
        assert set(built.namelist()) == {
            'Install.cmd', *(f'payload/{p.as_posix()}' for p in package.PACKAGE_FILES),
            *(f'app/{name}' for name in package.PLAYER_APP_FILES), *runtime,
        }
        assert b'--package "%~dp0payload" --install' in built.read('Install.cmd')
        assert built.read('runtime/python.exe') == runtime['runtime/python.exe']
        assert not any(name.endswith('.blp') for name in built.namelist())
        for path in package.PACKAGE_FILES:
            assert built.read(f'payload/{path.as_posix()}') == (published / path).read_bytes()
        for path in package.PLAYER_APP_FILES:
            assert built.read(f'app/{path}') == (fp.REPO / path).read_bytes()
    assert (published / 'northlight' / package.LAYER_FILES[0]).read_bytes() == b'updated layer'
    assert unrelated.read_text(encoding='ascii') == nested_unrelated.read_text(encoding='ascii') == 'keep'

install_out = folder / 'install-out'
stdout = io.StringIO()
with patch.object(package.subprocess, 'run', stage_layer), patch.object(package, 'build_stub', return_value=stub), \
        patch.object(package, 'write_player_archive', side_effect=AssertionError('unexpected archive')), \
        patch.object(package, 'player_runtime', side_effect=AssertionError('unexpected runtime')), \
        patch.object(package, 'install') as install_mock, \
        patch.object(sys, 'argv', [str(package.__file__), '--install', str(client), '--out', str(install_out)]), \
        redirect_stdout(stdout):
    package.main()
assert not (install_out / f'{install_out.name}.zip').exists()
assert all((install_out / path).is_file() for path in package.PACKAGE_FILES)
install_mock.assert_called_once_with(install_out, client, cache_only=False)
assert stdout.getvalue().splitlines() == [str(install_out)]
foreign = Path(os.environ.get('SystemRoot', r'C:\Windows')) / 'System32' / 'version.dll'
shutil.copy2(foreign, client / 'version.dll')
try:
    package.install(pkg, client)
    raise AssertionError('install replaced a foreign version.dll')
except SystemExit as e:
    assert 'not the Northlight loader stub' in str(e), e
(client / 'version.dll').unlink()
assert not (client / 'WTF/Config.wtf').exists()

with patch.object(package, 'refresh_cache') as refresh:
    package.install(pkg, client, cache_only=True)
    refresh.assert_called_once_with(client.resolve())
    assert not (client / 'version.dll').exists() and not (client / 'WTF/Config.wtf').exists()
    assert not (client / 'appearance-presets').exists() and not (client / 'celestial-profiles.ini').exists()
with patch.object(package.aurora_mask_art, 'read', return_value=b'local artwork') as read:
    package.install(pkg, client)
read.assert_called_once_with(client.resolve(), None)
mask = client / package.aurora_mask_art.MASK
assert mask.read_bytes() == b'local artwork'
mask.write_bytes(b'local override')
for name in package.DEFAULT_FILES:
    assert (client / name).read_bytes() == (fp.REPO / 'client-config' / name).read_bytes()
    (client / name).write_bytes(b'player edit')
addon = client / 'Interface/AddOns/NorthlightSceneWarmup'
assert not addon.exists()
legacy = {name: hashlib.sha256(name.encode()).hexdigest() for name in package.windows.LEGACY_SCENE_FILES}
addon.mkdir(parents=True)
def stage_old_addon():
    for name in legacy:
        (addon / name).write_bytes(name.encode())
        (client / 'northlight' / name).write_bytes(name.encode())

stage_old_addon()
config = client / 'WTF/Config.wtf'
assert config.read_bytes() == b'SET gxDxgiPresent "0"\r\n'
assert package.is_stub(client / 'version.dll')
assert all((client / 'northlight' / name).is_file() for name in package.LAYER_FILES)
assert (client / 'northlight' / notice).read_bytes() == (pkg / 'northlight' / notice).read_bytes()
(client / 'northlight' / 'northlight.debug.ini').write_text('strength = 50\n', encoding='ascii')
config_mtime = config.stat().st_mtime_ns
with patch.dict(package.windows.LEGACY_SCENE_FILES, legacy):
    package.install(pkg, client)
for name in legacy:
    assert not (addon / name).exists() and not (client / 'northlight' / name).exists()
assert config.stat().st_mtime_ns == config_mtime
assert mask.read_bytes() == b'local override'
assert all((client / name).read_bytes() == b'player edit' for name in package.DEFAULT_FILES)
assert (client / 'northlight' / 'northlight.debug.ini').read_text(encoding='ascii') == 'strength = 50\n'
# Install a previously built package without toolchain dependencies. Only the
# CVar values may change, even with multiple assignments and arbitrary bytes
# elsewhere in the file.
settings = b'SET gxApi "vulkan"\r\n; SET gxDxgiPresent "5"\r\n  set GXDXGIPRESENT "1"  # keep\r\nSET accountName "\xe9"\r\nSET gxDxgiPresent 2'
expected = settings.replace(b'"1"  # keep', b'"0"  # keep').replace(b'Present 2', b'Present "0"')
for bom, encoding in ((b'', 'latin-1'), (codecs.BOM_UTF8, 'latin-1'),
                      (codecs.BOM_UTF16_LE, 'utf-16-le'), (codecs.BOM_UTF16_BE, 'utf-16-be')):
    original = bom + settings.decode('latin-1').encode(encoding)
    wanted = bom + expected.decode('latin-1').encode(encoding)
    config.write_bytes(original)
    with patch.object(package, 'build', side_effect=AssertionError('unexpected build')), \
            patch.object(sys, 'argv', [str(package.__file__), '--install', str(client), '--package', str(pkg)]):
        package.main()
    assert config.read_bytes() == wanted
assert package.vulkan_config(b'SET gxApi "vulkan"\nSET gxDxgiPresentExtra "1"') == (
    b'SET gxApi "vulkan"\nSET gxDxgiPresentExtra "1"\nSET gxDxgiPresent "0"\n'
)
assert package.vulkan_config(b'SET Sound_EnableAllSound "1"') == (
    b'SET Sound_EnableAllSound "1"\r\nSET gxDxgiPresent "0"\r\n'
)
# A failed Config.wtf write leaves the previous layer and game settings intact.
config.write_bytes(settings)
layer_dll = client / 'northlight' / package.LAYER_FILES[0]
installed = layer_dll.read_bytes()
(pkg / 'northlight' / package.LAYER_FILES[0]).write_bytes(b'another layer')
replace_file = package.windows.replace_file


def refuse_config(source, target):
    if target == config:
        raise PermissionError('locked Config.wtf')
    replace_file(source, target)


stage_old_addon()
(client / 'appearance-presets/Vibrant.ini').unlink()
with patch.dict(package.windows.LEGACY_SCENE_FILES, legacy), patch.object(package.windows, 'replace_file', refuse_config):
    try:
        package.install(pkg, client)
        raise AssertionError('install ignored a locked Config.wtf')
    except PermissionError:
        pass
assert config.read_bytes() == settings
assert not (client / 'appearance-presets/Vibrant.ini').exists()
assert (client / 'celestial-profiles.ini').read_bytes() == b'player edit'
assert layer_dll.read_bytes() == installed

with patch.object(package.windows, 'windows_running', return_value=['WowClient64.exe']):
    try:
        package.install(pkg, client)
        raise AssertionError('install continued while the game was running')
    except SystemExit as error:
        assert 'Close the game' in str(error)
assert config.read_bytes() == settings
assert layer_dll.read_bytes() == installed
for name in legacy:
    assert (addon / name).read_bytes() == (client / 'northlight' / name).read_bytes() == name.encode()
modified = addon / 'NorthlightSceneWarmup.lua'
modified.write_bytes(b'local edit')
with patch.dict(package.windows.LEGACY_SCENE_FILES, legacy):
    package.uninstall(client)
assert modified.read_bytes() == b'local edit'
assert not (addon / 'NorthlightSceneWarmup.toc').exists()
assert not (client / 'version.dll').exists()
assert not any((client / 'northlight' / name).exists() for name in package.LAYER_FILES)
assert not (client / 'northlight' / notice).exists()
assert (client / 'northlight' / 'northlight.debug.ini').exists()

shutil.copy2(foreign, client / 'version.dll')
try:
    package.uninstall(client)
    raise AssertionError('uninstall removed a foreign version.dll')
except SystemExit as e:
    assert 'not the Northlight loader stub' in str(e), e
print('vklayer loader: all checks passed')
