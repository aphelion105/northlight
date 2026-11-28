"""Build the Northlight host and cooperative Tideglass core from this checkout."""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys

import tideglass_source

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import northlight_paths as fp


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     epilog='The pinned StormLib dependency requires CMake 3.25 or later.')
    parser.add_argument('--storm-source', type=Path, help='existing clean checkout of the pinned StormLib revision')
    parser.add_argument('--jobs', type=int, default=2,
                        help='parallel jobs for the Tideglass core build (the renderer build sets its own)')
    parser.add_argument('--x64', action='store_true', help='build the standalone AMD64 proxy and Tideglass core')
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be positive')
    try:
        tideglass_source.verify()
    except (OSError, ValueError) as error:
        parser.error(str(error))
    for tool in ('cmake', 'ninja'):
        if not shutil.which(tool):
            parser.error(f'Put {tool} on PATH')
    build = fp.out() / ('tideglass-x64' if args.x64 else 'tideglass')
    architecture = 'x86_64' if args.x64 else 'i686'
    configure = ['cmake', '-S', ROOT / 'tideglass', '-B', build, '-G', 'Ninja',
                 '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_SYSTEM_NAME=Windows']
    for key, binary in [('C', 'clang'), ('CXX', 'clang++'), ('RC', 'windres')]:
        tool = shutil.which(f'{architecture}-w64-mingw32-{binary}')
        if not tool:
            parser.error(f'Put the llvm-mingw {architecture} cross-toolchain on PATH')
        # Keep the triple-prefixed name: llvm-mingw wrappers derive their target from argv[0].
        configure.append(f'-DCMAKE_{key}_COMPILER={Path(tool).absolute().as_posix()}')
    configure.append('-DSTORM_SOURCE=' + (args.storm_source.resolve().as_posix() if args.storm_source else ''))
    # Start from an empty cache so flags, build type or generator from an earlier
    # development configure (for example WATER_VISUAL_CLOCK) never reach the player core.
    (build / 'CMakeCache.txt').unlink(missing_ok=True)
    subprocess.run(configure, check=True)
    subprocess.run(['cmake', '--build', build, '--target', 'water-core', '--parallel', str(args.jobs)], check=True)
    subprocess.run([sys.executable, ROOT / 'scripts/build_renderer.py', *(['--x64'] if args.x64 else [])], check=True)
    if args.x64:
        proxy = fp.out() / 'x64-proxy'
        products = (proxy / 'd3d9.dll', proxy / 'northlight-assets.bin', proxy / 'water-core.dll')
        shutil.copyfile(build / 'water-core.dll', products[-1])
    else:
        products = (fp.RENDERER / 'frd9.dll', fp.RENDERER / 'northlight-assets.bin', build / 'water-core.dll')
    for product in products:
        print(product)


if __name__ == '__main__':
    try:
        main()
    except subprocess.CalledProcessError as error:
        sys.exit(error.returncode)
