"""Cross-compile the renderer DLL. Does not run the game or the DLL."""
import argparse
import hashlib
import json
import os
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timezone
from pathlib import Path
import subprocess
import sys
import tempfile
import shutil
import re
import uuid

ROOT = Path(__file__).resolve().parent                 # scripts/: the generators
sys.path.insert(0, str(ROOT.parent))
import northlight_paths  # noqa: E402
import check_layout  # noqa: E402  (scripts/ is this script's directory)
SHADERS = northlight_paths.SHADERS                         # *.hlsl and their *-shader-build.json manifests
CXX_STANDARD = '-std=c++23'
DLL = northlight_paths.RENDERER / 'frd9.dll'
DEV_DLL = northlight_paths.RENDERER / 'frd9-dev-tuning.dll'  # the dev variant never overwrites frd9.dll
STAND_DLL = northlight_paths.RENDERER / 'frd9-stand-replay.dll'
PROFILE_DLL = northlight_paths.RENDERER / 'frd9-profile.dll'
OFFSCREEN_DLL = northlight_paths.RENDERER / 'frd9-offscreen.dll'

def source_identity(repo=northlight_paths.REPO):
    digest = hashlib.sha256()
    paths = []
    for folder in ('src', 'shaders'):
        for directory, subdirs, files in os.walk(repo / folder):
            # Visual Studio can hold the .vs index open while the renderer builds.
            subdirs[:] = [name for name in subdirs if name != '.vs']
            paths.extend(path for name in files if (path := Path(directory) / name).is_file())
    paths += [repo/'scripts/build_renderer.py', repo/'northlight_paths.py']
    water_manifest = repo/'tideglass/source.json'
    if water_manifest.is_file():
        paths.append(water_manifest)
    assets_builder = repo/'scripts/build_renderer_assets.py'
    if assets_builder.is_file():
        paths.append(assets_builder)
    for path in sorted(paths, key=lambda path: path.relative_to(repo).as_posix()):
        data = path.read_bytes()
        if path.suffix in ('.h', '.cpp', '.inl', '.inc', '.def', '.hlsl', '.asm', '.py', '.json'):
            data = data.replace(b'\r\n', b'\n')
        digest.update(path.relative_to(repo).as_posix().encode() + b'\0')
        digest.update(len(data).to_bytes(8, 'little'))
        digest.update(data)
    return digest.hexdigest()
OVERLAY_SOURCES = ('settings_overlay.cpp', 'settings_panel.cpp', 'imgui.cpp', 'imgui_draw.cpp', 'imgui_tables.cpp', 'imgui_widgets.cpp', 'imgui_impl_dx9.cpp')


def build_client_copy(zig, env, output):
    # Win32 SEH only in a freestanding leaf with a C ABI. Keep the
    # renderer, STL and all C++ exception handling on the GNU target.
    subprocess.run([str(zig), 'c++', '-target', 'x86-windows-msvc', '-ffreestanding',
                    '-fms-extensions', '-fexceptions', '-fno-builtin-memcpy', '-O2',
                    '-c', str(northlight_paths.src('client_snapshot_copy.cpp')), '-o', str(output)],
                   env=env, check=True)


def build_native_static(command, output):
    """Use the client's MSVC ABI and CRT for the library linked into WowClient."""
    clang = os.environ.get('NORTHLIGHT_NATIVE_CLANG') or shutil.which('clang++')
    librarian = shutil.which('lib.exe')
    if sys.platform != 'win32' or not clang or not librarian or not os.environ.get('INCLUDE'):
        raise SystemExit('Run from an x64 Visual Studio Developer Prompt with clang++ on PATH or NORTHLIGHT_NATIVE_CLANG set.')
    sources = [Path(arg) for arg in command if arg.endswith('.cpp')]
    flags = [arg for arg in command[4:command.index('-o')]
             if arg not in ('-shared', '-Wno-microsoft-exception-spec') and
             not arg.endswith(('.cpp', '.def')) and not arg.startswith('-l')]
    objects = output.parent / 'objects'
    objects.mkdir(exist_ok=True)
    sdk = objects / 'windows_sdk.h'
    sdk.write_text('#include <windows.h>\n#include <d3d9.h>\n#undef small\n', encoding='ascii')
    gi_abi = hashlib.sha256(northlight_paths.src('world_gi.h').read_bytes()).hexdigest()

    def compile_source(source):
        obj = objects / (source.stem + '.obj')
        subprocess.run([clang, '--target=x86_64-pc-windows-msvc', '-fms-runtime-lib=dll',
                        '-DNORTHLIGHT_NATIVE_GX=1', '-DNOMINMAX', '-DWINBOOL=BOOL', '-include', str(sdk),
                        '-DNORTHLIGHT_NATIVE_GI_ABI=NorthlightNativeGiAbi_' + gi_abi,
                        *flags, '-c', str(source), '-o', str(obj)], check=True)
        return obj

    with ThreadPoolExecutor(max_workers=4) as pool:
        compiled = list(pool.map(compile_source, sources))
    subprocess.run([librarian, '/nologo', '/OUT:' + str(output), *map(str, compiled)], check=True)


