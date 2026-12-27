"""Bundle the x64 player cache tools with D3D11 or the source-linked Vulkan kit."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
fp.use_source_modules()
from renderer import build_packages
from renderer.northlight_install import INSTALL
from install_x64_backend import BACKENDS, D3D11_FILES, TRANSLATOR

LAUNCHER = (
    '@echo off\r\nsetlocal\r\nchcp 65001 >nul\r\n'
    '"%~dp0runtime\\python.exe" -I -B -X utf8 "%~dp0app\\scripts\\install_x64_backend.py" %*\r\n'
    'set "result=%errorlevel%"\r\nif "%~1"=="" pause\r\nexit /b %result%\r\n'
)


def installer_files(backend, payload, *, translator=None, metadata=None):
    files = build_packages.windows_cache_runtime(backend + '-stormlib')
    app = ['scripts/install_x64_backend.py', *INSTALL.APPEARANCE_FILES.values()]
    if backend == 'd3d11':
        files[TRANSLATOR] = translator.read_bytes()
        if build_packages.pe_machine(files[TRANSLATOR]) != 0x8664:
            raise ValueError('The D3D11 cache translator must be AMD64.')
        app.extend(D3D11_FILES)
    build_packages.check_closure([*build_packages.APP_FILES, *app])
    for name in app:
        files['app/' + name] = (fp.REPO / name).read_bytes()
    files['Install.cmd'] = LAUNCHER.encode('ascii')
    info = dict(metadata or {})
    info.update(backend=backend, renderer_arch='x64',
                cache_versions=build_packages.install_world_cache.CACHE_VERSIONS)
    inputs = {BACKENDS[backend][1]: payload, **files}
    info['sha256'] = {**info.get('sha256', {}),
                      **{name: hashlib.sha256(data).hexdigest() for name, data in inputs.items()}}
    files['BUILD-INFO.json'] = (json.dumps(info, indent=2) + '\n').encode()
    return files


def package_native(folder, output, version):
    from build_renderer import source_identity
    identity = source_identity(fp.REPO)
    entries = {name: (folder / name).read_bytes() for name in ('northlight-native.lib', 'northlight-assets.bin')}
    if identity.encode() not in entries['northlight-native.lib']:
        raise ValueError('Rebuild the native library from this checkout.')
    entries['northlight-x64.patch'] = (fp.SCRIPTS / 'integrations/wowdecomp/northlight-x64.patch').read_bytes()
    info = dict(version=version, renderer_source_sha256=identity,
                source_commit=subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=fp.REPO, text=True).strip(),
                engine_commit='dc9d0a529a98ae61cc624da5eba9d12371852a33',
                sha256={k: hashlib.sha256(v).hexdigest() for k, v in entries.items()})
    entries.update(installer_files('native-vulkan', entries['northlight-assets.bin'], metadata=info))
    entries['README.md'] = (fp.REPO / 'docs/native-vulkan.md').read_bytes()
    entries['LICENSE'] = (fp.REPO / 'LICENSE').read_bytes()
    for name in ('ao-methods', 'imgui', 'miniz', 'nvapi', 'roboto', 'st0ny-more-lights', 'tideglass-archive'):
        path = f'licenses/{name}.txt'
        entries[path] = (fp.REPO / path).read_bytes()
    entries['licenses/tideglass-license.txt'] = (fp.REPO / 'tideglass/LICENSE').read_bytes()
    with zipfile.ZipFile(output, 'w', compression=zipfile.ZIP_DEFLATED) as archive:
        for name, content in entries.items():
            archive.writestr(name, content)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description='Package a source-linked Vulkan build with the cache installer.')
    parser.add_argument('--native', type=Path, default=fp.out() / 'x64-native')
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--version', required=True)
    args = parser.parse_args()
    package_native(args.native, args.output, args.version)
