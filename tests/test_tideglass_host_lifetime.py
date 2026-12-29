# northlight-test: requires=windows-exe,zig
"""Exercise the shared Tideglass worker, legacy liquid ABI and COM ownership."""
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp


def main():
    out = fp.output_dir()
    tg = fp.REPO / 'tideglass'
    flags = [fp.zig(), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17',
             '-DNOMINMAX', '-DWATER_COOPERATIVE_BUILD', '-O0', '-UNDEBUG',
             '-I', tg / 'src', '-I', tg / 'integrations', '-I', tg / 'generated']
    exe = out / 'tideglass-host-lifetime.exe'
    env = fp.zig_env()
    subprocess.run([*flags, fp.TESTS / 'tideglass_host_lifetime.cpp',
                    tg / 'src/client/liquid.cpp', tg / 'src/surface_depth.cpp',
                    tg / 'src/screen_pass.cpp', '-ldxguid', '-o', exe],
                   env=env, check=True, timeout=600)
    failures = []
    for case in ('ground', 'observe6', 'observe7', 'observe8', 'observe9', 'scene6',
                 'scene7', 'scene8', 'bridge', 'managed', 'default', 'capture'):
        try:
            subprocess.run([exe, case], check=True, timeout=15)
        except (subprocess.CalledProcessError, subprocess.TimeoutExpired) as error:
            failures.append(f'{case} failed: {error}')
    static = out / 'check-lava.cpp'
    static.write_text('#include "client/engine.cpp"\n'
                      'static_assert(std::is_same_v<decltype(engine::g_lavaDrawnAt),'
                      'std::atomic<uint64_t>>, "Game and render threads share one atomic clock");\n',
                      encoding='utf-8')
    if subprocess.run([*flags, '-c', static, '-o', out / 'check-lava.obj'], env=env, timeout=180).returncode:
        failures.append('lava timestamp')
    assert not failures, '\n'.join(failures)


if __name__ == '__main__':
    main()