def stale_zig_cache(stderr, env):
    """The Zig cache folder that a missing linker input lives in, or None."""
    for missing in re.findall(r"lld-link: error: could not open '([^']+)'", stderr):
        for name in ('ZIG_LOCAL_CACHE_DIR', 'ZIG_GLOBAL_CACHE_DIR'):
            cache = Path(env[name]) if env.get(name) else None
            if cache and Path(missing).is_relative_to(cache) and not Path(missing).exists():
                return cache
    return None


def link_renderer(command, env, output_dll):
    # Zig 0.15.2 does not forward --gc-sections to COFF, and rejects /OPT:REF.
    # Reuse its exact library/CRT selection, then repeat the cheap link with REF.
    # Keep PDBs and distinct function addresses; do not enable ICF or change -O2.
    output = northlight_paths.out()
    log = output / (output_dll.stem + '-build.log')
    # Zig prints cache paths relative to its working directory when possible.
    # Preserve the caller's caches and run in a fresh directory so the log contains
    # absolute inputs, including their spaces.
    env = dict(env)
    env['ZIG_LOCAL_CACHE_DIR'] = str(Path(env.get('ZIG_LOCAL_CACHE_DIR') or northlight_paths.REPO/'.zig-cache').resolve())
    for name in ('ZIG_GLOBAL_CACHE_DIR', 'ZIG_LIB_DIR'):
        if env.get(name):
            env[name] = str(Path(env[name]).resolve())
    # Link into a staging folder beside the destination. The DLL, PDB and import
    # library replace the previous build only after both links succeed.
    with tempfile.TemporaryDirectory(prefix='coff-link-', dir=output) as cwd, \
            tempfile.TemporaryDirectory(prefix='.link-', dir=output_dll.parent) as staging:
        final_dll, output_dll = output_dll, Path(staging) / output_dll.name
        command = [str(output_dll) if arg == str(final_dll) else arg for arg in command]
        result = subprocess.run([*command, '-v'], cwd=cwd, env=env, capture_output=True, text=True)
        stale = stale_zig_cache(result.stderr, env)
        if result.returncode and stale:
            # A cached object vanished while its manifest still reports a hit, so
            # every build links against it and fails. The cache is regenerable.
            print(f'Zig cache {stale} lost cached objects; clearing it and retrying once', flush=True)
            shutil.rmtree(stale)
            result = subprocess.run([*command, '-v'], cwd=cwd, env=env, capture_output=True, text=True)
        log.write_text(result.stdout + result.stderr, encoding='utf-8')
        if result.returncode:
            raise SystemExit(f'Renderer compilation failed; see {log}\n{result.stderr[-6000:]}')
        # A full Zig cache hit skips the link and prints no lld-link line; main()
        # prevents that with a per-build nonce in the generated build_info.cpp.
        lines = [line for line in result.stderr.splitlines() if line.startswith('lld-link ')]
        if len(lines) != 1:
            raise SystemExit(f'Expected one Zig 0.15.2 COFF link command; see {log}')
        # The pinned driver's COFF switches and absolute input paths mark
        # argument starts. A raw path may contain unquoted spaces.
        linker = re.split(r' (?=-[A-Z]|-lldmingw\b|[A-Za-z]:[\\/]|/)', lines[0])
        if linker[0] != 'lld-link' or '-OUT:' + str(output_dll) not in linker or any(
                not Path(arg).is_file() for arg in linker[1:] if not arg.startswith('-')):
            raise SystemExit(f'Cannot safely reconstruct Zig COFF inputs; see {log}')
        final = [command[0], *linker, '-OPT:REF', '-OPT:NOICF', '-MAP:' + str(output / (output_dll.stem + '.map'))]
        subprocess.run(final, cwd=cwd, env=env, check=True)
        for path in sorted(Path(staging).iterdir(), key=lambda path: path == output_dll):
            os.replace(path, final_dll.parent / path.name)

