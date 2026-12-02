#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""The version.dll loader stub (src/vklayer/version_stub.cpp) and the installer
(scripts/package_vulkan_layer.py), without a GPU: the stub forwards every system version.dll export,
sets the loader settings only when the layer is installed beside it, extends existing settings, and
honours NORTHLIGHT_DISABLE; install refuses a foreign version.dll and keeps the player's ao.ini.
See tests/version_stub_check.cpp."""
from pathlib import Path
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
subprocess.run([str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O1', '-Wall', '-Werror',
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
(layer / 'VkLayer_northlight.json').write_text('{}', encoding='ascii')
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
(pkg / 'northlight' / 'ao.ini').write_text('strength = 100\n', encoding='ascii')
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
with patch.object(package.subprocess, 'run', stage_layer), patch.object(package, 'build_stub', return_value=stub):
    archive = package.build(published)
    old_zip = archive.read_bytes()
    old_dll = (published / 'northlight' / package.LAYER_FILES[0]).read_bytes()
    (pkg / 'northlight' / package.LAYER_FILES[0]).write_bytes(b'updated layer')
    with patch.object(Path, 'replace', side_effect=PermissionError('locked ZIP')):
        try:
            package.build(published)
            raise AssertionError('package publication ignored a locked ZIP')
        except PermissionError:
            pass
    assert archive.read_bytes() == old_zip
    assert (published / 'northlight' / package.LAYER_FILES[0]).read_bytes() == old_dll
    (published / 'northlight' / notice).unlink()
    with zipfile.ZipFile(archive, 'w') as legacy:
        for path in package.LEGACY_PACKAGE_FILES:
            legacy.write(published / path, path.as_posix())
    package.build(published)
    with zipfile.ZipFile(archive) as built:
        assert set(built.namelist()) == {p.as_posix() for p in package.PACKAGE_FILES}
        for path in package.PACKAGE_FILES:
            assert built.read(path.as_posix()) == (published / path).read_bytes()
    assert (published / 'northlight' / package.LAYER_FILES[0]).read_bytes() == b'updated layer'
foreign = Path(os.environ.get('SystemRoot', r'C:\Windows')) / 'System32' / 'version.dll'
shutil.copy2(foreign, client / 'version.dll')
try:
    package.install(pkg, client)
    raise AssertionError('install replaced a foreign version.dll')
except SystemExit as e:
    assert 'not the Northlight loader stub' in str(e), e
(client / 'version.dll').unlink()

package.install(pkg, client)
assert package.is_stub(client / 'version.dll')
assert all((client / 'northlight' / name).is_file() for name in package.LAYER_FILES)
assert (client / 'northlight' / notice).read_bytes() == (pkg / 'northlight' / notice).read_bytes()
(client / 'northlight' / 'ao.ini').write_text('strength = 50\n', encoding='ascii')
package.install(pkg, client)   # an update keeps the player's settings
assert (client / 'northlight' / 'ao.ini').read_text(encoding='ascii') == 'strength = 50\n'
package.uninstall(client)
assert not (client / 'version.dll').exists()
assert not any((client / 'northlight' / name).exists() for name in package.LAYER_FILES)
assert not (client / 'northlight' / notice).exists()
assert (client / 'northlight' / 'ao.ini').exists()

shutil.copy2(foreign, client / 'version.dll')
try:
    package.uninstall(client)
    raise AssertionError('uninstall removed a foreign version.dll')
except SystemExit as e:
    assert 'not the Northlight loader stub' in str(e), e
print('vklayer loader: all checks passed')
