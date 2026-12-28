"""Build the x64 D3D11 add-on or run its hardware image tests with MSVC."""
import argparse
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
from tempfile import NamedTemporaryFile
from zipfile import ZIP_DEFLATED, ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp


def environment():
    if os.environ.get('VSCMD_ARG_TGT_ARCH') == 'x64':
        return os.environ.copy()
    locator = Path(os.environ['ProgramFiles(x86)']) / 'Microsoft Visual Studio/Installer/vswhere.exe'
    installation = subprocess.check_output(
        [locator, '-latest', '-products', '*', '-requires', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64',
         '-property', 'installationPath'], text=True).strip()
    tool = Path(installation) / 'VC/Auxiliary/Build/vcvars64.bat'
    if not installation or not tool.is_file():
        raise SystemExit('Install the x64 Visual C++ build tools and Windows SDK.')
    env = os.environ.copy()
    env['NORTHLIGHT_VCVARS_BATCH'] = str(tool)
    result = subprocess.check_output('cmd.exe /u /d /c call "%NORTHLIGHT_VCVARS_BATCH%" >nul && set',
                                     env=env, encoding='utf-16-le')
    return dict(line.split('=', 1) for line in result.splitlines() if '=' in line and not line.startswith('='))


def build_generator(out, gpu_test, env):
    """Use Ninja for independent shader jobs when available. Keep existing CMake trees intact."""
    if (out / 'CMakeCache.txt').is_file():
        return [], gpu_test and (out / 'build.ninja').is_file()
    if gpu_test:
        bundled = fp.REPO / '.local/tools/northlight-host-python/bin/ninja.exe'
        ninja = shutil.which('ninja', path=env.get('Path', env.get('PATH'))) or bundled
        if Path(ninja).is_file():
            return ['-G', 'Ninja', f'-DCMAKE_MAKE_PROGRAM={ninja}'], True
    return ['-G', 'NMake Makefiles'], False


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, default=fp.out() / 'd3d11')
    parser.add_argument('--sdk', type=Path, help='ReShade 6.8.0 SDK include directory')
    parser.add_argument('--engine', type=Path, help='Build the offline SM3 translator from a wowdecomp source tree')
    parser.add_argument('--gpu-test', action='store_true')
    parser.add_argument('--package', action='store_true', help='Create the x64 add-on distribution in the build directory')
    parser.add_argument('--version', default='dev', help='Version recorded in the player installer')
    parser.add_argument('--shader-pack', type=Path, help='Also create every shader in this compiled pack on the hardware')
    materials = parser.add_mutually_exclusive_group()
    materials.add_argument('--material-cache', type=Path, help='Validate a locally generated material cache on the GPU')
    materials.add_argument('--client', type=Path, help='Generate the material cache from this client with --engine')
    parser.add_argument('--liquid-cache', type=Path, help='Include a locally generated terrain and indoor liquid archive')
    parser.add_argument('--liquid-style-cache', type=Path, help='Include locally generated authored ocean and river colours')
    parser.add_argument('--emission-cache', type=Path, help='Include the client-derived world and sky emission texture identity catalog')
    parser.add_argument('--spell-fog-cache', type=Path, help='Validate or package client-derived SpellFog shaders')
    args = parser.parse_args()
    env = environment()
    bundled = fp.REPO / '.local/tools/northlight-host-python/cmake/data/bin/cmake.exe'
    cmake = os.environ.get('NORTHLIGHT_CMAKE') or shutil.which('cmake', path=env.get('Path', env.get('PATH'))) or bundled
    sdk = args.sdk or Path(os.environ.get('RESHADE_INCLUDE', fp.REPO / '.local/reshade-sdk-6.8.0/include'))
    if not (sdk / 'reshade.hpp').is_file():
        parser.error('Supply the ReShade SDK with --sdk or RESHADE_INCLUDE.')
    if args.shader_pack and not args.gpu_test:
        parser.error('--shader-pack requires --gpu-test')
    if (args.material_cache or args.client) and not args.gpu_test:
        parser.error('Material cache validation requires --gpu-test')
    if args.client and not args.engine:
        parser.error('--client requires --engine to build the stock shader translator')
    out = args.out.resolve()
    generator, parallel = build_generator(out, args.gpu_test, env)
    configure = [cmake, '-S', fp.SRC / 'd3d11', '-B', out, *generator, '-DCMAKE_BUILD_TYPE=Release',
                 '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded',  # player tools need no separate VC runtime
                 f'-DRESHADE_INCLUDE={sdk.resolve()}', f'-DPython3_EXECUTABLE={sys.executable}',
                 f'-DWOWDECOMP_SOURCE={args.engine.resolve() if args.engine else ""}']
    subprocess.run(configure, env=env, check=True)
    targets = ['d3d11_contact_gpu' if args.gpu_test else 'NorthlightD3D11']
    if args.engine:
        targets.append('translate_d3d11')
    jobs = ['--parallel', str(min(8, os.cpu_count() or 4))] if parallel else []
    subprocess.run([cmake, '--build', out, *jobs, '--target', *targets], env=env, check=True)
    material_cache = args.material_cache
    liquid_cache = args.liquid_cache
    liquid_style_cache = args.liquid_style_cache
    emission_cache = args.emission_cache
    spell_fog_cache = args.spell_fog_cache
    if args.client:
        local_emission = args.client / 'northlight-emission.bin'
        if emission_cache is None and local_emission.is_file():
            emission_cache = local_emission
        liquid_cache = out / 'northlight-liquids-d3d11.bin'
        subprocess.run([sys.executable, fp.REPO / 'scripts/build_d3d11_liquids.py', '--client', args.client.resolve(),
                        '--output', liquid_cache], env=env, check=True)
        if liquid_style_cache is None:
            liquid_style_cache = out / 'northlight-liquid-styles-d3d11.bin'
            subprocess.run([sys.executable, fp.REPO / 'scripts/build_d3d11_liquid_styles.py', '--client', args.client.resolve(),
                            '--output', liquid_style_cache], env=env, check=True)
        material_cache = out / 'northlight-materials-d3d11.bin'
        subprocess.run([sys.executable, fp.REPO / 'scripts/shaders/build_d3d11_materials.py',
                        '--translator', out / 'translate_d3d11.exe', '--client', args.client.resolve(),
                        '--output', material_cache], env=env, check=True)
        if spell_fog_cache is None:
            spell_fog_cache = out / 'northlight-spell-fog-d3d11.bin'
            subprocess.run([sys.executable, fp.REPO / 'scripts/shaders/build_d3d11_spell_fog.py',
                            '--translator', out / 'translate_d3d11.exe', '--client', args.client.resolve(),
                            '--output', spell_fog_cache], env=env, check=True)
    if args.gpu_test:
        command = [out / 'd3d11_contact_gpu.exe']
        if args.shader_pack:
            command.append(args.shader_pack.resolve())
        if material_cache:
            command.extend(['--materials', material_cache.resolve()])
        if spell_fog_cache:
            command.extend(['--spell-fog', spell_fog_cache.resolve()])
        subprocess.run(command, env=env, check=True)
    if args.package:
        addon = out / 'NorthlightD3D11.addon64'
        binary = addon.read_bytes()
        offset, = struct.unpack_from('<I', binary, 60)
        if binary[:2] != b'MZ' or binary[offset:offset+6] != b'PE\0\0\x64\x86':
            raise ValueError('The D3D11 package requires a Windows AMD64 binary')
        inputs = {addon.name: addon, 'README.md': fp.REPO / 'docs/x64-d3d11.md',
                  'LICENSE': fp.REPO / 'LICENSE', 'licenses/Tideglass.txt': fp.REPO / 'tideglass/LICENSE',
                  'licenses/ReShade-SDK.txt': sdk.resolve().parent / 'LICENSE.md',
                  'licenses/ao-methods.txt': fp.REPO / 'licenses/ao-methods.txt'}
        inputs['northlight-heat-shimmer.json'] = fp.REPO / 'client-config/northlight-heat-shimmer.json'
        inputs['licenses/miniz.txt'] = fp.REPO / 'licenses/miniz.txt'
        inputs['licenses/Dear-ImGui.txt'] = sdk.resolve().parent / 'deps/imgui/LICENSE.txt'
        package = out / 'Northlight-D3D11-x64.zip'
        if liquid_cache:
            inputs['northlight-liquids-d3d11.bin'] = liquid_cache
            package = out / 'Northlight-D3D11-x64-local.zip'
        if liquid_style_cache:
            inputs['northlight-liquid-styles-d3d11.bin'] = liquid_style_cache
            package = out / 'Northlight-D3D11-x64-local.zip'
        if emission_cache:
            inputs['northlight-emission.bin'] = emission_cache
            package = out / 'Northlight-D3D11-x64-local.zip'
        if material_cache:
            inputs['northlight-materials-d3d11.bin'] = material_cache
            package = out / 'Northlight-D3D11-x64-local.zip'
        if spell_fog_cache:
            inputs['northlight-spell-fog-d3d11.bin'] = spell_fog_cache
            package = out / 'Northlight-D3D11-x64-local.zip'
        tools = {}
        if args.engine and package.name == 'Northlight-D3D11-x64.zip':
            from package_x64_backend import installer_files
            tools = installer_files('d3d11', binary, translator=out / 'translate_d3d11.exe',
                                    metadata={'version': args.version})
        with NamedTemporaryFile(dir=out, suffix='.zip', delete=False) as temporary:
            path = Path(temporary.name)
        try:
            with ZipFile(path, 'w', compression=ZIP_DEFLATED) as archive:
                for name, source in inputs.items():
                    archive.write(source, name)
                for name, data in tools.items():
                    archive.writestr(name, data)
            with ZipFile(path) as archive:
                for name, data in tools.items():
                    if archive.read(name) != data:
                        raise ValueError(f'Installer verification failed for {name}')
                for name, source in inputs.items():
                    if archive.read(name) != source.read_bytes():
                        raise ValueError(f'Package verification failed for {name}')
            path.replace(package)
        finally:
            path.unlink(missing_ok=True)
        print(f'Verified {package}')


if __name__ == '__main__':
    main()