def check_compiler(zig, env, target='x86-windows-gnu'):
    if sys.platform != 'win32':
        return
    output = northlight_paths.out()
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='compiler-probe-', dir=output) as folder:
        source = Path(folder) / 'probe.cpp'
        source.write_text('int main(){return 0;}\n', encoding='utf-8')
        result = subprocess.run([str(zig), 'c++', '-target', target,
                                 CXX_STANDARD, '-O0', '-c', str(source), '-o', str(source.with_suffix('.obj'))],
                                env=env, capture_output=True, text=True)
    if result.returncode:
        log = output / 'build-preflight.log'
        log.write_text(result.stdout + result.stderr, encoding='utf-8')
        hint = ('\nZig cannot compile even a minimal C++ file in this execution environment.'
                '\nOn Windows, error: Unexpected can come from the restricted execution sandbox.'
                '\nRun the build outside that sandbox through the normal approval mechanism.'
                if 'error: Unexpected' in result.stderr else '')
        raise SystemExit(f'Compiler preflight failed; see {log}.{hint}\n{result.stderr.strip()}')


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--dev-tuning', action='store_true', help='developer zone-tuning variant (frd9-dev-tuning.dll)')
    parser.add_argument('--stand-replay', action='store_true', help='imported-input stand variant (frd9-stand-replay.dll)')
    parser.add_argument('--profile-symbols', action='store_true', help='optimized build with symbols for profiling')
    parser.add_argument('--memmap-sites', action='store_true', help='x86 diagnostic DLL with C++ allocation sites for MemMap')
    parser.add_argument('--offscreen', action='store_true', help='Native private desktop D3D9 host without draw probes')
    parser.add_argument('--x64', action='store_true', help='standalone AMD64 D3D9 proxy in out/x64-proxy/')
    parser.add_argument('--x86-on12', action='store_true', help='standalone 32-bit D3D9On12 proxy in out/x86-on12-proxy/')
    parser.add_argument('--native-static', action='store_true', help='source-linked AMD64 static library')
    arguments = parser.parse_args(argv)
    from tideglass_source import verify
    verify()
    dev_tuning = arguments.dev_tuning
    stand_replay = arguments.stand_replay
    profile_symbols = arguments.profile_symbols
    native_static = arguments.native_static
    x64 = arguments.x64 or native_static
    x86_on12 = arguments.x86_on12
    if arguments.memmap_sites and (x64 or x86_on12 or arguments.offscreen or profile_symbols or dev_tuning or stand_replay):
        parser.error('--memmap-sites is a separate x86 diagnostic build')
    if arguments.offscreen and (native_static or x86_on12 or profile_symbols or dev_tuning or stand_replay):
        raise SystemExit('--offscreen builds a separate D3D9 timing DLL.')
    if x86_on12 and (x64 or dev_tuning or stand_replay or profile_symbols):
        raise SystemExit('--x86-on12 builds a separate 32-bit comparison proxy.')
    if x64 and (dev_tuning or stand_replay or (native_static and profile_symbols)):
        raise SystemExit('--x64 builds the standalone game-folder proxy.')
    target = 'x86_64-windows-gnu' if x64 else 'x86-windows-gnu'
    if profile_symbols and (dev_tuning or stand_replay):
        raise SystemExit('--profile-symbols builds a separate optimized profiling DLL')
    if dev_tuning and stand_replay:
        raise SystemExit('Choose either dev tuning or the imported-input stand variant.')
    # A source recreated at its old renderer/ path would silently fork.
    problems = check_layout.layout_problems()
    if problems:
        raise SystemExit('build_renderer.py: layout check failed:\n' + '\n'.join(problems))
    try:
        zig = northlight_paths.zig()
    except northlight_paths.Missing as e:
        raise SystemExit(f'build_renderer.py: {e}\nInstall zig {northlight_paths.ZIG_VERSION} (https://ziglang.org/download/) and point NORTHLIGHT_ZIG at it.')
    env = northlight_paths.zig_env()
    check_compiler(zig, env, target)
    # Independent generators run concurrently. The mirror device and extension
    # method generators read the forwarders.h that generate_forwarders.py writes.
    with ThreadPoolExecutor() as pool:
        for stage in ((('generate_glue_lighting_selection.py', '--check'), ('generate_forwarders.py',),
                       ('generate_mirror_resource_forwarders.py',)),
                      (('generate_mirror_guarded_device.py',), ('generate_extension_raw_methods.py',))):
            for job in [pool.submit(subprocess.run, [sys.executable, str(ROOT/script), *args], check=True)
                        for script, *args in stage]:
                job.result()
    from build_sky_material_catalog import check_generated
    check_generated()
    manifest = json.loads((SHADERS/'shader-build.json').read_text(encoding='utf-8'))
    from shaders.compile_shaders import WATER_DISTANCE_ENTRIES
    from shaders.shader_sources import VBAO_ENTRIES, vbao_source_hash
    water_hash = hashlib.sha256((SHADERS/'water_distance.hlsl').read_bytes()).hexdigest()
    if any(manifest['shaders'].get(entry, {}).get('source_sha256') != water_hash for entry in WATER_DISTANCE_ENTRIES):
        raise SystemExit('Water distance source differs from its offline shader build.')
    # All shader modifications must pass the offline compile/SM3 gate first.
    actor_entries = ('AOActorPrepare', 'HBAOActorContactBloom', 'GTAOActorContactBloom', 'HBAOActorOnly', 'GTAOActorOnly')
    effects = (SHADERS/'effects.hlsl').read_bytes()
    source_hash = hashlib.sha256(effects).hexdigest()
    # Every ps_3_0 entry compiled from effects.hlsl alone must carry the current source hash.
    if manifest.get('source_sha256') != source_hash or any(
            info.get('source_sha256') != source_hash for entry, info in manifest['shaders'].items()
            if 'target' not in info and entry not in actor_entries and entry not in WATER_DISTANCE_ENTRIES and entry not in VBAO_ENTRIES):
        raise SystemExit('Shader source differs from the offline build; run scripts/shaders/compile_shaders.py.')
    vbao_hash = vbao_source_hash(SHADERS)
    if manifest.get('vbao_source_sha256') != vbao_hash or any(
            manifest['shaders'].get(entry, {}).get('source_sha256') != vbao_hash for entry in VBAO_ENTRIES):
        raise SystemExit('VBAO source differs from the offline build; rebuild all six VBAO entries.')
    actor_hash = hashlib.sha256(effects + b'\n' + (SHADERS/'ao_actor.hlsl').read_bytes()).hexdigest()
    if actor_hash != manifest.get('actor_source_sha256'):
        raise SystemExit('Actor AO source differs from the offline build; rebuild all actor shader entries.')
    for entry in actor_entries:
        if manifest['shaders'].get(entry, {}).get('source_sha256') != actor_hash:
            raise SystemExit(f'{entry} has stale actor AO dependencies; rebuild all actor shader entries.')
    world_manifest = json.loads((SHADERS/'world-shader-build.json').read_text(encoding='utf-8'))
    from shaders.shader_sources import source_hashes, world_source_bytes
    from shaders.compile_world_shaders import ENTRIES, NORMAL_ENTRIES, normal_sources
    world_source = SHADERS/'world_effects.hlsl'
    world_hash = hashlib.sha256(world_source_bytes(world_source)).hexdigest()
    if (world_manifest.get('sources') != source_hashes(world_source) or world_manifest['source_sha256'] != world_hash or
        any(world_manifest['shaders'][entry]['source_sha256'] != world_hash for entry, _ in ENTRIES if entry not in NORMAL_ENTRIES)):
        raise SystemExit('World shader source or an include differs from the offline build.')
    normal_inputs=normal_sources()
    if (world_manifest.get('normal_sources')!=normal_inputs or
        any(world_manifest['shaders'][entry]['source_sha256']!=normal_inputs['world_normals.hlsl'] for entry in NORMAL_ENTRIES)):
        raise SystemExit('World normal inputs differ from the offline build. Recompile all normal entries.')
    transition_manifest = json.loads((SHADERS/'shadow-transition-shader-build.json').read_text(encoding='utf-8'))
    if transition_manifest['sources'] != source_hashes(SHADERS/'shadow_transition.hlsl'):
        raise SystemExit('Shadow transition source differs from offline build; run scripts/shaders/compile_shadow_transition_shaders.py.')
    for name, metadata in transition_manifest['shaders'].items():
        if hashlib.sha256((northlight_paths.COMPILED/(name+'.bin')).read_bytes()).hexdigest() != metadata['sha256']:
            raise SystemExit(f'{name} differs from the validated shadow transition build.')
    local_manifest = json.loads((SHADERS/'local-light-shader-build.json').read_text(encoding='utf-8'))
    volume_manifest = json.loads((SHADERS/'fog-volume-shader-build.json').read_text(encoding='utf-8'))
    if volume_manifest['sources'] != source_hashes(SHADERS/'fog_volume.hlsl'):
        raise SystemExit('Volume fog source differs from offline build; run scripts/shaders/compile_fog_volume_shaders.py.')
    for name, metadata in volume_manifest['shaders'].items():
        if hashlib.sha256((northlight_paths.COMPILED/(name+'.bin')).read_bytes()).hexdigest() != metadata['sha256']:
            raise SystemExit(f'{name} differs from the validated volume fog build.')
    if source_hashes(SHADERS/'local_light_effects.hlsl') != local_manifest.get('sources'):
        raise SystemExit('Local light shader source differs from offline build.')
    if hashlib.sha256((ROOT/'shaders/compile_local_light_shaders.py').read_bytes()).hexdigest() != local_manifest.get('derivative_hoist_sha256'):
        raise SystemExit('Local light shader transform differs from offline build; run scripts/shaders/compile_local_light_shaders.py.')
    celestial_manifest = json.loads((SHADERS/'celestial-disc-shader-build.json').read_text(encoding='utf-8'))
    if (source_hashes(SHADERS/'celestial_disc_effects.hlsl') != celestial_manifest.get('sources') or
        celestial_manifest['sources']['celestial_disc_effects.hlsl'] != celestial_manifest['source_sha256']):
        raise SystemExit('Celestial disc shader source differs from offline build.')
    static_manifest = json.loads((SHADERS/'static-shadow-shader-build.json').read_text(encoding='utf-8'))
    if hashlib.sha256((SHADERS/'static_shadow_effects.hlsl').read_bytes()).hexdigest() != static_manifest['source_sha256']:
        raise SystemExit('Static caster shader source differs from offline build.')
    surface_manifest = json.loads((SHADERS/'surface-shader-build.json').read_text(encoding='utf-8'))
    if (hashlib.sha256((SHADERS/'surface_effects.hlsl').read_bytes()).hexdigest() != surface_manifest['source_sha256'] or
            hashlib.sha256((SHADERS/'lens_coatings.hlsli').read_bytes()).hexdigest() != surface_manifest.get('lens_coatings_sha256') or
            hashlib.sha256((SHADERS/'snow_lens.hlsli').read_bytes()).hexdigest() != surface_manifest.get('snow_lens_sha256') or
            hashlib.sha256((SHADERS/'heat_shimmer.hlsli').read_bytes()).hexdigest() != surface_manifest.get('heat_shimmer_sha256') or
            hashlib.sha256((SHADERS/'rain_lens.hlsli').read_bytes()).hexdigest() != surface_manifest.get('rain_lens_sha256')):
        raise SystemExit('Surface shader source differs from offline build.')
    weather_art = (northlight_paths.GENERATED/'weather_texture_data.h').read_text(encoding='utf-8')
    for name in ('camera-frost.png','snow-flocs.png'):
        expected = hashlib.sha256((SHADERS/'assets'/name).read_bytes()).hexdigest()
        if f'// source-sha256 {name} {expected}' not in weather_art:
            raise SystemExit('Weather art differs from embedded materials; run scripts/generate_weather_art.py.')
    hdr_manifest = json.loads((SHADERS/'hdr-shader-build.json').read_text(encoding='utf-8'))
    if (hashlib.sha256((SHADERS/'hdr_effects.hlsl').read_bytes()).hexdigest() != hdr_manifest['source_sha256'] or
            hashlib.sha256((SHADERS/'world_effects_transfer.hlsl').read_bytes()).hexdigest() != hdr_manifest.get('transfer_sha256') or
            hashlib.sha256((SHADERS/'hdr_emission.hlsli').read_bytes()).hexdigest() != hdr_manifest.get('emission_sha256') or
            hashlib.sha256((SHADERS/'hdr_output.hlsli').read_bytes()).hexdigest() != hdr_manifest.get('output_sha256') or
            hashlib.sha256((SHADERS/'wide_bloom.hlsl').read_bytes()).hexdigest() != hdr_manifest.get('wide_bloom_sha256')):
        raise SystemExit('HDR shader source differs from offline build; run scripts/shaders/compile_hdr_shaders.py.')
    aurora_manifest = json.loads((SHADERS/'aurora-shader-build.json').read_text(encoding='utf-8'))
    if (hashlib.sha256((SHADERS/'aurora_emission.hlsl').read_bytes()).hexdigest() != aurora_manifest['source_sha256'] or
            hashlib.sha256((SHADERS/'aurora_light_transfer.hlsli').read_bytes()).hexdigest() != aurora_manifest.get('transfer_sha256')):
        raise SystemExit('Aurora emission shader source differs from offline build; run scripts/shaders/compile_aurora_shaders.py.')
    bump_digest=hashlib.sha256((SHADERS/"auto_bump_normal.hlsl").read_bytes()).hexdigest()
    if any(m.get("bump_include_sha256")!=bump_digest for m in (world_manifest,local_manifest)):
        raise SystemExit("Auto bump include differs from the offline build.")
    bump_manifest=json.loads((SHADERS/"auto-bump-shader-build.json").read_text(encoding='utf-8'))
    if bump_manifest["source_sha256"]!=hashlib.sha256((SHADERS/"auto_bump_capture.hlsl").read_bytes()).hexdigest():
        raise SystemExit("Auto bump capture differs from the offline build.")
    if bump_manifest.get("normal_source_sha256")!=hashlib.sha256((SHADERS/"auto_normal_generate.hlsl").read_bytes()).hexdigest():
        raise SystemExit("Automatic normal-map generator differs from the offline build.")
    if any(digest!=hashlib.sha256((SHADERS/name).read_bytes()).hexdigest() for name,digest in bump_manifest.get('parallax_source_sha256',{}).items()):
        raise SystemExit("Parallax shaders differ from the offline build.")
    from build_renderer_assets import prepare, FILENAME, built_path
    output_dll = PROFILE_DLL if profile_symbols else STAND_DLL if stand_replay else DEV_DLL if dev_tuning else DLL
    if arguments.memmap_sites:
        output_dll = DLL.with_name('frd9-memmap.dll')
    exports = northlight_paths.src('frd9.def')
    if x64 or x86_on12:
        output_dll = northlight_paths.out() / ('x64-profile-proxy' if x64 and profile_symbols else 'x64-proxy' if x64 else 'x86-on12-proxy') / 'd3d9.dll'
    if arguments.offscreen:
        output_dll = northlight_paths.out() / 'x64-offscreen-proxy' / 'd3d9.dll' if x64 else OFFSCREEN_DLL
    if native_static:
        output_dll = northlight_paths.out() / 'x64-native' / 'northlight-native.lib'
    output_dll.parent.mkdir(parents=True, exist_ok=True)
    asset_key = 'x64-native' if native_static else 'd3d9-x64' if x64 else 'd3d9-x86-on12' if x86_on12 else output_dll.stem
    assets_dir = northlight_paths.out() / 'renderer-assets' / asset_key
    assets = prepare(assets_dir)
    if x64 and not native_static:
        # Keep ordinals in the common definition. AMD64 has no stdcall aliases.
        x64_exports = assets_dir / 'd3d9.def'
        x64_exports.write_text(re.sub(r'=\w+@\d+', '', exports.read_text(encoding='utf-8')).replace(
            'LIBRARY frd9', 'LIBRARY d3d9'), encoding='ascii')
        exports = x64_exports
    print('Resources', assets['raw_bytes'], '->', assets['bytes'], 'bytes', flush=True)
    identity = source_identity()
    built_utc = datetime.now(timezone.utc).strftime('%Y-%m-%d %H:%M:%S UTC')
    print('Source identity', identity, flush=True)
    print('Build time', built_utc, flush=True)
    # The identity and time change on every build. Keep them out of the shared
    # flags so Zig reuses the cached objects of unchanged sources; only this file
    # recompiles. Its nonce also changes every build, so Zig always relinks and
    # link_renderer always sees the lld-link command it reconstructs.
    build_info = assets_dir / 'build_info.cpp'
    build_info.write_text(f'// Generated by scripts/build_renderer.py; build {uuid.uuid4().hex}\n'
                          f'extern const char northlight_source_id[]="{identity}";\n'
                          f'extern const char northlight_build_utc[]="{built_utc}";\n', encoding='utf-8')
    command = [str(zig), 'c++', '-target', target, '-O2', '-shared',
               '-DNORTHLIGHT_BUILD_INFO_EXTERN=1',
               CXX_STANDARD, '-fno-rtti', '-ffunction-sections', '-fdata-sections',
               '-DNORTHLIGHT_EXTERNAL_ASSETS=1', '-I', str(assets_dir),
               '-Wall', '-Wextra', '-Wno-microsoft-exception-spec',
               *northlight_paths.include_flags(),
               *[str(northlight_paths.src(n)) for n in ('renderer.cpp', 'world_gi.cpp', 'world_mesh_plan.cpp', 'static_shadow_scene.cpp', 'renderer_assets.cpp')],
               str(build_info),
               str(exports),
               # Settings overlay (src/overlay/) and the vendored Dear ImGui it draws with (src/imgui/, configured by northlight_imconfig.h).
               '-DIMGUI_USER_CONFIG="northlight_imconfig.h"',
               *[str(northlight_paths.src(n)) for n in OVERLAY_SOURCES],
               '-luser32', '-luuid', '-o', str(output_dll)]
    water = northlight_paths.REPO / 'tideglass'
    command[command.index('-luser32'):command.index('-luser32')] = [
        '-DNORTHLIGHT_WATER=1',
        *['-I' + str(water / folder) for folder in ('src', 'integrations', 'generated')],
        str(water / 'src/surface_depth.cpp'), str(water / 'src/screen_pass.cpp'),
    ]
    if x64:
        command.insert(command.index('-luser32'), str(water / 'src/client/ground.cpp'))
    if not x64:
        command.insert(command.index('-luser32'), '-DNORTHLIGHT_X86_D3D9ON12=1')
        if not stand_replay:
            copy = assets_dir / 'client_snapshot_copy.obj'
            build_client_copy(zig, env, copy)
            command[command.index('-luser32'):command.index('-luser32')] = [
                '-DNORTHLIGHT_X86_SNAPSHOT_COPY=1', str(copy)]
    if arguments.memmap_sites:
        command[command.index('-shared'):command.index('-shared')] = [
            '-g', '-DNORTHLIGHT_MEMMAP_SITES=1', str(northlight_paths.src('memmap_cpp_sites.cpp'))]
    if profile_symbols:
        command[command.index('-shared'):command.index('-shared')] = ['-g', '-DNORTHLIGHT_PROFILE_BUILD=1']
    if arguments.offscreen:
        command.insert(command.index('-shared'), '-DNORTHLIGHT_OFFSCREEN_HOST=1')
    if dev_tuning:
        # Developer-only zone tuning (scripts/dev_tuning/). The DLL carries a marker that renderer/build_packages.py refuses.
        command.insert(command.index('-luser32'), '-DNORTHLIGHT_DEV_TUNING=1')
        print('Building the DEV TUNING variant (NORTHLIGHT DEV TUNING BUILD): not for release packages.')
    if stand_replay:
        command.insert(command.index('-luser32'), '-DNORTHLIGHT_REPLAY_STAND=1')
        print('Building the STAND REPLAY variant: imported context only, not for game installation.')
    if native_static:
        build_native_static(command, output_dll)
    else:
        link_renderer(command, env, output_dll)
    bundle = output_dll.with_name(FILENAME) if x64 or x86_on12 else built_path(output_dll)
    shutil.copyfile(assets_dir/FILENAME, bundle)
    print('Built', output_dll, 'and', bundle)

if __name__ == '__main__':
    main()
