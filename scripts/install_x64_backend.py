"""Install the ReShade add-on or stage source-linked assets and refresh this client's caches."""
import argparse
import hashlib
import json
from pathlib import Path
import sys
import tempfile

APP = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(APP))
from renderer.northlight_install import Failed, INSTALL, Installer, Package, Refusal, locked, read_json, sha
import client_archives
import install_world_cache

BACKENDS = {
    'd3d11': ('WowClient64.exe', 'NorthlightD3D11.addon64'),
    'native-vulkan': ('WowClientNorthlight64.exe', 'northlight-assets.bin'),
}
TRANSLATOR = 'runtime/translate_d3d11.exe'
D3D11_BUILDERS = {
    'northlight-materials-d3d11.bin': ('shaders/build_d3d11_materials.py', b'NLMAT18\0'),
    'northlight-spell-fog-d3d11.bin': ('shaders/build_d3d11_spell_fog.py', b'NLSPELL4'),
    'northlight-liquid-styles-d3d11.bin': ('build_d3d11_liquid_styles.py', b'NLSTYLE1'),
    'northlight-liquids-d3d11.bin': ('build_d3d11_liquids.py', b'NLLIQ12\0'),
}
D3D11_FILES = (
    *('scripts/' + path for path, _ in D3D11_BUILDERS.values()),
    'scripts/shaders/d3d11_cache_compiler.py', 'scripts/d3d11_shader_catalog.py',
    'renderer/extract_signatures.py', 'src/gamedata/auto_bump_identities.h',
    'src/d3d11/d3d11_material_variant.hlsl', 'src/d3d11/d3d11_spell_fog.hlsl',
    'shaders/auto_parallax.hlsl', 'shaders/world_effects_transfer.hlsl', 'shaders/hdr_emission.hlsli',
    'shaders/aurora_light_transfer.hlsli',
    'src/lights/native_hdr_lighting.h', 'src/lights/native_more_light_shader.h', 'scripts/shaders/translate_d3d11.cpp',
)
STATE = 'northlight-d3d11-cache.json'


def d3d11_inputs(package, client, locale):
    archives = client_archives.fingerprint(client_archives.chain(client, 'all', locale), client)
    data = [install_world_cache.CACHE_VERSIONS, package.info['sha256'], locale, archives]
    return hashlib.sha256(json.dumps(data, sort_keys=True).encode()).hexdigest()


def build_d3d11(installer, client, locale, stage):
    """Reuse only a complete verified set. Keep unfinished output outside the client."""
    package = installer.pkg
    key = d3d11_inputs(package, client, locale)
    receipt = read_json(INSTALL.safe_path(client, STATE))
    if isinstance(receipt, dict) and receipt.get('inputs') == key and isinstance(receipt.get('files'), dict):
        def current(name):
            path = INSTALL.safe_path(client, name)
            return path.is_file() and sha(path) == receipt['files'].get(name)
        if all(map(current, D3D11_BUILDERS)):
            installer.say('D3D11 caches are up to date.')
            return []
    hashes = {}
    for name, (script, magic) in D3D11_BUILDERS.items():
        installer.say('Building', name)
        output = stage / name
        args = ['--client', client, '--output', output]
        if script.startswith('shaders/'):
            args.extend(['--translator', package.root / TRANSLATOR, '--fxc', 'system'])
        code, _ = installer.run(APP / 'scripts' / script, args)
        if code or not output.is_file():
            raise Failed(f'Could not build {name}. The previous D3D11 files are still in place.')
        with output.open('rb') as stream:
            if stream.read(len(magic)) != magic or len(stream.read(4)) != 4:
                raise Failed(f'Invalid output from {script}.')
        hashes[name] = sha(output)
    if d3d11_inputs(package, client, locale) != key:
        raise Failed('Game archives changed during the D3D11 build. Close the game and retry.')
    (stage / STATE).write_bytes((json.dumps({'inputs': key, 'files': hashes}, sort_keys=True) + '\n').encode())
    return [*hashes, STATE]


def install(installer, client, backend, *, source_app=None):
    package = installer.pkg
    game, payload = BACKENDS[backend]
    package.x64, package.game_exe = True, game
    required = {payload, *package.info['sha256']}
    if source_app is None:
        source_app = package.root / 'app'
        required.update('app/' + path for path in INSTALL.APPEARANCE_FILES.values())
    if backend == 'd3d11':
        required.update([TRANSLATOR, *('app/' + path for path in D3D11_FILES)])
    for name in required:
        if sha(INSTALL.safe_path(package.root, name)) != package.info['sha256'].get(name):
            raise Refusal(f'Package verification failed for {name}. Extract a fresh copy.')
    with locked(client):
        locale = installer.refresh_managed_cache(client, provision=True)
        with tempfile.TemporaryDirectory(dir=package.root) as scratch:
            stage = Path(scratch)
            names = build_d3d11(installer, client, locale, stage) if backend == 'd3d11' else []
            extra = {payload: (package.root / payload).read_bytes()}
            for name, path in INSTALL.APPEARANCE_FILES.items():
                extra[name] = INSTALL.safe_path(source_app, path).read_bytes()
            changes, staged = INSTALL.extra_plan(client, extra, preserve=INSTALL.APPEARANCE_FILES)
            for name in names:
                path = INSTALL.safe_path(client, name)
                before, after = sha(path) if path.exists() else None, sha(stage / name)
                if before != after:
                    changes.append({'path': name, 'before': before, 'after': after})
            if changes:
                installer.still_closed(client, 'installing ' + payload)
                INSTALL.commit(client, changes, staged, payload=stage, version=package.version)
    installer.say('Installed', payload, 'in', client)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('client', nargs='?', help='Game folder')
    if APP.name != 'app':
        parser.add_argument('--native', type=Path, required=True, help='Directory from build_renderer.py --native-static')
    args = parser.parse_args()
    if APP.name == 'app':
        package = Package(APP.parent, 'windows')
    else:
        package = Package(args.native.resolve(), 'windows')
        name = BACKENDS['native-vulkan'][1]
        if not (package.root / name).is_file():
            parser.error(f'Missing {name} in the native build.')
        package.info.update(backend='native-vulkan', sha256={name: sha(package.root / name)})
    backend = package.info.get('backend')
    if backend not in BACKENDS or not isinstance(package.info.get('sha256'), dict):
        raise SystemExit('Extract the complete Northlight package and run Install.cmd.')
    package.game_exe = BACKENDS[backend][0]
    installer = Installer(package, yes=True)
    installer.open_log(backend)
    try:
        install(installer, installer.resolve_client(args.client), backend, source_app=None if APP.name == 'app' else APP)
    except (Failed, Refusal, ValueError, OSError) as exc:
        raise SystemExit(f'Northlight installation stopped: {exc}') from exc
    finally:
        if installer.log:
            installer.log.close()


if __name__ == '__main__':
    main()
